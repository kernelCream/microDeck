// TinyDeck Keeper renderer: a voxel island in a living sea, under a sky lit by the hour.
//  - The land (shared/island.h) is cached in five maps around the eye (1 m cells near to 512 m at the
//    horizon). Each cell keeps its height and either its slope class (land) or its depth (sea), so the
//    light can follow the sun all day without remaking the maps.
//  - Every screen column marches out over the maps, drawing what rises above what is drawn.
//  - The sea: colour by depth (turquoise shallows), the sky reflected (more at grazing angles), the
//    sun's or moon's glitter path, foam where waves break on the shallows.
//  - The sky: colours from the sun's height and direction (the warm side at sunset, the pink band
//    opposite), clouds lit from below, the moon, the stars.
//  - Polygons on top, depth-tested: the lighthouse, the cottage, the jetty. Then the beam.
#include "render.h"
#include "island.h"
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

namespace {

// ---------------------------------------------------------------- helpers
inline uint16_t pack(int r, int g, int b)
{
    r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
inline float frecip_pos(float x)
{
    union { float f; uint32_t i; } u = {x};
    u.i = 0x7EF311C7u - u.i;
    float r = u.f;
    r = r * (2.0f - x * r);
    r = r * (2.0f - x * r);
    return r;
}
inline uint16_t fmix(uint16_t a, uint16_t b, int t)   // t 0..32
{
    uint32_t A = (a | (uint32_t)a << 16) & 0x07E0F81F, B = (b | (uint32_t)b << 16) & 0x07E0F81F;
    uint32_t C = ((A * (32 - t) + B * t) >> 5) & 0x07E0F81F;
    return (uint16_t)(C | C >> 16);
}
inline uint16_t lerp565(uint16_t a, uint16_t b, int t) { return fmix(a, b, t < 0 ? 0 : t > 32 ? 32 : t); }
inline uint16_t add565(uint16_t a, uint16_t b, int k)   // a + b * k/32, saturating
{
    int r = (a >> 11) + (((b >> 11) * k) >> 5), g = ((a >> 5) & 63) + ((((b >> 5) & 63) * k) >> 5), bl = (a & 31) + (((b & 31) * k) >> 5);
    return (uint16_t)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (bl > 31 ? 31 : bl));
}
inline uint16_t swap16(uint16_t v) { return (uint16_t)(v >> 8 | v << 8); }
inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline int ifloor(float v) { int i = (int)v; return (v < i) ? i - 1 : i; }
inline uint32_t hash2(int x, int z)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)z * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
inline float fast_sin(float x)   // a parabola per half turn: plenty for waves
{
    float t = x * 0.15915494f;
    t -= (float)ifloor(t + 0.5f);
    float y = 8 * t - 16 * t * (t < 0 ? -t : t);
    return y * (0.775f + 0.225f * (y < 0 ? -y : y));
}
struct RGB { float r, g, b; };
inline RGB rgb3(float r, float g, float b) { RGB c = {r, g, b}; return c; }
inline RGB mixc(RGB a, RGB b, float t) { return rgb3(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t); }
inline uint16_t to565(RGB c) { return pack((int)c.r, (int)c.g, (int)c.b); }

typedef uint8_t zdepth_t;   // the land's depth per pixel: 2*sqrt(z), 255 = sky
constexpr zdepth_t ZSKY = 255;
inline zdepth_t zenc(float z) { float q = sqrtf(z > 0 ? z : 0) * 2; return (zdepth_t)(q > 254 ? 254 : q); }

// ---------------------------------------------------------------- the frame's light
Camera C;
kp_state_t ST;
fv3 SUN, MOON;            // unit directions (below the horizon at night / by day)
float SUNH_X, SUNH_Z;     // the sun's direction along the ground (unit)
float DAY;                // 0 night .. 1 day
float DUSK;               // 0..1: how sunset-coloured things are
float NIGHT;              // 0..1: how dark (stars, moon, lamps)
uint16_t SKY_ZEN, SKY_MID, SKY_HOR, SKY_HOR_SUN, SKY_SUNC, FOG, CLOUD_LIT, CLOUD_DARK, WATER_DEEP, WATER_SHALLOW, FOAM;
RGB AMB, SUNC, MOONC;
float VIS = 16000, s_fog_h = 9000;
float CL_COVER, CL_BASE = 1600, CL_DRIFT;
float s_t;                // seconds (waves, glitter, foam)

// keyframes of the sky by the sun's height (sun.y): night, twilight, sunset, golden, day
struct SkyKey { float y; RGB zen, mid, hor, hor_sun, sun, amb; };
const SkyKey SKEYS[] = {
    {-0.30f, {5, 8, 24}, {10, 16, 40}, {20, 30, 56}, {24, 34, 62}, {0, 0, 0}, {26, 34, 62}},
    {-0.10f, {18, 22, 66}, {58, 50, 104}, {120, 80, 112}, {200, 104, 86}, {0, 0, 0}, {64, 58, 96}},
    {0.00f, {40, 56, 132}, {170, 110, 140}, {236, 140, 110}, {255, 150, 70}, {255, 120, 50}, {124, 98, 112}},
    {0.12f, {52, 100, 186}, {140, 160, 210}, {240, 206, 170}, {255, 214, 150}, {255, 206, 140}, {110, 116, 140}},
    {0.40f, {34, 92, 184}, {96, 150, 222}, {190, 210, 232}, {214, 224, 236}, {255, 248, 232}, {120, 132, 156}},
};
const int NKEYS = sizeof SKEYS / sizeof SKEYS[0];

void sky_for_sun(float y)
{
    int k = 0;
    while (k < NKEYS - 2 && y > SKEYS[k + 1].y) k++;
    float t = clampf((y - SKEYS[k].y) / (SKEYS[k + 1].y - SKEYS[k].y), 0, 1);
    const SkyKey &a = SKEYS[k], &b = SKEYS[k + 1];
    SKY_ZEN = to565(mixc(a.zen, b.zen, t)); SKY_MID = to565(mixc(a.mid, b.mid, t));
    RGB hor = mixc(a.hor, b.hor, t), hs = mixc(a.hor_sun, b.hor_sun, t);
    SKY_HOR = to565(hor); SKY_HOR_SUN = to565(hs);
    SUNC = mixc(a.sun, b.sun, t);
    AMB = mixc(a.amb, b.amb, t);
    SKY_SUNC = to565(SUNC);
    FOG = to565(mixc(hor, hs, 0.35f));
}

inline float cloud_density(float x, float z)
{
    x += CL_DRIFT;
    float n = island_noise(x * (1 / 2400.0f), z * (1 / 2400.0f)) * 0.6f + island_noise(x * (1 / 700.0f) + 3.1f, z * (1 / 700.0f) + 1.7f) * 0.4f;
    float d = (n - (1 - CL_COVER)) * 3.0f;
    return d <= 0 ? 0 : d > 1 ? 1 : d;
}

// the sky in direction (dx, dy, dz) (camera-pixel units: |d| ~ fpx)
float C_px_inv = 1 / 277.0f;
uint16_t sky_color(float dx, float dy, float dz, bool glow = true)
{
    float e = dy * C_px_inv;
    // the horizon is warmer toward the sun (and the band opposite it pinker at dusk)
    float hl = dx * dx + dz * dz;
    float side = hl > 1 ? (dx * SUNH_X + dz * SUNH_Z) * frecip_pos(sqrtf(hl)) : 0;   // -1..1
    uint16_t hor = lerp565(SKY_HOR, SKY_HOR_SUN, (int)((side * 0.5f + 0.5f) * (side * 0.5f + 0.5f) * 32));
    uint16_t col;
    if (e < 0) col = hor;
    else if (e < 0.12f) col = lerp565(hor, SKY_MID, (int)(e * (32 / 0.12f)));
    else col = lerp565(SKY_MID, SKY_ZEN, (int)((e - 0.12f) * 44));
    float sd = (dx * SUN.x + dy * SUN.y + dz * SUN.z) * C_px_inv;
    if (glow && DAY > 0 && sd > 0.85f) { float g = (sd - 0.85f) * 6.67f; g *= g; col = add565(col, SKY_SUNC, (int)(g * g * 20 * (0.5f + DUSK))); }
    if (sd > 0.9975f && SUN.y > -0.02f) col = lerp565(SKY_SUNC, 0xFFFF, 20);
    if (NIGHT > 0) {
        float md = (dx * MOON.x + dy * MOON.y + dz * MOON.z) * C_px_inv;
        if (md > 0.9985f && MOON.y > 0) col = lerp565(col, pack(236, 236, 220), (int)(NIGHT * 32));
        else if (md > 0.97f && MOON.y > 0) col = add565(col, pack(80, 90, 110), (int)((md - 0.97f) * 900 * NIGHT));
    }
    return col;
}

uint16_t sky_pixel(float dx, float dy, float dz)
{
    uint16_t col = sky_color(dx, dy, dz);
    if (CL_COVER > 0.01f && dy > 0.002f * C.fpx) {
        float t = (CL_BASE - C.pos.y) * frecip_pos(dy), dist = t * C.fpx;
        if (dist < 26000) {
            float d = cloud_density(C.pos.x + t * dx, C.pos.z + t * dz);
            if (d > 0) {
                // lit from below at sunset; grey-blue at night
                uint16_t cc = lerp565(CLOUD_LIT, CLOUD_DARK, (int)(d * 24));
                float a = clampf(d * 2.2f, 0, 1) * (1 - dist * (1 / 26000.0f));
                col = lerp565(col, lerp565(cc, FOG, (int)(dist * (32 / 30000.0f))), (int)(a * 32));
            }
        }
    }
    return col;
}

// ---------------------------------------------------------------- the maps
struct VLevel {
    int N, sh;
    float s, inv;       // cell size and 1/size
    float zmax;         // used up to this distance
    float k;            // march step: fraction of the distance
    int ox, oz;
    bool valid;
    int gen_row;
    float hmax;
    uint16_t *h;        // the top (land, or the sea's surface at 0), decimetres
    uint8_t *p;         // material << 5 | class (land: slope class; sea: depth class)
};
VLevel LV[5] = {
    {128, 7, 1, 1 / 1.0f, 40, 0.030f},
    {128, 7, 4, 1 / 4.0f, 170, 0.030f},
    {64, 6, 16, 1 / 16.0f, 480, 0.034f},
    {64, 6, 64, 1 / 64.0f, 1900, 0.050f},
    {64, 6, 512, 1 / 512.0f, 15800, 0.085f},
};
constexpr int NLV = 5;
float s_hsuf[5], s_hnear;
// the tallest thing in the coarse maps (2-4) by bearing from the eye, 32 sectors: a column looking
// out over open sea can stop once past the island instead of marching to the horizon
float s_secmax[32];
inline int sector_of(float dx, float dz)
{
    float s = fabsf(dx) + fabsf(dz);
    if (s < 1e-6f) return 0;
    float p = dx >= 0 ? 1 - dz / s : 3 + dz / s;   // 0..4, monotonic in bearing
    return ((int)(p * 8)) & 31;
}
void make_sectors()
{
    for (float &v : s_secmax) v = 0;
    for (int l = 2; l < 5; l++) {
        const VLevel &L = LV[l];
        if (!L.h || !L.valid) continue;
        for (int iz = 0; iz < L.N; iz++)
            for (int ix = 0; ix < L.N; ix++) {
                int wxi = L.ox + ix, wzi = L.oz + iz;
                float hh = L.h[((wzi & (L.N - 1)) << L.sh) | (wxi & (L.N - 1))] * 0.1f;
                if (hh < 1) continue;
                float cx = (wxi + 0.5f) * L.s - C.pos.x, cz = (wzi + 0.5f) * L.s - C.pos.z;
                int sc = sector_of(cx, cz);
                if (hh > s_secmax[sc]) s_secmax[sc] = hh;
            }
    }
}
bool s_first = true;
int s_budget;

// slope classes: 0 flat; 1-8 gentle, 9-16 steep, 17-24 cliff, each by 8 compass directions
fv3 CLASSN[32];
void make_classes()
{
    CLASSN[0] = v3(0, 1, 0);
    const float NY[3] = {0.88f, 0.62f, 0.32f};
    for (int s = 0; s < 3; s++)
        for (int a = 0; a < 8; a++) {
            float ang = a * 0.785398f, ny = NY[s], nh = sqrtf(1 - ny * ny);
            CLASSN[1 + s * 8 + a] = v3(sinf(ang) * nh, ny, cosf(ang) * nh);
        }
    for (int i = 25; i < 32; i++) CLASSN[i] = v3(0, 1, 0);
}
int slope_class(float nx, float ny, float nz)
{
    if (ny > 0.95f) return 0;
    int s = ny > 0.75f ? 0 : ny > 0.45f ? 1 : 2;
    float ang = atan2f(nx, nz);
    int a = (int)floorf(ang / 0.785398f + 0.5f) & 7;
    return 1 + s * 8 + a;
}

HOTDATA uint16_t PAL[256];
uint16_t FLOWER_Y, FLOWER_P;   // wildflowers, lit like the flat ground
const uint8_t MATC[8][3] = {{0, 0, 0}, {204, 188, 144}, {128, 118, 108}, {92, 142, 64}, {150, 160, 86}, {124, 96, 66}, {44, 82, 44}, {240, 244, 250}};
void make_palette()
{
    for (int m = 1; m < 8; m++)
        for (int c = 0; c < 32; c++) {
            fv3 n = CLASSN[c];
            float ds = vdot(n, SUN), dm = vdot(n, MOON);
            ds = ds > 0 && SUN.y > -0.05f ? ds : 0;
            dm = dm > 0 && MOON.y > 0 ? dm * NIGHT : 0;
            float rr = AMB.r / 255 * 0.9f + SUNC.r / 255 * ds * 1.05f + 0.10f * dm;
            float gg = AMB.g / 255 * 0.9f + SUNC.g / 255 * ds * 1.05f + 0.12f * dm;
            float bb = AMB.b / 255 * 0.9f + SUNC.b / 255 * ds * 1.05f + 0.16f * dm;
            PAL[m * 32 + c] = pack((int)(MATC[m][0] * rr), (int)(MATC[m][1] * gg), (int)(MATC[m][2] * bb));
        }
    {
        float ds = SUN.y > 0 ? SUN.y : 0, dm = MOON.y > 0 ? MOON.y * NIGHT : 0;
        float rr = AMB.r / 255 * 0.9f + SUNC.r / 255 * ds * 1.05f + 0.10f * dm;
        float gg = AMB.g / 255 * 0.9f + SUNC.g / 255 * ds * 1.05f + 0.12f * dm;
        float bb = AMB.b / 255 * 0.9f + SUNC.b / 255 * ds * 1.05f + 0.16f * dm;
        rr = rr > 1.2f ? 1.2f : rr; gg = gg > 1.2f ? 1.2f : gg; bb = bb > 1.2f ? 1.2f : bb;
        FLOWER_Y = pack((int)(225 * rr), (int)(215 * gg), (int)(110 * bb));
        FLOWER_P = pack((int)(210 * rr), (int)(110 * gg), (int)(155 * bb));
    }
    // the sea by depth: turquoise in the shallows, deep blue offshore, lit by the sky
    for (int c = 0; c < 32; c++) {
        float t = clampf(c / 18.0f, 0, 1);
        RGB w = mixc(rgb3(56, 172, 168), rgb3(14, 52, 92), sqrtf(t));
        float l = (AMB.r + AMB.g + AMB.b) / (3 * 140.0f) + clampf(SUN.y, 0, 1) * 0.5f * (1 - ST.cloud * 0.7f);
        RGB grey = rgb3(60, 74, 76);
        w = mixc(w, grey, clampf(ST.cloud * 0.5f + ST.rain * 0.4f, 0, 0.8f));
        PAL[c] = pack((int)(w.r * l), (int)(w.g * l), (int)(w.b * l));
    }
}

void gen_cell(VLevel &L, int ix, int iz)
{
    float x = (ix + 0.5f) * L.s, z = (iz + 0.5f) * L.s;
    IslandSample is;
    island_sample(x, z, L.s, &is);
    int cls;
    float top = is.ground;
    if (is.mat == IM_SEA) {
        float dep = -is.ground;
        cls = (int)(dep < 1 ? dep * 2 : 2 + (dep - 1) * 0.8f);   // finer near the surface (foam, shallows)
        if (cls > 31) cls = 31;
        top = 0;
    } else {
        float d = L.s < 2 ? 2 : L.s;
        float gx = island_ground(x + d, z) - island_ground(x - d, z), gz = island_ground(x, z + d) - island_ground(x, z - d);
        float nx = -gx / (2 * d), nz = -gz / (2 * d), il = 1 / sqrtf(nx * nx + 1 + nz * nz);
        cls = slope_class(nx * il, il, nz * il);
        if (top < 0) top = 0;
    }
    int mat = is.mat;
    if (mat >= IM_GRASS && mat <= IM_MEADOW && cls >= 9) mat = IM_ROCK;   // too steep for grass: rock
    int i = ((iz & (L.N - 1)) << L.sh) | (ix & (L.N - 1));
    L.h[i] = (uint16_t)(top * 10 > 65000 ? 65000 : top * 10);
    L.p[i] = (uint8_t)(mat << 5 | cls);
    if (top > L.hmax) L.hmax = top;
}

void lv_update(VLevel &L, float cx, float cz)
{
    int tox = ifloor(cx * L.inv) - L.N / 2, toz = ifloor(cz * L.inv) - L.N / 2;
    if (L.valid && (abs(tox - L.ox) >= L.N / 4 || abs(toz - L.oz) >= L.N / 4)) L.valid = false, L.gen_row = -1;
    if (!L.valid) {
        if (L.gen_row < 0) { L.ox = tox; L.oz = toz; L.hmax = 0; L.gen_row = 0; }
        while (L.gen_row < L.N && (s_first || s_budget > 0)) {
            int iz = L.oz + L.gen_row++;
            for (int ix = L.ox; ix < L.ox + L.N; ix++) gen_cell(L, ix, iz);
            s_budget -= L.N;
        }
        if (L.gen_row >= L.N) L.valid = true;
        return;
    }
    if (tox != L.ox) {
        int d = tox > L.ox ? 1 : -1;
        L.ox += d;
        int ix = d > 0 ? L.ox + L.N - 1 : L.ox;
        for (int iz = L.oz; iz < L.oz + L.N; iz++) gen_cell(L, ix, iz);
    }
    if (toz != L.oz) {
        int d = toz > L.oz ? 1 : -1;
        L.oz += d;
        int iz = d > 0 ? L.oz + L.N - 1 : L.oz;
        for (int ix = L.ox; ix < L.ox + L.N; ix++) gen_cell(L, ix, iz);
    }
}

void lv_alloc()
{
    for (VLevel &L : LV) {
        if (L.h && L.p) continue;
        if (!L.h) L.h = (uint16_t *)malloc(L.N * L.N * 2);
        if (!L.p) L.p = (uint8_t *)malloc(L.N * L.N);
        if (!L.h || !L.p) { free(L.h); free(L.p); L.h = nullptr; L.p = nullptr; }
        else { L.valid = false; L.gen_row = -1; }
    }
}

// the distances every column steps through, shared
constexpr int ZT_MAX = 320;
float s_zt[ZT_MAX], s_izt[ZT_MAX];
uint8_t s_lvt[ZT_MAX], s_ftt[ZT_MAX];
zdepth_t s_zqt[ZT_MAX];
int s_zn;
void make_ztable()
{
    float z = 0.4f;
    int n = 0, l = 0;
    while (z < LV[NLV - 1].zmax && n < ZT_MAX) {
        while (l < NLV - 1 && z > LV[l].zmax) l++;
        s_zt[n] = z; s_izt[n] = 1 / z; s_lvt[n] = (uint8_t)l; s_zqt[n] = zenc(z);
        n++;
        z += 0.08f + z * LV[l].k;
    }
    s_zn = n;
}

// ---------------------------------------------------------------- the sea's surface, seen at distance z
uint16_t s_col_hor;   // this column's horizon colour (set per column: the sea mirrors it)
uint16_t sea_color(uint16_t base, int depth, float wx, float wz, float z, float dx, float dz, float dh)
{
    // the view's angle down to the water (dh < 0: we look down at it)
    float el = -dh * frecip_pos(z);
    float fres = el < 0.02f ? 0.9f : el > 0.5f ? 0.1f : 0.9f - (el - 0.02f) * 1.66f;   // grazing: a mirror
    // the sky it mirrors, by the angle (the gradient only: the glitter is the sun's reflection)
    uint16_t refl = el < 0.12f ? lerp565(s_col_hor, SKY_MID, (int)(el * (32 / 0.12f))) : lerp565(SKY_MID, SKY_ZEN, (int)((el - 0.12f) * 44));
    uint16_t c = lerp565(base, refl, (int)(fres * 28));
    // the glitter path: facets catching the sun (or moon) when we look toward it and the waves tilt
    // the reflection up to it - narrow across, long toward us
    // The glitter path: wave facets tilted up to 2a reflect the sun when the view's angle down (el) is
    // within 2a below the sun's height; across, the spread grows with el - so a column from the horizon
    // toward us, narrow far away and wider near.
    float wa = 0.07f + ST.swell * 0.10f;   // wave tilt
    if (DAY > 0 && SUN.y > -0.02f) {
        float ha = dx * SUNH_X + dz * SUNH_Z;
        float es = SUN.y, over = el - es;
        if (ha > 0.9f && over < 2 * wa && over > -0.015f) {
            float daz = sqrtf(2 * (1 - ha));   // radians off the sun's bearing
            float w = 0.008f + el * 0.2f * (0.5f + ST.swell);
            if (daz < w) {
                float k = (1 - daz / w) * (1 - (over > 0 ? over / (2 * wa) : 0));
                k *= k;   // only facets sparkle, thinning toward the edges
                uint32_t hh = hash2(ifloor(wx * 0.5f + s_t * 1.1f), ifloor(wz * 0.5f - s_t * 0.7f));
                int b = (hh & 7) == 0 ? 40 : (hh & 7) < 3 ? 12 : 0;
                c = add565(c, SKY_SUNC, (int)(k * b * (0.45f + DUSK * 0.55f)));
            }
        }
    } else if (NIGHT > 0.3f && MOON.y > 0) {
        float mhl = sqrtf(MOON.x * MOON.x + MOON.z * MOON.z);
        float hm = (dx * MOON.x + dz * MOON.z) / (mhl > 0.01f ? mhl : 0.01f);
        float over = el - MOON.y;
        if (hm > 0.9f && over < 2 * wa && over > -0.015f) {
            float daz = sqrtf(2 * (1 - hm)), w = 0.008f + el * 0.2f * (0.5f + ST.swell);
            uint32_t hh = hash2(ifloor(wx * 0.5f + s_t * 1.1f), ifloor(wz * 0.5f - s_t * 0.7f));
            if (daz < w && (hh & 3) == 0) c = add565(c, pack(210, 216, 230), (int)((1 - daz / w) * 24 * NIGHT));
        }
    }
    // foam where the waves break on the shallows, rolling in
    if (depth < 2 && z < 700) {   // the surf: soft bands rolling in
        float wv = fast_sin(s_t * 1.3f + (wx * 0.09f + wz * 0.06f) - depth * 1.5f) * 0.5f + 0.5f;
        int f = (int)((2 - depth) * wv * wv * 13);
        c = lerp565(c, FOAM, f);
    } else if (z < 400 && ST.swell > 0.35f) {   // whitecaps in a blow
        uint32_t hh = hash2(ifloor(wx * 0.15f + s_t * 0.5f), ifloor(wz * 0.15f));
        if ((hh & 15) == 0) c = lerp565(c, FOAM, (int)((ST.swell - 0.3f) * 30));
    }
    return c;
}

// ---------------------------------------------------------------- one column of land and sea
bool s_exact;
int voxel_column(uint16_t *col, zdepth_t *zc, int stride, int x, int ytop, int ybot)
{
    const float cx = RW * 0.5f, cy = RH * 0.5f, fpx = C.fpx;
    const float sx = x + 0.5f - cx, uy = C.u.y, fy = C.f.y, eye = C.pos.y;
    float ym = fabsf(uy) > 0.02f ? cy + (fy * fpx + C.r.y * sx) / uy : (fy > 0 ? (float)ybot : (float)ytop);
    ym = clampf(ym, ytop + 0.5f, ybot - 0.5f);
    float dx = C.f.x * fpx + C.r.x * sx + C.u.x * (cy - ym), dz = C.f.z * fpx + C.r.z * sx + C.u.z * (cy - ym);
    float hl = sqrtf(dx * dx + dz * dz);
    if (hl < 1e-3f) return ybot;
    dx /= hl; dz /= hl;
    const float a1 = dx * C.u.x + dz * C.u.z, b1 = dx * C.f.x + dz * C.f.z;
    if (b1 < 0.05f) return ybot;
    const float A = cy - fpx * a1 / b1, B = fpx * uy / b1;   // y = A - B * dh / z (small pitch)
    float colmax;
    {
        int sc = sector_of(dx, dz);
        colmax = fmaxf(s_secmax[sc], fmaxf(s_secmax[(sc + 1) & 31], s_secmax[(sc + 31) & 31]));
    }
    {   // this column's horizon colour, warmer toward the sun
        float side = dx * SUNH_X + dz * SUNH_Z;
        s_col_hor = lerp565(SKY_HOR, SKY_HOR_SUN, (int)((side * 0.5f + 0.5f) * (side * 0.5f + 0.5f) * 32));
    }
    const float px = C.pos.x, pz = C.pos.z;
    int yb = ybot;
    float z0 = 0.4f;
    {   // nothing near can rise into the bottom row: start where something could
        float by = cy - (ybot - 0.5f);
        float rdy = C.f.y * fpx + C.r.y * sx + C.u.y * by;
        if (rdy < 0) {
            float rdx = C.f.x * fpx + C.r.x * sx + C.u.x * by, rdz = C.f.z * fpx + C.r.z * sx + C.u.z * by;
            float k = sqrtf(rdx * rdx + rdz * rdz) / (-rdy) * 0.9f;
            if (eye > s_hnear + 0.2f) { float zs = (eye - s_hnear) * k; if (zs > 30) zs = 30; if (zs > z0) z0 = zs; }
            for (int l = 0; l < NLV; l++) {
                if (!LV[l].h || !LV[l].valid) continue;
                float zm = LV[l].zmax, zl = (eye - LV[l].hmax) * k;
                if (zl >= zm) { if (zm > z0) z0 = zm; continue; }
                if (zl > z0) z0 = zl;
                break;
            }
        }
    }
    int i;
    { int lo = 0, hi = s_zn; while (lo < hi) { int mid = (lo + hi) >> 1; if (s_zt[mid] < z0) lo = mid + 1; else hi = mid; } i = lo; }
    uint16_t prevc = 0;
    bool prevsea = false;
    int cur = -1, minl = 0, step = 0;
    float fx0 = 0, fz0 = 0, dfx = 0, dfz = 0, limf = 0, hs = 0;
    int lxm = 0, lzm = 0, lm = 0, lsh = 0;
    const uint16_t *lh = nullptr;
    const uint8_t *lp = nullptr;
    for (; i < s_zn && yb > ytop; i++) {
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
            hs = l <= 1 ? fmaxf(fmaxf(LV[l].hmax, LV[1].hmax), colmax) : colmax;
        }
        const float z = s_zt[i];
        float fxr = fx0 + dfx * z, fzr = fz0 + dfz * z;
        if (fxr < 0 || fzr < 0 || fxr >= limf || fzr >= limf) {
            minl = cur + 1; cur = -1;
            if (minl >= NLV) break;
            i--;
            continue;
        }
        int xi = (int)(fxr * 256.0f), zi = (int)(fzr * 256.0f);
        int tx = xi & 255, tz = zi & 255;
        int c0 = ((xi >> 8) + lxm) & lm, c1 = (c0 + 1) & lm;
        int r0 = (((zi >> 8) + lzm) & lm) << lsh, r1 = ((((zi >> 8) + lzm) + 1) & lm) << lsh;
        uint8_t p00 = lp[r0 + c0], p10 = lp[r0 + c1], p01 = lp[r1 + c0], p11 = lp[r1 + c1];
        uint8_t pc = lp[(tz >= 128 ? r1 : r0) + (tx >= 128 ? c1 : c0)];
        float h = 0;   // the sea lies flat; the land is smooth
        if (pc >> 5) {
            int h00 = lh[r0 + c0], h10 = lh[r0 + c1], h01 = lh[r1 + c0], h11 = lh[r1 + c1];
            int ha = h00 * 256 + (h10 - h00) * tx, hb = h01 * 256 + (h11 - h01) * tx;
            h = (float)(ha * 256 + (hb - ha) * tz) * (0.1f / 65536.0f);
        }
        float dh = h - eye;
        float yf;
        bool vis = true;
        if (s_exact) {
            float den = z * b1 + dh * fy;
            vis = den > 0.05f;
            yf = vis ? cy - fpx * (z * a1 + dh * uy) * frecip_pos(den) : 0;
        } else
            yf = A - B * dh * s_izt[i];
        if (vis) {
            int yi = yf < -4000 ? -4000 : (int)(yf + 4096.0f) - 4095;
            if (yi < yb) {
                int ys = yi < ytop ? ytop : yi;
                const zdepth_t zq = s_zqt[i];
                const int ft = s_ftt[i];
                float wx = px + dx * z, wz = pz + dz * z;
                uint16_t c;
                int mat = pc >> 5;
                if (mat == IM_SEA) {   // the water's own colour blended between cells (no steps in the shallows)
                    int ttx = tx >> 3, ttz = tz >> 3;
                    uint16_t q00 = p00 >> 5 ? PAL[pc & 31] : PAL[p00], q10 = p10 >> 5 ? PAL[pc & 31] : PAL[p10];
                    uint16_t q01 = p01 >> 5 ? PAL[pc & 31] : PAL[p01], q11 = p11 >> 5 ? PAL[pc & 31] : PAL[p11];
                    c = sea_color(fmix(fmix(q00, q10, ttx), fmix(q01, q11, ttx), ttz), pc & 31, wx, wz, z, dx, dz, dh);
                } else {
                    int ttx = tx >> 3, ttz = tz >> 3;   // the four cells' colours blended (sea neighbours: land's own)
                    uint16_t q00 = p00 >> 5 ? PAL[p00] : PAL[pc], q10 = p10 >> 5 ? PAL[p10] : PAL[pc];
                    uint16_t q01 = p01 >> 5 ? PAL[p01] : PAL[pc], q11 = p11 >> 5 ? PAL[p11] : PAL[pc];
                    c = fmix(fmix(q00, q10, ttx), fmix(q01, q11, ttx), ttz);
                    if (z < 140) {   // detail: grass tufts, flowers, pebbles - fixed to the ground, fading with distance
                        uint32_t hh = hash2(ifloor(wx * 2.0f), ifloor(wz * 2.0f));
                        int amp = z < 50 ? 6 : 6 - (int)((z - 50) * (6 / 90.0f));
                        c = fmix(0, c, 31 - ((amp * (int)(hh & 7)) >> 3));
                        if (mat == IM_MEADOW && z < 90 && (hh >> 8 & 7) == 0)   // wildflowers
                            c = (hh >> 12) & 1 ? FLOWER_Y : FLOWER_P;
                    }
                }
                c = fmix(c, FOG, ft);
                int n = yb - ys;
                bool sea = mat == IM_SEA;
                if (n >= 3 && prevc && sea == prevsea) {
                    int t = 0, dt = 32 * 256 / n;
                    for (int y = ys; y < yb; y++, t += dt) { col[y * stride] = fmix(c, prevc, t >> 8); zc[y * stride] = zq; }
                } else
                    for (int y = ys; y < yb; y++) { col[y * stride] = c; zc[y * stride] = zq; }
                prevc = c;
                prevsea = sea;
                yb = ys;
            }
        }
        if (cur > s_lvt[i]) {
            float zn = z + LV[cur].s * 0.75f;
            while (i + 1 < s_zn && s_zt[i + 1] < zn) i++;
        }
        if ((++step & 7) == 0) {
            float dH = hs - eye;
            if (dH <= 0) { if (yb <= A - B * dH * s_izt[s_zn - 1] + 1.5f) break; }   // within a pixel or two of where the farthest sea could reach
            else if (!s_exact && yb <= A - B * dH * s_izt[i]) break;
        }
    }
    return yb;
}

// ---------------------------------------------------------------- polygons
struct Poly {
    int8_t n;
    uint8_t mode;       // 0 solid, 1 glow (added, not depth-tested against itself)
    int16_t ymin, ymax, xmn, xmx;
    float depth;
    uint16_t color;
    float x[8], y[8], k[8];
};
constexpr int MAXP = 230;
Poly *s_polys;
int s_np;
int16_t s_order[MAXP];

inline fv3 to_cam(fv3 p) { fv3 d = vsub(p, C.pos); return v3(vdot(d, C.r), vdot(d, C.u), vdot(d, C.f)); }
uint16_t fogged(uint16_t c, float depth)
{
    int f = (int)(32 * depth / (depth + s_fog_h));
    return lerp565(c, FOG, f);
}
Poly *add_poly(const fv3 *pts, int n, uint16_t color, bool two_sided, uint8_t mode = 0)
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
        if (ai != bi) { float t = (NEAR - a.z) / (b.z - a.z); out[m++] = v3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, NEAR); }
        if (m >= 8) break;
    }
    if (m < 3) return nullptr;
    Poly &P = s_polys[s_np];
    float zs = 0, ymin = 1e9f, ymax = -1e9f, xmin = 1e9f, xmax = -1e9f;
    for (int i = 0; i < m; i++) {
        float iz = C.fpx / out[i].z;
        P.x[i] = RW / 2 + out[i].x * iz;
        P.y[i] = RH / 2 - out[i].y * iz;
        zs += out[i].z;
        ymin = fminf(ymin, P.y[i]); ymax = fmaxf(ymax, P.y[i]); xmin = fminf(xmin, P.x[i]); xmax = fmaxf(xmax, P.x[i]);
    }
    if (xmax < 0 || xmin >= RW || ymax < 0 || ymin >= RH) return nullptr;
    float area = 0;
    for (int i = 0; i < m; i++) { int j = (i + 1) % m; area += P.x[i] * P.y[j] - P.x[j] * P.y[i]; }
    if (!two_sided && area >= 0) return nullptr;
    P.n = (int8_t)m; P.mode = mode; P.depth = zs / m;
    P.ymin = (int16_t)clampf(ymin, -1000, 1000); P.ymax = (int16_t)clampf(ymax + 1, -1000, 1000);
    P.xmn = (int16_t)clampf(xmin - 1, -1000, 1000); P.xmx = (int16_t)clampf(xmax + 1, -1000, 1000);
    P.color = mode ? color : fogged(color, P.depth);
    for (int i = 0; i < m; i++) { int j = (i + 1) % m; float dy = P.y[j] - P.y[i]; P.k[i] = fabsf(dy) > 1e-4f ? (P.x[j] - P.x[i]) / dy : 0; }
    s_np++;
    return &P;
}
// light a face by its normal, like the land
uint16_t lit(RGB base, fv3 n)
{
    float ds = vdot(n, SUN);
    ds = ds > 0 && SUN.y > -0.05f ? ds : 0;
    float dm = vdot(n, MOON);
    dm = dm > 0 && MOON.y > 0 ? dm * NIGHT : 0;
    float r = AMB.r / 255 + SUNC.r / 255 * ds + 0.1f * dm, g = AMB.g / 255 + SUNC.g / 255 * ds + 0.12f * dm, b = AMB.b / 255 + SUNC.b / 255 * ds + 0.16f * dm;
    return pack((int)(base.r * r), (int)(base.g * g), (int)(base.b * b));
}
void quad(fv3 a, fv3 b, fv3 c, fv3 d, RGB col, bool two = false, int glow = 0)
{
    fv3 n = vnorm(vcross(vsub(b, a), vsub(c, a)));
    fv3 p[4] = {a, b, c, d};
    add_poly(p, 4, glow ? to565(col) : lit(col, n), two, glow ? 1 : 0);
}

// the lighthouse: a tapering tower in red and white bands, the gallery, the lantern, the roof
fv3 s_lamp;   // where the light is
void add_lighthouse()
{
    float g = island_ground(KP_LIGHT_X, KP_LIGHT_Z);
    const int SIDES = 12, BANDS = 6;
    const float R0 = 4.2f, R1 = 2.7f, H = KP_LIGHT_H - 3.5f;
    auto ring = [&](int k, float y, float r) { float a = k * 6.2831853f / SIDES; return v3(KP_LIGHT_X + sinf(a) * r, g + y, KP_LIGHT_Z + cosf(a) * r); };
    for (int b = 0; b < BANDS; b++) {
        float y0 = H * b / BANDS, y1 = H * (b + 1) / BANDS;
        float r0 = R0 + (R1 - R0) * b / BANDS, r1 = R0 + (R1 - R0) * (b + 1) / BANDS;
        RGB col = (b & 1) ? rgb3(196, 40, 36) : rgb3(240, 238, 230);
        for (int k = 0; k < SIDES; k++) quad(ring(k, y0, r0), ring(k, y1, r1), ring(k + 1, y1, r1), ring(k + 1, y0, r0), col);
    }
    // the gallery (a dark platform) and its rail
    for (int k = 0; k < SIDES; k++) {
        fv3 a = ring(k, H, R1 + 1.0f), b = ring(k + 1, H, R1 + 1.0f);
        quad(ring(k, H, 0.01f), ring(k + 1, H, 0.01f), b, a, rgb3(40, 40, 44), true);
        quad(a, ring(k, H + 1.0f, R1 + 1.0f), ring(k + 1, H + 1.0f, R1 + 1.0f), b, rgb3(30, 30, 34), true);
    }
    // the lantern room: glass, glowing when lit
    const float LR = 1.8f, LH0 = H, LH1 = H + 2.8f;
    bool lit_lamp = ST.lamp && NIGHT > 0.05f;
    float bk = 0.35f + 0.65f * ST.beam / 255.0f;
    RGB glass = lit_lamp ? rgb3(255 * bk, 230 * bk, 150 * bk) : rgb3(70, 90, 110);
    for (int k = 0; k < 8; k++) {
        float a0 = k * 0.785398f, a1 = (k + 1) * 0.785398f;
        fv3 p0 = v3(KP_LIGHT_X + sinf(a0) * LR, g + LH0, KP_LIGHT_Z + cosf(a0) * LR), p1 = v3(KP_LIGHT_X + sinf(a1) * LR, g + LH0, KP_LIGHT_Z + cosf(a1) * LR);
        fv3 q0 = vadd(p0, v3(0, LH1 - LH0, 0)), q1 = vadd(p1, v3(0, LH1 - LH0, 0));
        quad(p0, q0, q1, p1, glass, false, lit_lamp);
        // the roof: a red cone
        fv3 tip = v3(KP_LIGHT_X, g + LH1 + 2.0f, KP_LIGHT_Z);
        fv3 tri[3] = {q0, tip, q1};
        fv3 n = vnorm(vcross(vsub(tip, q0), vsub(q1, q0)));
        add_poly(tri, 3, lit(rgb3(170, 34, 30), n), false);
    }
    s_lamp = v3(KP_LIGHT_X, g + (LH0 + LH1) * 0.5f, KP_LIGHT_Z);
}

void add_house(float cx, float cz, float w, float d, float h, RGB wall, RGB roof, float yaw)
{
    float g = island_ground(cx, cz);
    float c = cosf(yaw), s = sinf(yaw);
    auto P = [&](float x, float y, float z) { return v3(cx + x * c + z * s, g + y, cz - x * s + z * c); };
    float x0 = -w / 2, x1 = w / 2, z0 = -d / 2, z1 = d / 2, rh = h + w * 0.42f;
    quad(P(x0, -1, z0), P(x0, h, z0), P(x1, h, z0), P(x1, -1, z0), wall);
    quad(P(x1, -1, z1), P(x1, h, z1), P(x0, h, z1), P(x0, -1, z1), wall);
    { fv3 g1[5] = {P(x0, -1, z1), P(x0, h, z1), P(x0, rh, 0), P(x0, h, z0), P(x0, -1, z0)}; fv3 n = vnorm(vcross(vsub(g1[1], g1[0]), vsub(g1[2], g1[0]))); add_poly(g1, 5, lit(wall, n), false); }
    { fv3 g2[5] = {P(x1, -1, z0), P(x1, h, z0), P(x1, rh, 0), P(x1, h, z1), P(x1, -1, z1)}; fv3 n = vnorm(vcross(vsub(g2[1], g2[0]), vsub(g2[2], g2[0]))); add_poly(g2, 5, lit(wall, n), false); }
    quad(P(x0 - 0.3f, h - 0.2f, z0 - 0.4f), P(x0 - 0.3f, rh, 0), P(x1 + 0.3f, rh, 0), P(x1 + 0.3f, h - 0.2f, z0 - 0.4f), roof);
    quad(P(x1 + 0.3f, h - 0.2f, z1 + 0.4f), P(x1 + 0.3f, rh, 0), P(x0 - 0.3f, rh, 0), P(x0 - 0.3f, h - 0.2f, z1 + 0.4f), roof);
    // a chimney, and windows that glow at night
    float chx = x1 * 0.5f;
    quad(P(chx - 0.5f, h, z1 * 0.4f - 0.5f), P(chx - 0.5f, rh + 1, z1 * 0.4f - 0.5f), P(chx + 0.5f, rh + 1, z1 * 0.4f - 0.5f), P(chx + 0.5f, h, z1 * 0.4f - 0.5f), rgb3(110, 100, 96));
    bool night = NIGHT > 0.2f;
    RGB win = night ? rgb3(255, 196, 110) : rgb3(60, 76, 92);
    for (int k = -1; k <= 1; k += 2) {
        float wx = k * w * 0.25f;
        quad(P(wx - 0.6f, h * 0.35f, z0 - 0.02f), P(wx - 0.6f, h * 0.75f, z0 - 0.02f), P(wx + 0.6f, h * 0.75f, z0 - 0.02f), P(wx + 0.6f, h * 0.35f, z0 - 0.02f), win, false, night);
        quad(P(wx + 0.6f, h * 0.35f, z1 + 0.02f), P(wx + 0.6f, h * 0.75f, z1 + 0.02f), P(wx - 0.6f, h * 0.75f, z1 + 0.02f), P(wx - 0.6f, h * 0.35f, z1 + 0.02f), win, false, night);
    }
}

void add_jetty()
{
    float y = 1.4f;
    RGB wood = rgb3(140, 104, 72);
    float x0 = KP_JETTY_X - 8, x1 = KP_JETTY_X + 30, z0 = KP_JETTY_Z - 1.6f, z1 = KP_JETTY_Z + 1.6f;
    quad(v3(x0, y, z0), v3(x0, y, z1), v3(x1, y, z1), v3(x1, y, z0), wood);
    quad(v3(x0, y - 0.4f, z0), v3(x0, y, z0), v3(x1, y, z0), v3(x1, y - 0.4f, z0), rgb3(100, 74, 52));
    quad(v3(x1, y - 0.4f, z1), v3(x1, y, z1), v3(x0, y, z1), v3(x0, y - 0.4f, z1), rgb3(100, 74, 52));
    for (int k = 0; k < 4; k++) {   // posts
        float px = x0 + 4 + k * 9;
        for (int s = -1; s <= 1; s += 2) {
            float pz = KP_JETTY_Z + s * 1.7f;
            quad(v3(px - 0.2f, -2, pz), v3(px - 0.2f, y + 0.8f, pz), v3(px + 0.2f, y + 0.8f, pz), v3(px + 0.2f, -2, pz), rgb3(90, 66, 46), true);
        }
    }
}


// ---------------------------------------------------------------- ships
// a face of a small closed object: lit by its outward normal (the one facing us, for the faces we see)
void sface(const fv3 *p, int n, RGB col, int glow = 0)
{
    fv3 nn = vnorm(vcross(vsub(p[1], p[0]), vsub(p[2], p[0])));
    if (vdot(nn, vsub(C.pos, p[0])) < 0) nn = vmul(nn, -1);
    add_poly(p, n, glow ? to565(col) : lit(col, nn), true, glow ? 1 : 0);
}
struct ShipFrame {
    fv3 o, f, r;
    fv3 P(float a, float y, float b) const { return v3(o.x + f.x * a + r.x * b, y, o.z + f.z * a + r.z * b); }
};
void sbox(const ShipFrame &S, float a0, float a1, float b0, float b1, float y0, float y1, RGB col, bool top = true)
{
    fv3 q[4];
    q[0] = S.P(a0, y0, b0); q[1] = S.P(a0, y1, b0); q[2] = S.P(a1, y1, b0); q[3] = S.P(a1, y0, b0); sface(q, 4, col);
    q[0] = S.P(a0, y0, b1); q[1] = S.P(a0, y1, b1); q[2] = S.P(a1, y1, b1); q[3] = S.P(a1, y0, b1); sface(q, 4, col);
    q[0] = S.P(a0, y0, b0); q[1] = S.P(a0, y1, b0); q[2] = S.P(a0, y1, b1); q[3] = S.P(a0, y0, b1); sface(q, 4, col);
    q[0] = S.P(a1, y0, b0); q[1] = S.P(a1, y1, b0); q[2] = S.P(a1, y1, b1); q[3] = S.P(a1, y0, b1); sface(q, 4, col);
    if (top) { q[0] = S.P(a0, y1, b0); q[1] = S.P(a1, y1, b0); q[2] = S.P(a1, y1, b1); q[3] = S.P(a0, y1, b1); sface(q, 4, col); }
}
// a point of light: a little square facing us, never smaller than a pixel or two
void slight(fv3 p, RGB col, float size)
{
    fv3 d = vsub(p, C.pos);
    float z = vdot(d, C.f);
    if (z < 1) return;
    float s = fmaxf(size, z * 1.3f / C.fpx);
    float fade = 1 - z / (z + VIS * 1.5f);   // dimmed by the haze, but carried far
    RGB c = rgb3(col.r * fade, col.g * fade, col.b * fade);
    fv3 q[4] = {vadd(p, vadd(vmul(C.r, -s), vmul(C.u, -s))), vadd(p, vadd(vmul(C.r, -s), vmul(C.u, s))),
                vadd(p, vadd(vmul(C.r, s), vmul(C.u, s))), vadd(p, vadd(vmul(C.r, s), vmul(C.u, -s)))};
    add_poly(q, 4, to565(c), true, 1);
}
void add_ship(const kp_ship_t &sh)
{
    float h = sh.hdg * 3.14159265f / 180;
    ShipFrame S = {v3(sh.x, 0, sh.z), v3(sinf(h), 0, cosf(h)), v3(cosf(h), 0, -sinf(h))};
    fv3 d = vsub(S.o, C.pos);
    float dist = vlen(d);
    if (dist > VIS * 1.6f + 400 || dist > 9000) return;
    if (vdot(d, C.f) < -60) return;   // behind us
    float L, W, F;
    RGB hull, deck = rgb3(150, 122, 92);
    switch (sh.kind) {
        case KS_STEAMER: L = 46; W = 8; F = 3.2f; hull = rgb3(38, 42, 54); break;
        case KS_SCHOONER: L = 30; W = 6; F = 2.2f; hull = rgb3(232, 228, 216); break;
        case KS_TENDER: L = 14; W = 4.6f; F = 1.6f; hull = rgb3(44, 98, 76); break;
        default: L = 12; W = 4; F = 1.5f; hull = rgb3(176, 56, 44); break;
    }
    float a0 = -L / 2, a1 = L / 2, ab = L / 2 - L * 0.22f, w = W / 2, y0 = -0.3f;
    fv3 q[5];
    // the hull: two sides, the bow, the transom, the deck
    for (int s = -1; s <= 1; s += 2) {
        q[0] = S.P(a0, y0, s * w * 0.9f); q[1] = S.P(a0, F, s * w); q[2] = S.P(ab, F, s * w); q[3] = S.P(ab, y0, s * w * 0.9f); sface(q, 4, hull);
        q[0] = S.P(ab, y0, s * w * 0.9f); q[1] = S.P(ab, F, s * w); q[2] = S.P(a1, F + 0.5f, 0); q[3] = S.P(a1 - 1.5f, y0, 0); sface(q, 4, hull);
    }
    q[0] = S.P(a0, y0, -w * 0.9f); q[1] = S.P(a0, F, -w); q[2] = S.P(a0, F, w); q[3] = S.P(a0, y0, w * 0.9f); sface(q, 4, hull);
    q[0] = S.P(a0, F, -w); q[1] = S.P(ab, F, -w); q[2] = S.P(a1, F + 0.5f, 0); q[3] = S.P(ab, F, w); q[4] = S.P(a0, F, w); sface(q, 5, deck);
    bool night = NIGHT > 0.2f || ST.fog > 0.4f;
    RGB win = night ? rgb3(255, 200, 120) : rgb3(50, 60, 72);
    float mast_a = 0, mast_h = 0;
    switch (sh.kind) {
        case KS_STEAMER: {
            sbox(S, -8, 8, -w + 0.8f, w - 0.8f, F, F + 3.6f, rgb3(232, 228, 220));
            sbox(S, 2, 7, -w + 1.4f, w - 1.4f, F + 3.6f, F + 6.2f, rgb3(240, 236, 228));
            sbox(S, -5, -1.8f, -1.4f, 1.4f, F + 3.6f, F + 10.5f, rgb3(196, 62, 40));
            sbox(S, -5, -1.8f, -1.4f, 1.4f, F + 10.5f, F + 11.8f, rgb3(30, 30, 32));
            for (int s = -1; s <= 1; s += 2) {   // a row of portholes / saloon windows
                q[0] = S.P(-7, F + 1.4f, s * (w - 0.78f)); q[1] = S.P(-7, F + 2.4f, s * (w - 0.78f)); q[2] = S.P(7, F + 2.4f, s * (w - 0.78f)); q[3] = S.P(7, F + 1.4f, s * (w - 0.78f));
                sface(q, 4, win, night);
            }
            for (int m = 0; m < 2; m++) {
                float a = m ? -15 : 15;
                q[0] = S.P(a - 0.25f, F, 0); q[1] = S.P(a - 0.25f, F + 15, 0); q[2] = S.P(a + 0.25f, F + 15, 0); q[3] = S.P(a + 0.25f, F, 0); sface(q, 4, rgb3(70, 60, 50));
            }
            mast_a = 15; mast_h = F + 15;
            break;
        }
        case KS_SCHOONER: {
            sbox(S, -9, -3, -1.6f, 1.6f, F, F + 1.4f, rgb3(150, 110, 76));
            RGB sail = rgb3(238, 230, 208);
            for (int m = 0; m < 2; m++) {
                float a = m ? -2 : 7, top = m ? 19 : 16;
                q[0] = S.P(a - 0.2f, F, 0); q[1] = S.P(a - 0.2f, F + top + 1, 0); q[2] = S.P(a + 0.2f, F + top + 1, 0); q[3] = S.P(a + 0.2f, F, 0); sface(q, 4, rgb3(110, 86, 60));
                // a gaff sail, bellied a little to leeward
                float bel = 1.2f;
                q[0] = S.P(a - 0.4f, F + 1.6f, 0); q[1] = S.P(a - 0.4f, F + top, 0); q[2] = S.P(a - 9.5f, F + top - 2.5f, bel); q[3] = S.P(a - 10.5f, F + 1.8f, bel);
                sface(q, 4, sail);
            }
            q[0] = S.P(7, F + 15, 0); q[1] = S.P(a1 + 4, F + 1, 0); q[2] = S.P(8, F + 1.5f, 0.6f); sface(q, 3, sail);   // the jib
            q[0] = S.P(a1 - 1, F + 0.4f, -0.12f); q[1] = S.P(a1 + 4.5f, F + 1.2f, 0); q[2] = S.P(a1 - 1, F + 0.4f, 0.12f); sface(q, 3, rgb3(110, 86, 60));
            mast_a = -2; mast_h = F + 20;
            break;
        }
        default: {   // the fishing boat and the keeper's tender: a wheelhouse and a mast
            bool tender = sh.kind == KS_TENDER;
            sbox(S, -L * 0.3f, -L * 0.3f + 3.4f, -w + 0.5f, w - 0.5f, F, F + 2.4f, tender ? rgb3(236, 226, 196) : rgb3(230, 232, 228));
            for (int s = -1; s <= 1; s += 2) {
                q[0] = S.P(-L * 0.3f + 0.6f, F + 1.3f, s * (w - 0.48f)); q[1] = S.P(-L * 0.3f + 0.6f, F + 2.0f, s * (w - 0.48f));
                q[2] = S.P(-L * 0.3f + 2.8f, F + 2.0f, s * (w - 0.48f)); q[3] = S.P(-L * 0.3f + 2.8f, F + 1.3f, s * (w - 0.48f));
                sface(q, 4, win, night);
            }
            float a = L * 0.18f;
            q[0] = S.P(a - 0.15f, F, 0); q[1] = S.P(a - 0.15f, F + 7, 0); q[2] = S.P(a + 0.15f, F + 7, 0); q[3] = S.P(a + 0.15f, F, 0); sface(q, 4, rgb3(80, 70, 60));
            if (!tender) { q[0] = S.P(a, F + 6.5f, 0); q[1] = S.P(-L * 0.45f, F + 1.5f, 0); q[2] = S.P(a, F + 1.0f, 0); sface(q, 3, rgb3(140, 74, 52)); }   // a steadying sail
            mast_a = a; mast_h = F + 7;
            break;
        }
    }
    if (sh.lights && (NIGHT > 0.1f || ST.fog > 0.3f)) {
        float side = vdot(vsub(C.pos, S.o), S.r), ahead = vdot(vsub(C.pos, S.o), S.f);
        float ls = 0.35f + L * 0.008f;
        slight(S.P(mast_a, mast_h + 0.3f, 0), rgb3(255, 250, 230), ls);   // masthead
        if (side < 0) slight(S.P(ab * 0.6f, F + 1.2f, -w - 0.1f), rgb3(255, 40, 30), ls);    // port: red
        if (side > 0) slight(S.P(ab * 0.6f, F + 1.2f, w + 0.1f), rgb3(40, 255, 90), ls);     // starboard: green
        if (ahead < -fabsf(side) * 0.5f) slight(S.P(a0 - 0.2f, F + 0.8f, 0), rgb3(255, 250, 230), ls);   // stern
    }
}

// ---------------------------------------------------------------- the stars
struct Star { fv3 d; uint8_t b; };
Star s_stars[180];
void make_stars()
{
    uint32_t seed = 777;
    auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0f; };
    for (Star &s : s_stars) {
        float az = rnd() * 6.2831853f, el = asinf(rnd() * 0.97f + 0.03f);
        s.d = v3(sinf(az) * cosf(el), sinf(el), cosf(az) * cosf(el));
        s.b = (uint8_t)(60 + rnd() * rnd() * 195);
    }
}
struct SP { int16_t x, y; uint8_t b; };
SP s_sp[180];
int s_nsp;

}  // namespace

// ---------------------------------------------------------------- the frame
static zdepth_t *s_zb;
static int16_t s_coltop[RW], s_colyb[RW];
constexpr int BANDW_MAX = 32;
static float s_beam_ang;   // radians
static bool s_beam;

void render_rebuild_now() { s_first = true; }
float render_ground(float x, float z) { island_init(); float g = island_ground(x, z); return g > 0 ? g : 0; }
int render_memory_ok()
{
    int m = 0;
    for (int i = 0; i < NLV; i++) if (LV[i].h && LV[i].p) m |= 1 << i;
    return m;
}

void render_begin(const Camera &cam, const kp_state_t &st)
{
    C = cam;
    ST = st;
    C_px_inv = 1.0f / C.fpx;
    s_t = st.t_ms * 0.001f;
    island_init();
    lv_alloc();
    if (!s_polys) s_polys = (Poly *)malloc(sizeof(Poly) * MAXP);
    if (!s_zb) s_zb = (zdepth_t *)malloc(BANDW_MAX * RH);
    if (!s_zn) { make_ztable(); make_classes(); make_stars(); }
    // the sun and moon by the hour: up in the east at 6, high in the south at noon, down in the west at 18
    float a = (st.hour - 6) / 12 * 3.14159265f;
    SUN = vnorm(v3(cosf(a), sinf(a) * 0.82f, -sinf(a) * 0.57f));
    float am = a + 3.14159265f + 0.35f;
    MOON = vnorm(v3(cosf(am), sinf(am) * 0.7f + 0.15f, -sinf(am) * 0.5f));
    { float l = sqrtf(SUN.x * SUN.x + SUN.z * SUN.z); SUNH_X = SUN.x / l; SUNH_Z = SUN.z / l; }
    DAY = clampf((SUN.y + 0.12f) / 0.3f, 0, 1);
    NIGHT = clampf((-SUN.y - 0.02f) / 0.2f, 0, 1);
    DUSK = clampf(1 - fabsf(SUN.y - 0.03f) / 0.18f, 0, 1);
    sky_for_sun(SUN.y);
    // weather: clouds, fog, rain grey the light
    CL_COVER = clampf(st.cloud, 0, 1) * 0.85f;
    CL_DRIFT = s_t * (2 + st.wind_kt * 0.6f);
    float grey = clampf(st.cloud * 0.6f + st.rain * 0.4f + st.fog * 0.3f, 0, 0.85f);
    if (grey > 0) {
        uint16_t g = pack(130, 136, 146), gn = pack(26, 30, 40);
        uint16_t gg = lerp565(g, gn, (int)(NIGHT * 32));
        SKY_ZEN = lerp565(SKY_ZEN, gg, (int)(grey * 28)); SKY_MID = lerp565(SKY_MID, gg, (int)(grey * 30));
        SKY_HOR = lerp565(SKY_HOR, gg, (int)(grey * 26)); SKY_HOR_SUN = lerp565(SKY_HOR_SUN, gg, (int)(grey * 22));
        SUNC = mixc(SUNC, rgb3(0, 0, 0), grey * 0.7f);
        SKY_SUNC = to565(SUNC);
        FOG = lerp565(FOG, gg, (int)(grey * 30));
    }
    VIS = 16000 * (1 - st.fog) * (1 - st.fog) * (1 - st.rain * 0.5f) + 250;
    s_fog_h = VIS * 0.55f;
    for (int i = 0; i < s_zn; i++) { int f = (int)(32 * s_zt[i] / (s_zt[i] + s_fog_h)); s_ftt[i] = (uint8_t)(f > 32 ? 32 : f); }
    if (st.fog > 0.05f) {   // a milky fog bank: the sky near the horizon and the distance turn to it
        uint16_t fc = lerp565(lerp565(pack(214, 218, 222), SKY_HOR_SUN, (int)(DUSK * 12)), pack(24, 28, 38), (int)(NIGHT * 30));
        FOG = lerp565(FOG, fc, (int)(st.fog * 32));
        SKY_HOR = lerp565(SKY_HOR, fc, (int)(st.fog * 32)); SKY_HOR_SUN = lerp565(SKY_HOR_SUN, fc, (int)(st.fog * 30));
        SKY_MID = lerp565(SKY_MID, fc, (int)(st.fog * 28)); SKY_ZEN = lerp565(SKY_ZEN, fc, (int)(st.fog * 20));
    }
    CLOUD_LIT = lerp565(pack(246, 246, 250), SKY_HOR_SUN, (int)(DUSK * 26));
    CLOUD_LIT = lerp565(CLOUD_LIT, pack(40, 46, 66), (int)(NIGHT * 30));
    CLOUD_DARK = lerp565(pack(150, 156, 172), pack(16, 18, 30), (int)(NIGHT * 30));
    if (DUSK > 0) CLOUD_DARK = lerp565(CLOUD_DARK, pack(120, 80, 110), (int)(DUSK * 18));
    FOAM = lerp565(pack(236, 242, 246), pack(60, 70, 90), (int)(NIGHT * 26));
    make_palette();
    s_exact = fabsf(C.f.y) > 0.14f;
    // the maps
    s_budget = 900;
    for (int i = NLV - 1; i >= 0; i--) if (LV[i].h) lv_update(LV[i], C.pos.x, C.pos.z);
    s_first = false;
    for (int i = NLV - 1; i >= 0; i--) s_hsuf[i] = fmaxf(LV[i].valid ? LV[i].hmax : 0, i < NLV - 1 ? s_hsuf[i + 1] : 0);
    { static int fr; static fv3 lastpos; static float lastyaw;
      float yaw = atan2f(C.f.x, C.f.z);
      if ((fr++ & 7) == 0 || vlen(vsub(C.pos, lastpos)) > 20 || fabsf(yaw - lastyaw) > 0.05f) { make_sectors(); lastpos = C.pos; lastyaw = yaw; } }
    s_hnear = 1e9f;
    if (LV[0].h && LV[0].valid) {
        const VLevel &L = LV[0];
        int cx = ifloor(C.pos.x * L.inv), cz = ifloor(C.pos.z * L.inv);
        float hm = 0;
        for (int iz = cz - 30; iz <= cz + 30; iz += 2)
            for (int ix = cx - 30; ix <= cx + 30; ix += 2) { float hh = L.h[((iz & (L.N - 1)) << L.sh) | (ix & (L.N - 1))] * 0.1f; if (hh > hm) hm = hh; }
        s_hnear = hm;
    }
    // polygons
    s_np = 0;
    add_lighthouse();
    add_house(KP_COTTAGE_X, KP_COTTAGE_Z, 8, 6, 3.4f, rgb3(236, 228, 210), rgb3(70, 74, 86), 0.3f);
    add_house(KP_COTTAGE_X + 12, KP_COTTAGE_Z - 6, 4, 3.5f, 2.4f, rgb3(150, 120, 92), rgb3(110, 60, 50), 0.3f);   // the shed
    add_jetty();
    for (int i = 0; i < st.nships && i < KP_MAXSHIPS; i++) add_ship(st.ships[i]);
    for (int i = 0; i < s_np; i++) s_order[i] = (int16_t)i;
    for (int gap = s_np / 2; gap > 0; gap /= 2)
        for (int i = gap; i < s_np; i++) {
            int16_t k = s_order[i];
            float d = s_polys[k].depth;
            int j = i;
            while (j >= gap && s_polys[s_order[j - gap]].depth < d) { s_order[j] = s_order[j - gap]; j -= gap; }
            s_order[j] = k;
        }
    // the stars, projected once
    s_nsp = 0;
    if (NIGHT > 0.05f && st.cloud < 0.95f) {
        for (const Star &s : s_stars) {
            float zc = vdot(s.d, C.f);
            if (zc < 0.05f) continue;
            float xs = RW / 2 + vdot(s.d, C.r) * C.fpx / zc, ys = RH / 2 - vdot(s.d, C.u) * C.fpx / zc;
            if (xs < 0 || xs >= RW || ys < 0 || ys >= RH) continue;
            int b = (int)(s.b * NIGHT * (1 - st.cloud * 0.8f));
            uint32_t tw = hash2((int)(s.d.x * 1000), (int)(s_t * 3));   // a little twinkle
            if ((tw & 7) == 0) b = b * 2 / 3;
            s_sp[s_nsp++] = {(int16_t)xs, (int16_t)ys, (uint8_t)(b > 255 ? 255 : b)};
        }
    }
    s_beam = st.lamp && NIGHT > 0.05f;
    s_beam_ang = st.lens_deg * 3.14159265f / 180;
}

// a run of sky rows [ya, yb): every 4th computed, the rows between blended
template <class F> static void sky_rows(uint16_t *col, zdepth_t *zc, int bw, int ya, int yb, F sky)
{
    if (yb <= ya) return;
    uint16_t c0 = sky(ya);
    for (int y = ya; y < yb; y += 4) {
        int y1 = y + 4 < yb ? y + 4 : yb - 1;
        uint16_t c1 = y1 > y ? sky(y1) : c0;
        int n = y1 - y;
        for (int k = 0; k < 4 && y + k < yb; k++) { col[(y + k) * bw] = n > 0 ? fmix(c0, c1, k * 32 / n) : c0; zc[(y + k) * bw] = ZSKY; }
        c0 = c1;
    }
}

static int land_column(uint16_t *col, zdepth_t *zc, int bw, int x, const uint16_t *nl = nullptr, const uint16_t *nr = nullptr, int ylo = 0, int yhi = 0)
{
    const float cx = RW * 0.5f, cy = RH * 0.5f, fpx = C.fpx;
    int ytop = 0, ybot = RH;
    int yb = voxel_column(col, zc, bw, x, ytop, ybot);
    s_coltop[x] = (int16_t)ytop;
    s_colyb[x] = (int16_t)yb;
    float sx = x + 0.5f - cx;
    float ax = C.f.x * fpx + C.r.x * sx, ay = C.f.y * fpx + C.r.y * sx, az = C.f.z * fpx + C.r.z * sx;
    auto sky = [&](int y) { float v = cy - y - 0.5f; return sky_pixel(ax + C.u.x * v, ay + C.u.y * v, az + C.u.z * v); };
    uint32_t ts = now_us();
    if (nl) { if (ylo < ytop) ylo = ytop; if (yhi > yb) yhi = yb; }
    if (nl && yhi > ylo) {
        sky_rows(col, zc, bw, ytop, ylo, sky);
        for (int y = ylo; y < yhi; y++) { col[y * bw] = fmix(nl[y * bw], nr[y * bw], 16); zc[y * bw] = ZSKY; }
        sky_rows(col, zc, bw, yhi, yb, sky);
    } else
        sky_rows(col, zc, bw, ytop, yb, sky);
    g_skyus += now_us() - ts;
    return yb;
}

// the beam: a cone of light from the lantern sweeping round, lighting the haze; a flash when it faces us
static void beam_band(uint16_t *buf, int bx, int bw, int x0, int x1)
{
    if (!s_beam) return;
    const float cx = RW * 0.5f, cy = RH * 0.5f, fpx = C.fpx;
    fv3 L = to_cam(s_lamp);
    float haze = (0.35f + ST.fog * 0.65f + ST.rain * 0.3f) * (ST.beam / 255.0f);
    uint16_t bc = pack(255, 236, 180);
    for (int side = 0; side < 2; side++) {   // the lens has two faces: two beams, opposite
        float ang = s_beam_ang + side * 3.14159265f;
        fv3 dirw = v3(sinf(ang), 0, cosf(ang));
        fv3 D = v3(vdot(dirw, C.r), vdot(dirw, C.u), vdot(dirw, C.f));
        for (int x = x0; x < x1; x++) {
            // where along the beam (t metres) is it seen in this column? x = cx + fpx*(L.x + D.x t)/(L.z + D.z t)
            float X = x + 0.5f - cx;
            float den = X * D.z - fpx * D.x;
            if (fabsf(den) < 1e-4f) continue;
            float t = (fpx * L.x - X * L.z) / den;
            if (t < 2 || t > 3000) continue;
            float zc = L.z + D.z * t;
            if (zc < 1) continue;
            float yc = cy - fpx * (L.y + D.y * t) / zc;
            float half = (0.8f + t * 0.07f) * fpx / zc;   // the cone widens
            float fade = haze * (1 - t / 3000.0f) * (t < 40 ? t / 40.0f : 1);
            int y0 = (int)(yc - half), y1 = (int)(yc + half) + 1;
            if (y0 < 0) y0 = 0;
            if (y1 > RH) y1 = RH;
            uint16_t *colp = buf + (x - bx);
            zdepth_t *zcol = s_zb + (x - bx);
            zdepth_t zt = zenc(zc);
            for (int y = y0; y < y1; y++) {
                if (zcol[y * bw] < zt) continue;   // land in front
                float u = fabsf(y + 0.5f - yc) / half;
                int k = (int)((1 - u * u) * fade * 26);
                if (k > 0) colp[y * bw] = add565(colp[y * bw], bc, k);
            }
        }
        // the flash: when a beam swings past us, the lantern blazes
        fv3 toc = vnorm(vsub(C.pos, s_lamp));
        float face = toc.x * dirw.x + toc.z * dirw.z;
        if (L.z > 1 && face > 0.9f && ST.beam > 40) {
            float lx = cx + fpx * L.x / L.z, ly = cy - fpx * L.y / L.z;
            float rad = 6 + (face - 0.9f) * 400;
            int k0 = (int)((face - 0.9f) * 320 * ST.beam / 255);
            for (int x = x0; x < x1; x++) {
                float ddx = x + 0.5f - lx;
                if (fabsf(ddx) > rad) continue;
                uint16_t *colp = buf + (x - bx);
                int ya = (int)(ly - rad), yb2 = (int)(ly + rad) + 1;
                if (ya < 0) ya = 0;
                if (yb2 > RH) yb2 = RH;
                for (int y = ya; y < yb2; y++) {
                    float ddy = y + 0.5f - ly, rr = (ddx * ddx + ddy * ddy) / (rad * rad);
                    if (rr >= 1) continue;
                    int k = (int)(k0 * (1 - rr) * (1 - rr));
                    colp[y * bw] = add565(colp[y * bw], 0xFFFF, k > 32 ? 32 : k);
                }
            }
        }
    }
}

void render_band(uint16_t *buf, int bx, int bw, int x0, int x1)
{
    if (!s_zb) { for (int y = 0; y < RH; y++) for (int x = x0; x < x1; x++) buf[y * bw + x - bx] = 0; return; }
    const bool timed = x0 == bx;
    uint32_t t0 = now_us();
    zdepth_t *zb = s_zb;
    // every column marched; the sky (smooth) computed on every 4th column and blended between
    for (int x = x0; x < x1; x += 4) land_column(buf + (x - bx), zb + (x - bx), bw, x);
    for (int pass = 0; pass < 2; pass++)
        for (int x = x0 + (pass ? 1 : 2); x < x1; x += pass ? 2 : 4) {
            int d = pass ? 1 : 2;
            uint16_t *c = buf + (x - bx);
            if (x + d < x1) {
                int ylo = s_coltop[x - d] > s_coltop[x + d] ? s_coltop[x - d] : s_coltop[x + d];
                int yhi = s_colyb[x - d] < s_colyb[x + d] ? s_colyb[x - d] : s_colyb[x + d];
                land_column(c, zb + (x - bx), bw, x, c - d, c + d, ylo, yhi);
            } else
                land_column(c, zb + (x - bx), bw, x);
        }
    // the stars, where the sky shows
    for (int k = 0; k < s_nsp; k++) {
        const SP &p = s_sp[k];
        if (p.x < x0 || p.x >= x1) continue;
        int i = p.y * bw + (p.x - bx);
        if (zb[i] != ZSKY) continue;
        buf[i] = add565(buf[i], 0xFFFF, p.b >> 3);
    }
    uint32_t t1 = now_us();
    if (timed) g_rstat[0] += t1 - t0;
    // polygons, where they are nearer than the land
    for (int k = 0; k < s_np; k++) {
        const Poly &P = s_polys[s_order[k]];
        if (P.xmx < x0 || P.xmn >= x1) continue;
        int ya = P.ymin < 0 ? 0 : P.ymin, yb = P.ymax >= RH ? RH - 1 : P.ymax;
        zdepth_t zq = zenc(P.depth);
        for (int y = ya; y <= yb; y++) {
            float yc = y + 0.5f, xl = 1e9f, xr = -1e9f;
            for (int i = 0; i < P.n; i++) {
                int j = (i + 1) % P.n;
                float a = P.y[i], b = P.y[j];
                if ((yc < a && yc < b) || (yc >= a && yc >= b)) continue;
                float xx = P.x[i] + (yc - a) * P.k[i];
                if (xx < xl) xl = xx;
                if (xx > xr) xr = xx;
            }
            if (xr < xl) continue;
            int a = -ifloor(-(xl - 0.5f)), b = ifloor(xr - 0.5f);
            if (a < x0) a = x0;
            if (b >= x1) b = x1 - 1;
            uint16_t *row = buf + y * bw - bx;
            zdepth_t *zr = zb + y * bw - bx;
            for (int x = a; x <= b; x++) if (zq <= zr[x]) { row[x] = P.color; zr[x] = zq; }
        }
    }
    uint32_t t2 = now_us();
    if (timed) g_rstat[1] += t2 - t1;
    beam_band(buf, bx, bw, x0, x1);
    if (ST.rain > 0.05f) {   // rain: streaks falling past
        int n = (int)(ST.rain * 6);
        for (int x = x0; x < x1; x++) {
            uint32_t h = hash2(x, 99);
            for (int k = 0; k < n; k++) {
                if (((h >> (k * 3)) & 7) > 2) continue;
                int y = (int)((h >> 8) + k * 977 + ST.t_ms / 3) % (RH + 20) - 10;
                for (int yy = y; yy < y + 7; yy++) if (yy >= 0 && yy < RH) { uint16_t *p = buf + yy * bw + (x - bx); *p = fmix(*p, pack(200, 206, 216), 9); }
            }
        }
    }
    if (timed) g_rstat[2] += now_us() - t2;
    for (int y = 0; y < RH; y++) {
        uint16_t *row = buf + y * bw - bx;
        for (int x = x0; x < x1; x++) row[x] = swap16(row[x]);
    }
}
