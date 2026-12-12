// TinyDeck Rally, the CYD's renderer. See render.h.
#include "render.h"
#include "stage.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <limits.h>
#include <initializer_list>
#include <stdio.h>

#if defined(ARDUINO) || defined(ESP_PLATFORM)
#include "esp_timer.h"
#include "esp_heap_caps.h"
static inline uint32_t now_us() { return (uint32_t)esp_timer_get_time(); }
static void *ralloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL); }
#else
#include <chrono>
static inline uint32_t now_us()
{
    using namespace std::chrono;
    return (uint32_t)duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
static void *ralloc(size_t n) { return malloc(n); }
#endif

uint32_t g_rus[4];
uint32_t g_rband[6];
uint32_t g_cnt[6];
#if defined(ARDUINO) || defined(ESP_PLATFORM)
#define CNT(i, v)
#else
#define CNT(i, v) (g_cnt[i] += (v))
#endif
   // host profiling: raster calls, past the y test, rows, spans, pixels, quads   // core 1's share of render_band: sky, car, road, sprites, terrain, shadow+dust

P3 pnorm(const P3 &a)
{
    float l = sqrtf(pdot(a, a));
    return l > 1e-9f ? a * (1 / l) : P3(0, 1, 0);
}

uint16_t rgb(int r, int g, int b)
{
    uint16_t c = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    return (uint16_t)((c >> 8) | (c << 8));
}

namespace {

// ---------------------------------------------------------------- colours
struct RGB { float r, g, b; };
inline RGB mix(RGB a, RGB b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
inline RGB scale(RGB a, float k) { return {a.r * k, a.g * k, a.b * k}; }
inline uint16_t pack565(RGB c)
{
    int r = (int)c.r, g = (int)c.g, b = (int)c.b;
    r = r < 0 ? 0 : r > 255 ? 255 : r;
    g = g < 0 ? 0 : g > 255 ? 255 : g;
    b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
inline RGB unpack565(uint16_t c) { return {(float)((c >> 11) << 3), (float)(((c >> 5) & 63) << 2), (float)((c & 31) << 3)}; }

struct Palette {
    RGB grass, grass2, verge, road_c, road_rut, road_edge, road_line, rock, canopy, sky_top, sky_hor, haze;
    float fog_d;   // m: how far the haze reaches
};
const Palette PAL[TH_COUNT] = {
    // forest (Finland: pines, birch, lakes of light)
    {{74, 116, 42}, {98, 128, 50}, {118, 96, 64}, {156, 138, 108}, {116, 100, 78}, {136, 118, 90}, {170, 152, 120}, {118, 116, 110}, {30, 58, 30},
     {58, 112, 196}, {176, 204, 228}, {170, 192, 210}, 900},
    // snow (Sweden, Norway)
    {{230, 236, 246}, {212, 222, 240}, {222, 228, 240}, {184, 188, 198}, {132, 136, 148}, {206, 212, 224}, {226, 232, 244}, {92, 96, 104}, {34, 56, 44},
     {70, 120, 200}, {200, 216, 236}, {198, 212, 230}, 750},
    // desert (Morocco)
    {{214, 158, 96}, {200, 140, 84}, {206, 156, 102}, {196, 156, 114}, {164, 124, 88}, {184, 144, 104}, {204, 166, 124}, {176, 100, 58}, {120, 110, 60},
     {66, 130, 212}, {222, 210, 190}, {226, 204, 172}, 1300},
    // tarmac (French and Italian Alps)
    {{90, 130, 50}, {112, 140, 64}, {112, 96, 70}, {64, 64, 68}, {52, 52, 56}, {58, 58, 62}, {232, 232, 226}, {140, 138, 130}, {38, 68, 34},
     {54, 108, 204}, {168, 196, 228}, {166, 190, 220}, 1100},
};
const Palette *P = &PAL[0];

// ---------------------------------------------------------------- the camera
Camera C;
constexpr float CX = RW / 2.0f, CY = RH / 2.0f;
constexpr float NEAR = 0.25f;
constexpr float ZS = 67108864.0f;    // depth buffer: 1/z x 2^26
const P3 SUN = pnorm(P3(-0.45f, 0.78f, -0.43f));
float fog_lut[65];                   // haze by depth, 0..1, every 25 m
inline float fog_at(float z)
{
    float f = z * (1 / 25.0f);
    if (f >= 64) return fog_lut[64];
    int i = (int)f;
    return fog_lut[i] + (fog_lut[i + 1] - fog_lut[i]) * (f - i);
}

// screen vertex: projected position (or camera-space position when OC_NEAR), depth, colour
enum { OC_L = 1, OC_R = 2, OC_T = 4, OC_B = 8, OC_NEAR = 16 };
struct SV {
    float x, y, iz;
    uint16_t c;
    uint8_t oc, pad;
};

inline void xform(const P3 &w, RGB col, bool fog, SV &o, float zbias = 1)
{
    P3 d = w - C.pos;
    float X = pdot(d, C.r), Y = pdot(d, C.u), Z = pdot(d, C.f);
    if (fog) col = mix(col, P->haze, fog_at(Z > 0 ? Z : 0));
    o.c = pack565(col);
    if (Z < NEAR) {
        o.x = X, o.y = Y, o.iz = Z;
        o.oc = OC_NEAR;
        return;
    }
    float iz = 1 / Z;
    o.x = CX + C.fpx * X * iz;
    o.y = CY - C.fpx * Y * iz;
    o.iz = iz * zbias;
    o.oc = (o.x < 0 ? OC_L : 0) | (o.x > RW ? OC_R : 0) | (o.y < 0 ? OC_T : 0) | (o.y > RH ? OC_B : 0);
}
// back to camera space (for clipping a polygon that crosses the near plane)
inline P3 cam_of(const SV &v)
{
    if (v.oc & OC_NEAR) return {v.x, v.y, v.iz};
    float Z = 1 / v.iz;
    return {(v.x - CX) * Z / C.fpx, (CY - v.y) * Z / C.fpx, Z};
}

// ---------------------------------------------------------------- the rasterizer
struct RV { float x, y, iz, r, g, b; };
enum { M_SOLID, M_SHADOW, M_STIPPLE };

struct Band {
    uint16_t *buf;
    int32_t *zb;
    int by, x0, x1;
};
int32_t *g_zb;   // RW x BANDH, shared by the cores (each writes only its own columns)

inline uint16_t swap16(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }
// ceil without the library call (the ESP32 has no instruction for it)
inline int iceil(float x)
{
    if (x > 30000) return 30000;
    if (x < -30000) return -30000;
    int i = (int)x;
    return i + (x > (float)i);
}


static inline int32_t fx12(float v) { return (int32_t)(v * 4096.0f); }
static inline int32_t clamp_col(int32_t v) { return v < 0 ? 0 : v > 0xFFFFFF ? 0xFFFFFF : v; }
// a span's colour step, adjusted so its far end stays in range
static inline int32_t span_step(int32_t v, int32_t d, int n)
{
    if (n <= 1) return d;
    int32_t e = v + d * (n - 1);
    if (e >= 0 && e <= 0xFFFFFF) return d;
    return ((e < 0 ? 0 : 0xFFFFFF) - v) / (n - 1);
}

HOT void raster(const Band &B, const RV &v0, const RV &v1, const RV &v2, int mode)
{
    CNT(0, 1);
    // sort by y (pointers, not copies)
    const RV *pa = &v0, *pb = &v1, *pc = &v2, *pt;
    if (pb->y < pa->y) { pt = pa; pa = pb; pb = pt; }
    if (pc->y < pa->y) { pt = pa; pa = pc; pc = pt; }
    if (pc->y < pb->y) { pt = pb; pb = pc; pc = pt; }
    const RV &a = *pa, &b = *pb, &c = *pc;
    int ys = iceil(a.y - 0.5f), ye = iceil(c.y - 0.5f);
    if (ys < B.by) ys = B.by;
    if (ye > B.by + BANDH) ye = B.by + BANDH;
    if (ys >= ye) return;
    CNT(1, 1);
    int ym = iceil(b.y - 0.5f);
    float e1y = b.y - a.y, e2y = c.y - a.y, e1x = b.x - a.x, e2x = c.x - a.x;
    float area = e1x * e2y - e2x * e1y;
    if (area > -0.05f && area < 0.05f) return;
    float ia = 1 / area;
    float dzx = ((b.iz - a.iz) * e2y - (c.iz - a.iz) * e1y) * ia, dzy = ((c.iz - a.iz) * e1x - (b.iz - a.iz) * e2x) * ia;
    bool flat = a.r == b.r && a.r == c.r && a.g == b.g && a.g == c.g && a.b == b.b && a.b == c.b;
    float ar = a.r, ag = a.g, ab = a.b;
    if (!flat && (area < 6 && area > -6)) {   // tiny: one colour (huge gradients would overshoot)
        ar = (a.r + b.r + c.r) * (1 / 3.0f), ag = (a.g + b.g + c.g) * (1 / 3.0f), ab = (a.b + b.b + c.b) * (1 / 3.0f);
        flat = true;
    }
    // from here on everything steps in integers: x in 20.12, depth in ZS units, colours in 8.16,
    // kept at the column xr0 (near the triangle) so the products stay small
    int xr0 = (int)a.x;
    float fy0 = ys + 0.5f - a.y, fx0 = xr0 + 0.5f - a.x;
    int32_t z_row = (int32_t)((a.iz + dzx * fx0 + dzy * fy0) * ZS), z_dx = (int32_t)(dzx * ZS), z_dy = (int32_t)(dzy * ZS);
    int32_t r_row = 0, g_row = 0, b_row = 0, r_dx = 0, g_dx = 0, b_dx = 0, r_dy = 0, g_dy = 0, b_dy = 0;
    uint16_t fc = 0;
    if (flat) fc = swap16(pack565({ar, ag, ab}));
    else {
        float drx = ((b.r - a.r) * e2y - (c.r - a.r) * e1y) * ia, dry = ((c.r - a.r) * e1x - (b.r - a.r) * e2x) * ia;
        float dgx = ((b.g - a.g) * e2y - (c.g - a.g) * e1y) * ia, dgy = ((c.g - a.g) * e1x - (b.g - a.g) * e2x) * ia;
        float dbx = ((b.b - a.b) * e2y - (c.b - a.b) * e1y) * ia, dby = ((c.b - a.b) * e1x - (b.b - a.b) * e2x) * ia;
        r_row = (int32_t)((a.r + drx * fx0 + dry * fy0) * 65536), r_dx = (int32_t)(drx * 65536), r_dy = (int32_t)(dry * 65536);
        g_row = (int32_t)((a.g + dgx * fx0 + dgy * fy0) * 65536), g_dx = (int32_t)(dgx * 65536), g_dy = (int32_t)(dgy * 65536);
        b_row = (int32_t)((a.b + dbx * fx0 + dby * fy0) * 65536), b_dx = (int32_t)(dbx * 65536), b_dy = (int32_t)(dby * 65536);
    }
    // the edges: the long one a->c; the short ones a->b, then b->c (slopes: one divide each)
    float s02 = e2x * (1 / e2y);
    int32_t xl = fx12(a.x + (ys + 0.5f - a.y) * s02), sl = fx12(s02);
    const bool mid_left = area < 0;   // b is left of the long edge (screen y down)
    int32_t xsh, ssh;
    bool second = ys >= ym;
    if (!second) { float s01 = e1x / e1y; xsh = fx12(a.x + (ys + 0.5f - a.y) * s01); ssh = fx12(s01); }
    else { float s12 = c.y > b.y ? (c.x - b.x) / (c.y - b.y) : 0; xsh = fx12(b.x + (ys + 0.5f - b.y) * s12); ssh = fx12(s12); }
    const int x0 = B.x0, x1 = B.x1;
    uint16_t *prow = B.buf + (ys - B.by) * RW;
    int32_t *zrow = B.zb + (ys - B.by) * RW;
    for (int y = ys; y < ye; y++) {
        if (!second && y >= ym) {
            second = true;
            float s12 = c.y > b.y ? (c.x - b.x) / (c.y - b.y) : 0;
            xsh = fx12(b.x + (y + 0.5f - b.y) * s12);
            ssh = fx12(s12);
        }
        int32_t Lx = mid_left ? xsh : xl, Rx = mid_left ? xl : xsh;
        int xs = (Lx + 2047) >> 12, xe = (Rx + 2047) >> 12;   // ceil(x - 0.5)
        if (xs < x0) xs = x0;
        if (xe > x1) xe = x1;
        int n = xe - xs;
        CNT(2, 1);
        if (n > 0) {
            CNT(3, 1); CNT(4, n);
            int dx = xs - xr0;
            int32_t iz = z_row + z_dx * dx;
            const int32_t zdx = z_dx;
            uint16_t *p = prow + xs;
            int32_t *zp = zrow + xs;
            if (mode == M_SHADOW) {
                for (int i = 0; i < n; i++, iz += zdx)
                    if (iz + (iz >> 5) > zp[i]) {
                        uint16_t v = swap16(p[i]);
                        p[i] = swap16((uint16_t)(((v >> 1) & 0x7BEF) + ((v >> 2) & 0x39E7)));
                    }
            } else if (flat) {
                if (mode == M_STIPPLE) {
                    for (int i = 0, x = xs; i < n; i++, x++, iz += zdx)
                        if (((x ^ y) & 1) && iz > zp[i]) { zp[i] = iz; p[i] = fc; }
                } else {
                    for (int i = 0; i < n; i++, iz += zdx)
                        if (iz > zp[i]) { zp[i] = iz; p[i] = fc; }
                }
            } else {
                int32_t r = clamp_col(r_row + r_dx * dx), g = clamp_col(g_row + g_dx * dx), bb = clamp_col(b_row + b_dx * dx);
                const int32_t dr = span_step(r, r_dx, n), dg = span_step(g, g_dx, n), db = span_step(bb, b_dx, n);
                // hidden runs are skipped cheaply; the colour is worked out where a visible run starts
                int i = 0;
                while (i < n) {
                    while (iz <= zp[i]) { iz += zdx; if (++i >= n) goto span_done; }
                    int32_t cr = r + dr * i, cg = g + dg * i, cb = bb + db * i;
                    do {
                        zp[i] = iz;
                        uint32_t cc = ((uint32_t)(cr >> 19) << 11) | ((uint32_t)(cg >> 18) << 5) | (uint32_t)(cb >> 19);
                        p[i] = (uint16_t)((cc >> 8) | (cc << 8));
                        iz += zdx, cr += dr, cg += dg, cb += db;
                    } while (++i < n && iz > zp[i]);
                }
            span_done:;
            }
        }
        prow += RW, zrow += RW, xl += sl, xsh += ssh;
        z_row += z_dy, r_row += r_dy, g_row += g_dy, b_row += b_dy;
    }
}

inline RV rv_of(const SV &v)
{
    RGB c = unpack565(v.c);
    return {v.x, v.y, v.iz, c.r, c.g, c.b};
}

// a polygon in camera space (some of it behind the near plane): clip, project, draw
struct CV { P3 p; RGB c; };
HOT void raster_clip(const Band &B, const CV *in, int n, int mode, float zbias = 1)
{
    CV out[8];
    int m = 0;
    for (int i = 0; i < n; i++) {
        const CV &a = in[i], &b = in[(i + 1) % n];
        bool ain = a.p.z >= NEAR, bin = b.p.z >= NEAR;
        if (ain) out[m++] = a;
        if (ain != bin && m < 8) {
            float t = (NEAR - a.p.z) / (b.p.z - a.p.z);
            out[m++] = {a.p + (b.p - a.p) * t, mix(a.c, b.c, t)};
        }
    }
    if (m < 3) return;
    RV v[8];
    for (int i = 0; i < m; i++) {
        float iz = 1 / out[i].p.z;
        v[i] = {CX + C.fpx * out[i].p.x * iz, CY - C.fpx * out[i].p.y * iz, iz * zbias, out[i].c.r, out[i].c.g, out[i].c.b};
    }
    for (int i = 1; i + 1 < m; i++) raster(B, v[0], v[i], v[i + 1], mode);
}

// a quad of screen vertices (a b c d around)
HOT void quad(const Band &B, const SV &a, const SV &b, const SV &c, const SV &d, bool flip)
{
    CNT(5, 1);
    uint8_t all = a.oc & b.oc & c.oc & d.oc;
    if (all) return;
    uint8_t any = a.oc | b.oc | c.oc | d.oc;
    if (any & OC_NEAR) {
        CV p[4] = {{cam_of(a), unpack565(a.c)}, {cam_of(b), unpack565(b.c)}, {cam_of(c), unpack565(c.c)}, {cam_of(d), unpack565(d.c)}};
        raster_clip(B, p, 4, M_SOLID);
        return;
    }
    float y0 = fminf(fminf(a.y, b.y), fminf(c.y, d.y)), y1 = fmaxf(fmaxf(a.y, b.y), fmaxf(c.y, d.y));
    if (y1 < B.by || y0 >= B.by + BANDH) return;
    float x0 = fminf(fminf(a.x, b.x), fminf(c.x, d.x)), x1 = fmaxf(fmaxf(a.x, b.x), fmaxf(c.x, d.x));
    if (x1 < B.x0 || x0 >= B.x1) return;
    RV A = rv_of(a), Bv = rv_of(b), Cc = rv_of(c), D = rv_of(d);
    if (!flip) { raster(B, A, Bv, Cc, M_SOLID); raster(B, A, Cc, D, M_SOLID); }
    else { raster(B, A, Bv, D, M_SOLID); raster(B, Bv, Cc, D, M_SOLID); }
}

// ---------------------------------------------------------------- terrain: nested scrolling grids
constexpr int NL = 7;     // levels: 2, 4, 8 .. 128 m cells
constexpr int N = 16;     // cells across a level
constexpr int S = N + 1;  // vertices across
struct Level {
    float cell;
    int ox = INT_MIN, oz = 0;    // the window's first vertex (in cells of this level)
    int16_t *h;                  // S x S, toroidal: heights (1/16 m)
    uint16_t *col;               // its colour (RGB565, before haze)
    SV *sv;                      // S x S, window order: this frame's screen vertices
    float rmin[N], rmax[N];      // per row of cells: the screen rows it covers
    uint8_t rnear[N];
    int hx0, hx1, hz0, hz1;      // the hole the finer level fills (cells)
};
Level LV[NL];
bool g_mem_ok = false;
int g_stage_gen = 0;

inline int wrapS(int a) { a %= S; return a < 0 ? a + S : a; }
inline uint32_t hsh(int x, int z) { uint32_t h = (uint32_t)x * 374761393u + (uint32_t)z * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); }

// the colour of the land at a point, for level k
uint16_t land_colour(int k, float x, float z, const GroundSample &g)
{
    const int th = g_stage.theme;
    RGB c;
    float patch = stage_noise(x * 0.013f, z * 0.013f);   // big patches of lighter and darker ground
    switch (g.surf) {
        case SF_GRAVEL: case SF_TARMAC: case SF_ICE:
            c = k >= 2 ? P->verge : P->road_c;   // the road ribbon draws the road; far away keep the land
            break;
        case SF_DIRT: c = P->verge; break;
        case SF_ROCK: c = mix(P->rock, P->grass, th == TH_SNOW ? 0.0f : 0.15f); break;
        case SF_SAND: c = mix(P->grass, P->grass2, patch); break;
        case SF_SNOW: c = th == TH_SNOW ? mix(P->grass, P->grass2, patch) : P->verge; break;
        default: c = mix(P->grass, P->grass2, patch); break;
    }
    if (th == TH_DESERT && g.surf == SF_ROCK) c = P->rock;
    // forest far away: the canopy instead of single trees (they are drawn up close)
    if (k >= 4 && g.road_d > 14 && g.surf != SF_ROCK && th != TH_DESERT) {
        float dens = th == TH_FOREST ? 0.9f : th == TH_SNOW ? 0.6f : 0.5f;
        float n2 = stage_noise(x * 0.004f + 40, z * 0.004f);
        float t = dens * (n2 > 0.35f ? 1.0f : n2 / 0.35f);
        c = mix(c, P->canopy, t);
    }
    // shading, and some grain up close
    float sh = g.shade;
    if (th == TH_SNOW) { c = scale(c, 0.55f + 0.45f * sh); c.b += (1.1f - sh) * 30; }
    else c = scale(c, sh);
    if (k <= 1) {
        float j = ((hsh((int)(x * 2), (int)(z * 2)) & 255) / 255.0f - 0.5f) * 0.16f;
        c = scale(c, 1 + j);
    }
    return pack565(c);
}

void level_fill(Level &L, int k, int gx, int gz)
{
    float x = gx * L.cell, z = gz * L.cell;
    GroundSample g;
    g_stage.sample(x, z, &g);
    int i = wrapS(gz) * S + wrapS(gx);
    float h = g.h * 16;
    L.h[i] = (int16_t)(h < -32000 ? -32000 : h > 32000 ? 32000 : h);
    L.col[i] = land_colour(k, x, z, g);
}

void level_update(Level &L, int k)
{
    float c = L.cell;
    int nox = 2 * (int)floorf(C.pos.x / (2 * c)) - N / 2;
    int noz = 2 * (int)floorf(C.pos.z / (2 * c)) - N / 2;
    bool all = L.ox == INT_MIN || abs(nox - L.ox) >= S || abs(noz - L.oz) >= S;
    if (!all && nox == L.ox && noz == L.oz) return;
    for (int gz = noz; gz < noz + S; gz++)
        for (int gx = nox; gx < nox + S; gx++)
            if (all || gx < L.ox || gx >= L.ox + S || gz < L.oz || gz >= L.oz + S) level_fill(L, k, gx, gz);
    L.ox = nox, L.oz = noz;
}

void level_transform(Level &L, int k)
{
    for (int j = 0; j < S; j++)
        for (int i = 0; i < S; i++) {
            int gx = L.ox + i, gz = L.oz + j;
            int ti = wrapS(gz) * S + wrapS(gx);
            float y = L.h[ti] * (1 / 16.0f);
            RGB col = unpack565(L.col[ti]);
            // the outer edge of a finer level: its odd vertices lie on the coarser level's edge, so
            // the two meet without cracks
            if (k < NL - 1) {
                bool ex = (j == 0 || j == N) && (gx & 1), ez = (i == 0 || i == N) && (gz & 1);
                if (ex || ez) {
                    int ta = ex ? wrapS(gz) * S + wrapS(gx - 1) : wrapS(gz - 1) * S + wrapS(gx);
                    int tb = ex ? wrapS(gz) * S + wrapS(gx + 1) : wrapS(gz + 1) * S + wrapS(gx);
                    y = (L.h[ta] + L.h[tb]) * (1 / 32.0f);
                    col = mix(unpack565(L.col[ta]), unpack565(L.col[tb]), 0.5f);
                }
            }
            xform(P3(gx * L.cell, y, gz * L.cell), col, true, L.sv[j * S + i]);
        }
    // the screen rows each row of cells covers
    for (int j = 0; j < N; j++) {
        float mn = 1e9f, mx = -1e9f;
        uint8_t nr = 0;
        for (int jj = j; jj <= j + 1; jj++)
            for (int i = 0; i < S; i++) {
                const SV &v = L.sv[jj * S + i];
                if (v.oc & OC_NEAR) { nr = 1; continue; }
                mn = fminf(mn, v.y), mx = fmaxf(mx, v.y);
            }
        L.rmin[j] = mn, L.rmax[j] = mx, L.rnear[j] = nr;
    }
}

void level_holes()
{
    for (int k = 0; k < NL; k++) {
        Level &L = LV[k];
        if (k > 0) {
            const Level &F = LV[k - 1];
            L.hx0 = F.ox / 2 - L.ox, L.hx1 = L.hx0 + N / 2;
            L.hz0 = F.oz / 2 - L.oz, L.hz1 = L.hz0 + N / 2;
        } else L.hx0 = L.hx1 = L.hz0 = L.hz1 = -1;
    }
}

// every visible terrain cell, listed under each band it touches (built once a frame)
constexpr int NBANDS = RH / BANDH, BIN_CAP = 4600;
uint16_t *g_bin;                 // cell refs: level << 10 | j << 5 | i
uint16_t g_bin_start[NBANDS + 1];
int g_bin_over = 0;

inline bool cell_bands(const Level &L, int j, int i, int *b0, int *b1)
{
    const SV &a = L.sv[j * S + i], &b = L.sv[j * S + i + 1], &c = L.sv[(j + 1) * S + i + 1], &d = L.sv[(j + 1) * S + i];
    if (a.oc & b.oc & c.oc & d.oc) return false;
    if ((a.oc | b.oc | c.oc | d.oc) & OC_NEAR) { *b0 = 0; *b1 = NBANDS - 1; return true; }
    float y0 = fminf(fminf(a.y, b.y), fminf(c.y, d.y)), y1 = fmaxf(fmaxf(a.y, b.y), fmaxf(c.y, d.y));
    int q0 = (int)y0 / BANDH, q1 = (int)y1 / BANDH;
    if (y0 < 0) q0 = 0;
    if (q1 >= NBANDS) q1 = NBANDS - 1;
    if (y1 < 0 || q0 >= NBANDS) return false;
    *b0 = q0, *b1 = q1;
    return true;
}

void bin_terrain()
{
    uint16_t cnt[NBANDS + 1] = {0};
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1) {
            int acc = 0;
            for (int b = 0; b < NBANDS; b++) { g_bin_start[b] = (uint16_t)acc; acc += cnt[b]; cnt[b] = g_bin_start[b]; }
            g_bin_start[NBANDS] = (uint16_t)acc;
            g_bin_over = acc > BIN_CAP;
            if (g_bin_over) return;
        }
        // nearest level first: what it covers hides the coarser levels behind it
        for (int k = 0; k < NL; k++) {
            const Level &L = LV[k];
            for (int j = 0; j < N; j++) {
                if (!L.rnear[j] && (L.rmax[j] < 0 || L.rmin[j] >= RH)) continue;
                bool hr = j >= L.hz0 && j < L.hz1;
                for (int i = 0; i < N; i++) {
                    if (hr && i >= L.hx0 && i < L.hx1) { i = L.hx1 - 1; continue; }
                    int b0, b1;
                    if (!cell_bands(L, j, i, &b0, &b1)) continue;
                    for (int b = b0; b <= b1; b++) {
                        if (pass == 0) cnt[b]++;
                        else g_bin[cnt[b]++] = (uint16_t)(k << 10 | j << 5 | i);
                    }
                }
            }
        }
    }
}

HOT void terrain_draw(const Band &B)
{
    int band = B.by / BANDH;
    for (int q = g_bin_start[band]; q < g_bin_start[band + 1]; q++) {
        uint16_t ref = g_bin[q];
        const Level &L = LV[ref >> 10];
        int j = (ref >> 5) & 31, i = ref & 31;
        const SV *r0 = L.sv + j * S, *r1 = r0 + S;
        bool flip = ((L.ox + i + L.oz + j) & 1) != 0;
        quad(B, r0[i], r0[i + 1], r1[i + 1], r1[i], flip);
    }
}

HOT void level_draw(const Band &B, const Level &L)
{
    for (int j = 0; j < N; j++) {
        if (!L.rnear[j] && (L.rmax[j] < B.by || L.rmin[j] >= B.by + BANDH)) continue;
        bool inhole_row = j >= L.hz0 && j < L.hz1;
        const SV *r0 = L.sv + j * S, *r1 = r0 + S;
        for (int i = 0; i < N; i++) {
            if (inhole_row && i >= L.hx0 && i < L.hx1) { i = L.hx1 - 1; continue; }
            bool flip = ((L.ox + i + L.oz + j) & 1) != 0;
            quad(B, r0[i], r0[i + 1], r1[i + 1], r1[i], flip);
        }
    }
}

// ---------------------------------------------------------------- the road ribbon
constexpr int ROAD_MAXV = 760, ROAD_MAXROW = 200;
SV *g_rsv;
struct RRow { int16_t v; uint8_t n; uint8_t joins; float ymin, ymax; uint8_t ocand, ocor; };   // joins: connects to the next row
RRow g_rrow[ROAD_MAXROW];
int g_nrrow = 0, g_nrsv = 0;
constexpr float ROAD_VIEW = 700;

struct Prof { float d; bool abs_from_edge; uint8_t col; };   // col: 0 edge, 1 line, 2 rut, 3 centre, 4 loose
// across the road, left to right (d < 0 left)
const Prof PROF_GRAVEL[] = {{-1, false, 0}, {-0.82f, false, 4}, {-0.48f, false, 2}, {0, false, 3}, {0.48f, false, 2}, {0.82f, false, 4}, {1, false, 0}};
const Prof PROF_TARMAC[] = {{-1, false, 1}, {-0.93f, false, 1}, {-0.925f, false, 3}, {-0.5f, false, 2}, {0, false, 3}, {0.5f, false, 2}, {0.925f, false, 3}, {0.93f, false, 1}, {1, false, 1}};
const Prof PROF_FAR[] = {{-1, false, 0}, {0, false, 3}, {1, false, 0}};

void road_row(float s, float dist, bool fine)
{
    const Stage &st = g_stage;
    bool tarmac = st.theme == TH_TARMAC;
    const Prof *pf = fine ? (tarmac ? PROF_TARMAC : PROF_GRAVEL) : PROF_FAR;
    int np = fine ? (tarmac ? 9 : 7) : 3;
    if (g_nrrow >= ROAD_MAXROW || g_nrsv + np > ROAD_MAXV) return;
    RoadPt p = st.at(s);
    RoadPt a = st.at(s - 1), b = st.at(s + 1);
    float tx = b.x - a.x, tz = b.z - a.z;
    float il = 1 / sqrtf(tx * tx + tz * tz + 1e-9f);
    tx *= il, tz *= il;
    float rx = tz, rz = -tx;   // right of the direction of travel
    // a little variation along the road, so speed shows on it
    float var = 1 + (((hsh((int)(s / 2), 7) & 255) / 255.0f) - 0.5f) * 0.10f;
    RRow &R = g_rrow[g_nrrow++];
    R.v = (int16_t)g_nrsv;
    R.n = (uint8_t)np;
    R.joins = 0;
    R.ymin = 1e9f, R.ymax = -1e9f;
    R.ocand = 0xFF, R.ocor = 0;
    float w = st.half_w;
    for (int k = 0; k < np; k++) {
        float d = pf[k].d * w;
        float y = p.h - p.bank * d - 0.012f * d * d + 0.03f;
        RGB c;
        switch (pf[k].col) {
            case 0: c = P->road_edge; break;
            case 1: c = P->road_line; break;
            case 2: c = P->road_rut; break;
            case 4: c = mix(P->road_c, P->road_edge, 0.5f); break;
            default: c = P->road_c; break;
        }
        if (!fine && pf[k].col == 3) c = mix(P->road_c, P->road_rut, 0.35f);
        if (pf[k].col != 1) c = scale(c, var);
        // the light on a banked road
        c = scale(c, 1 + p.bank * (d < 0 ? 0.6f : -0.6f) * 0);
        SV &v = g_rsv[g_nrsv++];
        xform(P3(p.x + rx * d, y, p.z + rz * d), c, true, v, 1.012f);
        R.ocand &= v.oc;
        R.ocor |= v.oc;
        if (!(v.oc & OC_NEAR)) R.ymin = fminf(R.ymin, v.y), R.ymax = fmaxf(R.ymax, v.y);
    }
    (void)dist;
}

void road_build()
{
    g_nrrow = g_nrsv = 0;
    const Stage &st = g_stage;
    if (!st.pt) return;
    const float KN = 16;
    int nk = (int)(st.length / KN);
    float prev_d = 1e9f;
    bool open = false;
    for (int k = 0; k < nk; k++) {
        float s0 = k * KN;
        RoadPt p0 = st.at(s0), p1 = st.at(s0 + KN);
        float d0 = hypotf(p0.x - C.pos.x, p0.z - C.pos.z), d1 = hypotf(p1.x - C.pos.x, p1.z - C.pos.z);
        float dm = fminf(d0, d1);
        // skip what is far, or wholly behind the camera
        bool vis = dm < ROAD_VIEW;
        if (vis && dm > 30) {
            float f0 = (p0.x - C.pos.x) * C.f.x + (p0.z - C.pos.z) * C.f.z, f1 = (p1.x - C.pos.x) * C.f.x + (p1.z - C.pos.z) * C.f.z;
            float hl = sqrtf(C.f.x * C.f.x + C.f.z * C.f.z) + 1e-6f;
            if (f0 / hl < -20 && f1 / hl < -20) vis = false;
        }
        if (!vis) {
            if (open && g_nrrow) g_rrow[g_nrrow - 1].joins = 0;
            open = false;
            continue;
        }
        int sub = dm < 25 ? 8 : dm < 60 ? 4 : dm < 160 ? 2 : 1;
        bool fine = dm < 110;
        for (int q = open ? 1 : 0; q <= sub; q++) {
            if (g_nrrow >= ROAD_MAXROW - 1) break;
            float s = s0 + KN * q / sub;
            if (open && g_nrrow) g_rrow[g_nrrow - 1].joins = 1;
            road_row(s, dm, fine);
            open = true;
        }
        prev_d = dm;
    }
    if (g_nrrow) g_rrow[g_nrrow - 1].joins = 0;
    (void)prev_d;
}

HOT void road_draw(const Band &B)
{
    for (int r = 0; r + 1 < g_nrrow; r++) {
        const RRow &A = g_rrow[r], &Bq = g_rrow[r + 1];
        if (!A.joins) continue;
        if (A.ocand & Bq.ocand) continue;
        bool nr = (A.ocor | Bq.ocor) & OC_NEAR;
        if (!nr && (fmaxf(A.ymax, Bq.ymax) < B.by || fminf(A.ymin, Bq.ymin) >= B.by + BANDH)) continue;
        const SV *va = g_rsv + A.v, *vb = g_rsv + Bq.v;
        if (A.n == Bq.n) {
            for (int k = 0; k + 1 < A.n; k++) quad(B, va[k], va[k + 1], vb[k + 1], vb[k], false);
        } else {
            // a fine row meets a coarse one: the fine row's edges and centre
            const SV *f = A.n > Bq.n ? va : vb, *c = A.n > Bq.n ? vb : va;
            int nf = A.n > Bq.n ? A.n : Bq.n;
            int idx[3] = {0, nf / 2, nf - 1};
            for (int k = 0; k < 2; k++) {
                if (f == va) quad(B, f[idx[k]], f[idx[k + 1]], c[k + 1], c[k], false);
                else quad(B, c[k], c[k + 1], f[idx[k + 1]], f[idx[k]], false);
            }
        }
    }
}

// ---------------------------------------------------------------- trees, poles, rocks
constexpr int TS = 36;   // cells of the tree cache across (8 m each)
struct TObj { int16_t x, z, y; uint8_t kind, size; };   // 1/8 m; size 1/4 m
TObj *g_tc;
int g_tox = INT_MIN, g_toz = 0;
inline int wrapT(int a) { a %= TS; return a < 0 ? a + TS : a; }

void tree_fill(int cx, int cz)
{
    Obj o[2];
    int n = g_stage.objects(cx, cz, o);
    TObj &t = g_tc[wrapT(cz) * TS + wrapT(cx)];
    t.kind = OB_NONE;
    for (int i = 0; i < n; i++)
        if (o[i].kind != OB_POLE) {
            t = {(int16_t)(o[i].x * 8), (int16_t)(o[i].z * 8), (int16_t)(o[i].y * 8), o[i].kind, (uint8_t)fminf(255, o[i].size * 4)};
            break;
        }
}

void trees_update()
{
    int nox = (int)floorf(C.pos.x / OBJ_CELL) - TS / 2, noz = (int)floorf(C.pos.z / OBJ_CELL) - TS / 2;
    bool all = g_tox == INT_MIN || abs(nox - g_tox) >= TS || abs(noz - g_toz) >= TS;
    if (!all && nox == g_tox && noz == g_toz) return;
    for (int cz = noz; cz < noz + TS; cz++)
        for (int cx = nox; cx < nox + TS; cx++)
            if (all || cx < g_tox || cx >= g_tox + TS || cz < g_toz || cz >= g_toz + TS) tree_fill(cx, cz);
    g_tox = nox, g_toz = noz;
}

struct Sprite { float x, y, iz, h; uint16_t c1, c2; uint8_t kind, pad; };   // base centre, height in px
constexpr int MAXSPR = 300;
Sprite *g_spr;
int g_nspr = 0;

void sprite_add(float wx, float wy, float wz, float size, uint8_t kind)
{
    if (g_nspr >= MAXSPR) return;
    P3 d = P3(wx, wy, wz) - C.pos;
    float Z = pdot(d, C.f);
    if (Z < 1.0f || Z > 170) return;
    float X = pdot(d, C.r), Y = pdot(d, C.u);
    float iz = 1 / Z;
    float sx = CX + C.fpx * X * iz, sy = CY - C.fpx * Y * iz;
    float h = C.fpx * size * iz;
    if (h < 1.5f) return;
    float hw = h * 0.5f;
    if (sx + hw < 0 || sx - hw > RW || sy < 0 || sy - h > RH) return;
    float fog = fog_at(Z);
    RGB a, b;
    switch (kind) {
        case OB_PINE: a = {34, 74, 34}; b = {58, 58, 40}; break;
        case OB_SNOWPINE: a = {40, 70, 52}; b = {232, 238, 248}; break;
        case OB_BIRCH: a = {84, 126, 46}; b = {226, 222, 210}; break;
        case OB_CACTUS: a = {70, 112, 52}; b = {50, 88, 40}; break;
        case OB_ROCK: a = {150, 98, 62}; b = {112, 72, 46}; break;
        case OB_POLE: a = {20, 20, 22}; b = {236, 236, 236}; break;
        default: a = {80, 80, 80}; b = a; break;
    }
    Sprite &s = g_spr[g_nspr++];
    s = {sx, sy, iz, h, pack565(mix(a, P->haze, fog)), pack565(mix(b, P->haze, fog)), kind, 0};
}

void objects_build()
{
    g_nspr = 0;
    // trees from the cache, nearest rings first (so the near ones win when the list fills up)
    int ccx = (int)floorf(C.pos.x / OBJ_CELL), ccz = (int)floorf(C.pos.z / OBJ_CELL);
    for (int ring = 0; ring < TS / 2; ring++)
        for (int dz = -ring; dz <= ring; dz++)
            for (int dx = -ring; dx <= ring; dx++) {
                if (abs(dx) != ring && abs(dz) != ring) continue;
                int cx = ccx + dx, cz = ccz + dz;
                // in front of the camera (roughly)?
                float fx = dx * C.f.x + dz * C.f.z;
                if (ring > 2 && fx < -1.5f) continue;
                if (cx < g_tox || cx >= g_tox + TS || cz < g_toz || cz >= g_toz + TS) continue;
                const TObj &t = g_tc[wrapT(cz) * TS + wrapT(cx)];
                if (t.kind == OB_NONE) continue;
                sprite_add(t.x / 8.0f, t.y / 8.0f, t.z / 8.0f, t.size / 4.0f, t.kind);
            }
    // the marker poles, every 32 m on alternate sides
    const Stage &st = g_stage;
    if (st.theme != TH_DESERT && st.pt) {
        RoadHit rh;
        float sc = st.road(C.pos.x, C.pos.z, &rh) ? rh.s : -1;
        if (sc >= 0)
            for (float s = floorf((sc - 40) / 32) * 32; s < sc + 170; s += 32) {
                if (s < 0) continue;
                RoadPt p = st.at(s), q = st.at(s + 1);
                float ex = q.x - p.x, ez = q.z - p.z;
                float inv = 1 / sqrtf(ex * ex + ez * ez + 1e-6f);
                ex *= inv, ez *= inv;
                float side = ((int)(s / 32)) & 1 ? 1.0f : -1.0f;
                float px = p.x + ez * side * (st.half_w + 1.6f), pz = p.z - ex * side * (st.half_w + 1.6f);
                sprite_add(px, st.ground(px, pz), pz, 1.0f, OB_POLE);
            }
    }
}

// fill a screen rectangle at one depth
HOT void rect(const Band &B, float x0, float y0, float x1, float y1, int32_t iz, uint16_t c)
{
    int xs = iceil(x0 - 0.5f), xe = iceil(x1 - 0.5f), ys = iceil(y0 - 0.5f), ye = iceil(y1 - 0.5f);
    if (xe <= xs) xe = xs + 1;   // never thinner than a pixel
    if (ye <= ys) ye = ys + 1;
    if (xs < B.x0) xs = B.x0;
    if (xe > B.x1) xe = B.x1;
    if (ys < B.by) ys = B.by;
    if (ye > B.by + BANDH) ye = B.by + BANDH;
    uint16_t sc = swap16(c);
    for (int y = ys; y < ye; y++) {
        uint16_t *p = B.buf + (y - B.by) * RW;
        int32_t *z = B.zb + (y - B.by) * RW;
        for (int x = xs; x < xe; x++)
            if (iz > z[x]) { z[x] = iz; p[x] = sc; }
    }
}
inline void stri(const Band &B, float ax, float ay, float bx, float by, float cx, float cy, float iz, uint16_t c)
{
    RGB k = unpack565(c);
    RV p{ax, ay, iz, k.r, k.g, k.b}, q{bx, by, iz, k.r, k.g, k.b}, r{cx, cy, iz, k.r, k.g, k.b};
    raster(B, p, q, r, M_SOLID);
}

// a tree tier: a triangle with its point at the top, the left half lit, the right half in shade
HOT void tier(const Band &B, float x, float yt, float yb, float w, int32_t iz, uint16_t cl, uint16_t cr)
{
    int ys = iceil(yt - 0.5f), ye = iceil(yb - 0.5f);
    if (ys < B.by) ys = B.by;
    if (ye > B.by + BANDH) ye = B.by + BANDH;
    if (ys >= ye) return;
    float k = w / (yb - yt + 1e-3f);
    uint16_t sl = swap16(cl), sr = swap16(cr);
    int xm = iceil(x - 0.5f);
    for (int y = ys; y < ye; y++) {
        float hw = (y + 0.5f - yt) * k;
        int xs = iceil(x - hw - 0.5f), xe = iceil(x + hw - 0.5f);
        if (xe <= xs) { xe = xs + 1; }
        if (xs < B.x0) xs = B.x0;
        if (xe > B.x1) xe = B.x1;
        uint16_t *p = B.buf + (y - B.by) * RW;
        int32_t *z = B.zb + (y - B.by) * RW;
        for (int xx = xs; xx < xe; xx++)
            if (iz > z[xx]) { z[xx] = iz; p[xx] = xx < xm ? sl : sr; }
    }
}

// a round crown (an ellipse), lit on the left
HOT void blob(const Band &B, float x, float y, float rx, float ry, int32_t iz, uint16_t cl, uint16_t cr)
{
    int ys = iceil(y - ry - 0.5f), ye = iceil(y + ry - 0.5f);
    if (ys < B.by) ys = B.by;
    if (ye > B.by + BANDH) ye = B.by + BANDH;
    uint16_t sl = swap16(cl), sr = swap16(cr);
    int xm = iceil(x - rx * 0.2f);
    for (int yy = ys; yy < ye; yy++) {
        float dy = (yy + 0.5f - y) / ry, w2 = 1 - dy * dy;
        if (w2 <= 0) continue;
        float hw = rx * sqrtf(w2);
        int xs = iceil(x - hw - 0.5f), xe = iceil(x + hw - 0.5f);
        if (xs < B.x0) xs = B.x0;
        if (xe > B.x1) xe = B.x1;
        uint16_t *p = B.buf + (yy - B.by) * RW;
        int32_t *z = B.zb + (yy - B.by) * RW;
        for (int xx = xs; xx < xe; xx++)
            if (iz > z[xx]) { z[xx] = iz; p[xx] = xx < xm ? sl : sr; }
    }
}

HOT void sprites_draw(const Band &B)
{
    for (int i = 0; i < g_nspr; i++) {
        const Sprite &s = g_spr[i];
        if (s.y < B.by || s.y - s.h >= B.by + BANDH) continue;
        float hw = s.h * 0.5f;
        if (s.x + hw < B.x0 || s.x - hw >= B.x1) continue;
        int32_t iz = (int32_t)(s.iz * ZS);
        float x = s.x, y = s.y, h = s.h;
        RGB a = unpack565(s.c1);
        uint16_t dark = pack565(scale(a, 0.72f)), light = pack565(scale(a, 1.15f));
        switch (s.kind) {
            case OB_PINE:
            case OB_SNOWPINE: {
                // a trunk and three tiers, lit from the left
                float tw = fmaxf(0.6f, h * 0.035f);
                rect(B, x - tw, y - h * 0.22f, x + tw, y, iz, pack565({70, 52, 36}));
                int tiers = h < 8 ? 1 : 3;
                for (int t = 0; t < tiers; t++) {
                    float yb = y - h * (0.12f + 0.27f * t), yt = yb - h * (0.46f - 0.06f * t);
                    float w = h * (0.25f - 0.055f * t);
                    if (tiers == 1) { yb = y - h * 0.12f; yt = y - h; w = h * 0.25f; }
                    tier(B, x, yt, yb, w, iz, light, dark);
                    if (s.kind == OB_SNOWPINE) tier(B, x, yt, yt + (yb - yt) * 0.4f, w * 0.4f, iz + 64, s.c2, s.c2);
                }
                break;
            }
            case OB_BIRCH: {
                float tw = fmaxf(0.6f, h * 0.03f);
                rect(B, x - tw, y - h * 0.55f, x + tw, y, iz, s.c2);
                blob(B, x, y - h * 0.68f, h * 0.19f, h * 0.25f, iz, light, s.c1);
                break;
            }
            case OB_CACTUS: {
                float w = h * 0.09f;
                rect(B, x - w, y - h, x + w, y, iz, s.c1);
                rect(B, x - w * 3.2f, y - h * 0.62f, x - w * 2.0f, y - h * 0.38f, iz, s.c2);
                rect(B, x - w * 3.2f, y - h * 0.40f, x - w, y - h * 0.30f, iz, s.c2);
                rect(B, x + w * 2.0f, y - h * 0.78f, x + w * 3.2f, y - h * 0.50f, iz, s.c2);
                rect(B, x + w, y - h * 0.56f, x + w * 3.2f, y - h * 0.46f, iz, s.c2);
                break;
            }
            case OB_ROCK: {
                float w = h * 0.7f;
                stri(B, x - w, y, x - w * 0.5f, y - h * 0.8f, x, y, s.iz, s.c1);
                stri(B, x - w * 0.5f, y - h * 0.8f, x + w * 0.4f, y - h, x, y, s.iz, s.c1);
                stri(B, x, y, x + w * 0.4f, y - h, x + w, y, s.iz, s.c2);
                break;
            }
            case OB_POLE: {
                float w = fmaxf(0.5f, h * 0.06f);
                rect(B, x - w, y - h, x + w, y - h * 0.5f, iz, s.c1);
                rect(B, x - w, y - h * 0.5f, x + w, y, iz, s.c2);
                break;
            }
        }
    }
}

// ---------------------------------------------------------------- the car (and the ghost)
struct XT { float x[3], y[3], iz[3]; uint16_t c; uint8_t mode; float ymin, ymax; };
constexpr int MAXXT = 260;
XT *g_xt;
int g_nxt = 0, g_nxt_solid = 0;

void xt_push(const RV *v, int mode)
{
    if (g_nxt >= MAXXT) return;
    XT &t = g_xt[g_nxt++];
    for (int i = 0; i < 3; i++) t.x[i] = v[i].x, t.y[i] = v[i].y, t.iz[i] = v[i].iz;
    t.c = pack565({v[0].r, v[0].g, v[0].b});
    t.mode = (uint8_t)mode;
    t.ymin = fminf(fminf(v[0].y, v[1].y), v[2].y);
    t.ymax = fmaxf(fmaxf(v[0].y, v[1].y), v[2].y);
}

// a flat-coloured triangle in world space: to camera space, clipped, projected, stored
void emit(const P3 &a, const P3 &b, const P3 &c, RGB col, int mode, float zbias = 1)
{
    P3 w[3] = {a, b, c}, cs[3];
    for (int i = 0; i < 3; i++) {
        P3 d = w[i] - C.pos;
        cs[i] = {pdot(d, C.r), pdot(d, C.u), pdot(d, C.f)};
    }
    if (cs[0].z < NEAR && cs[1].z < NEAR && cs[2].z < NEAR) return;
    P3 out[4];
    int m = 0;
    for (int i = 0; i < 3; i++) {
        const P3 &p = cs[i], &q = cs[(i + 1) % 3];
        bool pin = p.z >= NEAR, qin = q.z >= NEAR;
        if (pin) out[m++] = p;
        if (pin != qin) out[m++] = p + (q - p) * ((NEAR - p.z) / (q.z - p.z));
    }
    RV v[4];
    for (int i = 0; i < m; i++) {
        float iz = 1 / out[i].z;
        v[i] = {CX + C.fpx * out[i].x * iz, CY - C.fpx * out[i].y * iz, iz * zbias, col.r, col.g, col.b};
    }
    for (int i = 1; i + 1 < m; i++) {
        RV t[3] = {v[0], v[i], v[i + 1]};
        // all off one side of the screen?
        if ((t[0].x < 0 && t[1].x < 0 && t[2].x < 0) || (t[0].x > RW && t[1].x > RW && t[2].x > RW)) continue;
        if ((t[0].y < 0 && t[1].y < 0 && t[2].y < 0) || (t[0].y > RH && t[1].y > RH && t[2].y > RH)) continue;
        xt_push(t, mode);
    }
}

// the body: cross-sections along the car (z forward), six points each, left to right over the top
struct Ring { float z; float p[6][2]; };
const Ring RINGS[] = {
    {2.06f, {{-0.80f, -0.40f}, {-0.84f, 0.02f}, {-0.70f, 0.10f}, {0.70f, 0.10f}, {0.84f, 0.02f}, {0.80f, -0.40f}}},
    {1.75f, {{-0.88f, -0.44f}, {-0.91f, 0.14f}, {-0.78f, 0.24f}, {0.78f, 0.24f}, {0.91f, 0.14f}, {0.88f, -0.44f}}},
    {0.82f, {{-0.88f, -0.44f}, {-0.91f, 0.22f}, {-0.80f, 0.32f}, {0.80f, 0.32f}, {0.91f, 0.22f}, {0.88f, -0.44f}}},
    {0.05f, {{-0.88f, -0.44f}, {-0.90f, 0.24f}, {-0.64f, 0.76f}, {0.64f, 0.76f}, {0.90f, 0.24f}, {0.88f, -0.44f}}},
    {-1.28f, {{-0.88f, -0.44f}, {-0.90f, 0.24f}, {-0.64f, 0.73f}, {0.64f, 0.73f}, {0.90f, 0.24f}, {0.88f, -0.44f}}},
    {-1.92f, {{-0.86f, -0.42f}, {-0.88f, 0.22f}, {-0.72f, 0.36f}, {0.72f, 0.36f}, {0.88f, 0.22f}, {0.86f, -0.42f}}},
    {-2.02f, {{-0.84f, -0.36f}, {-0.86f, 0.12f}, {-0.72f, 0.30f}, {0.72f, 0.30f}, {0.86f, 0.12f}, {0.84f, -0.36f}}},
};
constexpr int NRING = sizeof RINGS / sizeof RINGS[0];
enum { CW_WHITE, CW_BLUE, CW_GLASS, CW_DARK, CW_RED, CW_LIGHT, CW_TYRE, CW_RIM };
// what each panel between ring r and r+1 is, for the 6 segments (lower left, upper left, top, upper right, lower right, bottom)
const uint8_t PANEL[NRING - 1][6] = {
    {CW_BLUE, CW_WHITE, CW_WHITE, CW_WHITE, CW_BLUE, CW_DARK},
    {CW_BLUE, CW_WHITE, CW_WHITE, CW_WHITE, CW_BLUE, CW_DARK},
    {CW_BLUE, CW_GLASS, CW_GLASS, CW_GLASS, CW_BLUE, CW_DARK},
    {CW_BLUE, CW_GLASS, CW_WHITE, CW_GLASS, CW_BLUE, CW_DARK},
    {CW_BLUE, CW_GLASS, CW_GLASS, CW_GLASS, CW_BLUE, CW_DARK},
    {CW_BLUE, CW_WHITE, CW_WHITE, CW_WHITE, CW_BLUE, CW_DARK},
};
RGB car_rgb(int k, bool ghost, bool brake)
{
    if (ghost) return k == CW_GLASS || k == CW_DARK || k == CW_TYRE ? RGB{70, 110, 170} : RGB{150, 200, 255};
    switch (k) {
        case CW_WHITE: return {236, 236, 232};
        case CW_BLUE: return {26, 70, 190};
        case CW_GLASS: return {28, 36, 50};
        case CW_DARK: return {30, 30, 32};
        case CW_RED: return brake ? RGB{255, 40, 30} : RGB{140, 20, 20};
        case CW_LIGHT: return {255, 248, 214};
        case CW_TYRE: return {26, 26, 28};
        default: return {170, 172, 178};
    }
}

struct CarXf {
    const CarView *cv;
    P3 to_world(P3 b) const { return cv->pos + cv->r * b.x + cv->u * b.y + cv->f * b.z; }
};

// a lit, back-face-culled panel (the car is convex enough: a face points away from its middle)
void car_face(const CarXf &X, P3 a, P3 b, P3 c, RGB col, int mode, bool twosided = false)
{
    P3 wa = X.to_world(a), wb = X.to_world(b), wc = X.to_world(c);
    P3 n = pcross(wb - wa, wc - wa);
    P3 mid = (a + b + c) * (1 / 3.0f);
    P3 out = X.cv->r * mid.x + X.cv->u * (mid.y - 0.1f) + X.cv->f * mid.z;
    if (pdot(n, out) < 0) n = n * -1;
    P3 eye = C.pos - wa;
    if (!twosided && pdot(n, eye) <= 0) return;
    n = pnorm(n);
    float l = pdot(n, SUN);
    if (twosided && pdot(n, eye) < 0) l = -l;
    float k = 0.42f + 0.62f * (l > 0 ? l : 0);
    emit(wa, wb, wc, scale(col, k), mode);
}

void car_build(const CarView &cv, bool ghost)
{
    CarXf X{&cv};
    int mode = ghost ? M_STIPPLE : M_SOLID;
    // the body
    for (int r = 0; r + 1 < NRING; r++) {
        const Ring &A = RINGS[r], &Bq = RINGS[r + 1];
        for (int s = 0; s < 6; s++) {
            int s2 = (s + 1) % 6;
            P3 a(A.p[s][0], A.p[s][1], A.z), b(A.p[s2][0], A.p[s2][1], A.z), c(Bq.p[s2][0], Bq.p[s2][1], Bq.z), d(Bq.p[s][0], Bq.p[s][1], Bq.z);
            RGB col = car_rgb(PANEL[r][s], ghost, false);
            car_face(X, a, b, c, col, mode);
            car_face(X, a, c, d, col, mode);
        }
    }
    // the nose and the tail
    for (int e = 0; e < 2; e++) {
        const Ring &R = RINGS[e ? NRING - 1 : 0];
        RGB col = car_rgb(e ? CW_WHITE : CW_DARK, ghost, false);
        for (int s = 1; s + 1 < 6; s++)
            car_face(X, P3(R.p[0][0], R.p[0][1], R.z), P3(R.p[s][0], R.p[s][1], R.z), P3(R.p[s + 1][0], R.p[s + 1][1], R.z), col, mode);
    }
    if (!ghost) {
        // headlights, tail lights
        for (float sx : {-1.0f, 1.0f}) {
            float z = 2.075f;
            P3 a(sx * 0.44f, -0.04f, z), b(sx * 0.74f, -0.04f, z), c(sx * 0.72f, 0.07f, z - 0.01f), d(sx * 0.46f, 0.07f, z - 0.01f);
            RGB lc = car_rgb(CW_LIGHT, false, false);
            emit(X.to_world(a), X.to_world(b), X.to_world(c), lc, M_SOLID);
            emit(X.to_world(a), X.to_world(c), X.to_world(d), lc, M_SOLID);
            z = -2.035f;
            P3 e(sx * 0.56f, 0.02f, z), f(sx * 0.82f, 0.02f, z), g(sx * 0.81f, 0.15f, z), h(sx * 0.57f, 0.15f, z);
            RGB tc = car_rgb(CW_RED, false, cv.brake);
            if (cv.reverse && sx > 0) tc = {255, 255, 240};
            car_face(X, e, f, g, tc, M_SOLID, true);
            car_face(X, e, g, h, tc, M_SOLID, true);
        }
        // the rear wing
        P3 w0(-0.74f, 0.86f, -1.18f), w1(0.74f, 0.86f, -1.18f), w2(0.74f, 0.82f, -1.62f), w3(-0.74f, 0.82f, -1.62f);
        RGB wc = car_rgb(CW_BLUE, false, false);
        car_face(X, w0, w1, w2, wc, M_SOLID, true);
        car_face(X, w0, w2, w3, wc, M_SOLID, true);
        for (float sx : {-0.72f, 0.72f}) {
            P3 a(sx, 0.86f, -1.18f), b(sx, 0.82f, -1.62f), c(sx, 0.70f, -1.62f), d(sx, 0.72f, -1.24f);
            car_face(X, a, b, c, wc, M_SOLID, true);
            car_face(X, a, c, d, wc, M_SOLID, true);
        }
    }
    // the wheels: eight-sided, turning and steering
    for (int i = 0; i < 4; i++) {
        float sx = (i & 1) ? 1.0f : -1.0f;
        float wz = i < 2 ? RL_HP_ZF : RL_HP_ZR;
        P3 c0(sx * 0.84f, RL_HP_Y - (RL_REST - cv.comp[i]), wz);
        float st = cv.steer[i], cs = cosf(st), sn = sinf(st);
        // the wheel's axes in body space: axle (outward), and the two in its plane
        P3 ax(sx * cs, 0, -sx * sn);
        P3 fw(sn, 0, cs);
        P3 up(0, 1, 0);
        const float R = RL_WHEEL_R, HW = 0.11f;
        P3 rim_o[8], rim_i[8];
        for (int k = 0; k < 8; k++) {
            float a = cv.spin[i] + k * 0.7854f;
            P3 rad = fw * (R * sinf(a)) + up * (R * cosf(a));
            rim_o[k] = c0 + rad + ax * HW;
            rim_i[k] = c0 + rad - ax * HW;
        }
        RGB tyre = car_rgb(CW_TYRE, ghost, false), rim = car_rgb(CW_RIM, ghost, false);
        for (int k = 0; k < 8; k++) {
            int k2 = (k + 1) & 7;
            car_face(X, rim_o[k], rim_o[k2], rim_i[k2], tyre, mode);
            car_face(X, rim_o[k], rim_i[k2], rim_i[k], tyre, mode);
        }
        if (!ghost) {
            P3 hub = c0 + ax * (HW + 0.005f);
            for (int k = 0; k < 8; k++) {
                int k2 = (k + 1) & 7;
                P3 a = hub + (rim_o[k] - c0 - ax * HW) * 0.72f, b = hub + (rim_o[k2] - c0 - ax * HW) * 0.72f;
                car_face(X, hub, a, b, (k & 1) ? rim : scale(rim, 0.6f), M_SOLID, true);
            }
        }
    }
}

void shadow_build(const CarView &cv)
{
    // a soft-edged dark patch on the ground under the car
    P3 hr = pnorm(P3(cv.r.x, 0, cv.r.z)), hf = pnorm(P3(cv.f.x, 0, cv.f.z));
    P3 c[4];
    const float sx[4] = {-0.95f, 0.95f, 0.95f, -0.95f}, sz[4] = {2.05f, 2.05f, -2.0f, -2.0f};
    float sun_dx = -SUN.x / SUN.y * 0.5f, sun_dz = -SUN.z / SUN.y * 0.5f;   // the sun moves it a little
    for (int i = 0; i < 4; i++) {
        float x = cv.pos.x + hr.x * sx[i] + hf.x * sz[i] + sun_dx, z = cv.pos.z + hr.z * sx[i] + hf.z * sz[i] + sun_dz;
        c[i] = P3(x, g_stage.ground(x, z) + 0.06f, z);
    }
    // the car high in the air: no shadow under it to speak of
    if (cv.pos.y - c[0].y > 4) return;
    emit(c[0], c[1], c[2], {0, 0, 0}, M_SHADOW);
    emit(c[0], c[2], c[3], {0, 0, 0}, M_SHADOW);
}

// ---------------------------------------------------------------- dust
struct Part { P3 p, v; float life, max, size; uint16_t c; };
constexpr int MAXP = 110;
Part g_p[MAXP];
int g_pnext = 0;
struct PDraw { float x, y, r, iz; uint16_t c; uint8_t a; };
PDraw g_pd[MAXP];
int g_npd = 0;
uint32_t g_rng = 12345;
inline float frand() { g_rng = g_rng * 1664525u + 1013904223u; return (g_rng >> 8) * (1.0f / 16777216.0f); }

void particles_step(const CarView *cv, float dt)
{
    if (dt > 0.1f) dt = 0.1f;
    for (auto &p : g_p) {
        if (p.life <= 0) continue;
        p.life -= dt;
        p.v.y += (0.6f - p.v.y * 0.8f) * dt;   // dust rises slowly and hangs
        p.v = p.v * (1 - 1.6f * dt);
        p.p = p.p + p.v * dt;
    }
    if (cv) {
        float speed = sqrtf(0);
        (void)speed;
        for (int i = 0; i < 4; i++) {
            uint8_t sf = cv->surf[i];
            bool dusty = sf == SF_GRAVEL || sf == SF_DIRT || sf == SF_SAND || sf == SF_SNOW || sf == SF_GRASS;
            if (!dusty) continue;
            float skid = cv->skid[i] / 255.0f;
            // the rate: sliding throws up a cloud; on gravel even rolling leaves a trail
            float rate = sf == SF_GRASS ? skid * 6 : skid * 70 + (i >= 2 ? 12 : 0);
            float n = rate * dt;
            while (n > 0) {
                if (frand() > n) break;
                n -= 1;
                Part &p = g_p[g_pnext];
                g_pnext = (g_pnext + 1) % MAXP;
                float sx = (i & 1) ? 0.9f : -0.9f, sz = i < 2 ? RL_HP_ZF : RL_HP_ZR - 0.3f;
                p.p = cv->pos + cv->r * sx + cv->f * sz - cv->u * 0.55f;
                p.v = P3((frand() - 0.5f) * 3, 0.8f + frand() * 1.5f, (frand() - 0.5f) * 3) + cv->f * (-1.5f - skid * 2) + cv->r * (sx * skid);
                p.max = p.life = 0.9f + frand() * 1.1f + skid;
                p.size = 0.5f + frand() * 0.5f;
                RGB c;
                switch (sf) {
                    case SF_SNOW: c = {242, 246, 255}; break;
                    case SF_SAND: c = {226, 190, 140}; break;
                    case SF_DIRT: c = {150, 124, 92}; break;
                    case SF_GRASS: c = {110, 130, 70}; break;
                    default: c = {192, 174, 146}; break;
                }
                p.c = pack565(c);
            }
        }
    }
    g_npd = 0;
    for (auto &p : g_p) {
        if (p.life <= 0) continue;
        P3 d = p.p - C.pos;
        float Z = pdot(d, C.f);
        if (Z < 0.6f) continue;
        float age = 1 - p.life / p.max;
        float size = p.size + age * 3.4f;
        float iz = 1 / Z;
        PDraw &q = g_pd[g_npd++];
        q.x = CX + C.fpx * pdot(d, C.r) * iz;
        q.y = CY - C.fpx * pdot(d, C.u) * iz;
        q.r = fminf(17, C.fpx * size * 0.5f * iz);
        q.iz = iz;
        q.c = p.c;
        q.a = (uint8_t)(150 * (1 - age) * (1 - age) + 20);
    }
}

HOT void particles_draw(const Band &B)
{
    for (int i = 0; i < g_npd; i++) {
        const PDraw &q = g_pd[i];
        if (q.y + q.r < B.by || q.y - q.r >= B.by + BANDH || q.x + q.r < B.x0 || q.x - q.r >= B.x1) continue;
        int32_t iz = (int32_t)(q.iz * ZS);
        int ys = (int)(q.y - q.r), ye = (int)(q.y + q.r) + 1;
        if (ys < B.by) ys = B.by;
        if (ye > B.by + BANDH) ye = B.by + BANDH;
        int a = q.a;
        uint16_t half = (uint16_t)((q.c & 0xF7DE) >> 1);
        float r2 = q.r * q.r;
        for (int y = ys; y < ye; y++) {
            float dy = y + 0.5f - q.y;
            float w2 = r2 - dy * dy;
            if (w2 <= 0) continue;
            float w = sqrtf(w2);
            int xs = iceil(q.x - w - 0.5f), xe = iceil(q.x + w - 0.5f);
            if (xs < B.x0) xs = B.x0;
            if (xe > B.x1) xe = B.x1;
            uint16_t *p = B.buf + (y - B.by) * RW;
            int32_t *z = B.zb + (y - B.by) * RW;
            if (a < 90) {   // faint: half the pixels, alternating rows
                xs += (xs ^ y) & 1;
                for (int x = xs; x < xe; x += 2) {
                    if (iz <= z[x]) continue;
                    uint16_t v = swap16(p[x]);
                    p[x] = swap16((uint16_t)(((v & 0xF7DE) >> 1) + half));
                }
            } else {
                for (int x = xs; x < xe; x++) {
                    if (iz <= z[x]) continue;
                    uint16_t v = swap16(p[x]);
                    p[x] = swap16((uint16_t)(((v & 0xF7DE) >> 1) + half));
                }
            }
        }
    }
}

// ---------------------------------------------------------------- sky
uint16_t g_sky[64];
constexpr float SKY_K = 64 / 0.55f;

HOT void sky_draw(const Band &B)
{
    for (int y = B.by; y < B.by + BANDH; y++) {
        float yv = (CY - (y + 0.5f)) / C.fpx;
        float norm = 1 / sqrtf(1 + yv * yv);
        float e = (C.f.y + C.u.y * yv + C.r.y * ((B.x0 + 0.5f - CX) / C.fpx)) * norm;
        float de = C.r.y / C.fpx * norm;
        int32_t ei = (int32_t)((e + 0.02f) * SKY_K * 65536), dei = (int32_t)(de * SKY_K * 65536);
        uint16_t *p = B.buf + (y - B.by) * RW;
        int k0 = ei >> 16, k1 = (ei + dei * (B.x1 - B.x0 - 1)) >> 16;
        k0 = k0 < 0 ? 0 : k0 > 63 ? 63 : k0;
        k1 = k1 < 0 ? 0 : k1 > 63 ? 63 : k1;
        if (k0 == k1) {
            uint16_t c = g_sky[k0];
            int x = B.x0;
            if (x & 1) p[x++] = c;
            uint32_t c2 = (uint32_t)c << 16 | c, *q = (uint32_t *)(p + x);
            int n2 = (B.x1 - x) >> 1;
            for (int i = 0; i < n2; i++) q[i] = c2;
            if ((B.x1 - x) & 1) p[B.x1 - 1] = c;
            continue;
        }
        for (int x = B.x0; x < B.x1; x++) {
            int k = ei >> 16;
            p[x] = g_sky[k < 0 ? 0 : k > 63 ? 63 : k];
            ei += dei;
        }
    }
}

void sky_build()
{
    for (int k = 0; k < 64; k++) {
        float t = k / 63.0f;
        RGB c = mix(P->sky_hor, P->sky_top, powf(t, 0.6f));
        if (k == 0) c = P->haze;
        g_sky[k] = swap16(pack565(c));
    }
}

int g_last_theme = -1;
}  // namespace

// ---------------------------------------------------------------- the API
void render_init()
{
    bool ok = true;
    for (int k = 0; k < NL; k++) {
        Level &L = LV[k];
        L.cell = 2.0f * (1 << k);
        L.h = (int16_t *)ralloc(S * S * 2);
        L.col = (uint16_t *)ralloc(S * S * 2);
        L.sv = (SV *)ralloc(S * S * sizeof(SV));
        ok = ok && L.h && L.col && L.sv;
    }
    g_rsv = (SV *)ralloc(ROAD_MAXV * sizeof(SV));
    g_tc = (TObj *)ralloc(TS * TS * sizeof(TObj));
    g_spr = (Sprite *)ralloc(MAXSPR * sizeof(Sprite));
    g_xt = (XT *)ralloc(MAXXT * sizeof(XT));
    g_zb = (int32_t *)ralloc(RW * BANDH * 4);
    g_bin = (uint16_t *)ralloc(BIN_CAP * 2);
    g_mem_ok = ok && g_rsv && g_tc && g_spr && g_xt && g_zb && g_bin;
}

int render_memory_ok() { return g_mem_ok; }

void render_stage_changed()
{
    for (auto &L : LV) L.ox = INT_MIN;
    g_tox = INT_MIN;
    for (auto &p : g_p) p.life = 0;
    g_stage_gen++;
}

void render_stats(int *tris, int *trees, int *parts)
{
    *tris = g_nxt;
    *trees = g_nspr;
    *parts = g_npd;
}

// the frame's setup, in three steps so the two cores can share the middle one
static const CarView *s_car, *s_ghost;
static float s_dt;
uint32_t g_rt[8];
void render_begin_setup(const Camera &cam, const CarView *car, const CarView *ghost, float dt)
{
    C = cam;
    s_car = car, s_ghost = ghost, s_dt = dt;
    P = &PAL[g_stage.theme < TH_COUNT ? g_stage.theme : 0];
    if (g_last_theme != g_stage.theme) {
        g_last_theme = g_stage.theme;
        sky_build();
        for (int i = 0; i <= 64; i++) {
            float z = i * 25.0f;
            float t = 1 - expf(-z / P->fog_d);
            fog_lut[i] = t * t * 0.9f + t * 0.1f;
        }
    }
}

// part 0: the near levels, the road, the trees; part 1: the far levels, the cars, the dust
void render_begin_part(int part)
{
    if (!g_mem_ok || !g_stage.pt) return;
    uint32_t t0 = now_us();
    if (part == 0) {
        uint32_t a = now_us();
        for (int k = 0; k < 3; k++) level_update(LV[k], k);
        uint32_t b = now_us();
        for (int k = 0; k < 3; k++) level_transform(LV[k], k);
        uint32_t c = now_us();
        trees_update();
        uint32_t d = now_us();
        objects_build();
        uint32_t e = now_us();
        g_rt[0] = b - a, g_rt[1] = c - b, g_rt[2] = d - c, g_rt[3] = e - d;
        g_rus[0] = now_us() - t0;
    } else {
        uint32_t a = now_us();
        for (int k = 3; k < NL; k++) level_update(LV[k], k);
        uint32_t b = now_us();
        for (int k = 3; k < NL; k++) level_transform(LV[k], k);
        uint32_t c = now_us();
        road_build();
        uint32_t d = now_us();
        g_rt[4] = b - a, g_rt[5] = c - b, g_rt[6] = d - c;
        g_nxt = 0;
        if (s_car) car_build(*s_car, false);
        if (s_ghost) car_build(*s_ghost, true);
        g_nxt_solid = g_nxt;
        if (s_car) shadow_build(*s_car);
        particles_step(s_car, s_dt);
        g_rus[1] = now_us() - t0;
    }
}

void render_begin_finish()
{
    if (!g_mem_ok || !g_stage.pt) return;
    uint32_t t0 = now_us();
    level_holes();
    bin_terrain();
    g_rus[2] = now_us() - t0;
}

void render_begin(const Camera &cam, const CarView *car, const CarView *ghost, float dt)
{
    render_begin_setup(cam, car, ghost, dt);
    render_begin_part(0);
    render_begin_part(1);
    render_begin_finish();
}

HOT void render_band(uint16_t *buf, int by, int x0, int x1)
{
    Band B{buf, g_zb, by, x0, x1};
    bool prof = x0 == 0;
    uint32_t t0 = prof ? now_us() : 0, t1;
    for (int y = 0; y < BANDH; y++) memset(g_zb + y * RW + x0, 0, (x1 - x0) * 4);
    sky_draw(B);
    if (prof) { t1 = now_us(); g_rband[0] += t1 - t0; t0 = t1; }
    if (!g_mem_ok || !g_stage.pt) return;
    // near things first: what is behind them then fails the depth test cheaply
    for (int i = 0; i < g_nxt_solid; i++) {
        const XT &t = g_xt[i];
        if (t.ymax < by || t.ymin >= by + BANDH) continue;
        RGB c = unpack565(t.c);
        raster(B, {t.x[0], t.y[0], t.iz[0], c.r, c.g, c.b}, {t.x[1], t.y[1], t.iz[1], c.r, c.g, c.b}, {t.x[2], t.y[2], t.iz[2], c.r, c.g, c.b}, t.mode);
    }
    if (prof) { t1 = now_us(); g_rband[1] += t1 - t0; t0 = t1; }
    road_draw(B);
    if (prof) { t1 = now_us(); g_rband[2] += t1 - t0; t0 = t1; }
    sprites_draw(B);
    if (prof) { t1 = now_us(); g_rband[3] += t1 - t0; t0 = t1; }
    if (!g_bin_over) terrain_draw(B);
    else for (int k = 0; k < NL; k++) level_draw(B, LV[k]);
    if (prof) { t1 = now_us(); g_rband[4] += t1 - t0; t0 = t1; }
    for (int i = g_nxt_solid; i < g_nxt; i++) {
        const XT &t = g_xt[i];
        if (t.ymax < by || t.ymin >= by + BANDH) continue;
        raster(B, {t.x[0], t.y[0], t.iz[0], 0, 0, 0}, {t.x[1], t.y[1], t.iz[1], 0, 0, 0}, {t.x[2], t.y[2], t.iz[2], 0, 0, 0}, t.mode);
    }
    particles_draw(B);
    if (prof) { t1 = now_us(); g_rband[5] += t1 - t0; }
}

// the benchmark build: what the basic operations cost on this chip
void render_microbench(uint16_t *buf)
{
    Band B{buf, g_zb, 0, 0, RW};
    auto t = [] { return now_us(); };
    memset(g_zb, 0, RW * BANDH * 4);
    uint32_t t0 = t();
    for (int k = 0; k < 10; k++) for (int i = 0; i < RW * BANDH; i++) buf[i] = (uint16_t)i;
    uint32_t t1 = t();
    printf("  plain fill: %.1f ns/px\n", (t1 - t0) * 1000.0f / (10 * RW * BANDH));
    // one big Gouraud triangle (the whole band, twice), depth passing
    RV a{0, 0, 0.1f, 50, 100, 30}, b{RW, 0, 0.1f, 200, 150, 60}, c{0, BANDH, 0.1f, 90, 60, 200}, d{RW, BANDH, 0.1f, 90, 60, 200};
    t0 = t();
    for (int k = 0; k < 10; k++) {
        memset(g_zb, 0, RW * BANDH * 4);
        raster(B, a, b, c, M_SOLID);
        raster(B, b, d, c, M_SOLID);
    }
    t1 = t();
    printf("  big Gouraud: %.1f ns/px (incl. clearing depth)\n", (t1 - t0) * 1000.0f / (10 * RW * BANDH));
    // the same, depth failing
    t0 = t();
    for (int k = 0; k < 10; k++) { raster(B, a, b, c, M_SOLID); raster(B, b, d, c, M_SOLID); }
    t1 = t();
    printf("  big, hidden: %.1f ns/px\n", (t1 - t0) * 1000.0f / (10 * RW * BANDH));
    // small triangles: ~20 px each
    memset(g_zb, 0, RW * BANDH * 4);
    t0 = t();
    int n = 0;
    for (int k = 0; k < 2000; k++) {
        float x = (k * 37) % 300, y = (k * 13) % 18;
        RV p{x, y, 0.2f, 100, 120, 80}, q{x + 7, y + 1, 0.2f, 110, 130, 90}, r{x + 2, y + 6, 0.2f, 90, 110, 70};
        raster(B, p, q, r, M_SOLID);
        n++;
    }
    t1 = t();
    printf("  small Gouraud triangles: %.2f us each\n", (t1 - t0) / (float)n);
    // a triangle entirely outside the band (the cost of rejecting)
    t0 = t();
    for (int k = 0; k < 5000; k++) {
        RV p{10, 100, 0.2f, 100, 120, 80}, q{17, 101, 0.2f, 110, 130, 90}, r{12, 106, 0.2f, 90, 110, 70};
        raster(B, p, q, r, M_SOLID);
    }
    t1 = t();
    printf("  rejected triangle: %.2f us each\n", (t1 - t0) / 5000.0f);
    // float ops
    volatile float acc = 1.0001f;
    float v = acc;
    t0 = t();
    for (int k = 0; k < 100000; k++) v = v * 1.0000001f + 0.5f;
    t1 = t();
    acc = v;
    printf("  float mul-add: %.1f ns\n", (t1 - t0) * 1000.0f / 100000);
    v = acc;
    t0 = t();
    for (int k = 0; k < 100000; k++) v = 1.0f / (v + 1.0f);
    t1 = t();
    acc = v;
    printf("  float divide: %.1f ns\n", (t1 - t0) * 1000.0f / 100000);
}
