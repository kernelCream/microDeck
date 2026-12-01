// TinyDeck Flight renderer, v3: voxel terrain.
//  1. The land (shared/terrain.h) is cached in five maps around the eye, from 4 m cells near to
//     1 km cells at the horizon, each scrolling as you fly (only the cells coming into range are
//     made). Each cell holds a height and a pre-lit colour.
//  2. Every screen column marches out over the maps, near to far, drawing the slice of each step
//     that shows above what is already drawn (the classic voxel-space method, with exact
//     perspective for pitch). Building facades get floors of windows; water reflects the sky;
//     runways get their markings up close; haze, and the cloud layer, by where you are.
//  3. Above the land: the sky, with the cloud layer seen from below.
//  4. Polygons on top, tested against the land's depth: the airplane, bridges, PAPI lights.
//  5. The cockpit (cockpit.cpp).
// The screen is drawn in bands of columns (a voxel column is a screen column); each band's
// columns are split between the two cores.
#include "render.h"
#include "draw2d.h"
#include "cockpit.h"
#include "terrain.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#if defined(ARDUINO) || defined(ESP_PLATFORM)
#include "esp_timer.h"
static inline uint32_t now_us() { return (uint32_t)esp_timer_get_time(); }
#else
#include <chrono>
static inline uint32_t now_us() { return (uint32_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
#endif
uint32_t g_rstat[3];
uint32_t g_skyus;
#ifdef BENCH
uint32_t g_lvsteps[5], g_lvdraws[5], g_lvus[5];   // benchmark: per map, march steps, slices drawn, time (left part)
#define BSTAT(...) __VA_ARGS__
#else
#define BSTAT(...)
#endif   // benchmark: time in the sky (left part only)

namespace {

inline uint16_t pack(int r, int g, int b) { return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)); }
// Division and sqrtf are slow library routines on the CYD's ESP32: these use the bit tricks instead.
inline float frecip_pos(float x)
{
    union { float f; uint32_t i; } u = {x};
    u.i = 0x7EF311C7u - u.i;
    float r = u.f;
    r = r * (2.0f - x * r);
    r = r * (2.0f - x * r);
    return r;
}
inline float frecip(float x) { return x < 0 ? -frecip_pos(-x) : frecip_pos(x); }
inline float fsqrt(float x)
{
    if (x <= 0) return 0;
    union { float f; uint32_t i; } u = {x};
    u.i = 0x5F3759DFu - (u.i >> 1);
    float y = u.f;
    y = y * (1.5f - 0.5f * x * y * y);
    return x * y;
}
inline uint16_t fmix(uint16_t a, uint16_t b, int t)   // mix565, inlined here where it is hot
{
    uint32_t A = (a | (uint32_t)a << 16) & 0x07E0F81F, B = (b | (uint32_t)b << 16) & 0x07E0F81F;
    uint32_t C = ((A * (32 - t) + B * t) >> 5) & 0x07E0F81F;
    return (uint16_t)(C | C >> 16);
}
inline uint16_t swap16(uint16_t v) { return (uint16_t)(v >> 8 | v << 8); }
HOT inline uint16_t lerp565(uint16_t a, uint16_t b, int t) { return fmix(a, b, t < 0 ? 0 : t > 32 ? 32 : t); }
HOT inline uint16_t shade565(uint16_t c, int k) { return fmix(0, c, k < 0 ? 0 : k > 32 ? 32 : k); }
inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline int ifloor(float v) { int i = (int)v; return (v < i) ? i - 1 : i; }
inline float fmodp(float v, float m, float inv_m) { return v - ifloor(v * inv_m) * m; }
HOT inline uint32_t hash2(int x, int z)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)z * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
HOT inline float h01(int x, int z) { return (hash2(x, z) & 0xFFFF) * (1.0f / 65535.0f); }
// depth of the land per pixel, one byte: 2*sqrt(z), 255 = sky
typedef uint8_t zdepth_t;
constexpr zdepth_t ZSKY = 255;
inline zdepth_t zenc(float z) { float q = sqrtf(z > 0 ? z : 0) * 2; return (zdepth_t)(q > 254 ? 254 : q); }

Camera C;
Scene SC;
fv3 SUN;
float SUNH_X, SUNH_Z;   // the sun's direction along the ground (unit)
uint16_t FOG, SKY_ZEN, SKY_MID, SKY_HOR, SKY_SUN, CLOUD_LIT, CLOUD_DARK, CLOUD_TOP, CLOUD_IN;
float VIS = 15000;
float CL_BASE = 1000, CL_TOP = 1520, CL_COVER = 0, CL_DRIFT = 0;
float s_eye_dens;
float s_fog_h;     // haze: fraction z / (z + s_fog_h)
float s_foot_k;

inline float vnoise(float x, float z) { return tn_noise(x, z); }
HOT inline float cloud_density(float x, float z)
{
    x += CL_DRIFT;
    float n = vnoise(x * (1 / 2600.0f), z * (1 / 2600.0f)) * 0.62f + vnoise(x * (1 / 820.0f) + 3.1f, z * (1 / 820.0f) + 1.7f) * 0.38f;
    float d = (n - (1 - CL_COVER)) * 3.2f;
    return d <= 0 ? 0 : d > 1 ? 1 : d;
}
HOT inline float cloud_density_coarse(float x, float z)
{
    float n = vnoise((x + CL_DRIFT) * (1 / 2600.0f), z * (1 / 2600.0f)) * 0.62f + 0.19f;
    float d = (n - (1 - CL_COVER)) * 3.2f;
    return d <= 0 ? 0 : d > 1 ? 1 : d;
}

// ---------------------------------------------------------------- airports up close
// ---------------------------------------------------------------- the ground
HOTDATA const uint16_t FIELD[10] = {
    pack(84, 122, 56), pack(102, 138, 60), pack(124, 150, 70), pack(146, 150, 78), pack(128, 110, 74),
    pack(94, 118, 54), pack(112, 132, 64), pack(152, 140, 86), pack(76, 110, 52), pack(138, 128, 70),
};
const uint16_t FIELD_AVG = pack(112, 130, 64);
const uint16_t GRASS = pack(106, 148, 72), GRASS2 = pack(98, 140, 68);
const uint16_t ASPHALT = pack(70, 72, 78), ASPHALT2 = pack(62, 64, 70), PAINT = pack(236, 236, 230);
const uint16_t TAXI = pack(86, 88, 92), TAXI_LINE = pack(230, 200, 60);
const uint16_t WATER = pack(48, 92, 146), WATER_FAR = pack(118, 148, 184), SAND = pack(190, 178, 136);
const uint16_t ROAD = pack(92, 92, 96), ROAD_LINE = pack(210, 210, 200), URBAN = pack(146, 142, 136), URBAN2 = pack(168, 158, 148);
const uint16_t FOREST = pack(42, 78, 42), FOREST2 = pack(34, 66, 36);

HOTDATA const uint8_t DIGITS[10][5] = {
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
    {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 2, 2, 2}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
};
struct RwyFast { float x, z, sh, ch, hl, hw; int lo, hi, taxi; };
RwyFast RWF[FL_NRUNWAYS];
float C_px_inv = 1 / 266.0f;

HOT bool marking(float s, float c, int num)
{
    float ac = fabsf(c);
    if (s >= 6 && s <= 36) return ac > 2.5f && fmodp(ac - 2.5f, 3.6f, 1 / 3.6f) < 1.8f && ac < 13.5f;
    if (s >= 44 && s <= 62) {
        int row = (int)((62 - s) * (5 / 18.0f));
        int d = c < 0 ? num / 10 : num % 10;
        float x0 = c < 0 ? -8.0f : 1.5f;
        int col = (int)((c - x0) * (3 / 6.5f));
        if (num < 10 && c < 0) return false;
        if (col < 0 || col > 2 || row < 0 || row > 4) return false;
        return (DIGITS[d][row] >> (2 - col)) & 1;
    }
    if (s >= 300 && s <= 345) return ac > 4.5f && ac < 9.5f;
    if ((s >= 150 && s <= 172) || (s >= 450 && s <= 472)) return ac > 4.0f && ac < 9.0f && fmodp(ac - 4, 2.0f, 0.5f) < 1.0f;
    return false;
}

HOT uint16_t airport(int i, float dx, float dz, float depth, float foot, bool *hit, uint8_t &det)
{
    const RwyFast &w = RWF[i];
    float a = dx * w.sh + dz * w.ch, c = dx * w.ch - dz * w.sh, aa = fabsf(a);
    *hit = false;
    if (aa > w.hl + 160 || fabsf(c) > 200) return 0;
    *hit = true;
    float hw_eff = w.hw, minw = depth * C_px_inv * 2.6f;
    if (minw > hw_eff) hw_eff = minw;
    {   // fine sampling near the runway (markings) and the taxiways; grass alone blends
        float m = 3 * foot, tc = c * w.taxi, ac = fabsf(c);
        float slo = a + w.hl, shi = w.hl - a, sm = fminf(slo, shi);
        auto zone = [&](float lo, float hi) { return (slo > lo - m && slo < hi + m) || (shi > lo - m && shi < hi + m); };
        bool on = aa <= w.hl + m && ac <= hw_eff + m;
        bool marks = ac > w.hw - 0.9f - m || ac < 0.45f + m || sm < 66 + m || zone(150, 172) || zone(300, 345) || zone(450, 472) ||
                     (hw_eff > w.hw && foot >= 3) || aa > w.hl - m;
        if ((on && marks) || (tc > 95 - m && tc < 110 + m && aa < w.hl + m) ||
            (tc > w.hw - m && tc < 110 + m && (fabsf(aa - (w.hl - 40)) < 9 + m || fabsf(a) < 9 + m)) || (tc > 110 - m && tc < 170 + m && aa < 320 + m))
            det = 1;
    }
    if (aa <= w.hl && fabsf(c) <= hw_eff) {
        if (foot < 3) {
            if (fabsf(c) > w.hw - 0.9f) return PAINT;
            float s_lo = a + w.hl, s_hi = w.hl - a;
            if (marking(s_lo, c, w.lo) || marking(s_hi, -c, w.hi)) return PAINT;
            if (fabsf(c) < 0.45f && s_lo > 90 && s_hi > 90 && fmodp(s_lo - 90, 50, 0.02f) < 30) return PAINT;
            if ((s_lo > 260 && s_lo < 480 && fabsf(c) < 3.5f) || (s_hi > 260 && s_hi < 480 && fabsf(c) < 3.5f))
                if ((hash2((int)(a * 0.5f), (int)(c * 2)) & 7) < 3) return ASPHALT2;
            return (hash2((int)a / 3, (int)(c / 3)) & 3) ? ASPHALT : ASPHALT2;
        }
        return fmix(ASPHALT, PAINT, foot < 8 ? 3 : 1);
    }
    float tc = c * w.taxi;
    if (tc > 95 && tc < 110 && aa < w.hl) return fabsf(tc - 102.5f) < 0.3f && foot < 1.5f ? TAXI_LINE : TAXI;
    if (tc > w.hw && tc < 110 && (fabsf(aa - (w.hl - 40)) < 9 || fabsf(a) < 9)) return TAXI;
    if (tc > 110 && tc < 170 && aa < 320) return TAXI;
    if (foot > 12) return fmix(GRASS, GRASS2, 16);
    return ((int)((a + 2000) * 0.04f) & 1) ? GRASS : GRASS2;
}

// sine without the library call: a parabola per half turn, plenty for a river's meander
// ---------------------------------------------------------------- the sky
HOT inline uint16_t sky_color(float dx, float dy, float dz)
{
    float e = dy * C_px_inv;
    uint16_t col;
    if (e < 0.10f) col = lerp565(SKY_HOR, SKY_MID, (int)(e * (32 / 0.10f)));
    else col = lerp565(SKY_MID, SKY_ZEN, (int)((e - 0.10f) * 48));
    float sd = (dx * SUN.x + dy * SUN.y + dz * SUN.z) * C_px_inv;
    if (sd > 0.80f) col = lerp565(col, SKY_SUN, (int)((sd - 0.80f) * (sd - 0.80f) * 700));
    if (sd > 0.996f) col = 0xFFFF;
    return col;
}

// the sky, with the cloud layer's underside when we are below it
HOT uint16_t sky_pixel(float dx, float dy, float dz)
{
    uint16_t col = sky_color(dx, dy, dz);
    if (CL_COVER > 0.01f && C.pos.y < CL_BASE && dy > 0.0005f * C.fpx) {
        float t = (CL_BASE - C.pos.y) * frecip_pos(dy), dist = t * C.fpx;
        if (dist < 30000) {
            float d = cloud_density(C.pos.x + t * dx, C.pos.z + t * dz);
            if (d > 0) {
                uint16_t cc = lerp565(CLOUD_LIT, CLOUD_DARK, (int)(d * 26));
                float a = clampf(d * 2.2f, 0, 1) * (1 - dist * (1 / 30000.0f));
                col = lerp565(col, lerp565(cc, FOG, (int)(dist * (32 / 32000.0f))), (int)(a * 32));
            }
        }
    }
    if (s_eye_dens > 0) col = lerp565(col, CLOUD_IN, (int)(s_eye_dens * 30));
    return col;
}

// ---------------------------------------------------------------- polygons
struct Poly {
    int8_t n;
    uint8_t mode;
    int16_t ymin, ymax;
    float depth;
    uint16_t color;
    float x[8], y[8];
    float k[8];   // dx/dy of each edge
    int16_t xmn, xmx;   // columns it covers
};
inline void slopes(Poly &P)
{
    float xa = 1e9f, xb = -1e9f;
    for (int i = 0; i < P.n; i++) { xa = fminf(xa, P.x[i]); xb = fmaxf(xb, P.x[i]); }
    P.xmn = (int16_t)(xa < -1000 ? -1000 : xa > 2000 ? 2000 : xa) - 1;
    P.xmx = (int16_t)(xb < -1000 ? -1000 : xb > 2000 ? 2000 : xb) + 1;
    for (int i = 0; i < P.n; i++) {
        int j = (i + 1) % P.n;
        float dy = P.y[j] - P.y[i];
        P.k[i] = fabsf(dy) > 1e-4f ? (P.x[j] - P.x[i]) / dy : 0;
    }
}
constexpr int MAXP = 140;   // the airplane ~80, PAPI 16, a few bridges (memory is tight with the voxel maps)
Poly *s_polys;   // MAXP of them, on the heap (static RAM is short on the ESP32)
int s_np;
int16_t s_order[MAXP];

inline fv3 to_cam(fv3 p)
{
    fv3 d = vsub(p, C.pos);
    return v3(vdot(d, C.r), vdot(d, C.u), vdot(d, C.f));
}

uint16_t fogged(uint16_t c, float depth, float vis)
{
    c = lerp565(c, FOG, (int)(depth / vis * 32));
    if (s_eye_dens > 0) c = lerp565(c, CLOUD_IN, (int)(s_eye_dens * 30));
    return c;
}

Poly *add_poly(const fv3 *pts, int n, uint16_t color, bool two_sided, float vis = 0, uint8_t mode = 0)
{
    if (!s_polys || s_np >= MAXP) return nullptr;
    const float NEAR = 0.3f;
    fv3 in[8], out[10];
    for (int i = 0; i < n; i++) in[i] = to_cam(pts[i]);
    int m = 0;
    for (int i = 0; i < n; i++) {
        fv3 a = in[i], b = in[(i + 1) % n];
        bool ai = a.z >= NEAR, bi = b.z >= NEAR;
        if (ai) out[m++] = a;
        if (ai != bi) {
            float t = (NEAR - a.z) / (b.z - a.z);
            out[m++] = v3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, NEAR);
        }
        if (m >= 8) break;
    }
    if (m < 3) return nullptr;
    Poly &P = s_polys[s_np];
    float zsum = 0, ymin = 1e9f, ymax = -1e9f, xmin = 1e9f, xmax = -1e9f;
    for (int i = 0; i < m; i++) {
        float iz = C.fpx / out[i].z;
        P.x[i] = RW / 2 + out[i].x * iz;
        P.y[i] = RH / 2 - out[i].y * iz;
        zsum += out[i].z;
        ymin = fminf(ymin, P.y[i]); ymax = fmaxf(ymax, P.y[i]);
        xmin = fminf(xmin, P.x[i]); xmax = fmaxf(xmax, P.x[i]);
    }
    if (xmax < 0 || xmin >= RW || ymax < 0 || ymin >= RH) return nullptr;
    float area = 0;
    for (int i = 0; i < m; i++) { int j = (i + 1) % m; area += P.x[i] * P.y[j] - P.x[j] * P.y[i]; }
    if (!two_sided && area >= 0) return nullptr;
    P.n = (int8_t)m;
    P.mode = mode;
    P.depth = zsum / m;
    P.ymin = (int16_t)ifloor(ymin);
    P.ymax = (int16_t)(ifloor(ymax) + 1);
    P.color = mode ? 0 : fogged(color, P.depth, vis > 0 ? vis : VIS);
    slopes(P);
    s_np++;
    return &P;
}

uint16_t face_shade(uint16_t c, fv3 n)
{
    float l = 0.5f + 0.5f * clampf(vdot(n, SUN), 0, 1);
    if (n.y > 0.85f) l = 0.98f;
    return shade565(c, (int)(l * 32));
}

void add_box(float cx, float cz, float w, float d, float h, uint16_t col, uint16_t roof = 0, float y0 = 0)
{
    float x0 = cx - w / 2, x1 = cx + w / 2, z0 = cz - d / 2, z1 = cz + d / 2, y1 = y0 + h;
    fv3 r[4] = {v3(x0, y1, z0), v3(x0, y1, z1), v3(x1, y1, z1), v3(x1, y1, z0)};
    fv3 s1[4] = {v3(x0, y0, z0), v3(x0, y1, z0), v3(x1, y1, z0), v3(x1, y0, z0)};
    fv3 s2[4] = {v3(x1, y0, z1), v3(x1, y1, z1), v3(x0, y1, z1), v3(x0, y0, z1)};
    fv3 s3[4] = {v3(x0, y0, z1), v3(x0, y1, z1), v3(x0, y1, z0), v3(x0, y0, z0)};
    fv3 s4[4] = {v3(x1, y0, z0), v3(x1, y1, z0), v3(x1, y1, z1), v3(x1, y0, z1)};
    add_poly(s1, 4, face_shade(col, v3(0, 0, -1)), false);
    add_poly(s2, 4, face_shade(col, v3(0, 0, 1)), false);
    add_poly(s3, 4, face_shade(col, v3(-1, 0, 0)), false);
    add_poly(s4, 4, face_shade(col, v3(1, 0, 0)), false);
    add_poly(r, 4, face_shade(roof ? roof : lerp565(col, 0, 6), v3(0, 1, 0)), false);
}

void add_house(float cx, float cz, float w, float d, float h, uint16_t wall, uint16_t roof)
{
    float x0 = cx - w / 2, x1 = cx + w / 2, z0 = cz - d / 2, z1 = cz + d / 2, rh = h + w * 0.35f;
    fv3 s1[5] = {v3(x0, 0, z0), v3(x0, h, z0), v3(cx, rh, z0), v3(x1, h, z0), v3(x1, 0, z0)};
    fv3 s2[5] = {v3(x1, 0, z1), v3(x1, h, z1), v3(cx, rh, z1), v3(x0, h, z1), v3(x0, 0, z1)};
    fv3 s3[4] = {v3(x0, 0, z1), v3(x0, h, z1), v3(x0, h, z0), v3(x0, 0, z0)};
    fv3 s4[4] = {v3(x1, 0, z0), v3(x1, h, z0), v3(x1, h, z1), v3(x1, 0, z1)};
    fv3 r1[4] = {v3(x0, h, z0), v3(x0, h, z1), v3(cx, rh, z1), v3(cx, rh, z0)};
    fv3 r2[4] = {v3(cx, rh, z0), v3(cx, rh, z1), v3(x1, h, z1), v3(x1, h, z0)};
    add_poly(s1, 5, face_shade(wall, v3(0, 0, -1)), false);
    add_poly(s2, 5, face_shade(wall, v3(0, 0, 1)), false);
    add_poly(s3, 4, face_shade(wall, v3(-1, 0, 0)), false);
    add_poly(s4, 4, face_shade(wall, v3(1, 0, 0)), false);
    add_poly(r1, 4, face_shade(roof, v3(-0.6f, 0.8f, 0)), false);
    add_poly(r2, 4, face_shade(roof, v3(0.6f, 0.8f, 0)), false);
}

void add_tree(float x, float z, float h, uint32_t seed)
{
    fv3 c = to_cam(v3(x, 0, z));
    if (!s_polys || c.z < 2 || s_np >= MAXP - 1) return;
    float iz = C.fpx / c.z;
    float sx = RW / 2 + c.x * iz, sy = RH / 2 - c.y * iz;
    fv3 tc = to_cam(v3(x, h, z));
    if (tc.z < 1) return;
    float tx = RW / 2 + tc.x * (C.fpx / tc.z), ty = RH / 2 - tc.y * (C.fpx / tc.z);
    float wpx = h * 0.42f * iz;
    if (sx + wpx < 0 || sx - wpx > RW || fminf(ty, sy) > RH || fmaxf(ty, sy) < 0) return;
    static const uint16_t TC[3] = {pack(44, 90, 44), pack(56, 100, 46), pack(38, 80, 42)};
    uint16_t col = fogged(TC[seed % 3], c.z, VIS);
    float lx = (tx - sx) * 0.15f, ly = (ty - sy) * 0.15f;
    Poly &P = s_polys[s_np++];
    P.n = 3; P.mode = 0; P.depth = c.z;
    P.x[0] = sx - wpx + lx; P.y[0] = sy + ly;
    P.x[1] = tx; P.y[1] = ty;
    P.x[2] = sx + wpx + lx; P.y[2] = sy + ly;
    P.ymin = (int16_t)ifloor(fminf(ty, sy + ly)); P.ymax = (int16_t)(ifloor(fmaxf(ty, sy + ly)) + 1);
    P.color = col;
    slopes(P);
    if (wpx > 3 && s_np < MAXP) {
        Poly &T = s_polys[s_np++];
        float tw = wpx * 0.12f + 0.5f;
        T.n = 4; T.mode = 0; T.depth = c.z + 0.01f;
        T.x[0] = sx - tw; T.y[0] = sy; T.x[1] = sx - tw + lx; T.y[1] = sy + ly; T.x[2] = sx + tw + lx; T.y[2] = sy + ly; T.x[3] = sx + tw; T.y[3] = sy;
        T.ymin = (int16_t)ifloor(fminf(sy, sy + ly)); T.ymax = (int16_t)(ifloor(fmaxf(sy, sy + ly)) + 1);
        T.color = fogged(pack(80, 60, 40), c.z, VIS);
        slopes(T);
    }
}

void add_light(fv3 p, uint16_t col, float size_m, float minpx = 1.2f)
{
    fv3 c = to_cam(p);
    if (!s_polys || c.z < 0.5f || s_np >= MAXP) return;
    float iz = C.fpx / c.z, sx = RW / 2 + c.x * iz, sy = RH / 2 - c.y * iz;
    float r = fmaxf(minpx, size_m * iz);
    if (sx < -r || sx > RW + r || sy < -r || sy > RH + r) return;
    Poly &P = s_polys[s_np++];
    P.n = 4; P.mode = 0;
    P.x[0] = sx - r; P.y[0] = sy - r; P.x[1] = sx + r; P.y[1] = sy - r;
    P.x[2] = sx + r; P.y[2] = sy + r; P.x[3] = sx - r; P.y[3] = sy + r;
    P.depth = c.z - 3;
    P.ymin = (int16_t)ifloor(sy - r); P.ymax = (int16_t)(ifloor(sy + r) + 1);
    P.color = lerp565(col, FOG, (int)(c.z / (VIS * 3) * 32));
    slopes(P);
}

void add_papi()
{
    static const float ANG[4] = {3.5f, 3.17f, 2.83f, 2.5f};
    for (int i = 0; i < FL_NRUNWAYS; i++) {
        const RwyFast &w = RWF[i];
        for (int end = 0; end < 2; end++) {
            float dir = end == 0 ? 1.0f : -1.0f;
            for (int k = 0; k < 4; k++) {
                float c = -(w.hw + 15 + k * 9), a = (-w.hl + 300) * dir, cc = c * dir;
                fv3 p = v3(w.x + a * w.sh + cc * w.ch, 0.6f, w.z + a * w.ch - cc * w.sh);
                fv3 d = vsub(C.pos, p);
                float horiz = sqrtf(d.x * d.x + d.z * d.z), along = d.x * w.sh * dir + d.z * w.ch * dir;
                if (along > -50 || horiz > 9000) continue;
                float ang = atan2f(d.y, horiz) * 57.2958f;
                add_light(p, ang > ANG[k] ? pack(255, 255, 240) : pack(255, 40, 30), 0.9f);
            }
        }
    }
}

// ---------------------------------------------------------------- the Cessna 172
const uint16_t WHITE = pack(238, 238, 234), STRIPE = pack(34, 64, 150), STRIPE2 = pack(200, 40, 40), GLASS = pack(36, 52, 70),
               DARK = pack(36, 36, 40), TIRE = pack(24, 24, 26), PROP = pack(30, 30, 32);
fl_basis_t PB;
fv3 PCG;
inline fv3 bp(float x, float y, float z) { return vadd(PCG, vadd(vadd(vmul(PB.f, x), vmul(PB.u, y)), vmul(PB.r, z))); }

void plane_poly(const float (*v)[3], int n, uint16_t col, bool two)
{
    fv3 w[8];
    for (int i = 0; i < n; i++) w[i] = bp(v[i][0], v[i][1], v[i][2]);
    fv3 nn = vcross(vsub(w[1], w[0]), vsub(w[2], w[0]));
    float l = vlen(nn);
    nn = l > 0 ? vmul(nn, 1 / l) : v3(0, 1, 0);
    if (two && vdot(nn, vsub(C.pos, w[0])) < 0) nn = vmul(nn, -1);   // a plate: light the face we see
    add_poly(w, n, face_shade(col, nn), two);
}

const float ST[7][4] = {
    {2.45f, 0.18f, 0.10f, -0.18f}, {2.25f, 0.42f, 0.32f, -0.42f}, {1.55f, 0.52f, 0.52f, -0.56f}, {0.95f, 0.56f, 0.86f, -0.60f},
    {-0.95f, 0.56f, 0.86f, -0.60f}, {-1.70f, 0.46f, 0.60f, -0.46f}, {-5.0f, 0.12f, 0.34f, 0.02f},
};
void section(int i, float out[8][3])
{
    float x = ST[i][0], hw = ST[i][1], t = ST[i][2], b = ST[i][3];
    float yu = t - 0.25f * (t - b), yl = b + 0.3f * (t - b);
    float P[8][2] = {{t, -0.5f * hw}, {t, 0.5f * hw}, {yu, hw}, {yl, hw}, {b, 0.5f * hw}, {b, -0.5f * hw}, {yl, -hw}, {yu, -hw}};
    for (int k = 0; k < 8; k++) { out[k][0] = x; out[k][1] = P[k][0]; out[k][2] = P[k][1]; }
}

void add_plane(const fl_state_t &s)
{
    PB = fl_basis(s.hdg_deg, s.pitch_deg, s.roll_deg);
    PCG = v3(s.x, s.y, s.z);
    float A[8][3], B[8][3];
    for (int i = 0; i < 6; i++) {
        section(i, A);
        section(i + 1, B);
        for (int k = 0; k < 8; k++) {
            int k2 = (k + 1) % 8;
            float q[4][3] = {{A[k][0], A[k][1], A[k][2]}, {B[k][0], B[k][1], B[k][2]}, {B[k2][0], B[k2][1], B[k2][2]}, {A[k2][0], A[k2][1], A[k2][2]}};
            uint16_t c = WHITE;
            if (i == 2 && k == 0) c = GLASS;                       // windshield
            if (i == 3 && (k == 2 || k == 6)) c = GLASS;           // cabin side windows
            if (i == 4 && k == 0) c = GLASS;                       // rear window
            if (i >= 2 && (k == 3 || k == 5)) c = STRIPE;          // the cheat line
            if (i == 0) c = pack(214, 214, 210);
            plane_poly(q, 4, c, false);
        }
    }
    section(0, A);
    for (int k = 0; k < 8; k++) {
        int k2 = (k + 1) % 8;
        float t[3][3] = {{A[k][0], A[k][1], A[k][2]}, {A[k2][0], A[k2][1], A[k2][2]}, {2.78f, 0, 0}};
        plane_poly(t, 3, k & 1 ? STRIPE2 : WHITE, false);
    }
    section(6, A);
    { float cap[8][3]; for (int k = 0; k < 8; k++) memcpy(cap[7 - k], A[k], sizeof cap[0]); plane_poly(cap, 8, WHITE, false); }
    float pa = fmodf(s.t_ms * (s.rpm / 60.0f) * 0.36f + 30, 360) * 0.01745f;
    for (int bl = 0; bl < 2; bl++) {
        float a = pa + bl * 3.14159f, cy_ = cosf(a), sz = sinf(a);
        float q[4][3] = {{2.62f, cy_ * 0.08f - sz * 0.04f, sz * 0.08f + cy_ * 0.04f}, {2.62f, cy_ * 0.95f - sz * 0.05f, sz * 0.95f + cy_ * 0.05f},
                         {2.60f, cy_ * 0.95f + sz * 0.05f, sz * 0.95f - cy_ * 0.05f}, {2.60f, cy_ * 0.08f + sz * 0.04f, sz * 0.08f - cy_ * 0.04f}};
        plane_poly(q, 4, PROP, true);
    }
    float fl = s.flaps * 10 * 0.01745f, ail = s.aileron * 18 * 0.01745f;
    for (int side = -1; side <= 1; side += 2) {
        float z0 = 0.5f * side, z1 = 2.6f * side, z2 = 5.5f * side;
        float in_[4][3] = {{0.72f, 0.88f, z0}, {0.72f, 0.88f, z1}, {-0.60f, 0.88f, z1}, {-0.60f, 0.88f, z0}};
        float out_[4][3] = {{0.72f, 0.88f, z1}, {0.56f, 1.0f, z2}, {-0.32f, 1.0f, z2}, {-0.60f, 0.88f, z1}};
        plane_poly(in_, 4, WHITE, true);
        plane_poly(out_, 4, WHITE, true);
        float fx = -0.60f - 0.36f * cosf(fl), fy = 0.88f - 0.36f * sinf(fl);
        float fq[4][3] = {{-0.60f, 0.88f, z0}, {-0.60f, 0.88f, z1}, {fx, fy, z1}, {fx, fy, z0}};
        plane_poly(fq, 4, pack(226, 226, 222), true);
        float za = 3.0f * side, zb = 5.2f * side;
        float d = ail * (side > 0 ? 1 : -1);
        auto te = [](float z) { float t = (fabsf(z) - 2.6f) / 2.9f; return -0.60f + t * 0.28f; };
        float ya = 0.88f + (fabsf(za) - 2.6f) / 2.9f * 0.12f, yb = 0.88f + (fabsf(zb) - 2.6f) / 2.9f * 0.12f;
        float aq[4][3] = {{te(za), ya, za}, {te(zb), yb, zb}, {te(zb) - 0.3f * cosf(d), yb + 0.3f * sinf(d), zb}, {te(za) - 0.3f * cosf(d), ya + 0.3f * sinf(d), za}};
        plane_poly(aq, 4, pack(220, 220, 216), true);
        float tipc[4][3] = {{0.56f, 1.0f, z2}, {0.50f, 1.0f, z2 + 0.08f * side}, {-0.28f, 1.0f, z2 + 0.08f * side}, {-0.32f, 1.0f, z2}};
        plane_poly(tipc, 4, side < 0 ? STRIPE2 : pack(40, 160, 70), true);
        float sq[4][3] = {{0.18f, -0.35f, 0.55f * side}, {0.28f, -0.35f, 0.55f * side}, {0.08f, 0.88f, 2.6f * side}, {-0.02f, 0.88f, 2.6f * side}};
        plane_poly(sq, 4, pack(214, 214, 210), true);
        float lq[4][3] = {{-0.45f, -0.58f, 0.45f * side}, {-0.60f, -0.58f, 0.45f * side}, {-0.62f, -0.98f, 1.25f * side}, {-0.50f, -0.98f, 1.25f * side}};
        plane_poly(lq, 4, DARK, true);
        float wz = 1.25f * side;
        float pant[4][3] = {{-0.2f, -0.86f, wz}, {-0.95f, -0.86f, wz}, {-0.95f, -1.12f, wz}, {-0.25f, -1.16f, wz}};
        plane_poly(pant, 4, WHITE, true);
        float tire[4][3] = {{-0.45f, -1.08f, wz + 0.06f * side}, {-0.70f, -1.08f, wz + 0.06f * side}, {-0.70f, -1.18f, wz + 0.06f * side}, {-0.45f, -1.18f, wz + 0.06f * side}};
        plane_poly(tire, 4, TIRE, true);
    }
    float ng[4][3] = {{1.42f, -0.50f, -0.03f}, {1.48f, -0.50f, 0.03f}, {1.40f, -0.92f, 0.03f}, {1.34f, -0.92f, -0.03f}};
    plane_poly(ng, 4, DARK, true);
    float np_[4][3] = {{1.65f, -0.86f, 0}, {1.05f, -0.86f, 0}, {1.10f, -1.12f, 0}, {1.60f, -1.12f, 0}};
    plane_poly(np_, 4, WHITE, true);
    float el = -s.elevator * 22 * 0.01745f, rd = s.rudder * 16 * 0.01745f;
    float hs[4][3] = {{-4.55f, 0.18f, -1.7f}, {-4.55f, 0.18f, 1.7f}, {-5.15f, 0.18f, 1.7f}, {-5.15f, 0.18f, -1.7f}};
    plane_poly(hs, 4, WHITE, true);
    float ex = -5.15f - 0.32f * cosf(el), ey = 0.18f + 0.32f * sinf(el);
    float ev[4][3] = {{-5.15f, 0.18f, -1.7f}, {-5.15f, 0.18f, 1.7f}, {ex, ey, 1.6f}, {ex, ey, -1.6f}};
    plane_poly(ev, 4, pack(226, 226, 222), true);
    float fin[4][3] = {{-4.40f, 0.30f, 0}, {-5.12f, 1.72f, 0}, {-5.38f, 1.72f, 0}, {-5.38f, 0.30f, 0}};
    plane_poly(fin, 4, WHITE, true);
    float fs[4][3] = {{-4.85f, 1.15f, 0}, {-5.08f, 1.62f, 0}, {-5.38f, 1.62f, 0}, {-5.38f, 1.15f, 0}};
    plane_poly(fs, 4, STRIPE, true);
    float rx = -5.38f - 0.30f * cosf(rd), rz = 0.30f * sinf(rd);
    float rv[4][3] = {{-5.38f, 0.30f, 0}, {-5.38f, 1.72f, 0}, {rx, 1.70f, rz}, {rx, 0.34f, rz}};
    plane_poly(rv, 4, pack(226, 226, 222), true);
    uint32_t t = s.t_ms;
    add_light(bp(0.1f, 1.0f, -5.6f), pack(255, 30, 30), 0.12f, 1.0f);
    add_light(bp(0.1f, 1.0f, 5.6f), pack(40, 255, 60), 0.12f, 1.0f);
    if ((t % 1100) < 60) { add_light(bp(-0.2f, 1.0f, -5.6f), 0xFFFF, 0.3f, 2.0f); add_light(bp(-0.2f, 1.0f, 5.6f), 0xFFFF, 0.3f, 2.0f); }
    if ((t % 1000) < 120) add_light(bp(-5.3f, 1.78f, 0), pack(255, 40, 20), 0.2f, 1.5f);
    float gh = terrain_ground(s.x, s.z);
    if (s.y - gh < 400 && SUN.y > 0.1f) {
        auto proj = [&](float x, float y, float z) { fv3 p = bp(x, y, z); float k = (p.y - gh) / SUN.y; return v3(p.x - SUN.x * k, gh + 0.05f, p.z - SUN.z * k); };
        fv3 wing[4] = {proj(0.7f, 0.9f, -5.5f), proj(0.7f, 0.9f, 5.5f), proj(-0.6f, 0.9f, 5.5f), proj(-0.6f, 0.9f, -5.5f)};
        fv3 body[4] = {proj(2.6f, 0, -0.4f), proj(2.6f, 0, 0.4f), proj(-5.0f, 0.2f, 0.12f), proj(-5.0f, 0.2f, -0.12f)};
        Poly *a = add_poly(wing, 4, 0, true, 0, 1);
        if (a) a->depth += 30;
        Poly *b = add_poly(body, 4, 0, true, 0, 1);
        if (b) b->depth += 30;
    }
}

// ---------------------------------------------------------------- bridges (polygons: a voxel
// column can't have a gap under it)
TerrainBridge s_bridges[24];
int s_nbridges = -1;
void add_bridges()
{
    if (s_nbridges < 0) s_nbridges = terrain_bridges(s_bridges, 24);
    for (int i = 0; i < s_nbridges; i++) {
        const TerrainBridge &b = s_bridges[i];
        float dx = b.x - C.pos.x, dz = b.z - C.pos.z;
        if (dx * dx + dz * dz > 3500.0f * 3500.0f || s_np > MAXP - 95) continue;   // (keep room for the airplane)
        add_box(b.x, b.z, b.width, b.len, 2.0f, pack(178, 174, 166), pack(80, 80, 86), 6.0f);   // the deck
        for (int k = -1; k <= 1; k += 2) add_box(b.x, b.z + k * b.len * 0.22f, b.width * 0.6f, 3, 6.0f, pack(150, 146, 140), 0, 0);   // piers
    }
}

// ---------------------------------------------------------------- the voxel maps
struct VLevel {
    int N, sh;          // cells across (a power of two) and its log2
    float s, inv;       // cell size (m) and 1/size
    float zmax;         // used up to this distance
    float k;            // march step: this fraction of the distance
    int ox, oz;         // world cell index of the window's corner
    bool valid;         // every cell made (the renderer uses only valid maps)
    int gen_row;        // a rebuild in progress: rows made so far
    float hmax;         // the tallest cell made since the last full rebuild
    uint16_t *h;        // the top, decimetres
    uint8_t *p;         // colour: material * 8 + light (0..7)
};
VLevel LV[5] = {
    {128, 7, 4, 1 / 4.0f, 130, 0.040f},
    {128, 7, 16, 1 / 16.0f, 680, 0.030f},
    {64, 6, 64, 1 / 64.0f, 1950, 0.035f},
    {64, 6, 256, 1 / 256.0f, 7800, 0.040f},
    {32, 5, 1024, 1 / 1024.0f, 15800, 0.060f},
};
constexpr int NLV = 5;
#ifndef RWY_DETAIL_Z
#define RWY_DETAIL_Z 120   // runway markings are drawn up to this far
#endif
float s_hmax;
float s_hsuf[5];
float s_hnear;
bool s_exact;   // steep pitch: true perspective in the march   // the tallest thing within ~50 m (for skipping the first steps on the ground)   // the tallest thing in this level or any farther one
int s_pal_tod = -1;
uint32_t g_gen_cells;   // cells made (benchmark)

HOTDATA uint16_t PAL[256];
const uint8_t MATC[32][3] = {
    {84, 122, 56}, {102, 138, 60}, {124, 150, 70}, {146, 150, 78}, {128, 110, 74}, {94, 118, 54}, {112, 132, 64}, {152, 140, 86}, {76, 110, 52}, {138, 128, 70},
    {96, 138, 62}, {122, 150, 72}, {38, 74, 38}, {50, 88, 42}, {128, 120, 110}, {240, 244, 250}, {196, 184, 140}, {40, 84, 130},
    {86, 86, 90}, {70, 70, 76}, {158, 154, 148}, {66, 68, 74}, {92, 94, 98}, {162, 162, 158},
    {120, 124, 130}, {170, 162, 148}, {92, 98, 110}, {152, 86, 66}, {130, 134, 142}, {216, 214, 206}, {170, 80, 60}, {182, 186, 190},
};
// facades of the building styles: the wall and the glass
HOTDATA uint16_t FAC_WALL[8], FAC_WIN[8];
const uint8_t FACW[8][3] = {{96, 124, 152}, {206, 196, 176}, {62, 72, 88}, {166, 94, 72}, {152, 158, 168}, {228, 228, 222}, {232, 220, 196}, {188, 192, 196}};
const uint8_t FACG[8][3] = {{44, 76, 118}, {64, 78, 98}, {26, 34, 48}, {52, 58, 70}, {54, 68, 90}, {76, 94, 120}, {84, 94, 106}, {150, 154, 160}};

void make_palette()
{
    float tr = 1, tg = 1, tb = 1;
    if (C.tod == 1) { tr = 1.05f; tg = 0.82f; tb = 0.68f; }   // sunset light
    for (int m = 0; m < 32; m++)
        for (int s = 0; s < 8; s++) {
            float f = 0.46f + 0.105f * s;
            int r = (int)(MATC[m][0] * f * tr), g = (int)(MATC[m][1] * f * tg), b = (int)(MATC[m][2] * f * tb);
            PAL[m * 8 + s] = pack(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
        }
    for (int i = 0; i < 8; i++) {
        FAC_WALL[i] = pack((int)fminf(255, FACW[i][0] * tr), (int)fminf(255, FACW[i][1] * tg), (int)fminf(255, FACW[i][2] * tb));
        FAC_WIN[i] = pack(FACG[i][0], FACG[i][1], FACG[i][2]);
    }
}

void gen_cell(VLevel &L, int ix, int iz)
{
    float x = (ix + 0.5f) * L.s, z = (iz + 0.5f) * L.s;
    TerrainSample ts;
    terrain_sample(x, z, L.s, &ts);
    int mat = ts.mat, shade;
    if (tm_building(mat)) shade = 6;
    else if (mat == TM_WATER) shade = 5;
    else {
        float d = L.s < 8 ? 8 : L.s;   // the slope over a cell (8 m at least)
        float gx = terrain_ground(x + d, z), gz = terrain_ground(x, z + d);
        float nx = -(gx - ts.ground) / d, nz = -(gz - ts.ground) / d;
        float il = 1 / sqrtf(nx * nx + 1 + nz * nz);
        float ny = il;
        float l = (nx * SUN.x + SUN.y + nz * SUN.z) * il;
        if (ny < 0.78f && tm_natural(mat)) mat = TM_ROCK;   // too steep for anything to grow
        float b = 0.22f + 0.95f * (l > 0 ? l : 0);
        shade = (int)(b * 7.2f);
        if (mat == TM_FOREST || mat == TM_FOREST2) shade -= (int)(hash2(ix, iz) & 1);   // canopy texture
        if (shade < 0) shade = 0;
        if (shade > 7) shade = 7;
    }
    int i = ((iz & (L.N - 1)) << L.sh) | (ix & (L.N - 1));
    float top = ts.top < 0 ? 0 : ts.top;
    L.h[i] = (uint16_t)(top * 10 > 65000 ? 65000 : top * 10);
    L.p[i] = (uint8_t)(mat * 8 + shade);
    if (top > L.hmax) L.hmax = top;
    g_gen_cells++;
}

// Move a map's window toward the eye. Ordinary flight moves it at most a column and a row a frame.
// A jump (a restart, the tower view) rebuilds it a few rows a frame within `budget` cells, while the
// renderer leaves it out and uses the next coarser map there; the very first build happens at once.
int s_gen_budget;
bool s_first_build = true;
}  // namespace
void render_rebuild_now() { s_first_build = true; }
namespace {
void lv_update(VLevel &L, float cx, float cz)
{
    int tox = ifloor(cx * L.inv) - L.N / 2, toz = ifloor(cz * L.inv) - L.N / 2;
    if (L.valid && (abs(tox - L.ox) >= L.N / 4 || abs(toz - L.oz) >= L.N / 4)) L.valid = false, L.gen_row = -1;
    if (!L.valid) {
        if (L.gen_row < 0) { L.ox = tox; L.oz = toz; L.hmax = 0; L.gen_row = 0; }   // start over here
        while (L.gen_row < L.N && (s_first_build || s_gen_budget > 0)) {
            int iz = L.oz + L.gen_row++;
            for (int ix = L.ox; ix < L.ox + L.N; ix++) gen_cell(L, ix, iz);
            s_gen_budget -= L.N;
        }
        if (L.gen_row >= L.N) L.valid = true;
        return;
    }
    if (tox != L.ox) {   // one column: the one entering on the side we move toward
        int d = tox > L.ox ? 1 : -1;
        L.ox += d;
        int ix = d > 0 ? L.ox + L.N - 1 : L.ox;
        for (int iz = L.oz; iz < L.oz + L.N; iz++) gen_cell(L, ix, iz);
    }
    if (toz != L.oz) {   // and one row
        int d = toz > L.oz ? 1 : -1;
        L.oz += d;
        int iz = d > 0 ? L.oz + L.N - 1 : L.oz;
        for (int ix = L.ox; ix < L.ox + L.N; ix++) gen_cell(L, ix, iz);
    }
}

bool lv_alloc()
{
    bool ok = true;
    for (VLevel &L : LV) {
        if (L.h && L.p) continue;
        if (!L.h) L.h = (uint16_t *)malloc(L.N * L.N * 2);
        if (!L.p) L.p = (uint8_t *)malloc(L.N * L.N);
        if (!L.h || !L.p) {   // both or neither: a map without its colours is no map
            free(L.h); free(L.p);
            L.h = nullptr; L.p = nullptr;
            ok = false;
        } else {
            L.valid = false;
            L.gen_row = -1;   // build it where the eye is
        }
    }
    return ok;
}

// ---------------------------------------------------------------- one column of land

// a building's face from row ys down to row ye: floors of windows
HOT void facade(uint16_t *col, zdepth_t *zc, int stride, int ys, int ye, float z, zdepth_t zq, float wx, float wz,
                float dx, float dz, float a1, float b1, int st, int ft)
{
    float lit = -(dx * SUNH_X + dz * SUNH_Z);   // the face toward us is lit when the sun is behind us
    int k = 19 + (int)(13 * (lit > 0 ? lit : 0));
    uint16_t wall = fmix(shade565(FAC_WALL[st], k), FOG, ft);
    uint16_t win = fmix(fmix(shade565(FAC_WIN[st], k + 4), SKY_HOR, 7), FOG, ft);   // glass shows a little sky
    bool columnw = (((int)((wx + wz) * 0.42f)) & 1) && st != 7;
    if (!columnw || z > 520) {
        uint16_t c = columnw ? fmix(wall, win, 13) : wall;
        for (int y = ys; y < ye; y++) { col[y * stride] = c; zc[y * stride] = zq; }
        return;
    }
    const float cy = RH * 0.5f, ifpx = C_px_inv, eye = C.pos.y, fy = C.f.y, uy = C.u.y;
    uint32_t wh = hash2(ifloor(wx * 0.1f), ifloor(wz * 0.1f));
    for (int y = ys; y < ye; y++) {
        float Y = (cy - y - 0.5f) * ifpx;
        float hh = eye + z * (a1 - Y * b1) * frecip(Y * fy - uy);   // the height of this pixel on the wall
        float ph = fmodp(hh, 3.4f, 1 / 3.4f);
        uint16_t c = wall;
        if (ph > 1.0f && ph < 2.5f) {
            c = win;
            if (C.tod == 1 && ((wh ^ (uint32_t)(int)(hh * (1 / 3.4f)) * 2654435761u) % 5u) == 0) c = fmix(pack(255, 196, 110), FOG, ft);
        }
        col[y * stride] = c;
        zc[y * stride] = zq;
    }
}

// a runway's paint, close up: the edge lines, the nearer end's markings, the centre line, the asphalt
int airport_detail(float wx, float wz, float z, uint16_t *out)
{
    for (int i = 0; i < FL_NRUNWAYS; i++) {
        const RwyFast &w = RWF[i];
        float dx = wx - w.x, dz = wz - w.z;
        float a = dx * w.sh + dz * w.ch, c = dx * w.ch - dz * w.sh, aa = fabsf(a), ac = fabsf(c);
        if (aa > w.hl || ac > w.hw) continue;
        float s_from = w.hl - aa;   // from the nearer end
        uint16_t col;
        if (ac > w.hw - 0.9f || marking(s_from, a < 0 ? c : -c, a < 0 ? w.lo : w.hi)) col = PAINT;
        else if (ac < 0.45f && s_from > 90 && fmodp(a + w.hl - 90, 50, 0.02f) < 30) col = PAINT;
        else col = (hash2((int)(a * 0.34f), (int)(c * 0.34f)) & 3) ? ASPHALT : ASPHALT2;
        *out = col;
        return 1;
    }
    return 0;
}

// The distances every column steps through, shared: the same for all columns (only where each
// column starts differs), with what each step needs looked up instead of computed.
constexpr int ZT_MAX = 300;
float s_zt[ZT_MAX], s_izt[ZT_MAX];   // distance, 1/distance
uint8_t s_lvt[ZT_MAX];               // which map
uint8_t s_ftt[ZT_MAX];               // haze 0..32 (per frame: it depends on the weather)
zdepth_t s_zqt[ZT_MAX];              // depth for the polygons
int s_zn;
void make_ztable()
{
    float z = 0.6f;
    int n = 0, l = 0;
    while (z < LV[NLV - 1].zmax && n < ZT_MAX) {
        while (l < NLV - 1 && z > LV[l].zmax) l++;
        s_zt[n] = z; s_izt[n] = 1 / z; s_lvt[n] = (uint8_t)l;
        s_zqt[n] = zenc(z);
        n++;
        z += 0.15f + z * LV[l].k;
    }
    s_zn = n;
}

// march one screen column; returns the row above which the sky shows. EXACT: true perspective for
// steep pitch (the tower view); otherwise the small-pitch form, which needs no division per step.
template <bool EXACT>
HOT int voxel_column(uint16_t *col, zdepth_t *zc, int stride, int x, int ytop, int ybot, float zlim = 1e9f)
{
    const float cx = RW * 0.5f, cy = RH * 0.5f, fpx = C.fpx;
    const float sx = x + 0.5f - cx, uy = C.u.y, fy = C.f.y, eye = C.pos.y;
    // the march direction: the ground direction of the ray through this column's horizon
    float ym = fabsf(uy) > 0.02f ? cy + (fy * fpx + C.r.y * sx) / uy : (fy > 0 ? (float)ybot : (float)ytop);
    ym = clampf(ym, ytop + 0.5f, ybot - 0.5f);
    float dx = C.f.x * fpx + C.r.x * sx + C.u.x * (cy - ym), dz = C.f.z * fpx + C.r.z * sx + C.u.z * (cy - ym);
    float hl = sqrtf(dx * dx + dz * dz);
    if (hl < 1e-3f) return ybot;
    dx /= hl; dz /= hl;
    const float a1 = dx * C.u.x + dz * C.u.z, b1 = dx * C.f.x + dz * C.f.z;
    if (!EXACT && b1 < 0.05f) return ybot;
    const float A = EXACT ? 0 : cy - fpx * a1 / b1, B = EXACT ? 0 : fpx * uy / b1;   // y = A - B * dh / z
    const float px = C.pos.x, pz = C.pos.z;
    int yb = ybot;
    float z0 = 0.6f;
    {   // nothing near can rise into the bottom row: start where something could
        float by = cy - (ybot - 0.5f);
        float rdy = C.f.y * fpx + C.r.y * sx + C.u.y * by;
        if (rdy < 0) {
            float rdx = C.f.x * fpx + C.r.x * sx + C.u.x * by, rdz = C.f.z * fpx + C.r.z * sx + C.u.z * by;
            float k = sqrtf(rdx * rdx + rdz * rdz) / (-rdy) * 0.9f;
            if (eye > s_hnear + 0.2f) { float zs = (eye - s_hnear) * k; if (zs > 48) zs = 48; if (zs > z0) z0 = zs; }
            for (int l = 0; l < NLV; l++) {
                if (!LV[l].h || !LV[l].valid) continue;
                float zm = LV[l].zmax, zl = (eye - LV[l].hmax) * k;
                if (zl >= zm) { if (zm > z0) z0 = zm; continue; }
                if (zl > z0) z0 = zl;
                break;
            }
        }
    }
    int i = 0;
    { int lo = 0, hi = s_zn; while (lo < hi) { int mid = (lo + hi) >> 1; if (s_zt[mid] < z0) lo = mid + 1; else hi = mid; } i = lo; }
    uint16_t prevc = 0;
    float prevh = -1e9f;
    bool prevb = false;
    const bool clouds = CL_COVER > 0.01f;
    // the current map, in locals
    int cur = -1, minl = 0;
    float fx0 = 0, fz0 = 0, dfx = 0, dfz = 0, limf = 0, hs = 0;
    int lxm = 0, lzm = 0, lm = 0, lsh = 0;
    const uint16_t *lh = nullptr;
    const uint8_t *lp = nullptr;
    int step = 0;
    for (; i < s_zn && yb > ytop; i++) {
        if (s_zt[i] > zlim) break;   // the near part only: the rest comes from the neighbours
        int l = s_lvt[i] < minl ? minl : s_lvt[i];
        if (l != cur) {
            while (l < NLV && (!LV[l].h || !LV[l].valid)) l++;
            if (l >= NLV) break;
            const VLevel &LL = LV[l];
            cur = l;
            fx0 = px * LL.inv - 0.5f - LL.ox; fz0 = pz * LL.inv - 0.5f - LL.oz;
            dfx = dx * LL.inv; dfz = dz * LL.inv;
            limf = (float)(LL.N - 1);
            lm = LL.N - 1; lsh = LL.sh; lxm = LL.ox & lm; lzm = LL.oz & lm;
            lh = LL.h; lp = LL.p;
            hs = s_hsuf[l];
        }
        BSTAT(g_lvsteps[cur]++;)
        const float z = s_zt[i];
        float fxr = fx0 + dfx * z, fzr = fz0 + dfz * z;
        if (fxr < 0 || fzr < 0 || fxr >= limf || fzr >= limf) {   // off this map: the next, coarser one
            minl = cur + 1;
            cur = -1;
            if (minl >= NLV) break;
            i--;
            continue;
        }
        int xi = (int)(fxr * 256.0f), zi = (int)(fzr * 256.0f);
        int tx = xi & 255, tz = zi & 255;
        int c0 = ((xi >> 8) + lxm) & lm, c1 = (c0 + 1) & lm;
        int r0 = (((zi >> 8) + lzm) & lm) << lsh, r1 = ((((zi >> 8) + lzm) + 1) & lm) << lsh;
        uint8_t p00 = lp[r0 + c0], p10 = lp[r0 + c1], p01 = lp[r1 + c0], p11 = lp[r1 + c1];
        int nidx = (tz >= 128 ? r1 : r0) + (tx >= 128 ? c1 : c0);   // the nearest cell
        uint8_t pc = lp[nidx];
        bool bld = (p00 >= TM_BUILDING * 8) | (p10 >= TM_BUILDING * 8) | (p01 >= TM_BUILDING * 8) | (p11 >= TM_BUILDING * 8);
        float h;
        if (bld) h = lh[nidx] * 0.1f;   // buildings keep their sharp edges
        else {                          // the land is smooth (integer bilinear, decimetres)
            int h00 = lh[r0 + c0], h10 = lh[r0 + c1], h01 = lh[r1 + c0], h11 = lh[r1 + c1];
            int ha = h00 * 256 + (h10 - h00) * tx, hb = h01 * 256 + (h11 - h01) * tx;
            h = (float)(ha * 256 + (hb - ha) * tz) * (0.1f / 65536.0f);
        }
        int mat = pc >> 3;
        bool isb = mat >= TM_BUILDING;
        float dh = h - eye;
        float yf;
        bool vis = true;
        if (EXACT) {
            float den = z * b1 + dh * fy;
            vis = den > 0.05f;
            yf = vis ? cy - fpx * (z * a1 + dh * uy) * frecip_pos(den) : 0;
        } else
            yf = A - B * dh * s_izt[i];
        if (vis) {
            int yi = yf < -4000 ? -4000 : (int)(yf + 4096.0f) - 4095;   // ceil-ish without a branchy floor
            if (yi < yb) {
                int ys = yi < ytop ? ytop : yi;
                BSTAT(g_lvdraws[cur]++;)
                const zdepth_t zq = s_zqt[i];
                const int ft = s_ftt[i];
                float wx = px + dx * z, wz = pz + dz * z;
                if (isb && !(prevb && fabsf(h - prevh) < 0.6f)) {
                    facade(col, zc, stride, ys, yb, z, zq, wx, wz, dx, dz, a1, b1, mat - TM_BUILDING, ft);
                    prevc = 0;
                } else {
                    uint16_t c;
                    if (mat == TM_WATER) {
                        c = lerp565(PAL[pc], SKY_HOR, 5 + (int)(z * (1 / 120.0f)));   // the far water mirrors the sky
                        if (z < 400 && (hash2(ifloor(wx * 0.5f), ifloor(wz * 0.17f)) & 31) == 0) c = fmix(c, 0xFFFF, 12);
                    } else {
                        if (bld) c = PAL[pc];
                        else {   // blend the four cells' colours
                            int ttx = tx >> 3, ttz = tz >> 3;
                            c = fmix(fmix(PAL[p00], PAL[p10], ttx), fmix(PAL[p01], PAL[p11], ttx), ttz);
                        }
                        if (z < RWY_DETAIL_Z && mat == TM_RUNWAY) {   // markings, up close
                            uint16_t ac;
                            if (airport_detail(wx, wz, z, &ac)) c = shade565(ac, 22 + (pc & 7) * 2);
                        }
                        if (z < 320 && mat <= TM_FOREST2) {   // detail texture: fixed to the ground, fading before it can shimmer
                            uint32_t hh = z < 70 ? hash2(ifloor(wx * 1.4f), ifloor(wz * 1.4f)) : hash2(ifloor(wx * 0.5f), ifloor(wz * 0.5f));
                            int amp = z < 120 ? 5 : 5 - (int)((z - 120) * (5 / 200.0f));
                            int v = (int)(hh & 7);   // 0..7
                            if (mat == TM_FOREST || mat == TM_FOREST2) v = (hh >> 3) & 1 ? 7 : v >> 1;   // tree crowns: dark gaps
                            c = shade565(c, 32 - (amp * v >> 3) - 1);
                        }
                    }
                    if (clouds) {   // the cloud layer between us and this spot
                        if (eye < CL_BASE && h > CL_BASE) {
                            float f = (CL_BASE - eye) / (h - eye);
                            float d = cloud_density_coarse(px + dx * z * f, pz + dz * z * f);
                            if (d > 0) c = lerp565(c, CLOUD_DARK, (int)(d * 2.4f * 32));
                        } else if (eye > CL_TOP && h < CL_TOP) {
                            float f = (eye - CL_TOP) / (eye - h);
                            float d = cloud_density_coarse(px + dx * z * f, pz + dz * z * f);
                            if (d > 0) c = lerp565(c, lerp565(CLOUD_TOP, FOG, (int)(z * f * (32 / 40000.0f))), (int)(d * 2.6f * 32));
                        }
                    }
                    c = fmix(c, FOG, ft);
                    if (s_eye_dens > 0) c = lerp565(c, CLOUD_IN, (int)(s_eye_dens * 30));
                    int n = yb - ys;
                    if (n >= 3 && prevc && !isb && !prevb) {   // shade smoothly down to the nearer step
                        int t = 0, dt = 32 * 256 / n;
                        for (int y = ys; y < yb; y++, t += dt) { col[y * stride] = fmix(c, prevc, t >> 8); zc[y * stride] = zq; }
                    } else
                        for (int y = ys; y < yb; y++) { col[y * stride] = c; zc[y * stride] = zq; }
                    prevc = c;
                }
                yb = ys;
            }
        }
        prevh = h;
        prevb = isb;
        if (cur > s_lvt[i]) {   // standing in for a finer map (being rebuilt): steps sized for this one
            float zn = z + LV[cur].s * 0.75f;
            while (i + 1 < s_zn && s_zt[i + 1] < zn) i++;
        }
        if ((++step & 7) == 0) {   // stop once nothing farther can rise above what is drawn
            float dH = hs - eye;
            if (dH <= 0) { if (yb <= ym) break; }
            else if (EXACT) {
                float den2 = z * b1 + dH * fy;
                if (den2 > 0.05f && yb <= cy - fpx * (z * a1 + dH * uy) * frecip_pos(den2)) break;
            } else if (yb <= A - B * dH * s_izt[i]) break;
        }
    }
    return yb;
}

}  // namespace

uint16_t rgb(int r, int g, int b) { return swap16(pack(r, g, b)); }
int render_poly_count() { return s_np; }

static zdepth_t *s_zb;          // the land's depth for one band of columns, BANDW_MAX x RH
constexpr int BANDW_MAX = 32;

void render_begin(const Camera &cam, const Scene &sc)
{
    C = cam;
    SC = sc;
    C_px_inv = 1.0f / C.fpx;
    s_foot_k = 2.0f / C.fpx;
    terrain_init();
    lv_alloc();   // the big blocks first
    if (!s_polys) s_polys = (Poly *)malloc(sizeof(Poly) * MAXP);
    if (!s_zb) s_zb = (zdepth_t *)malloc(BANDW_MAX * RH);
    for (int i = 0; i < FL_NRUNWAYS; i++) {
        const fl_runway_t &r = FL_RUNWAYS[i];
        float h = r.hdg * 3.14159265f / 180;
        RWF[i] = {r.x, r.z, sinf(h), cosf(h), r.len / 2, r.wid / 2, r.num_lo, r.num_hi, i == 0 ? -1 : 1};
    }
    if (C.tod == 1) {
        FOG = pack(232, 180, 146); SKY_ZEN = pack(52, 62, 134); SKY_MID = pack(186, 132, 136); SKY_HOR = pack(248, 184, 128); SKY_SUN = pack(255, 220, 150);
        CLOUD_LIT = pack(252, 194, 156); CLOUD_DARK = pack(126, 104, 124); CLOUD_TOP = pack(255, 210, 176); CLOUD_IN = pack(220, 190, 176);
        SUN = v3(-0.9f, 0.14f, 0.25f);
    } else {
        FOG = pack(190, 208, 228); SKY_ZEN = pack(30, 84, 176); SKY_MID = pack(84, 142, 218); SKY_HOR = pack(190, 208, 228); SKY_SUN = pack(255, 248, 224);
        CLOUD_LIT = pack(246, 248, 252); CLOUD_DARK = pack(146, 154, 170); CLOUD_TOP = pack(252, 252, 255); CLOUD_IN = pack(214, 218, 226);
        SUN = v3(0.45f, 0.62f, -0.48f);
    }
    SUN = vmul(SUN, 1 / vlen(SUN));
    { float l = sqrtf(SUN.x * SUN.x + SUN.z * SUN.z); SUNH_X = SUN.x / l; SUNH_Z = SUN.z / l; }
    static const float COVER[4] = {0, 0.38f, 0.62f, 0.92f};
    int wx = sc.weather & 3;
    CL_COVER = COVER[wx];
    CL_BASE = wx == 3 ? 800 : 1150;
    CL_TOP = CL_BASE + (wx == 3 ? 600 : 520);
    CL_DRIFT = (sc.st ? sc.st->t_ms : 0) * 0.004f;
    VIS = wx == 3 ? 7000 : wx == 2 ? 12000 : 16000;
    s_fog_h = VIS * 0.55f;
    s_eye_dens = 0;
    if (CL_COVER > 0 && C.pos.y > CL_BASE - 30 && C.pos.y < CL_TOP + 30) {
        float edge = fminf(C.pos.y - (CL_BASE - 30), (CL_TOP + 30) - C.pos.y) / 60;
        s_eye_dens = cloud_density(C.pos.x, C.pos.z) * clampf(edge, 0, 1) * 0.97f;
    }
    if (wx == 3 && C.pos.y < CL_BASE) { SKY_ZEN = SKY_MID = pack(146, 152, 164); SKY_HOR = FOG = pack(172, 178, 188); }
    // the land around us: scroll the maps (the light is baked in, so a new time of day remakes them)
    if (s_pal_tod != C.tod) {
        make_palette();
        for (VLevel &L : LV) L.valid = false, L.gen_row = -1;
        s_pal_tod = C.tod;
    }
    s_hmax = 0;
    s_gen_budget = 640;   // cells a frame for rebuilds (~16 ms on the CYD)
    for (int i = NLV - 1; i >= 0; i--) {   // coarse maps first: they stand in while the fine ones rebuild
        VLevel &L = LV[i];
        if (!L.h) continue;
        lv_update(L, C.pos.x, C.pos.z);
        if (L.hmax > s_hmax) s_hmax = L.hmax;
    }
    s_first_build = false;
    for (int i = NLV - 1; i >= 0; i--) s_hsuf[i] = fmaxf(LV[i].hmax, i < NLV - 1 ? s_hsuf[i + 1] : 0);
    s_hnear = 1e9f;
    if (LV[0].h && LV[0].valid) {
        const VLevel &L = LV[0];
        int cx = ifloor(C.pos.x * L.inv), cz = ifloor(C.pos.z * L.inv);
        float hm = 0;
        for (int iz = cz - 13; iz <= cz + 13; iz++)
            for (int ix = cx - 13; ix <= cx + 13; ix++) {
                float hh = L.h[((iz & (L.N - 1)) << L.sh) | (ix & (L.N - 1))] * 0.1f;
                if (hh > hm) hm = hh;
            }
        s_hnear = hm;
    }
    if (!s_zn) make_ztable();
    for (int i = 0; i < s_zn; i++) { int f = (int)(32 * s_zt[i] / (s_zt[i] + s_fog_h)); s_ftt[i] = (uint8_t)(f > 32 ? 32 : f); }
    s_exact = fabsf(C.f.y) > 0.14f;   // beyond ~8 degrees of pitch the fast form bends the ground visibly
    s_np = 0;
    add_bridges();
    add_papi();
    if (SC.draw_plane && SC.st) add_plane(*SC.st);
    for (int i = 0; i < s_np; i++) s_order[i] = (int16_t)i;
    for (int gap = s_np / 2; gap > 0; gap /= 2)
        for (int i = gap; i < s_np; i++) {
            int16_t k = s_order[i];
            float d = s_polys[k].depth;
            int j = i;
            while (j >= gap && s_polys[s_order[j - gap]].depth < d) { s_order[j] = s_order[j - gap]; j -= gap; }
            s_order[j] = k;
        }
}

uint32_t g_cols[2];

// one column of land and sky into col (stride bw), depth into zc; returns where the sky ends
static int16_t s_coltop[RW], s_colyb[RW];   // per column: rows drawn from s_coltop, sky above s_colyb

// a run of sky rows [ya, yb): every 4th computed, the rows between blended
template <class F> static void sky_rows(uint16_t *col, zdepth_t *zc, int bw, int ya, int yb, F sky)
{
    if (yb <= ya) return;
    uint16_t c0 = sky(ya);
    for (int y = ya; y < yb; y += 4) {
        int y1 = y + 4 < yb ? y + 4 : yb - 1;
        uint16_t c1 = y1 > y ? sky(y1) : c0;
        int n = y1 - y;
        for (int k = 0; k < 4 && y + k < yb; k++) {
            col[(y + k) * bw] = n > 0 ? fmix(c0, c1, k * 32 / n) : c0;
            zc[(y + k) * bw] = ZSKY;
        }
        c0 = c1;
    }
}

// one column of land and sky into col (stride bw), depth into zc; returns where the sky ends.
// With nl/nr (the columns two to the left and right, already drawn), the sky they share is blended
// from them instead of computed.
static int land_column(uint16_t *col, zdepth_t *zc, int bw, int x, int x0, const uint16_t *nl = nullptr, const uint16_t *nr = nullptr, int ylo = 0, int yhi = 0, float zlim = 1e9f)
{
    const float cx = RW * 0.5f, cy = RH * 0.5f, fpx = C.fpx;
    const bool hide = SC.cockpit && fabsf(SC.look_yaw) < 25;
    int ytop = 0, ybot = RH;
    if (hide) { ytop = cockpit_ceil(x); ybot = cockpit_floor(x); }
    int yb = ybot <= ytop ? ytop : (s_exact ? voxel_column<true>(col, zc, bw, x, ytop, ybot, zlim) : voxel_column<false>(col, zc, bw, x, ytop, ybot, zlim));
    if (zlim < 1e8f) return yb;   // near only: the caller fills the rest
    s_coltop[x] = (int16_t)ytop;
    s_colyb[x] = (int16_t)yb;
    uint32_t ts = x0 == (x & ~31) ? now_us() : 0;
    float sx = x + 0.5f - cx;
    float ax = C.f.x * fpx + C.r.x * sx, ay = C.f.y * fpx + C.r.y * sx, az = C.f.z * fpx + C.r.z * sx;
    auto sky = [&](int y) { float v = cy - y - 0.5f; return sky_pixel(ax + C.u.x * v, ay + C.u.y * v, az + C.u.z * v); };
    int a = ytop, b = yb;
    if (nl) {
        if (ylo < ytop) ylo = ytop;
        if (yhi > yb) yhi = yb;
    }
    if (nl && yhi > ylo) {
        sky_rows(col, zc, bw, a, ylo, sky);
        for (int y = ylo; y < yhi; y++) { col[y * bw] = fmix(nl[y * bw], nr[y * bw], 16); zc[y * bw] = ZSKY; }
        sky_rows(col, zc, bw, yhi, b, sky);
    } else
        sky_rows(col, zc, bw, a, b, sky);
    if (ts) g_skyus += now_us() - ts;
    return yb;
}



HOT void render_band(uint16_t *buf, int bx, int bw, int x0, int x1)
{
    if (!s_zb) { for (int y = 0; y < RH; y++) for (int x = x0; x < x1; x++) buf[y * bw + x - bx] = 0; return; }
    const bool timed = x0 == bx;
    uint32_t t0 = now_us();
    zdepth_t *zb = s_zb;
    const bool hide = SC.cockpit && fabsf(SC.look_yaw) < 25;
    int core = timed ? 0 : 1;
    // even columns first (x0 is even: the cores split bands on even columns)
    // even columns in full (the sky, smooth, computed on every 4th and blended between)
    for (int x = x0; x < x1; x += 4) land_column(buf + (x - bx), zb + (x - bx), bw, x, x0);
    for (int x = x0 + 2; x < x1; x += 4) {
        uint16_t *c = buf + (x - bx);
        if (x + 2 < x1) {
            int ylo = s_coltop[x - 2] > s_coltop[x + 2] ? s_coltop[x - 2] : s_coltop[x + 2];
            int yhi = s_colyb[x - 2] < s_colyb[x + 2] ? s_colyb[x - 2] : s_colyb[x + 2];
            land_column(c, zb + (x - bx), bw, x, x0, c - 2, c + 2, ylo, yhi);
        } else
            land_column(c, zb + (x - bx), bw, x, x0);
    }
    // odd columns: marched in full (Sharp), or only near by, with the far view (hazy, small) from the
    // neighbours either side - always the same way, so nothing flickers
    static const float ZLIM[3] = {170, 700, 1e9f};
    const float zlim = ZLIM[SC.detail > 2 ? 2 : SC.detail < 0 ? 0 : SC.detail];
    const zdepth_t znear = zenc(zlim);
    for (int x = x0 + 1; x < x1; x += 2) {
        uint16_t *c = buf + (x - bx);
        zdepth_t *zc = zb + (x - bx);
        if (zlim > 1e8f || x + 1 >= x1) {
            int ylo = s_coltop[x - 1] > (x + 1 < x1 ? s_coltop[x + 1] : RH) ? s_coltop[x - 1] : (x + 1 < x1 ? s_coltop[x + 1] : RH);
            int yhi = x + 1 < x1 ? (s_colyb[x - 1] < s_colyb[x + 1] ? s_colyb[x - 1] : s_colyb[x + 1]) : 0;
            if (x + 1 < x1) land_column(c, zc, bw, x, x0, c - 1, c + 1, ylo, yhi);
            else land_column(c, zc, bw, x, x0);
            continue;
        }
        int ytop = 0, ybot = RH;
        if (SC.cockpit && fabsf(SC.look_yaw) < 25) { ytop = cockpit_ceil(x); ybot = cockpit_floor(x); }
        int yn = land_column(c, zc, bw, x, x0, nullptr, nullptr, 0, 0, zlim);   // the near land
        // above it: the neighbours' far view, where they show far things; if neither does, march on
        const uint16_t *L = c - 1, *R = c + 1;
        const zdepth_t *Lz = zc - 1, *Rz = zc + 1;
        bool lack = false;
        for (int y = ytop; y < yn; y++) {
            bool lf = Lz[y * bw] >= znear, rf = Rz[y * bw] >= znear;
            if (!lf && !rf) { lack = true; break; }
        }
        if (lack) { land_column(c, zc, bw, x, x0); continue; }
        for (int y = ytop; y < yn; y++) {
            zdepth_t a = Lz[y * bw], b = Rz[y * bw];
            bool lf = a >= znear, rf = b >= znear;
            if (lf && rf) { c[y * bw] = fmix(L[y * bw], R[y * bw], 16); zc[y * bw] = a < b ? a : b; }
            else if (lf) { c[y * bw] = L[y * bw]; zc[y * bw] = a; }
            else { c[y * bw] = R[y * bw]; zc[y * bw] = b; }
        }
        s_coltop[x] = (int16_t)ytop;
        s_colyb[x] = (int16_t)ytop;
    }
    uint32_t t1 = now_us();
    if (timed) g_rstat[0] += t1 - t0;
    // polygons over the land, where they are nearer than it
    for (int k = 0; k < s_np; k++) {
        const Poly &P = s_polys[s_order[k]];
        if (P.xmx < x0 || P.xmn >= x1) continue;
        int ya = P.ymin < 0 ? 0 : P.ymin, yb = P.ymax >= RH ? RH - 1 : P.ymax;
        zdepth_t zq = zenc(P.depth);
        for (int y = ya; y <= yb; y++) {
            float yc = y + 0.5f, xl = 1e9f, xr = -1e9f;
            for (int i = 0; i < P.n; i++) {
                int j = (i + 1) % P.n;
                float ya_ = P.y[i], yb_ = P.y[j];
                if ((yc < ya_ && yc < yb_) || (yc >= ya_ && yc >= yb_)) continue;
                float xx = P.x[i] + (yc - ya_) * P.k[i];
                if (xx < xl) xl = xx;
                if (xx > xr) xr = xx;
            }
            if (xr < xl) continue;
            int a = -ifloor(-(xl - 0.5f)), b = ifloor(xr - 0.5f);
            if (a < x0) a = x0;
            if (b >= x1) b = x1 - 1;
            uint16_t *row = buf + y * bw - bx;
            zdepth_t *zr = zb + y * bw - bx;
            if (P.mode == 1) { for (int x = a; x <= b; x++) row[x] = fmix(0, row[x], 20); }
            else for (int x = a; x <= b; x++) if (zq <= zr[x]) row[x] = P.color;
        }
    }
    uint32_t t2 = now_us();
    if (timed) g_rstat[1] += t2 - t1;
    if (SC.cockpit && SC.st) {
        Band bd = {buf - bx, 0, RH, x0, x1, bw};
        cockpit_draw(bd, *SC.st, SC.look_yaw);
    }
    if (timed) g_rstat[2] += now_us() - t2;
    for (int y = 0; y < RH; y++) {
        uint16_t *row = buf + y * bw - bx;
        for (int x = x0; x < x1; x++) row[x] = swap16(row[x]);
    }
}

float render_ground(float x, float z) { terrain_init(); return terrain_ground(x, z); }
int render_memory_ok()   // bit per voxel map allocated, plus 32: polygons, 64: depth buffer
{
    int m = 0;
    for (int i = 0; i < NLV; i++) if (LV[i].h && LV[i].p) m |= 1 << i;
    if (s_polys) m |= 32;
    if (s_zb) m |= 64;
    return m;
}

// ---------------------------------------------------------------- micro benchmark
#include <stdio.h>
void render_microbench()
{
    volatile float sink = 0;
    volatile uint32_t isink = 0;
    const int N = 4000;
    uint32_t t;
    TerrainSample ts;
#define MB(label, expr) t = now_us(); for (int i = 0; i < N; i++) { expr; } printf("  %-26s %7.1f ns\n", label, (now_us() - t) * 1000.0f / N);
    MB("tn_noise", sink += tn_noise(i * 0.013f, i * 0.007f));
    MB("terrain_ground", sink += terrain_ground(i * 3.7f, i * 1.3f));
    MB("terrain_sample", { terrain_sample(i * 3.7f - 3000, i * 1.3f + 1000, 4, &ts); sink += ts.top; });
    MB("cloud_density", sink += cloud_density(i * 7.0f, i * 3.0f));
    MB("sky_pixel", isink += sky_pixel(i * 0.01f, 50 + (i & 31), 200));
#undef MB
    printf("  cells made so far: %u\n", (unsigned)g_gen_cells);
    (void)sink; (void)isink;
}
