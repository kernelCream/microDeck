// Rally's renderer (rally/render.h).
#include "rally/render.h"
#include "rally/fast.h"
#include "rally/stage.h"
#include "port.h"
#include <initializer_list>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace rally {

P3 pnorm(const P3 &a)
{
    const float l2 = pdot(a, a);
    return l2 > 1e-18f ? a * inv_root(l2) : P3(0, 1, 0);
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
int RW = 320, RH = 216;              // this picture
float CX = 160, CY = 108;
constexpr float NEAR = 0.25f;
constexpr float ZS = 67108864.0f;    // depth buffer: 1/z x 2^26
constexpr P3 SUN(-0.450948f, 0.781643f, -0.430906f);   // of length 1, and worked out here: before main the chip has no floating point yet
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
    float iz = inv(Z);
    o.x = CX + C.fpx * X * iz;
    o.y = CY - C.fpx * Y * iz;
    o.iz = iz * zbias;
    o.oc = (o.x < 0 ? OC_L : 0) | (o.x > RW ? OC_R : 0) | (o.y < 0 ? OC_T : 0) | (o.y > RH ? OC_B : 0);
}
// back to camera space (for clipping a polygon that crosses the near plane)
inline P3 cam_of(const SV &v)
{
    if (v.oc & OC_NEAR) return {v.x, v.y, v.iz};
    float Z = inv(v.iz);
    return {(v.x - CX) * Z / C.fpx, (CY - v.y) * Z / C.fpx, Z};
}

// ---------------------------------------------------------------- the rasterizer
struct RV { float x, y, iz, r, g, b; };
enum { M_SOLID, M_SHADOW, M_STIPPLE };

struct Band {
    uint16_t *buf;
    int32_t *zb;
    int by, x0, x1;   // its first row; its columns
};

inline int iceil(float x) { const int i = ceil_int(x); return i > 30000 ? 30000 : i < -30000 ? -30000 : i; }

// Close to the camera, edges and slivers run far out of 32 bits, and would wrap round to the other side. Where a value starts and what
// it gains a row are kept so small that a band's rows can't get there.
static inline int32_t at_fix(float v) { return (int32_t)(v > 1e9f ? 1e9f : v < -1e9f ? -1e9f : v); }
static inline int32_t by_fix(float v) { constexpr float M = 1e9f / BANDH; return (int32_t)(v > M ? M : v < -M ? -M : v); }
static inline int32_t fx12(float v) { return at_fix(v * 4096.0f); }
static inline int32_t fx12_by(float v) { return by_fix(v * 4096.0f); }
// v + d * n. In a sliver d * n can pass 32 bits on the way, but where there's a pixel the sum is in range, and wrapping gets there.
static inline int32_t along(int32_t v, int32_t d, int n) { return (int32_t)((uint32_t)v + (uint32_t)d * (uint32_t)n); }
static inline int32_t clamp_col(int32_t v) { return v < 0 ? 0 : v > 0xFFFFFF ? 0xFFFFFF : v; }
// a span's colour step, adjusted so its far end stays in range
static inline int32_t span_step(int32_t v, int32_t d, int n)
{
    if (n <= 1) return d;
    const int32_t e = along(v, d, n - 1);
    if (e >= 0 && e <= 0xFFFFFF) return d;
    return ((e < 0 ? 0 : 0xFFFFFF) - v) / (n - 1);
}

void raster(const Band &B, const RV &v0, const RV &v1, const RV &v2, int mode)
{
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
    int ym = iceil(b.y - 0.5f);
    float e1y = b.y - a.y, e2y = c.y - a.y, e1x = b.x - a.x, e2x = c.x - a.x;
    float area = e1x * e2y - e2x * e1y;
    if (area > -0.05f && area < 0.05f) return;
    const float ia = inv(area);
    float dzx = ((b.iz - a.iz) * e2y - (c.iz - a.iz) * e1y) * ia, dzy = ((c.iz - a.iz) * e1x - (b.iz - a.iz) * e2x) * ia;
    bool flat = a.r == b.r && a.r == c.r && a.g == b.g && a.g == c.g && a.b == b.b && a.b == c.b;
    float ar = a.r, ag = a.g, ab = a.b;
    // Tiny: one colour (huge gradients would overshoot). And so when the corners differ by a step or two of what the screen can show.
    auto near = [](float p, float q, float r) { return fabsf(p - q) < 8.1f && fabsf(p - r) < 8.1f && fabsf(q - r) < 8.1f; };
    if (!flat && ((area < 6 && area > -6) || (near(a.r, b.r, c.r) && near(a.g, b.g, c.g) && near(a.b, b.b, c.b)))) {
        ar = (a.r + b.r + c.r) * (1 / 3.0f), ag = (a.g + b.g + c.g) * (1 / 3.0f), ab = (a.b + b.b + c.b) * (1 / 3.0f);
        flat = true;
    }
    // from here on everything steps in integers: x in 20.12, depth in ZS units, colours in 8.16,
    // kept at the column xr0 (near the triangle) so the products stay small
    int xr0 = (int)a.x;
    float fy0 = ys + 0.5f - a.y, fx0 = xr0 + 0.5f - a.x;
    int32_t z_row = at_fix((a.iz + dzx * fx0 + dzy * fy0) * ZS), z_dx = (int32_t)(dzx * ZS), z_dy = by_fix(dzy * ZS);
    int32_t r_row = 0, g_row = 0, b_row = 0, r_dx = 0, g_dx = 0, b_dx = 0, r_dy = 0, g_dy = 0, b_dy = 0;
    uint16_t fc = 0;
    if (flat) fc = pack565({ar, ag, ab});
    else {
        float drx = ((b.r - a.r) * e2y - (c.r - a.r) * e1y) * ia, dry = ((c.r - a.r) * e1x - (b.r - a.r) * e2x) * ia;
        float dgx = ((b.g - a.g) * e2y - (c.g - a.g) * e1y) * ia, dgy = ((c.g - a.g) * e1x - (b.g - a.g) * e2x) * ia;
        float dbx = ((b.b - a.b) * e2y - (c.b - a.b) * e1y) * ia, dby = ((c.b - a.b) * e1x - (b.b - a.b) * e2x) * ia;
        r_row = at_fix((a.r + drx * fx0 + dry * fy0) * 65536), r_dx = (int32_t)(drx * 65536), r_dy = by_fix(dry * 65536);
        g_row = at_fix((a.g + dgx * fx0 + dgy * fy0) * 65536), g_dx = (int32_t)(dgx * 65536), g_dy = by_fix(dgy * 65536);
        b_row = at_fix((a.b + dbx * fx0 + dby * fy0) * 65536), b_dx = (int32_t)(dbx * 65536), b_dy = by_fix(dby * 65536);
    }
    // the edges: the long one a->c; the short ones a->b, then b->c (slopes: one divide each)
    float s02 = e2x * inv(e2y);
    int32_t xl = fx12(a.x + (ys + 0.5f - a.y) * s02), sl = fx12_by(s02);
    const bool mid_left = area < 0;   // b is left of the long edge (screen y down)
    int32_t xsh, ssh;
    bool second = ys >= ym;
    if (!second) { float s01 = e1x * inv(e1y); xsh = fx12(a.x + (ys + 0.5f - a.y) * s01); ssh = fx12_by(s01); }
    else { float s12 = c.y > b.y ? (c.x - b.x) * inv(c.y - b.y) : 0; xsh = fx12(b.x + (ys + 0.5f - b.y) * s12); ssh = fx12_by(s12); }
    const int x0 = B.x0, x1 = B.x1;
    uint16_t *prow = B.buf + (ys - B.by) * RW;
    int32_t *zrow = B.zb + (ys - B.by) * RW;
    for (int y = ys; y < ye; y++) {
        if (!second && y >= ym) {
            second = true;
            float s12 = c.y > b.y ? (c.x - b.x) * inv(c.y - b.y) : 0;
            xsh = fx12(b.x + (y + 0.5f - b.y) * s12);
            ssh = fx12_by(s12);
        }
        int32_t Lx = mid_left ? xsh : xl, Rx = mid_left ? xl : xsh;
        int xs = (Lx + 2047) >> 12, xe = (Rx + 2047) >> 12;   // ceil(x - 0.5)
        if (xs < x0) xs = x0;
        if (xe > x1) xe = x1;
        int n = xe - xs;
        if (n > 0) {
            int dx = xs - xr0;
            int32_t iz = along(z_row, z_dx, dx);
            const int32_t zdx = z_dx;
            uint16_t *p = prow + xs;
            int32_t *zp = zrow + xs;
            if (mode == M_SHADOW) {
                for (int i = 0; i < n; i++, iz += zdx)
                    if (iz + (iz >> 5) > zp[i]) {
                        uint16_t v = p[i];
                        p[i] = (uint16_t)(((v >> 1) & 0x7BEF) + ((v >> 2) & 0x39E7));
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
                int32_t r = clamp_col(along(r_row, r_dx, dx)), g = clamp_col(along(g_row, g_dx, dx)), bb = clamp_col(along(b_row, b_dx, dx));
                const int32_t dr = span_step(r, r_dx, n), dg = span_step(g, g_dx, n), db = span_step(bb, b_dx, n);
                // hidden runs are skipped cheaply; the colour is worked out where a visible run starts
                int i = 0;
                while (i < n) {
                    while (iz <= zp[i]) { iz += zdx; if (++i >= n) goto span_done; }
                    int32_t cr = r + dr * i, cg = g + dg * i, cb = bb + db * i;
                    do {
                        zp[i] = iz;
                        p[i] = (uint16_t)(((uint32_t)(cr >> 19) << 11) | ((uint32_t)(cg >> 18) << 5) | (uint32_t)(cb >> 19));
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
int project_clip(const CV *in, int n, RV *v, float zbias = 1)   // how many corners are left; v has room for 8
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
    if (m < 3) return 0;
    for (int i = 0; i < m; i++) {
        float iz = inv(out[i].p.z);
        v[i] = {CX + C.fpx * out[i].p.x * iz, CY - C.fpx * out[i].p.y * iz, iz * zbias, out[i].c.r, out[i].c.g, out[i].c.b};
    }
    return m;
}

// Pieces of the land and the road that pass the camera, cut and projected once for all the bands: there are few that show,
// but each would be in every band.
struct Cut { RV v[5]; uint8_t n; float y0, y1; };
struct Cuts {
    static constexpr int MAX = 40;
    Cut *c;
    int n;
    bool add(const SV &a, const SV &b, const SV &c_, const SV &d)   // false: it doesn't show
    {
        const CV p[4] = {{cam_of(a), unpack565(a.c)}, {cam_of(b), unpack565(b.c)}, {cam_of(c_), unpack565(c_.c)}, {cam_of(d), unpack565(d.c)}};
        RV v[8];
        const int m = project_clip(p, 4, v);   // (a corner cut off makes five)
        if (m < 3 || n >= MAX) return false;
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (int i = 0; i < m; i++) x0 = fminf(x0, v[i].x), x1 = fmaxf(x1, v[i].x), y0 = fminf(y0, v[i].y), y1 = fmaxf(y1, v[i].y);
        if (x1 < 0 || x0 >= RW || y1 < 0 || y0 >= RH) return false;
        Cut &q = c[n++];
        for (int i = 0; i < 5; i++) q.v[i] = v[i < m ? i : 0];
        q.n = (uint8_t)(m < 5 ? m : 5), q.y0 = y0, q.y1 = y1;
        return true;
    }
    void draw(const Band &B) const
    {
        for (int k = 0; k < n; k++) {
            const Cut &q = c[k];
            if (q.y1 < B.by || q.y0 >= B.by + BANDH) continue;
            for (int i = 1; i + 1 < q.n; i++) raster(B, q.v[0], q.v[i], q.v[i + 1], M_SOLID);
        }
    }
};
Cuts g_landcut, g_roadcut;

// a quad of screen vertices (a b c d around)
void quad(const Band &B, const SV &a, const SV &b, const SV &c, const SV &d, bool flip)
{
    uint8_t all = a.oc & b.oc & c.oc & d.oc;
    if (all) return;
    uint8_t any = a.oc | b.oc | c.oc | d.oc;
    if (any & OC_NEAR) return;   // it's among the cuts
    float y0 = fminf(fminf(a.y, b.y), fminf(c.y, d.y)), y1 = fmaxf(fmaxf(a.y, b.y), fmaxf(c.y, d.y));
    const int top = iceil(y0 - 0.5f), end = iceil(y1 - 0.5f);
    if (top >= end || end <= B.by || top >= B.by + BANDH) return;   // (far away most lie between two rows)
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
    int nox = 2 * ifloor(C.pos.x / (2 * c)) - N / 2;
    int noz = 2 * ifloor(C.pos.z / (2 * c)) - N / 2;
    bool all = L.ox == INT_MIN || abs(nox - L.ox) >= S || abs(noz - L.oz) >= S;
    if (!all && nox == L.ox && noz == L.oz) return;
    for (int gz = noz; gz < noz + S; gz++)
        for (int gx = nox; gx < nox + S; gx++)
            if (all || gx < L.ox || gx >= L.ox + S || gz < L.oz || gz >= L.oz + S) level_fill(L, k, gx, gz);
    L.ox = nox, L.oz = noz;
}

// a colour in the haze, k of 256
inline uint16_t hazed(uint16_t c, const int *h, int k)
{
    const int q = 256 - k, r = ((c >> 11) * q * 8 + h[0] * k) >> 11, g = ((c >> 5 & 63) * q * 4 + h[1] * k) >> 10, b = ((c & 31) * q * 8 + h[2] * k) >> 11;
    return (uint16_t)(r << 11 | g << 5 | b);
}

void level_transform(Level &L, int k)
{
    const int haze[3] = {(int)P->haze.r, (int)P->haze.g, (int)P->haze.b};
    // from one vertex to the next in a row: the same step every time
    const float cell = L.cell, dX = cell * C.r.x, dY = cell * C.u.x, dZ = cell * C.f.x;
    for (int j = 0; j < S; j++) {
        const int gz = L.oz + j, row = wrapS(gz) * S;
        const P3 d0(L.ox * cell - C.pos.x, -C.pos.y, gz * cell - C.pos.z);
        float X0 = pdot(d0, C.r), Y0 = pdot(d0, C.u), Z0 = pdot(d0, C.f);
        int ti = row + wrapS(L.ox);
        SV *o = L.sv + j * S;
        for (int i = 0; i < S; i++, o++, X0 += dX, Y0 += dY, Z0 += dZ) {
            const int gx = L.ox + i;
            float y = L.h[ti] * (1 / 16.0f);
            uint16_t col = L.col[ti];
            // the outer edge of a finer level: its odd vertices lie on the coarser level's edge, so
            // the two meet without cracks
            if (k < NL - 1) {
                bool ex = (j == 0 || j == N) && (gx & 1), ez = (i == 0 || i == N) && (gz & 1);
                if (ex || ez) {
                    int ta = ex ? row + wrapS(gx - 1) : wrapS(gz - 1) * S + wrapS(gx);
                    int tb = ex ? row + wrapS(gx + 1) : wrapS(gz + 1) * S + wrapS(gx);
                    y = (L.h[ta] + L.h[tb]) * (1 / 32.0f);
                    col = pack565(mix(unpack565(L.col[ta]), unpack565(L.col[tb]), 0.5f));
                }
            }
            if (++ti == row + S) ti = row;
            const float X = X0 + y * C.r.y, Y = Y0 + y * C.u.y, Z = Z0 + y * C.f.y;
            if (Z < NEAR) { *o = {X, Y, Z, col, OC_NEAR, 0}; continue; }
            const float iz = inv(Z), sx = CX + C.fpx * X * iz, sy = CY - C.fpx * Y * iz;
            const uint8_t oc = (uint8_t)((sx < 0 ? OC_L : 0) | (sx > RW ? OC_R : 0) | (sy < 0 ? OC_T : 0) | (sy > RH ? OC_B : 0));
            *o = {sx, sy, iz, hazed(col, haze, (int)(fog_at(Z) * 256)), oc, 0};
        }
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
constexpr int MAXBANDS = MAXH / BANDH, BIN_CAP = 7000;
int NBANDS = 0;
uint16_t *g_bin;                 // cell refs: level << 10 | j << 5 | i
uint16_t g_bin_start[MAXBANDS + 1];
int g_bin_over = 0;

inline bool cell_bands(const Level &L, int j, int i, int *b0, int *b1)
{
    const SV &a = L.sv[j * S + i], &b = L.sv[j * S + i + 1], &c = L.sv[(j + 1) * S + i + 1], &d = L.sv[(j + 1) * S + i];
    if (a.oc & b.oc & c.oc & d.oc) return false;
    if ((a.oc | b.oc | c.oc | d.oc) & OC_NEAR) return false;   // (those are cut)
    float y0 = fminf(fminf(a.y, b.y), fminf(c.y, d.y)), y1 = fmaxf(fmaxf(a.y, b.y), fmaxf(c.y, d.y));
    int top = iceil(y0 - 0.5f), end = iceil(y1 - 0.5f);   // its rows: [top, end)
    if (top < 0) top = 0;
    if (end > RH) end = RH;
    if (top >= end) return false;
    *b0 = top / BANDH, *b1 = (end - 1) / BANDH;
    return true;
}

void cut_terrain()
{
    g_landcut.n = 0;
    for (int k = 0; k < NL; k++) {
        const Level &L = LV[k];
        for (int j = 0; j < N; j++) {
            if (!L.rnear[j]) continue;
            const bool hr = j >= L.hz0 && j < L.hz1;
            const SV *r0 = L.sv + j * S, *r1 = r0 + S;
            for (int i = 0; i < N; i++) {
                if (hr && i >= L.hx0 && i < L.hx1) { i = L.hx1 - 1; continue; }
                const SV &a = r0[i], &b = r0[i + 1], &c = r1[i + 1], &d = r1[i];
                if ((a.oc | b.oc | c.oc | d.oc) & OC_NEAR && !(a.oc & b.oc & c.oc & d.oc)) g_landcut.add(a, b, c, d);
            }
        }
    }
}

struct Cell { uint16_t ref; uint8_t b0, b1; };
Cell *g_cells;
void bin_terrain()
{
    uint16_t cnt[MAXBANDS + 1] = {0};
    int n = 0;
    // nearest level first: what it covers hides the coarser levels behind it
    for (int k = 0; k < NL; k++) {
        const Level &L = LV[k];
        for (int j = 0; j < N; j++) {
            if (!L.rnear[j] && (L.rmax[j] < 0 || L.rmin[j] >= RH)) continue;
            const bool hr = j >= L.hz0 && j < L.hz1;
            for (int i = 0; i < N; i++) {
                if (hr && i >= L.hx0 && i < L.hx1) { i = L.hx1 - 1; continue; }
                int b0, b1;
                if (!cell_bands(L, j, i, &b0, &b1)) continue;
                g_cells[n++] = {(uint16_t)(k << 10 | j << 5 | i), (uint8_t)b0, (uint8_t)b1};
                for (int b = b0; b <= b1; b++) cnt[b]++;
            }
        }
    }
    int acc = 0;
    for (int b = 0; b < NBANDS; b++) { g_bin_start[b] = (uint16_t)acc; acc += cnt[b]; cnt[b] = g_bin_start[b]; }
    g_bin_start[NBANDS] = (uint16_t)acc;
    g_bin_over = acc > BIN_CAP;
    if (g_bin_over) return;
    for (int c = 0; c < n; c++) for (int b = g_cells[c].b0; b <= g_cells[c].b1; b++) g_bin[cnt[b]++] = g_cells[c].ref;
}

void terrain_draw(const Band &B)
{
    g_landcut.draw(B);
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

void level_draw(const Band &B, const Level &L)   // when there are too many cells to list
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
RRow *g_rrow;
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
    float il = inv_root(tx * tx + tz * tz + 1e-9f);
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
    bool open = false;
    const float hl = root(C.f.x * C.f.x + C.f.z * C.f.z) + 1e-6f;
    auto from = [&](const RoadPt &p) { const float dx = p.x - C.pos.x, dz = p.z - C.pos.z; return dx * dx + dz * dz; };
    auto ahead = [&](const RoadPt &p) { return (p.x - C.pos.x) * C.f.x + (p.z - C.pos.z) * C.f.z; };
    RoadPt p0 = st.at(0), p1;
    float d0 = from(p0), d1;
    for (int k = 0; k < nk; k++, p0 = p1, d0 = d1) {
        float s0 = k * KN;
        p1 = st.at(s0 + KN), d1 = from(p1);
        const float d2 = fminf(d0, d1);
        // skip what is far, or wholly behind the camera
        bool vis = d2 < ROAD_VIEW * ROAD_VIEW;
        if (vis && d2 > 30 * 30 && ahead(p0) < -20 * hl && ahead(p1) < -20 * hl) vis = false;
        if (!vis) {
            if (open && g_nrrow) g_rrow[g_nrrow - 1].joins = 0;
            open = false;
            continue;
        }
        const float dm = root(d2);
        int sub = dm < 25 ? 8 : dm < 60 ? 4 : dm < 160 ? 2 : 1;
        bool fine = dm < 110;
        for (int q = open ? 1 : 0; q <= sub; q++) {
            if (g_nrrow >= ROAD_MAXROW - 1) break;
            float s = s0 + KN * q / sub;
            if (open && g_nrrow) g_rrow[g_nrrow - 1].joins = 1;
            road_row(s, dm, fine);
            open = true;
        }
    }
    if (g_nrrow) g_rrow[g_nrrow - 1].joins = 0;
}

// the quads between two rows
template <class F> inline void road_pair(const RRow &A, const RRow &Bq, F each)
{
    const SV *va = g_rsv + A.v, *vb = g_rsv + Bq.v;
    if (A.n == Bq.n) { for (int k = 0; k + 1 < A.n; k++) each(va[k], va[k + 1], vb[k + 1], vb[k]); return; }
    // a fine row meets a coarse one: the fine row's edges and centre
    const SV *f = A.n > Bq.n ? va : vb, *c = A.n > Bq.n ? vb : va;
    const int nf = A.n > Bq.n ? A.n : Bq.n, idx[3] = {0, nf / 2, nf - 1};
    for (int k = 0; k < 2; k++) if (f == va) each(f[idx[k]], f[idx[k + 1]], c[k + 1], c[k]); else each(c[k], c[k + 1], f[idx[k + 1]], f[idx[k]]);
}
void road_cut()
{
    g_roadcut.n = 0;
    for (int r = 0; r + 1 < g_nrrow; r++) {
        const RRow &A = g_rrow[r], &Bq = g_rrow[r + 1];
        if (!A.joins || A.ocand & Bq.ocand || !((A.ocor | Bq.ocor) & OC_NEAR)) continue;
        road_pair(A, Bq, [](const SV &a, const SV &b, const SV &c, const SV &d) { if (!(a.oc & b.oc & c.oc & d.oc)) g_roadcut.add(a, b, c, d); });
    }
}

void road_draw(const Band &B)
{
    g_roadcut.draw(B);
    for (int r = 0; r + 1 < g_nrrow; r++) {
        const RRow &A = g_rrow[r], &Bq = g_rrow[r + 1];
        if (!A.joins) continue;
        if (A.ocand & Bq.ocand) continue;
        bool nr = (A.ocor | Bq.ocor) & OC_NEAR;
        if (!nr && (fmaxf(A.ymax, Bq.ymax) < B.by || fminf(A.ymin, Bq.ymin) >= B.by + BANDH)) continue;
        if (!nr) road_pair(A, Bq, [&](const SV &a, const SV &b, const SV &c, const SV &d) { quad(B, a, b, c, d, false); });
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
    int nox = ifloor(C.pos.x / OBJ_CELL) - TS / 2, noz = ifloor(C.pos.z / OBJ_CELL) - TS / 2;
    bool all = g_tox == INT_MIN || abs(nox - g_tox) >= TS || abs(noz - g_toz) >= TS;
    if (!all && nox == g_tox && noz == g_toz) return;
    for (int cz = noz; cz < noz + TS; cz++)
        for (int cx = nox; cx < nox + TS; cx++)
            if (all || cx < g_tox || cx >= g_tox + TS || cz < g_toz || cz >= g_toz + TS) tree_fill(cx, cz);
    g_tox = nox, g_toz = noz;
}

struct Sprite { float x, y, iz, h; uint16_t c1, c2, dark, light; int32_t z; uint8_t kind; };   // base centre, height in px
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
    float iz = inv(Z);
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
    const uint16_t c1 = pack565(mix(a, P->haze, fog));
    const RGB lit = unpack565(c1);
    s = {sx, sy, iz, h, c1, pack565(mix(b, P->haze, fog)), pack565(scale(lit, 0.72f)), pack565(scale(lit, 1.15f)), (int32_t)(iz * ZS), kind};
}

void objects_build()
{
    g_nspr = 0;
    // trees from the cache, nearest rings first (so the near ones win when the list fills up)
    int ccx = ifloor(C.pos.x / OBJ_CELL), ccz = ifloor(C.pos.z / OBJ_CELL);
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
                sprite_add(t.x * 0.125f, t.y * 0.125f, t.z * 0.125f, t.size * 0.25f, t.kind);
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
                const float il = inv_root(ex * ex + ez * ez + 1e-6f);
                ex *= il, ez *= il;
                float side = ((int)(s / 32)) & 1 ? 1.0f : -1.0f;
                float px = p.x + ez * side * (st.half_w + 1.6f), pz = p.z - ex * side * (st.half_w + 1.6f);
                sprite_add(px, st.ground(px, pz), pz, 1.0f, OB_POLE);
            }
    }
}

// fill a screen rectangle at one depth
void rect(const Band &B, float x0, float y0, float x1, float y1, int32_t iz, uint16_t c)
{
    int xs = iceil(x0 - 0.5f), xe = iceil(x1 - 0.5f), ys = iceil(y0 - 0.5f), ye = iceil(y1 - 0.5f);
    if (xe <= xs) xe = xs + 1;   // never thinner than a pixel
    if (ye <= ys) ye = ys + 1;
    if (xs < B.x0) xs = B.x0;
    if (xe > B.x1) xe = B.x1;
    if (ys < B.by) ys = B.by;
    if (ye > B.by + BANDH) ye = B.by + BANDH;
    uint16_t sc = c;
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
void tier(const Band &B, float x, float yt, float yb, float w, int32_t iz, uint16_t cl, uint16_t cr)
{
    int ys = iceil(yt - 0.5f), ye = iceil(yb - 0.5f);
    if (ys < B.by) ys = B.by;
    if (ye > B.by + BANDH) ye = B.by + BANDH;
    if (ys >= ye) return;
    float k = w * inv(yb - yt + 1e-3f);
    const int xm = iceil(x - 0.5f);
    const float hw = (ys + 0.5f - yt) * k;
    int32_t L = fx12(x - hw), R = fx12(x + hw);
    const int32_t dk = fx12_by(k);
    uint16_t *p = B.buf + (ys - B.by) * RW;
    int32_t *z = B.zb + (ys - B.by) * RW;
    for (int y = ys; y < ye; y++, p += RW, z += RW, L -= dk, R += dk) {
        int xs = (L + 2047) >> 12, xe = (R + 2047) >> 12;
        if (xe <= xs) xe = xs + 1;
        if (xs < B.x0) xs = B.x0;
        if (xe > B.x1) xe = B.x1;
        int xx = xs;
        for (const int m = xm < xe ? xm : xe; xx < m; xx++) if (iz > z[xx]) z[xx] = iz, p[xx] = cl;
        for (; xx < xe; xx++) if (iz > z[xx]) z[xx] = iz, p[xx] = cr;
    }
}

// a round crown (an ellipse), lit on the left
void blob(const Band &B, float x, float y, float rx, float ry, int32_t iz, uint16_t cl, uint16_t cr)
{
    int ys = iceil(y - ry - 0.5f), ye = iceil(y + ry - 0.5f);
    if (ys < B.by) ys = B.by;
    if (ye > B.by + BANDH) ye = B.by + BANDH;
    if (ys >= ye) return;
    const int xm = iceil(x - rx * 0.2f);
    const float per_ry = inv(ry);
    for (int yy = ys; yy < ye; yy++) {
        float dy = (yy + 0.5f - y) * per_ry, w2 = 1 - dy * dy;
        if (w2 <= 0) continue;
        float hw = rx * root(w2);
        int xs = iceil(x - hw - 0.5f), xe = iceil(x + hw - 0.5f);
        if (xs < B.x0) xs = B.x0;
        if (xe > B.x1) xe = B.x1;
        uint16_t *p = B.buf + (yy - B.by) * RW;
        int32_t *z = B.zb + (yy - B.by) * RW;
        for (int xx = xs; xx < xe; xx++)
            if (iz > z[xx]) { z[xx] = iz; p[xx] = xx < xm ? cl : cr; }
    }
}

void sprites_draw(const Band &B)
{
    for (int i = 0; i < g_nspr; i++) {
        const Sprite &s = g_spr[i];
        if (s.y < B.by || s.y - s.h >= B.by + BANDH) continue;
        float hw = s.h * 0.5f;
        if (s.x + hw < B.x0 || s.x - hw >= B.x1) continue;
        const int32_t iz = s.z;
        const float x = s.x, y = s.y, h = s.h;
        const uint16_t dark = s.dark, light = s.light;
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
                    if (yb < B.by || yt >= B.by + BANDH) continue;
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
        float iz = inv(out[i].z);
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
enum { CW_WHITE, CW_BLUE /* the stripes */, CW_GLASS, CW_DARK, CW_RED, CW_LIGHT, CW_TYRE, CW_RIM };
// what each panel between ring r and r+1 is, for the 6 segments (lower left, upper left, top, upper right, lower right, bottom)
const uint8_t PANEL[NRING - 1][6] = {
    {CW_BLUE, CW_WHITE, CW_WHITE, CW_WHITE, CW_BLUE, CW_DARK},
    {CW_BLUE, CW_WHITE, CW_WHITE, CW_WHITE, CW_BLUE, CW_DARK},
    {CW_BLUE, CW_GLASS, CW_GLASS, CW_GLASS, CW_BLUE, CW_DARK},
    {CW_BLUE, CW_GLASS, CW_WHITE, CW_GLASS, CW_BLUE, CW_DARK},
    {CW_BLUE, CW_GLASS, CW_GLASS, CW_GLASS, CW_BLUE, CW_DARK},
    {CW_BLUE, CW_WHITE, CW_WHITE, CW_WHITE, CW_BLUE, CW_DARK},
};
RGB g_livery = {26, 70, 190};
RGB car_rgb(int k, bool ghost, bool brake)
{
    if (ghost) return k == CW_GLASS || k == CW_DARK || k == CW_TYRE ? RGB{70, 110, 170} : RGB{150, 200, 255};
    switch (k) {
        case CW_WHITE: return {236, 236, 232};
        case CW_BLUE: return g_livery;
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
Part *g_p;
int g_pnext = 0;
struct PDraw { float x, y, r, iz; uint16_t c; uint8_t a; };
PDraw *g_pd;
int g_npd = 0;
uint32_t g_rng = 12345;
inline float frand() { g_rng = g_rng * 1664525u + 1013904223u; return (g_rng >> 8) * (1.0f / 16777216.0f); }

void particles_step(const CarView *cv, float dt)
{
    if (dt > 0.1f) dt = 0.1f;
    for (int i = 0; i < MAXP; i++) {
        Part &p = g_p[i];
        if (p.life <= 0) continue;
        p.life -= dt;
        p.v.y += (0.6f - p.v.y * 0.8f) * dt;   // dust rises slowly and hangs
        p.v = p.v * (1 - 1.6f * dt);
        p.p = p.p + p.v * dt;
    }
    if (cv) {
        for (int i = 0; i < 4; i++) {
            uint8_t sf = cv->surf[i];
            bool dusty = sf == SF_GRAVEL || sf == SF_DIRT || sf == SF_SAND || sf == SF_SNOW || sf == SF_GRASS;
            if (!dusty) continue;
            float skid = cv->skid[i] / 255.0f;
            // the rate: sliding throws up a cloud; on gravel even rolling leaves a trail
            float pace = cv->speed < 6 ? cv->speed / 6 : 1;
            float rate = sf == SF_GRASS ? skid * 6 : skid * 70 + (i >= 2 ? 12 * pace : 0);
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
    for (int i = 0; i < MAXP; i++) {
        const Part &p = g_p[i];
        if (p.life <= 0) continue;
        P3 d = p.p - C.pos;
        float Z = pdot(d, C.f);
        if (Z < 0.6f) continue;
        float age = 1 - p.life / p.max;
        float size = p.size + age * 3.4f;
        float iz = inv(Z);
        PDraw &q = g_pd[g_npd++];
        q.x = CX + C.fpx * pdot(d, C.r) * iz;
        q.y = CY - C.fpx * pdot(d, C.u) * iz;
        q.r = fminf(17, C.fpx * size * 0.5f * iz);
        q.iz = iz;
        q.c = p.c;
        q.a = (uint8_t)(150 * (1 - age) * (1 - age) + 20);
    }
}

void particles_draw(const Band &B)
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
            float w = root(w2);
            int xs = iceil(q.x - w - 0.5f), xe = iceil(q.x + w - 0.5f);
            if (xs < B.x0) xs = B.x0;
            if (xe > B.x1) xe = B.x1;
            uint16_t *p = B.buf + (y - B.by) * RW;
            int32_t *z = B.zb + (y - B.by) * RW;
            if (a < 90) {   // faint: half the pixels, alternating rows
                xs += (xs ^ y) & 1;
                for (int x = xs; x < xe; x += 2) {
                    if (iz <= z[x]) continue;
                    uint16_t v = p[x];
                    p[x] = (uint16_t)(((v & 0xF7DE) >> 1) + half);
                }
            } else {
                for (int x = xs; x < xe; x++) {
                    if (iz <= z[x]) continue;
                    uint16_t v = p[x];
                    p[x] = (uint16_t)(((v & 0xF7DE) >> 1) + half);
                }
            }
        }
    }
}

// ---------------------------------------------------------------- sky
uint16_t g_sky[64];
constexpr float SKY_K = 64 / 0.55f;

void sky_draw(const Band &B)
{
    for (int y = B.by; y < B.by + BANDH; y++) {
        float yv = (CY - (y + 0.5f)) / C.fpx;
        float norm = inv_root(1 + yv * yv);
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
        g_sky[k] = pack565(c);
    }
}

int g_last_theme = -1;
}  // namespace

// ---------------------------------------------------------------- the API
namespace {
struct Work { uint16_t *px; int32_t *z; } g_work[2];   // a band and its depths, for each of the two that draw
const CarView *s_car, *s_ghost;
float s_dt;
template <class T> bool take(T *&p, size_t n) { if (!p) p = (T *)port::fast_alloc(n * sizeof(T)); return p; }
template <class T> void give(T *&p) { port::big_free(p); p = nullptr; }
}

bool render_open()
{
    // the most used first: while there's room they go into the chip's own memory
    bool ok = true;
    for (auto &w : g_work) ok = take(w.z, MAXW * BANDH) && take(w.px, MAXW * BANDH) && ok;
    // (what's read the most first: the quick memory doesn't hold it all)
    for (auto &L : LV) ok = take(L.sv, S * S) && ok;
    ok = take(g_rsv, ROAD_MAXV) && take(g_spr, MAXSPR) && take(g_xt, MAXXT) && take(g_bin, BIN_CAP) && take(g_rrow, ROAD_MAXROW) && take(g_cells, NL * N * N) && take(g_landcut.c, Cuts::MAX) && take(g_roadcut.c, Cuts::MAX) && ok;
    for (int k = 0; k < NL; k++) {
        Level &L = LV[k];
        L.cell = 2.0f * (float)(1 << k);
        ok = take(L.h, S * S) && take(L.col, S * S) && ok;
    }
    ok = take(g_pd, MAXP) && take(g_p, MAXP) && take(g_tc, TS * TS) && ok;
    g_mem_ok = ok;
    if (ok) render_stage_changed(); else render_close();
    return ok;
}

void render_close()
{
    g_mem_ok = false;
    for (auto &w : g_work) give(w.z), give(w.px);
    for (auto &L : LV) give(L.sv), give(L.h), give(L.col);
    give(g_bin), give(g_xt), give(g_spr), give(g_rsv), give(g_rrow), give(g_cells), give(g_landcut.c), give(g_roadcut.c), give(g_pd), give(g_p), give(g_tc);
}

void render_stage_changed()
{
    for (auto &L : LV) L.ox = INT_MIN;
    g_tox = INT_MIN;
    for (int i = 0; g_p && i < MAXP; i++) g_p[i].life = 0;
    g_last_theme = -1;
}

void render_livery(int red, int green, int blue) { g_livery = {(float)red, (float)green, (float)blue}; }

RenderStats render_stats() { return {g_nxt, g_nspr, g_npd, g_nrrow, NBANDS ? g_bin_start[NBANDS] : 0, g_bin_over != 0}; }

int render_setup(const Camera &cam, const CarView *car, const CarView *ghost, float dt, int w, int h)
{
    if (!g_mem_ok || !g_stage.pt) return 0;
    static uint32_t s_made;
    if (s_made != g_stage.made) s_made = g_stage.made, render_stage_changed();
    RW = w < 16 ? 16 : w > MAXW ? MAXW : w, RH = h < 16 ? 16 : h > MAXH ? MAXH : h;
    CX = (float)RW / 2, CY = (float)RH / 2, NBANDS = (RH + BANDH - 1) / BANDH;
    C = cam;
    C.fpx *= sqrtf((float)RW / 320 * (float)RH / 216);   // a small window shows about the same, smaller
    s_car = car, s_ghost = ghost, s_dt = dt;
    P = &PAL[g_stage.theme < TH_COUNT ? g_stage.theme : 0];
    if (g_last_theme != g_stage.theme) {
        g_last_theme = g_stage.theme;
        sky_build();
        for (int i = 0; i <= 64; i++) {
            float z = (float)i * 25.0f;
            float t = 1 - expf(-z / P->fog_d);
            fog_lut[i] = t * t * 0.9f + t * 0.1f;
        }
    }
    return NBANDS;
}

// part 0: the near land, the trees; part 1: the far land, the road, the cars, the dust
void render_part(int part)
{
    switch (part) {
        case 0: for (int k = 3; k < NL; k++) level_update(LV[k], k), level_transform(LV[k], k); break;
        case 1: for (int k = 0; k < 3; k++) level_update(LV[k], k), level_transform(LV[k], k); break;
        case 2:
            road_build(), road_cut();
            g_nxt = 0;
            if (s_car) car_build(*s_car, false);
            if (s_ghost) car_build(*s_ghost, true);
            g_nxt_solid = g_nxt;
            if (s_car) shadow_build(*s_car);
            particles_step(s_car, s_dt);
            break;
        case 3: trees_update(), objects_build(); break;
    }
}

void render_finish() { level_holes(), cut_terrain(), bin_terrain(); }

void render_band(int band, int who, uint16_t *out, int stride)
{
    const int by = band * BANDH;
    Band B{g_work[who].px, g_work[who].z, by, 0, RW};
    memset(B.zb, 0, (size_t)(RW * BANDH) * 4);
    sky_draw(B);
    // near things first: what is behind them then fails the depth test cheaply
    for (int i = 0; i < g_nxt_solid; i++) {
        const XT &t = g_xt[i];
        if (t.ymax < by || t.ymin >= by + BANDH) continue;
        RGB c = unpack565(t.c);
        raster(B, {t.x[0], t.y[0], t.iz[0], c.r, c.g, c.b}, {t.x[1], t.y[1], t.iz[1], c.r, c.g, c.b}, {t.x[2], t.y[2], t.iz[2], c.r, c.g, c.b}, t.mode);
    }
    road_draw(B);
    sprites_draw(B);
    if (!g_bin_over) terrain_draw(B);
    else { g_landcut.draw(B); for (int k = 0; k < NL; k++) level_draw(B, LV[k]); }
    for (int i = g_nxt_solid; i < g_nxt; i++) {
        const XT &t = g_xt[i];
        if (t.ymax < by || t.ymin >= by + BANDH) continue;
        raster(B, {t.x[0], t.y[0], t.iz[0], 0, 0, 0}, {t.x[1], t.y[1], t.iz[1], 0, 0, 0}, {t.x[2], t.y[2], t.iz[2], 0, 0, 0}, t.mode);
    }
    particles_draw(B);
    const int rows = RH - by < BANDH ? RH - by : BANDH;
    for (int y = 0; y < rows; y++) memcpy(out + (by + y) * stride, B.buf + y * RW, (size_t)RW * 2);
}

}  // namespace rally
