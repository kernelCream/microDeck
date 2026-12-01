// The aquarium, drawn: soft water and far plants, light from the surface, sand with caustics, stones,
// driftwood, swaying plants, fish with living bodies, shrimp, snails, bubbles, plankton, food.
#include "aqua_render.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define AQ_HOT IRAM_ATTR
#define AQ_DATA DRAM_ATTR
#else
#define AQ_HOT
#define AQ_DATA
#endif

// ---------------------------------------------------------------- colour
struct RGB { uint8_t r, g, b; };
static inline uint16_t pk(int r, int g, int b)
{
    r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
}
static inline uint16_t blend(uint16_t fg, uint16_t bg, int a)   // a 0..32
{
    uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81F;
    uint32_t b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81F;
    uint32_t r = (b + (((f - b) * (uint32_t)a) >> 5)) & 0x07E0F81F;
    return (uint16_t)(r | (r >> 16));
}
static inline uint16_t addc(uint16_t c, int r8, int g8, int b8)
{
    int r = ((c >> 11) << 3) + r8, g = (((c >> 5) & 63) << 2) + g8, b = ((c & 31) << 3) + b8;
    return pk(r, g, b);
}
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
static inline RGB mixc(RGB a, RGB b, float t) { return {(uint8_t)mixf(a.r, b.r, t), (uint8_t)mixf(a.g, b.g, t), (uint8_t)mixf(a.b, b.b, t)}; }
static const AQ_DATA uint8_t BAYER[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

uint32_t (*aq_clock_us)() = nullptr;
volatile uint32_t aq_stage_us[8];
#define STAGE_T0 uint32_t _t = aq_clock_us ? aq_clock_us() : 0
#define STAGE(k) do { if (aq_clock_us) { uint32_t _n = aq_clock_us(); aq_stage_us[k] += _n - _t; _t = _n; } } while (0)

// ---------------------------------------------------------------- tables
static uint8_t CAUS[128 * 128];
static float SINT[1024];
static inline float fsin(float a)   // radians, any range
{
    int i = (int)(a * 162.97466f);   // 1024 / 2pi
    return SINT[i & 1023];
}
static uint8_t NOI[64 * 64];
static bool s_init;
void aq_render_init()
{
    if (s_init) return;
    s_init = true;
    for (int i = 0; i < 1024; i++) SINT[i] = sinf(i * 6.2831853f / 1024);
    const float k = 6.2831853f / 128;
    for (int y = 0; y < 128; y++)
        for (int x = 0; x < 128; x++) {
            // a tileable network of bright lines, like light through a rippled surface
            float a = sinf(x * k * 3 + 2.0f * sinf(y * k * 2 + 0.5f)) + sinf(y * k * 3 + 1.8f * sinf(x * k * 2 + 1.7f));
            float b = sinf((x + y) * k * 2 + 1.5f * sinf((x - y) * k * 1)) * 0.6f;
            float v = 1 - fabsf(a + b) * 0.55f;
            v = clampf(v, 0, 1);
            v = v * v * v * v;
            CAUS[y * 128 + x] = (uint8_t)(v * 255);
        }
    for (int i = 0; i < 64 * 64; i++) NOI[i] = (uint8_t)(aq_hash(i, 991) & 255);
    // smooth the noise once (value noise feel)
    static uint8_t tmp[64 * 64];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            int s = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) s += NOI[((y + dy) & 63) * 64 + ((x + dx) & 63)];
            tmp[y * 64 + x] = (uint8_t)(s / 9);
        }
    memcpy(NOI, tmp, sizeof tmp);
}
static inline int noise(int x, int y) { return NOI[(y & 63) * 64 + (x & 63)]; }
static inline int caus(const AqFrame &f, float wx, float wy)
{
    int a = CAUS[((int)(wy * 0.9f + f.cy_t) & 127) * 128 + ((int)(wx * 0.9f + f.cx_t) & 127)];
    int b = CAUS[((int)(wy * 0.7f - f.cy_t * 0.8f + 40) & 127) * 128 + ((int)(wx * 0.7f - f.cx_t * 0.6f + 17) & 127)];
    return (a * b) >> 8;
}

// the water's colour at a depth (world y)
AQ_HOT static RGB water(float wy)
{
    float d = clampf((wy - AQ_SURFACE) / 760.0f, 0, 1);
    RGB top = {46, 128, 138}, mid = {16, 72, 92}, deep = {8, 38, 56};
    return d < 0.4f ? mixc(top, mid, d / 0.4f) : mixc(mid, deep, (d - 0.4f) / 0.6f);
}

// ---------------------------------------------------------------- the soft background (built once per screen)
void aq_cache_build(AqCache &c, const Scene &s, const AqView &v)
{
    aq_render_init();
    c.v = v;
    c.bw = v.W / 4 + 2;
    c.bh = v.H / 4 + 2;
    free(c.bg);
    c.bg = (uint8_t *)malloc(c.bw * c.bh * 3);
    if (!c.bg) return;
    for (int j = 0; j < c.bh; j++)
        for (int i = 0; i < c.bw; i++) {
            float wx = v.ox + i * 4 / v.sc, wy = v.oy + j * 4 / v.sc;
            RGB w = water(wy);
            float r = w.r, g = w.g, b = w.b;
            // far plants: soft dark-green columns of different heights, out of focus
            float fl = (float)aq_floor(s.gap, wx);
            float colh = 260 + 260 * (0.5f + 0.5f * sinf(wx * 0.021f + 1.0f) * sinf(wx * 0.0073f + 2.0f));
            float top = fl - colh;
            if (wy > top) {
                float dens = clampf((wy - top) / 120, 0, 1) * (0.45f + 0.35f * sinf(wx * 0.09f) * sinf(wx * 0.031f + 0.4f));
                dens = clampf(dens, 0, 0.75f);
                r = mixf(r, 14, dens); g = mixf(g, 62, dens); b = mixf(b, 48, dens);
            }
            // the far sand
            if (wy > fl - 6) {
                float t = clampf((wy - fl + 6) / 30, 0, 1);
                r = mixf(r, 96, t * 0.6f); g = mixf(g, 92, t * 0.6f); b = mixf(b, 74, t * 0.6f);
            }
            uint8_t *p = c.bg + (j * c.bw + i) * 3;
            p[0] = (uint8_t)r; p[1] = (uint8_t)g; p[2] = (uint8_t)b;
        }
}

// ---------------------------------------------------------------- species
struct Spec {
    float L;
    float prof[9];
    float top_f, bot_f;
    float tl, th;
    uint8_t tail;        // 0 fork, 1 fan, 2 round, 3 long lobes
    float d0, d1, dh, a0, a1, ah;
    RGB back, belly, fin, acc, acc2;
    uint8_t pattern;
};
static const AQ_DATA Spec SPEC[SP_NSPECIES] = {
    // neon tetra: slim, an electric blue line, red rear
    {58, {0.05f, 0.07f, 0.1f, 0.125f, 0.14f, 0.145f, 0.135f, 0.11f, 0.05f}, 1.0f, 1.0f, 0.24f, 0.15f, 0, 0.42f, 0.55f, 0.07f, 0.12f, 0.4f, 0.06f,
     {92, 98, 70}, {226, 222, 214}, {200, 210, 220}, {40, 200, 255}, {230, 40, 50}, 1},
    // male guppy: small body, a huge coloured tail
    {42, {0.06f, 0.08f, 0.11f, 0.13f, 0.14f, 0.14f, 0.13f, 0.1f, 0.05f}, 1.0f, 1.0f, 0.62f, 0.46f, 1, 0.3f, 0.6f, 0.16f, 0.15f, 0.35f, 0.05f,
     {120, 130, 110}, {220, 210, 190}, {255, 120, 40}, {60, 120, 255}, {20, 20, 30}, 2},
    // female guppy: bigger, plain, grey
    {56, {0.06f, 0.09f, 0.13f, 0.16f, 0.18f, 0.18f, 0.16f, 0.12f, 0.06f}, 1.0f, 1.15f, 0.3f, 0.22f, 2, 0.35f, 0.5f, 0.08f, 0.18f, 0.32f, 0.05f,
     {130, 132, 118}, {222, 214, 196}, {170, 168, 150}, {120, 110, 90}, {50, 50, 50}, 0},
    // angelfish: a tall silver disc, black bars, trailing fins
    {78, {0.08f, 0.22f, 0.36f, 0.45f, 0.48f, 0.46f, 0.4f, 0.28f, 0.1f}, 1.0f, 1.0f, 0.32f, 0.3f, 3, 0.15f, 0.62f, 0.75f, 0.12f, 0.58f, 0.78f,
     {170, 176, 180}, {232, 232, 228}, {200, 205, 210}, {28, 26, 30}, {240, 190, 60}, 3},
    // dwarf gourami: orange-red with blue bars, thread fins
    {62, {0.07f, 0.12f, 0.19f, 0.26f, 0.3f, 0.3f, 0.27f, 0.19f, 0.07f}, 1.0f, 1.0f, 0.26f, 0.24f, 2, 0.25f, 0.7f, 0.1f, 0.12f, 0.7f, 0.12f,
     {220, 80, 50}, {240, 150, 90}, {230, 110, 70}, {60, 120, 230}, {255, 200, 120}, 6},
    // corydoras: bronze, spotted, flat belly, barbels
    {48, {0.07f, 0.1f, 0.14f, 0.19f, 0.22f, 0.23f, 0.22f, 0.17f, 0.08f}, 1.2f, 0.7f, 0.25f, 0.2f, 0, 0.55f, 0.72f, 0.18f, 0.18f, 0.3f, 0.07f,
     {130, 120, 92}, {228, 220, 196}, {180, 170, 140}, {50, 46, 40}, {200, 170, 110}, 4},
    // bristlenose pleco: dark, broad head, pale spots
    {82, {0.05f, 0.07f, 0.09f, 0.12f, 0.15f, 0.17f, 0.18f, 0.17f, 0.12f}, 1.25f, 0.6f, 0.2f, 0.17f, 2, 0.45f, 0.75f, 0.12f, 0.15f, 0.35f, 0.05f,
     {58, 52, 44}, {120, 110, 92}, {70, 64, 56}, {190, 180, 150}, {30, 26, 22}, 5},
    {32, {0}, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, {200, 40, 50}, {230, 120, 120}, {220, 80, 80}, {255, 240, 240}, {0, 0, 0}, 0},   // shrimp
    {18, {0}, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, {150, 90, 40}, {230, 200, 150}, {120, 120, 110}, {60, 40, 20}, {0, 0, 0}, 0},  // snail
};

// ---------------------------------------------------------------- band drawing context
struct Band {
    uint16_t *buf;
    int W, y0, y1;
    inline uint16_t *at(int x, int y) const { return buf + (y - y0) * W + x; }
    inline bool in(int x, int y) const { return (unsigned)x < (unsigned)W && y >= y0 && y < y1; }
    inline void put(int x, int y, uint16_t c, int a) const
    {
        if (!in(x, y)) return;
        uint16_t *p = at(x, y);
        *p = a >= 32 ? c : blend(c, *p, a);
    }
};

// a filled disc (anti-aliased)
AQ_HOT static void disc(const Band &b, float cx, float cy, float r, uint16_t c, int a)
{
    int y0 = (int)floorf(cy - r - 1), y1 = (int)ceilf(cy + r + 1);
    if (y0 < b.y0) y0 = b.y0;
    if (y1 > b.y1) y1 = b.y1;
    for (int y = y0; y < y1; y++) {
        float dy = y + 0.5f - cy;
        float w2 = r * r - dy * dy;
        if (w2 < -r) continue;
        float w = w2 > 0 ? sqrtf(w2) : 0;
        int x0 = (int)floorf(cx - w - 1), x1 = (int)ceilf(cx + w + 1);
        for (int x = x0; x <= x1; x++) {
            float dx = x + 0.5f - cx;
            float d = r - sqrtf(dx * dx + dy * dy);
            if (d <= -0.5f) continue;
            int aa = d >= 0.5f ? a : (int)(a * (d + 0.5f));
            b.put(x, y, c, aa);
        }
    }
}
// a thin line (anti-aliased, ~1 px)
AQ_HOT static void line(const Band &b, float x0, float y0, float x1, float y1, uint16_t c, int a, float w = 1.0f)
{
    float dx = x1 - x0, dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.01f) return;
    int n = (int)(len * 1.5f) + 1;
    for (int i = 0; i <= n; i++) {
        float t = i / (float)n, x = x0 + dx * t, y = y0 + dy * t;
        int iy = (int)floorf(y);
        if (iy < b.y0 - 1 || iy >= b.y1 + 1) continue;
        if (w <= 1.2f) {
            int ix = (int)floorf(x);
            float fx = x - ix, fy = y - iy;
            b.put(ix, iy, c, (int)(a * (1 - fx) * (1 - fy) * 1.6f) > a ? a : (int)(a * (1 - fx) * (1 - fy) * 1.6f));
            b.put(ix + 1, iy, c, (int)(a * fx * (1 - fy) * 1.6f) > a ? a : (int)(a * fx * (1 - fy) * 1.6f));
            b.put(ix, iy + 1, c, (int)(a * (1 - fx) * fy * 1.6f) > a ? a : (int)(a * (1 - fx) * fy * 1.6f));
            b.put(ix + 1, iy + 1, c, (int)(a * fx * fy * 1.6f) > a ? a : (int)(a * fx * fy * 1.6f));
        } else disc(b, x, y, w * 0.5f, c, a / 2 + 1);
    }
}

// a ribbon along points (screen px) with a width profile, shaded by kind
enum Shade : uint8_t { SH_VALLIS, SH_STEM, SH_FERN, SH_SAG, SH_WOOD, SH_ROOT };

struct RibbonParams { Shade sh; float w0, w1; float taper; uint32_t seed; float light; float depthfade; RGB fog; };

AQ_HOT static void ribbon_draw(const AqFrame &f, const Band &b, const float *xs, const float *ys, int n, const RibbonParams &rp)
{
    float total = 0;
    float seglen[24];
    for (int i = 0; i + 1 < n; i++) {
        float dx = xs[i + 1] - xs[i], dy = ys[i + 1] - ys[i];
        seglen[i] = sqrtf(dx * dx + dy * dy);
        total += seglen[i];
    }
    if (total < 0.5f) return;
    float acc = 0;
    const float inv_sc = 1 / f.v.sc;
    for (int i = 0; i + 1 < n; i++) {
        float ax = xs[i], ay = ys[i], bx = xs[i + 1], by = ys[i + 1];
        float L = seglen[i];
        float s0 = acc / total, s1 = (acc + L) / total;
        acc += L;
        if (L < 0.01f) continue;
        float nx = -(by - ay) / L, ny = (bx - ax) / L;   // the normal
        // width at both ends (px)
        auto wid = [&](float s) {
            float w = mixf(rp.w0, rp.w1, s);
            if (rp.sh == SH_FERN) w = rp.w0 * sinf(clampf(s, 0, 1) * 3.14159f) * (1.1f - s * 0.4f) + 0.3f;
            if (rp.sh == SH_SAG) w = rp.w0 * (1 - s * 0.85f);
            if (rp.sh == SH_VALLIS && s > 0.9f) w *= 1 - (s - 0.9f) * 6;
            return w < 0.35f ? 0.35f : w;
        };
        float wa = wid(s0), wb = wid(s1);
        // the quad's bounding rows
        float qy0 = fminf(ay, by) - fmaxf(wa, wb) - 1, qy1 = fmaxf(ay, by) + fmaxf(wa, wb) + 1;
        int ry0 = (int)floorf(qy0), ry1 = (int)ceilf(qy1);
        if (ry0 < b.y0) ry0 = b.y0;
        if (ry1 > b.y1) ry1 = b.y1;
        if (ry0 >= ry1) continue;
        float qx0 = fminf(ax, bx) - fmaxf(wa, wb) - 1, qx1 = fmaxf(ax, bx) + fmaxf(wa, wb) + 1;
        int rx0 = (int)floorf(qx0), rx1 = (int)ceilf(qx1);
        if (rx0 < 0) rx0 = 0;
        if (rx1 > b.W - 1) rx1 = b.W - 1;
        const float invLL = 1 / (L * L), dxs = bx - ax, dys = by - ay;
        for (int y = ry0; y < ry1; y++) {
            float py = y + 0.5f - ay;
            // only the columns this segment can touch on this row
            int cx0 = rx0, cx1 = rx1;
            if (fabsf(dys) > 0.5f) {
                float tt = py / dys, xc = ax + dxs * tt;
                float span = (fmaxf(wa, wb) + 1.5f) * L / fabsf(dys) + 1;
                if (xc - span > cx0) cx0 = (int)(xc - span);
                if (xc + span < cx1) cx1 = (int)(xc + span);
            }
            for (int x = cx0; x <= cx1; x++) {
                float px = x + 0.5f - ax;
                float along = (px * dxs + py * dys) * invLL;   // 0..1 on this segment
                if (along < -0.02f || along > 1.02f) continue;
                along = clampf(along, 0, 1);
                float across = px * nx + py * ny;
                float w = mixf(wa, wb, along);
                float d = w - fabsf(across);
                if (d <= -0.5f) continue;
                float cov = d >= 0.5f ? 1 : d + 0.5f;
                float s = mixf(s0, s1, along);
                float ac = across * (1 / w);   // -1..1 (one divide: w varies per pixel)
                RGB col = {0, 0, 0};
                float alpha = 1;
                switch (rp.sh) {
                    case SH_VALLIS: {
                        float vein = fabsf(ac) < 0.12f ? 0.12f : 0;
                        float lite = 0.55f + 0.35f * (1 - ac * ac) + vein;
                        RGB base = mixc(RGB{40, 120, 50}, RGB{150, 190, 70}, clampf(s * 1.1f - 0.1f, 0, 1));
                        col = {(uint8_t)clampf(base.r * lite, 0, 255), (uint8_t)clampf(base.g * lite, 0, 255), (uint8_t)clampf(base.b * lite, 0, 255)};
                        alpha = 0.82f;
                        break;
                    }
                    case SH_STEM: col = mixc(RGB{50, 110, 50}, RGB{90, 150, 70}, 1 - fabsf(ac)); break;
                    case SH_FERN: {
                        float vein = fabsf(ac) < 0.1f ? 0.25f : (((int)(s * 18 + fabsf(ac) * 6)) % 3 == 0 ? 0.08f : 0);
                        float lite = 0.5f + 0.4f * (1 - ac * ac) + vein;
                        col = {(uint8_t)(30 * lite), (uint8_t)clampf(110 * lite, 0, 255), (uint8_t)(48 * lite)};
                        break;
                    }
                    case SH_SAG: {
                        float lite = 0.6f + 0.4f * (1 - ac * ac);
                        RGB base = mixc(RGB{50, 130, 40}, RGB{140, 200, 80}, s);
                        col = {(uint8_t)(base.r * lite), (uint8_t)(base.g * lite), (uint8_t)(base.b * lite)};
                        break;
                    }
                    case SH_WOOD: {
                        // bark: grooves along the branch, darker underneath
                        int along_px = (int)(s * total * 0.6f);
                        int gr = noise((int)(ac * 6 + 20), along_px / 3 + (int)(rp.seed & 31));
                        float groove = ((int)(ac * 5 + gr * 0.04f) & 1) ? 0.85f : 1.0f;
                        float lite = (0.45f + 0.55f * (1 - (ac + 0.3f) * (ac + 0.3f) * 0.6f)) * groove;
                        float knot = noise(along_px + 5, (int)(ac * 4) + 40) > 200 ? 0.7f : 1.0f;
                        col = {(uint8_t)clampf(108 * lite * knot, 0, 255), (uint8_t)clampf(74 * lite * knot, 0, 255), (uint8_t)clampf(46 * lite * knot, 0, 255)};
                        break;
                    }
                    case SH_ROOT: col = {200, 210, 190}; alpha = 0.45f * (1 - s * 0.6f); break;
                }
                // light from above, caustics on the lit side, haze with distance
                float wx = f.v.ox + x * inv_sc, wy = f.v.oy + y * inv_sc;
                float lit = rp.light;
                if (rp.sh != SH_ROOT && ac < 0.3f) lit += caus(f, wx, wy) * (1 / 255.0f) * 0.5f * (0.3f - ac);
                int r = (int)(col.r * lit), g = (int)(col.g * lit), bl = (int)(col.b * lit);
                r = (int)mixf(r, rp.fog.r, rp.depthfade); g = (int)mixf(g, rp.fog.g, rp.depthfade); bl = (int)mixf(bl, rp.fog.b, rp.depthfade);
                int a = (int)(alpha * cov * 32);
                b.put(x, y, pk(r, g, bl), a > 32 ? 32 : a);
            }
        }
    }
}

// ---------------------------------------------------------------- stones
AQ_HOT static void rock_draw(const AqFrame &f, const Band &b, const Rock &r)
{
    const AqView &v = f.v;
    // the outline in screen space
    float xs[12], ys[12];
    for (int i = 0; i < r.n; i++) { xs[i] = (r.px[i] - v.ox) * v.sc; ys[i] = (r.py[i] - v.oy) * v.sc; }
    float top = 1e9f, bot = (r.y - v.oy) * v.sc;
    for (int i = 0; i < r.n; i++) top = fminf(top, ys[i]);
    int y0 = (int)floorf(top), y1 = (int)ceilf(bot);
    if (y0 < b.y0) y0 = b.y0;
    if (y1 > b.y1) y1 = b.y1;
    float cx = (r.x - v.ox) * v.sc, rw = r.w * 0.5f * v.sc, rh = r.h * v.sc;
    const float inv_sc = 1 / v.sc, irw = 1 / (rw + 0.1f), irh = 1 / (rh + 0.1f);
    for (int y = y0; y < y1; y++) {
        float fy = y + 0.5f;
        // the span: crossings of the outline (a lumpy dome: one span)
        float xl = 1e9f, xr = -1e9f;
        for (int i = 0; i + 1 < r.n; i++) {
            float ya = ys[i], yb = ys[i + 1];
            if ((fy < ya) == (fy < yb)) continue;
            float x = xs[i] + (xs[i + 1] - xs[i]) * (fy - ya) / (yb - ya);
            xl = fminf(xl, x); xr = fmaxf(xr, x);
        }
        if (xl > xr) { xl = xs[0]; xr = xs[r.n - 1]; if (fy < top) continue; }
        for (int x = (int)floorf(xl); x <= (int)ceilf(xr); x++) {
            float cov = 1;
            if (x < xl) cov = 1 - (xl - x);
            if (x > xr) cov = 1 - (x - xr);
            if (cov <= 0) continue;
            float wx = v.ox + x * inv_sc, wy = v.oy + y * inv_sc;
            float nx = (x + 0.5f - cx) * irw, ny = (fy - (bot - rh * 0.2f)) * irh;
            float lite = 0.55f + 0.45f * clampf(-ny * 0.9f - nx * 0.25f, 0, 1);
            int n1 = noise((int)(wx * 0.8f) + (r.seed & 63), (int)(wy * 0.8f)), n2 = noise((int)(wx * 2.5f), (int)(wy * 2.5f) + 9);
            float tex = 0.8f + n1 * 0.0012f + (n2 > 190 ? 0.15f : 0) - (n2 < 50 ? 0.15f : 0);
            float base = 112 * lite * tex;
            int c = caus(f, wx, wy);
            float lc = c * (1 / 255.0f) * clampf(-ny, 0, 1) * 90;
            uint16_t col = pk((int)(base * 0.92f + lc), (int)(base * 0.98f + lc), (int)(base * 1.06f + lc * 0.9f));
            b.put(x, y, col, (int)(cov * 32));
        }
    }
}

// ---------------------------------------------------------------- creatures
AQ_HOT static float prof(const Spec &s, float u)   // u 0 tail base .. 1 snout
{
    float x = u * 8;
    int i = (int)x;
    if (i < 0) return s.prof[0];
    if (i >= 8) return s.prof[8];
    return mixf(s.prof[i], s.prof[i + 1], x - i);
}

struct FishPx {
    float cx, cy, scale, cosr, sinr, tf, phase, beat, fog, light;
    RGB fogc;
    uint8_t seed, sp, sleep;
};

AQ_HOT static void fish_draw(const AqFrame &f, const Band &b, const aq_cr_t &c)
{
    const Spec &S = SPEC[c.sp];
    const AqView &v = f.v;
    float depth = c.z / 255.0f;
    float size = 0.88f + (c.seed & 15) * 0.016f;
    float scale = v.sc * (1 - depth * 0.3f) * size;
    float Lp = S.L * scale;                              // body length in px
    float cx = (c.x - v.ox) * v.sc, cy = (c.y - v.oy) * v.sc;
    float tf = c.turn / 127.0f;
    if (fabsf(tf) < 0.14f) tf = tf < 0 ? -0.14f : 0.14f;
    float pr = -c.pitch * 2 * 0.0174533f;   // pitch > 0 is nose up
    if (tf < 0) pr = -pr;
    float cr = aq_cos(pr), sr = aq_sin(pr);
    float pmax = 0;
    for (int k = 0; k < 9; k++) pmax = fmaxf(pmax, S.prof[k]);
    float hh = Lp * (pmax * fmaxf(S.top_f, S.bot_f) + fmaxf(fmaxf(S.dh, S.ah), S.th) + 0.1f);
    if (c.sp == SP_GOURAMI) hh += Lp * 0.45f;
    float ext0 = Lp * (0.5f + S.tl + 0.08f) * fabsf(tf) + Lp * 0.12f;
    float ext = ext0 * cr + hh * fabsf(sr), hext = hh * cr + ext0 * fabsf(sr);
    int y0 = (int)floorf(cy - hext), y1 = (int)ceilf(cy + hext);
    if (y0 < b.y0) y0 = b.y0;
    if (y1 > b.y1) y1 = b.y1;
    if (y0 >= y1) return;
    int x0 = (int)floorf(cx - ext), x1 = (int)ceilf(cx + ext);
    if (x0 < 0) x0 = 0;
    if (x1 > b.W - 1) x1 = b.W - 1;
    float inv = 1 / Lp, inv_tf = 1 / tf;
    float phase = c.phase / 255.0f * 6.2831853f, beat = c.beat / 255.0f;
    RGB fogc = water(c.y);
    float fog = depth * 0.5f;
    float light = f.light;
    bool sleep = c.flags & CF_SLEEP;
    // the neon's stripe fades at night
    float glow = sleep ? 0.35f : 1.0f;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float dx = (x + 0.5f - cx) * inv, dy = (y + 0.5f - cy) * inv;
            float lx = dx * cr + dy * sr, ly = -dx * sr + dy * cr;
            float u = lx * inv_tf;                      // along the body: -0.5 tail base .. +0.5 snout
            float s = u + 0.5f;
            if (s < -S.tl - 0.02f || s > 1.03f) continue;
            float sw = 1 - clampf(s, 0, 1);
            float off = beat * 0.07f * sw * sw * fsin(phase - s * 5.0f + 62.83f) + (s < 0 ? beat * 0.07f * fsin(phase + 0.5f) * (1 - s * 2) : 0);
            float vv = ly - off;
            RGB col = {0, 0, 0};
            float a = 0;
            if (s >= 0) {
                float h = prof(S, s);
                float ht = h * S.top_f, hb = h * S.bot_f;
                float d = vv < 0 ? ht + vv : hb - vv;   // distance inside the body edge (body lengths)
                if (d > -1.2f * inv) {
                    float tv = vv * (vv < 0 ? 1 / ht : 1 / hb);   // -1 back .. +1 belly
                    float m = clampf((tv + 1) * 0.5f, 0, 1);
                    m = m * m * (3 - 2 * m);
                    col = mixc(S.back, S.belly, m);
                    switch (S.pattern) {
                        case 1:   // neon
                            if (tv > -0.55f && tv < -0.05f && s > 0.12f && s < 0.9f) {
                                float sh = 0.75f + 0.25f * fsin(s * 9 + f.t * 2.2f + c.x * 0.01f);
                                col = mixc(col, RGB{(uint8_t)(S.acc.r * sh), (uint8_t)(S.acc.g * sh), (uint8_t)(S.acc.b * sh)}, glow);
                            } else if (tv >= -0.05f && s < 0.55f && tv < 0.85f) col = mixc(col, S.acc2, 0.85f * (0.6f + 0.4f * glow));
                            break;
                        case 2: {   // guppy: a few bright spots
                            int nn = noise((int)(s * 14) + c.seed, (int)(tv * 4) + 7);
                            if (s < 0.4f && nn > 160) col = mixc(col, S.fin, 0.8f);
                            if (s < 0.45f && s > 0.1f && tv < 0 && nn < 70) col = mixc(col, S.acc, 0.7f);
                            break;
                        }
                        case 3: {   // angel: dark bars
                            float bar = s * 4.2f + 0.2f; bar -= (int)bar;
                            if (bar < 0.16f && s > 0.18f) col = mixc(col, S.acc, 0.85f);
                            if (s > 0.83f && tv < 0) col = mixc(col, S.acc2, 0.3f);
                            break;
                        }
                        case 4: {   // cory spots
                            int nn = noise((int)(s * 22) + c.seed * 3, (int)(tv * 6) + 30);
                            if (nn > 170 && tv < 0.4f) col = mixc(col, S.acc, 0.7f);
                            break;
                        }
                        case 5: {   // pleco: pale spots on dark
                            int nn = noise((int)(s * 26) + 3, (int)(tv * 7) + 50);
                            if (nn > 180) col = mixc(col, S.acc, 0.5f);
                            break;
                        }
                        case 6: {   // gourami: blue bars across red
                            float bar = s * 9 + tv * 0.6f + 2; bar -= (int)bar;
                            if (bar < 0.35f && s > 0.1f && s < 0.88f) col = mixc(col, S.acc, 0.75f);
                            break;
                        }
                    }
                    // round body shading, a sheen along the back
                    float lite = 0.62f + 0.42f * (1 - tv * tv) - (tv > 0.5f ? (tv - 0.5f) * 0.3f : 0);
                    if (tv > -0.75f && tv < -0.45f) lite += 0.18f;
                    // the eye
                    float ex = (s - 0.85f) * 1.0f, ey = vv + ht * 0.3f;
                    float er = 0.052f + h * 0.08f;
                    float e2 = (ex * ex + ey * ey) * (1 / (er * er));
                    if (e2 < 1) {
                        if (e2 < 0.45f) col = RGB{12, 12, 16};
                        else col = c.sp == SP_NEON ? RGB{60, 180, 220} : RGB{190, 170, 120};
                        float gx = ex + er * 0.3f, gy = ey + er * 0.3f;
                        if ((gx * gx + gy * gy) < er * er * 0.06f) col = RGB{255, 255, 255};
                        lite = 1;
                    }
                    // the gill cover's edge
                    if (fabsf(s - 0.74f - tv * tv * 0.04f) < 0.012f && tv > -0.7f && tv < 0.7f) lite *= 0.8f;
                    col = {(uint8_t)clampf(col.r * lite * light, 0, 255), (uint8_t)clampf(col.g * lite * light, 0, 255), (uint8_t)clampf(col.b * lite * light, 0, 255)};
                    a = clampf(d * Lp + 0.5f, 0, 1);
                }
                // fins over the back and belly
                if (a < 0.99f) {
                    float fin = 0;
                    if (s > S.d0 && s < S.d1 && vv < -ht) {
                        float t = (s - S.d0) / (S.d1 - S.d0);
                        float fh = S.dh * (c.sp == SP_ANGEL ? (1 - t) * 1.1f + 0.05f : fsin(t * 3.14159f));
                        if (-vv - ht < fh) fin = 0.5f;
                    }
                    if (s > S.a0 && s < S.a1 && vv > hb) {
                        float t = (s - S.a0) / (S.a1 - S.a0);
                        float fh = S.ah * (c.sp == SP_ANGEL ? (1 - t) * 1.1f + 0.05f : fsin(t * 3.14159f));
                        if (vv - hb < fh) fin = 0.45f;
                    }
                    if (c.sp == SP_GOURAMI && s > 0.6f && s < 0.66f && vv > hb && vv < hb + 0.45f) fin = 0.6f;   // thread fins
                    if (c.sp == SP_CORY && s > 0.96f && vv > -0.02f && vv < 0.06f) fin = 0.7f;                    // barbels
                    if (fin > 0 && a < fin) {
                        RGB fc = S.fin;
                        if (c.sp == SP_GUPPY_M) fc = (c.seed & 1) ? RGB{70, 130, 255} : RGB{255, 130, 40};
                        col = {(uint8_t)(fc.r * light), (uint8_t)(fc.g * light), (uint8_t)(fc.b * light)};
                        a = fin;
                    }
                }
            } else {
                // the tail
                float t = -s / S.tl;   // 0 at the base .. 1 at the tip
                float outer, inner = 0;
                switch (S.tail) {
                    case 0: outer = S.th * (0.25f + 0.75f * t); inner = t > 0.35f ? S.th * 0.85f * (t - 0.35f) * 1.4f : 0; break;
                    case 1: outer = S.th * (0.15f + 0.95f * (t * (2.2f - 1.2f * t))); break;
                    case 2: outer = S.th * (0.3f + 0.7f * fsin(t * 2.6f)); break;
                    default: outer = S.th * (0.3f + 0.9f * t); inner = t > 0.25f ? S.th * 0.7f * (t - 0.25f) : 0; break;
                }
                float av = fabsf(vv);
                if (av < outer && av >= inner) {
                    RGB fc = S.fin;
                    if (c.sp == SP_GUPPY_M) {
                        fc = (c.seed & 1) ? RGB{70, 130, 255} : RGB{255, 130, 40};
                        int nn = noise((int)(t * 12) + c.seed * 5, (int)(vv * 30) + 60);
                        if (nn > 175) fc = RGB{20, 20, 30};
                        if (nn < 60) fc = mixc(fc, RGB{255, 240, 200}, 0.5f);
                    }
                    if (c.sp == SP_NEON && t < 0.3f) fc = mixc(fc, S.acc2, 0.6f);
                    float ray = ((int)((vv / (outer + 0.001f)) * 7 + 8) & 1) ? 0.9f : 1.0f;
                    col = {(uint8_t)(fc.r * light * ray), (uint8_t)(fc.g * light * ray), (uint8_t)(fc.b * light * ray)};
                    float edge = (outer - av) * Lp;
                    a = clampf(edge + 0.3f, 0, 1) * (c.sp == SP_GUPPY_M ? 0.85f : 0.55f) * (1 - t * 0.3f);
                }
            }
            if (a <= 0.02f) continue;
            col = mixc(col, fogc, fog);
            b.put(x, y, pk(col.r, col.g, col.b), (int)(a * 32));
        }
    }
}

AQ_HOT static void shrimp_draw(const AqFrame &f, const Band &b, const aq_cr_t &c)
{
    const AqView &v = f.v;
    float depth = c.z / 255.0f;
    float sc = v.sc * (1 - depth * 0.3f) * (0.85f + (c.seed & 7) * 0.04f);
    float L = SPEC[SP_SHRIMP].L * sc;
    float cx = (c.x - v.ox) * v.sc, cy = (c.y - v.oy) * v.sc;
    if (cy + L < b.y0 || cy - L > b.y1) return;
    float dir = c.turn >= 0 ? 1 : -1;
    float lt = f.light;
    RGB fog = water(c.y);
    auto tone = [&](RGB k, float m) { RGB o = mixc(RGB{(uint8_t)(k.r * lt * m), (uint8_t)(k.g * lt * m), (uint8_t)(k.b * lt * m)}, fog, depth * 0.5f); return pk(o.r, o.g, o.b); };
    RGB body = (c.seed & 3) == 0 ? RGB{90, 160, 210} : RGB{205, 45, 55};   // a blue dream among the cherries
    // the body: a hunched arc of segments, head forward
    float px[7], py[7];
    for (int k = 0; k < 7; k++) {
        float t = k / 6.0f;                      // 0 head .. 1 tail
        float ang = -0.2f + t * 1.6f;            // curls down at the tail
        px[k] = cx + dir * (0.45f - t * 0.75f) * L;
        py[k] = cy - aq_sin(ang) * 0.12f * L + t * t * 0.18f * L;
    }
    // legs, flickering as it walks
    for (int k = 0; k < 5; k++) {
        float t = 0.15f + k * 0.11f;
        int i = (int)(t * 6);
        float lx = px[i], ly = py[i] + 0.08f * L;
        float kick = aq_sin(c.phase / 255.0f * 6.28f * 2 + k * 1.3f) * 0.06f * L;
        line(b, lx, ly, lx + kick, ly + 0.14f * L, tone(body, 0.7f), 18);
    }
    for (int k = 6; k >= 0; k--) {
        float t = k / 6.0f;
        float r = (0.13f - t * 0.07f) * L;
        disc(b, px[k], py[k], r, tone(body, 0.8f + 0.3f * (1 - t)), 26);
        disc(b, px[k] - 0.02f * L * dir, py[k] - r * 0.35f, r * 0.45f, tone(body, 1.25f), 14);   // the shine
    }
    // tail fan
    disc(b, px[6] - dir * 0.06f * L, py[6] + 0.05f * L, 0.07f * L, tone(body, 0.9f), 18);
    // eye, antennae
    disc(b, px[0] + dir * 0.06f * L, py[0] - 0.03f * L, fmaxf(0.6f, 0.035f * L), pk(10, 10, 10), 32);
    float wav = aq_sin(f.t * 3 + c.seed) * 0.08f * L;
    line(b, px[0] + dir * 0.08f * L, py[0] - 0.02f * L, px[0] + dir * 0.75f * L, py[0] - 0.45f * L + wav, tone(body, 0.9f), 14);
    line(b, px[0] + dir * 0.08f * L, py[0], px[0] + dir * 0.6f * L, py[0] - 0.15f * L - wav, tone(body, 0.9f), 12);
}

AQ_HOT static void snail_draw(const AqFrame &f, const Band &b, const aq_cr_t &c)
{
    const AqView &v = f.v;
    float sc = v.sc * (0.85f + (c.seed & 7) * 0.05f);
    float R = SPEC[SP_SNAIL].L * 0.5f * sc;
    float cx = (c.x - v.ox) * v.sc, cy = (c.y - v.oy) * v.sc;
    if (cy + R * 2 < b.y0 || cy - R * 2 > b.y1) return;
    float dir = c.turn >= 0 ? 1 : -1;
    float lt = f.light;
    // the foot, then the shell over it
    for (int k = 0; k < 6; k++) disc(b, cx + dir * (k * 0.25f - 0.3f) * R, cy + R * 0.85f, R * 0.33f, pk((int)(140 * lt), (int)(130 * lt), (int)(118 * lt)), 26);
    line(b, cx + dir * 1.1f * R, cy + R * 0.7f, cx + dir * 1.45f * R, cy + R * 0.15f, pk((int)(150 * lt), (int)(140 * lt), (int)(128 * lt)), 26, 1.3f);
    bool horn = c.seed & 1;   // a ramshorn (red) or a nerite (striped olive)
    int y0 = (int)floorf(cy - R - 1), y1 = (int)ceilf(cy + R + 1);
    if (y0 < b.y0) y0 = b.y0;
    if (y1 > b.y1) y1 = b.y1;
    for (int y = y0; y < y1; y++)
        for (int x = (int)(cx - R - 1); x <= (int)(cx + R + 1); x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float rr = sqrtf(dx * dx + dy * dy);
            if (rr > R + 0.5f) continue;
            float a = atan2f(dy, dx * dir) / 6.2831853f;
            float sp = a + logf(rr / R + 0.05f) * 1.6f;
            float band = sp - floorf(sp);
            RGB k = horn ? (band < 0.5f ? RGB{170, 70, 50} : RGB{120, 40, 30}) : (band < 0.25f ? RGB{40, 36, 20} : RGB{150, 140, 70});
            float lite = (0.65f + 0.5f * clampf(-dy / R, 0, 1)) * lt;
            if (rr > R * 0.88f) lite *= 0.75f;
            float cov = clampf(R + 0.5f - rr, 0, 1);
            b.put(x, y, pk((int)(k.r * lite), (int)(k.g * lite), (int)(k.b * lite)), (int)(cov * 32));
        }
}

// ---------------------------------------------------------------- plants
AQ_HOT static void plant_draw(const AqFrame &f, const Band &b, const Plant &p, int idx)
{
    const PPts &pp = f.pp[idx];
    if (pp.n < 2 || pp.y1 < b.y0 || pp.y0 >= b.y1) return;
    const float *xs = f.px + pp.first, *ys = f.py + pp.first;
    float depth = p.z / 255.0f;
    float sc = f.v.sc;
    RibbonParams rp;
    rp.seed = p.seed;
    rp.depthfade = depth * 0.42f;
    rp.fog = water(p.y - p.height * 0.5f);
    rp.light = f.light * (0.85f + 0.3f * (1 - depth));
    switch (p.kind) {
        case PK_VALLIS:
            rp.sh = SH_VALLIS; rp.w0 = rp.w1 = p.width * 0.5f * sc;
            ribbon_draw(f, b, xs, ys, pp.n, rp);
            break;
        case PK_SAG:
            rp.sh = SH_SAG; rp.w0 = p.width * 0.5f * sc; rp.w1 = rp.w0 * 0.2f;
            ribbon_draw(f, b, xs, ys, pp.n, rp);
            break;
        case PK_FERN:
            rp.sh = SH_FERN; rp.w0 = p.width * 0.5f * sc; rp.w1 = 0;
            ribbon_draw(f, b, xs, ys, pp.n, rp);
            break;
        case PK_FROGBIT: {
            // roots hang below the leaf at the surface
            rp.sh = SH_ROOT; rp.w0 = rp.w1 = fmaxf(0.45f, 0.5f * sc);
            ribbon_draw(f, b, xs, ys, pp.n, rp);
            // more roots, fanned out
            for (int r = 1; r < 3; r++) {
                float ox = (r * 2 - 3) * p.width * 0.3f * sc;
                float tx[8], ty[8];
                for (int i = 0; i < pp.n; i++) { tx[i] = xs[i] + ox * (i / (float)pp.n) * 1.5f + ox * 0.3f; ty[i] = ys[0] + (ys[i] - ys[0]) * (0.6f + r * 0.12f); }
                ribbon_draw(f, b, tx, ty, pp.n, rp);
            }
            // the leaf, edge-on at the surface: a dark lens with a lit rim
            float cx = xs[0], cy = ys[0], w = p.width * sc;
            for (int y = (int)(cy - w * 0.3f); y <= (int)(cy + w * 0.35f); y++)
                for (int x = (int)(cx - w); x <= (int)(cx + w); x++) {
                    float dx = (x + 0.5f - cx) / w, dy = (y + 0.5f - cy) / (w * 0.28f);
                    float d = dx * dx + dy * dy;
                    if (d > 1) continue;
                    float lt = f.light;
                    uint16_t col = dy < -0.4f ? pk((int)(120 * lt), (int)(200 * lt), (int)(90 * lt)) : pk((int)(30 * lt), (int)(80 * lt), (int)(30 * lt));
                    b.put(x, y, col, d > 0.8f ? 18 : 30);
                }
            break;
        }
        case PK_CABOMBA:
        case PK_LUDWIGIA:
        case PK_ROTALA: {
            rp.sh = SH_STEM; rp.w0 = rp.w1 = fmaxf(0.55f, 0.9f * sc);
            ribbon_draw(f, b, xs, ys, pp.n, rp);
            float lt = f.light * (0.85f + 0.3f * (1 - depth));
            for (int i = 1; i < pp.n; i++) {
                float nx = xs[i], ny = ys[i];
                float t = i / (float)(pp.n - 1);
                float reach = p.width * sc * 1.2f + 2;
                if (ny < b.y0 - reach || ny > b.y1 + reach) continue;
                if (p.kind == PK_CABOMBA) {
                    // a whorl of fine forked leaves
                    for (int k = 0; k < 6; k++) {
                        float a = k * 1.047f + i * 0.5f + aq_sin(f.t * 0.7f + i) * 0.1f;
                        float r = p.width * sc * (0.9f - t * 0.3f);
                        float ex = nx + aq_cos(a) * r, ey = ny + aq_sin(a) * r * 0.45f - r * 0.15f;
                        uint16_t col = pk((int)(70 * lt), (int)(170 * lt), (int)(70 * lt));
                        line(b, nx, ny, ex, ey, col, 20);
                        line(b, ex, ey, ex + aq_cos(a + 0.5f) * r * 0.3f, ey + aq_sin(a + 0.5f) * r * 0.15f, col, 16);
                        line(b, ex, ey, ex + aq_cos(a - 0.5f) * r * 0.3f, ey + aq_sin(a - 0.5f) * r * 0.15f, col, 16);
                    }
                } else {
                    // paired leaves; red toward the light
                    bool lud = p.kind == PK_LUDWIGIA;
                    RGB lc = mixc(lud ? RGB{70, 110, 40} : RGB{90, 140, 60}, lud ? RGB{200, 60, 50} : RGB{240, 110, 130}, clampf(t * 1.2f - 0.1f, 0, 1));
                    float lw = p.width * sc * (lud ? 0.9f : 0.6f) * (1 - t * 0.35f);
                    for (int side = -1; side <= 1; side += 2) {
                        float a = side * (0.9f + 0.2f * aq_sin(i * 1.7f)) - 1.5707963f * 0.3f;
                        float ex = nx + aq_cos(a) * lw * side * side, ey = ny - fabsf(aq_sin(a)) * lw * 0.35f;
                        float mx = (nx + ex) * 0.5f, my = (ny + ey) * 0.5f;
                        float rx = lw * 0.55f, ry = lw * (lud ? 0.28f : 0.18f);
                        const float ca = aq_cos(a), sa = aq_sin(a) * side, irx = 1 / rx, iry = 1 / ry;
                        int ly0 = (int)(my - rx), ly1 = (int)(my + rx);
                        if (ly0 < b.y0) ly0 = b.y0;
                        if (ly1 >= b.y1) ly1 = b.y1 - 1;
                        for (int y = ly0; y <= ly1; y++)
                            for (int x = (int)(mx - rx); x <= (int)(mx + rx); x++) {
                                float dx = x + 0.5f - mx, dy = y + 0.5f - my;
                                float u = (dx * ca + dy * sa) * irx, w = (-dx * sa + dy * ca) * iry;
                                float d = u * u + w * w;
                                if (d > 1) continue;
                                float lite = (0.7f + 0.3f * (1 - d)) * lt;
                                b.put(x, y, pk((int)(lc.r * lite), (int)(lc.g * lite), (int)(lc.b * lite)), d > 0.75f ? 20 : 30);
                            }
                    }
                }
            }
            break;
        }
        case PK_MOSS: {
            float cx = xs[0], cy = ys[0], r = p.height * sc;
            for (int y = (int)(cy - r); y <= (int)(cy + r * 0.6f); y++)
                for (int x = (int)(cx - r * 1.4f); x <= (int)(cx + r * 1.4f); x++) {
                    if (y < b.y0 || y >= b.y1) continue;
                    float dx = (x + 0.5f - cx) / (r * 1.4f), dy = (y + 0.5f - cy) / r;
                    float d = dx * dx + dy * dy;
                    int nn = noise(x * 3 + (p.seed & 31), y * 3);
                    if (d > 0.6f + nn * 0.002f) continue;
                    float lt = f.light * (0.6f + nn * 0.0025f) * (dy < 0 ? 1.1f : 0.8f);
                    b.put(x, y, pk((int)(40 * lt), (int)(120 * lt), (int)(40 * lt)), 26);
                }
            break;
        }
    }
}

// ---------------------------------------------------------------- frame setup
void aq_prepare(AqFrame &f, const AqCache &c, const Scene &s, const aq_state_t &st, float t)
{
    f.sc = &s;
    f.v = c.v;
    f.st = &st;
    f.t = t;
    const AqView &v = f.v;
    // daylight and its colour: dawn and dusk warm, night a dim blue moonlight
    f.light = 0.42f + 0.58f * (st.light / 255.0f);   // night keeps a moonlit glow
    float day = st.daytime / 65536.0f;   // 0 = midnight
    float warm = clampf(1 - fabsf(day - 0.31f) / 0.04f, 0, 1) + clampf(1 - fabsf(day - 0.81f) / 0.04f, 0, 1);
    float night = 1 - st.light / 255.0f;
    float kr = f.light * (1 + warm * 0.25f) * (1 - night * 0.45f), kg = f.light * (1 + warm * 0.05f) * (1 - night * 0.15f), kb = f.light * (1 - warm * 0.15f) * (1 + night * 0.55f);
    for (int i = 0; i < 32; i++) {
        f.lut_r[i] = (uint8_t)clampf(i * kr + 0.5f, 0, 31);
        f.lut_b[i] = (uint8_t)clampf(i * kb + 0.5f, 0, 31);
    }
    for (int i = 0; i < 64; i++) f.lut_g[i] = (uint8_t)clampf(i * kg + 0.5f, 0, 63);
    f.cx_t = t * 9; f.cy_t = t * 6;
    for (int i = 0; i < 1024; i++) {
        float p = (float)i;
        float ray = fmaxf(0, sinf(p * 0.021f + t * 0.13f)) * fmaxf(0, sinf(p * 0.0063f - t * 0.05f + 1));
        ray += 0.6f * fmaxf(0, sinf(p * 0.047f - t * 0.21f + 2)) * fmaxf(0, sinf(p * 0.009f + 3));
        float v = ray * ray * 40;
        f.ray[i] = (uint8_t)(v > 255 ? 255 : v);
    }
    for (int x = 0; x < v.W && x < 320; x++) f.floor_px[x] = (int16_t)((aq_floor(s.gap, v.ox + x / v.sc) - v.oy) * v.sc);
    // the surface, the plankton and the bubbles: once a frame
    f.surf_min = 32000; f.surf_max = -32000;
    if (v.top)
        for (int x = 0; x < v.W && x < 320; x++) {
            float wx = v.ox + x / v.sc;
            float sy = AQ_SURFACE + 1.2f * sinf(wx * 0.05f + t * 1.3f) + 0.8f * sinf(wx * 0.13f - t * 2.1f);
            int Y = (int)((sy - v.oy) * v.sc);
            f.surf_px[x] = (int16_t)Y;
            if (Y < f.surf_min) f.surf_min = Y;
            if (Y > f.surf_max) f.surf_max = Y;
        }
    for (int i = 0; i < AQ_MAX_PLANKTON; i++) {
        float x, y, z;
        aq_plankton(s, i, t, &x, &y, &z);
        f.pl_x[i] = (x - v.ox) * v.sc; f.pl_y[i] = (y - v.oy) * v.sc; f.pl_z[i] = z;
    }
    f.nbu = 0;
    for (int k = 0; k < AQ_BUBBLE_STREAMS; k++)
        for (int i = 0; i < aq_bubbles_per_stream() && f.nbu < AQ_BUBBLE_STREAMS * 40; i++) {
            float x, y, r;
            if (!aq_bubble(s, k, i, t, &x, &y, &r)) continue;
            float X = (x - v.ox) * v.sc, Y = (y - v.oy) * v.sc, R = r * v.sc;
            if (Y + R < 0 || Y - R >= v.H || X + R < 0 || X - R >= v.W) continue;
            f.bu_x[f.nbu] = X; f.bu_y[f.nbu] = Y; f.bu_r[f.nbu] = R; f.nbu++;
        }
    // plant shapes
    int np = 0;
    f.nd = 0;
    auto vis = [&](float y0, float y1) { return y1 >= 0 && y0 < v.H; };
    const float view_y0 = v.oy - 40, view_y1 = v.oy + v.H / v.sc + 40, view_x0 = v.ox - 120, view_x1 = v.ox + v.W / v.sc + 120;
    for (int i = 0; i < s.nplants; i++) {
        const Plant &p = s.plants[i];
        f.pp[i].n = 0;
        // can it reach this window at all? (the sand's carpet never reaches the CYD)
        float reach = p.height * 1.1f + p.width * 2 + 30;
        if (p.kind == PK_FROGBIT) { if (p.y - 20 > view_y1 || p.y + reach < view_y0) continue; }
        else if (p.y - reach > view_y1 || p.y + 30 < view_y0) continue;
        if (p.x + reach < view_x0 || p.x - reach > view_x1) continue;
        float xs[20], ys[20];
        int n = aq_plant_points(p, t, xs, ys, 20);
        PPts &pp = f.pp[i];
        pp.n = 0;
        if (np + n > AQ_MAX_PTS) continue;
        float mnx = 1e9f, mny = 1e9f, mxx = -1e9f, mxy = -1e9f;
        for (int k = 0; k < n; k++) {
            float X = (xs[k] - v.ox) * v.sc, Y = (ys[k] - v.oy) * v.sc;
            f.px[np + k] = X; f.py[np + k] = Y;
            mnx = fminf(mnx, X); mxx = fmaxf(mxx, X); mny = fminf(mny, Y); mxy = fmaxf(mxy, Y);
        }
        float pad = (p.width + (p.kind == PK_CABOMBA ? p.width : 0) + (p.kind == PK_MOSS ? p.height * 1.5f : 0)) * v.sc + 3;
        if (mxx + pad < 0 || mnx - pad >= v.W || !vis(mny - pad, mxy + pad)) continue;
        pp.first = (int16_t)np; pp.n = (int16_t)n;
        pp.x0 = (int16_t)(mnx - pad); pp.x1 = (int16_t)(mxx + pad); pp.y0 = (int16_t)(mny - pad); pp.y1 = (int16_t)(mxy + pad);
        np += n;
        if (f.nd < AQ_MAX_DRAW) f.d[f.nd++] = {0, p.z, (int16_t)i, pp.y0, pp.y1};
    }
    for (int i = 0; i < s.nwood && f.nd < AQ_MAX_DRAW; i++) f.d[f.nd++] = {1, s.wood[i].z, (int16_t)i, -32000, 32000};
    for (int i = 0; i < s.nrocks && f.nd < AQ_MAX_DRAW; i++) {
        const Rock &r = s.rocks[i];
        float y0 = (r.y - r.h * 1.3f - v.oy) * v.sc, y1 = (r.y - v.oy) * v.sc + 1;
        if (vis(y0, y1)) f.d[f.nd++] = {2, r.z, (int16_t)i, (int16_t)y0, (int16_t)y1};
    }
    for (int i = 0; i < st.ncr && f.nd < AQ_MAX_DRAW; i++) {
        const aq_cr_t &cr = st.cr[i];
        float r = (cr.sp == SP_ANGEL ? 90 : 60) * v.sc;
        float x = (cr.x - v.ox) * v.sc, y = (cr.y - v.oy) * v.sc;
        if (x + r < 0 || x - r >= v.W || !vis(y - r, y + r)) continue;
        f.d[f.nd++] = {3, cr.z, (int16_t)i, (int16_t)(y - r), (int16_t)(y + r)};
    }
    f.d[f.nd++] = {4, 128, 0, -32000, 32000};   // bubbles, plankton, food: mid-depth
    // far first
    for (int a = 1; a < f.nd; a++) {
        AqFrame::D k = f.d[a];
        int j = a - 1;
        while (j >= 0 && f.d[j].z < k.z) { f.d[j + 1] = f.d[j]; j--; }
        f.d[j + 1] = k;
    }
}

// ---------------------------------------------------------------- the band
AQ_HOT static void particles(const AqFrame &f, const Band &b)
{
    const AqView &v = f.v;
    const Scene &s = *f.sc;
    // plankton specks
    for (int i = 0; i < AQ_MAX_PLANKTON; i++) {
        float X = f.pl_x[i], Y = f.pl_y[i], z = f.pl_z[i];
        if (Y < b.y0 - 2 || Y >= b.y1 + 2 || X < -2 || X >= v.W + 2) continue;
        int a = (int)(10 + (1 - z) * 14);
        uint16_t col = pk((int)(210 * f.light), (int)(220 * f.light), (int)(200 * f.light));
        if (z < 0.3f) disc(b, X, Y, 0.9f * v.sc * 5, col, a);
        else b.put((int)X, (int)Y, col, a);
    }
    // bubbles
    for (int n = 0; n < f.nbu; n++) {
        float X = f.bu_x[n], Y = f.bu_y[n], R = f.bu_r[n];
        if (Y + R < b.y0 || Y - R >= b.y1) continue;
        int y0 = (int)(Y - R - 1), y1 = (int)(Y + R + 2);
        float invR = 1 / R;
        for (int yy = y0 < b.y0 ? b.y0 : y0; yy < y1 && yy < b.y1; yy++)
            for (int xx = (int)(X - R - 1); xx <= (int)(X + R + 1); xx++) {
                float dx = (xx + 0.5f - X) * invR, dy = (yy + 0.5f - Y) * invR;
                float d2 = dx * dx + dy * dy;
                if (d2 > 1.1f) continue;
                int a;
                uint16_t col;
                float hx = dx + 0.35f, hy = dy + 0.35f;
                if (hx * hx + hy * hy < 0.06f) { col = 0xFFFF; a = 28; }
                else if (d2 > 0.52f) { col = pk(200, 240, 255); a = d2 > 1.0f ? 6 : 18; }
                else { col = pk(170, 220, 240); a = 4; }
                b.put(xx, yy, col, a);
            }
    }
    (void)s;
    // food
    const aq_state_t &st = *f.st;
    for (int i = 0; i < st.nfood; i++) {
        float X = (st.food[i].x - v.ox) * v.sc, Y = (st.food[i].y - v.oy) * v.sc;
        if (Y < b.y0 - 3 || Y >= b.y1 + 3) continue;
        uint32_t h = aq_hash(i, 5);
        uint16_t col = (h & 1) ? pk((int)(220 * f.light), (int)(120 * f.light), (int)(40 * f.light)) : pk((int)(170 * f.light), (int)(130 * f.light), (int)(70 * f.light));
        float r = 0.9f + v.sc * 2.2f;
        disc(b, X, Y, r, col, 30);
    }
}

AQ_HOT void aq_band(const AqFrame &f, const AqCache &c, uint16_t *out, int y0, int y1, bool swap)
{
    const AqView &v = f.v;
    const Scene &s = *f.sc;
    Band b{out, v.W, y0, y1};
    STAGE_T0;
    // 1. the water and the soft far plants (1/4 size, smoothed), light shafts from the surface: integers only
    {
        const int bw = c.bw;
        int32_t rowc[3 * 84];          // this row of the soft background, 8.8 fixed (on the stack: each core its own)
        const float inv_sc = 1 / v.sc;
        for (int y = y0; y < y1; y++) {
            uint16_t *row = b.at(0, y);
            int gy = y * 64;                       // 1/256 of a low-res cell
            int j = gy >> 8, fy = gy & 255;
            if (j >= c.bh - 1) { j = c.bh - 2; fy = 255; }
            const uint8_t *r0 = c.bg + j * bw * 3, *r1 = r0 + bw * 3;
            for (int i = 0; i < bw * 3; i++) rowc[i] = (r0[i] * (256 - fy) + r1[i] * fy);   // 8.8
            float wy = v.oy + y * inv_sc;
            float depth_k = clampf(1 - (wy - AQ_SURFACE) / 520.0f, 0, 1);
            int dk = (int)(depth_k * depth_k * 256);
            int p0 = (int)(v.ox + (wy - AQ_SURFACE) * 0.42f);
            int pstep = (int)(inv_sc * 256);       // world units a pixel, 8.8
            int pacc = 0;
            const uint8_t *dith = BAYER + (y & 3) * 4;
            for (int i = 0, x = 0; i < bw - 1 && x < v.W; i++) {
                const int32_t *A = rowc + i * 3, *B = A + 3;
                for (int k = 0; k < 4 && x < v.W; k++, x++) {
                    int w2 = k * 64;   // across the cell, /256
                    int R = (A[0] * (256 - w2) + B[0] * w2) >> 16, G = (A[1] * (256 - w2) + B[1] * w2) >> 16, Bl = (A[2] * (256 - w2) + B[2] * w2) >> 16;
                    if (dk) {
                        int ray = (f.ray[(p0 + (pacc >> 8)) & 1023] * dk) >> 8;
                        R += (ray * 205) >> 8; G += ray; Bl += (ray * 230) >> 8;
                    }
                    pacc += pstep;
                    int d = dith[x & 3];
                    R += d >> 1; G += d >> 2; Bl += d >> 1;
                    row[x] = (uint16_t)((R > 255 ? 255 : R) >> 3 << 11 | (G > 255 ? 255 : G) >> 2 << 5 | (Bl > 255 ? 255 : Bl) >> 3);
                }
            }
        }
    }
    STAGE(0);
    // 2. the sand
    bool sees_floor = false;
    for (int x = 0; x < v.W; x += 8) if (f.floor_px[x] < y1) { sees_floor = true; break; }
    if (sees_floor) {
        const float isc = 1 / v.sc;
        for (int y = y0; y < y1; y++)
            for (int x = 0; x < v.W; x++) {
                int fy = f.floor_px[x < 320 ? x : 319];
                if (y < fy) continue;
                float wx = v.ox + x * isc, wy = v.oy + y * isc;
                float dd = (y - fy) * isc;   // below the surface of the sand (units)
                int n1 = noise((int)(wx * 1.3f), (int)(wy * 1.3f)), n2 = (int)(aq_hash((int)(wx * 3), (int)(wy * 3)) & 255);
                float rip = 0.08f * aq_sin(wx * 0.18f + aq_sin(wy * 0.05f) * 2 + n1 * 0.02f);
                float lite = 0.95f + rip + (n2 - 128) * 0.0018f - clampf(dd * 0.025f, 0, 1) * 0.25f;
                if (dd < 2) lite *= 0.85f + dd * 0.07f;
                float R = 168 * lite, G = 152 * lite, B = 118 * lite;
                if (n2 > 248) { R = 90; G = 80; B = 70; }   // a dark grain
                if (n1 > 205) { R *= 0.78f; G *= 0.8f; B *= 0.86f; }   // a pebble
                int cs = caus(f, wx, wy);
                float ck = cs * (1 / 255.0f) * 70 * clampf(1 - dd * 0.0333f, 0.3f, 1);
                b.put(x, y, pk((int)(R + ck), (int)(G + ck), (int)(B + ck * 0.8f)), 32);
            }
    }
    STAGE(1);
    // 3. everything else, far to near
    for (int i = 0; i < f.nd; i++) {
        const AqFrame::D &d = f.d[i];
        if (d.y1 < y0 || d.y0 >= y1) continue;
        static const uint8_t SK[5] = {2, 3, 3, 4, 5};
        struct Timer { int k; uint32_t t0; Timer(int kk) : k(kk), t0(aq_clock_us ? aq_clock_us() : 0) {}
                       ~Timer() { if (aq_clock_us) aq_stage_us[k] += aq_clock_us() - t0; } } tm(SK[d.kind]);
        switch (d.kind) {
            case 0: plant_draw(f, b, s.plants[d.i], d.i); break;
            case 1: {
                const Branch &w = s.wood[d.i];
                float xs[8], ys[8];
                for (int k = 0; k < w.n; k++) { xs[k] = (w.x[k] - v.ox) * v.sc; ys[k] = (w.y[k] - v.oy) * v.sc; }
                RibbonParams rp;
                rp.sh = SH_WOOD; rp.w0 = w.w[0] * 0.5f * v.sc; rp.w1 = w.w[w.n - 1] * 0.5f * v.sc; rp.seed = d.i * 77;
                rp.light = f.light; rp.depthfade = w.z / 255.0f * 0.3f; rp.fog = water(w.y[w.n / 2]);
                ribbon_draw(f, b, xs, ys, w.n, rp);
                break;
            }
            case 2: rock_draw(f, b, s.rocks[d.i]); break;
            case 3: {
                const aq_cr_t &cr = f.st->cr[d.i];
                if (cr.sp == SP_SHRIMP) shrimp_draw(f, b, cr);
                else if (cr.sp == SP_SNAIL) snail_draw(f, b, cr);
                else fish_draw(f, b, cr);
                break;
            }
            case 4: particles(f, b); break;
        }
    }
    if (aq_clock_us) _t = aq_clock_us();
    // 4. the surface (in the CYD's view): a bright wavy line, the lamp-lit air above it
    if (v.top && y0 <= f.surf_max + 1) {
        int ka = (int)(10 + 18 * 0), la = (int)(14 + 14 * f.light), lb = (int)(8 + 10 * f.light);
        uint16_t air = pk((int)(60 + 40 * f.light), (int)(70 + 50 * f.light), (int)(70 + 40 * f.light)), hi = pk(230, 250, 255), hi2 = pk(150, 220, 230);
        (void)ka;
        for (int x = 0; x < v.W; x++) {
            int Y = f.surf_px[x];
            for (int y = y0; y < y1 && y < Y; y++) {
                int k = Y - y;
                b.put(x, y, air, 10 + (k > 6 ? 18 : k * 3));
            }
            if (Y >= y0 && Y < y1) b.put(x, Y, hi, la);
            if (Y + 1 >= y0 && Y + 1 < y1) b.put(x, Y + 1, hi2, lb);
        }
    }
    STAGE(6);
    // 5. a tap on the glass, the fitting guide
    const aq_state_t &st = *f.st;
    if (st.ripple) {
        float X = (st.tap_x - v.ox) * v.sc, Y = (st.tap_y - v.oy) * v.sc;
        float R = (255 - st.ripple) / 255.0f * 60 * v.sc * 5 + 2;
        for (int k = 0; k < 64; k++) {
            float a = k * 0.0982f;
            int px = (int)(X + cosf(a) * R), py = (int)(Y + sinf(a) * R);
            b.put(px, py, 0xFFFF, st.ripple / 12);
        }
    }
    if (st.flags & AF_FIT) {
        // a long diagonal and a vertical through the Cardputer's centre: they must look unbroken
        float ax = (60 - v.ox) * v.sc, ay = (60 - v.oy) * v.sc, bx = (520 - v.ox) * v.sc, by = (s.bot_y + AQ_BOT_H - 10 - v.oy) * v.sc;
        line(b, ax, ay, bx, by, pk(255, 230, 60), 32, 2.0f);
        float cx = (s.bot_x + AQ_BOT_W / 2 - v.ox) * v.sc;
        line(b, cx, -10, cx, v.H + 10, pk(80, 255, 140), 32, 2.0f);
    }
    if (aq_clock_us) _t = aq_clock_us();
    // 6. the day's light and colour; a soft vignette at the glass's edges; out (integers)
    {
        static int16_t colv[320];
        static int colv_w;
        if (colv_w != v.W) {
            for (int x = 0; x < v.W; x++) { float vx = (x - v.W * 0.5f) / (v.W * 0.5f); colv[x] = (int16_t)(vx * vx * 0.12f * 1024); }
            colv_w = v.W;
        }
        for (int y = y0; y < y1; y++) {
            uint16_t *row = b.at(0, y);
            float vy = (y - v.H * 0.5f) / (v.H * 0.5f);
            int rv = (int)(vy * vy * 0.18f * 1024);
            for (int x = 0; x < v.W; x++) {
                uint16_t c0 = row[x];
                int sv = colv[x] + rv;                       // 0..~300 (/1024)
                int k = 256 - ((sv * sv * 9) >> 14);         // 1 - 2.2 * s^2
                int d = BAYER[(y & 3) * 4 + (x & 3)] * 16;   // dither the rounding: no rings in the dark water
                int r = (f.lut_r[c0 >> 11] * k + d) >> 8, g = (f.lut_g[(c0 >> 5) & 63] * k + d) >> 8, bl = (f.lut_b[c0 & 31] * k + d) >> 8;
                uint16_t o = (uint16_t)(r << 11 | g << 5 | bl);
                row[x] = swap ? (uint16_t)(o << 8 | o >> 8) : o;
            }
        }
    }
    STAGE(7);
}
