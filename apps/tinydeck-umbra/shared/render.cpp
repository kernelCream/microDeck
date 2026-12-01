// UMBRA renderer: sky, parallax, painted terrain, sprites, beams, water, light, particles, HUD.
// Everything is drawn at the logical resolution into an RGB565 framebuffer, then scaled 2x.
#include "render.h"
#include "art_data.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// ---------------------------------------------------------------- colour helpers
static inline constexpr uint16_t C(uint32_t rgb)
{
    return (uint16_t)((((rgb >> 16) & 0xFF) >> 3) << 11 | (((rgb >> 8) & 0xFF) >> 2) << 5 | ((rgb & 0xFF) >> 3));
}
static inline uint16_t blend(uint16_t fg, uint16_t bg, int a)   // a 0..32
{
    uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81F;
    uint32_t b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81F;
    uint32_t r = (b + (((f - b) * (uint32_t)a) >> 5)) & 0x07E0F81F;
    return (uint16_t)(r | (r >> 16));
}
static inline uint16_t add565(uint16_t a, uint16_t b)
{
    int r = (a >> 11) + (b >> 11), g = ((a >> 5) & 63) + ((b >> 5) & 63), bl = (a & 31) + (b & 31);
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (bl > 31) bl = 31;
    return (uint16_t)(r << 11 | g << 5 | bl);
}
static inline uint16_t scale565(uint16_t c, int l)   // l 0..256
{
    int r = ((c >> 11) * l) >> 8, g = (((c >> 5) & 63) * l) >> 8, b = ((c & 31) * l) >> 8;
    return (uint16_t)(r << 11 | g << 5 | b);
}
static inline uint16_t addscaled(uint16_t dst, uint16_t col, int l) { return add565(dst, scale565(col, l)); }
static inline uint32_t hash2(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static inline uint32_t hash1(int x) { return hash2(x, 0x5bd1e995); }
static inline float frand(Render &r)
{
    r.rng ^= r.rng << 13; r.rng ^= r.rng >> 17; r.rng ^= r.rng << 5;
    return (r.rng & 0xFFFFFF) / 16777216.0f;
}
static const uint8_t BAYER4[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

// ---------------------------------------------------------------- noise
static uint8_t NOISE[64 * 64];
static int16_t RIDGE[1024];   // 1D fractal, -1000..1000
static float SINT[256];
static bool s_tables;
static inline float fsin(float a)   // a in turns
{
    float x = a * 256;
    int i = (int)floorf(x);
    float f = x - i;
    float s0 = SINT[i & 255], s1 = SINT[(i + 1) & 255];
    return s0 + (s1 - s0) * f;
}
static void make_tables()
{
    if (s_tables) return;
    s_tables = true;
    for (int i = 0; i < 256; i++) SINT[i] = sinf(i * 6.2831853f / 256);
    // tileable value noise, three octaves (16 KB of scratch: on the heap, task stacks are small)
    float *acc = (float *)calloc(64 * 64, sizeof(float));
    if (!acc) return;
    for (int oct = 0; oct < 3; oct++) {
        int cell = 16 >> oct;
        int n = 64 / cell;
        float amp = oct == 0 ? 0.55f : oct == 1 ? 0.3f : 0.15f;
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) {
                int gx = x / cell, gy = y / cell;
                float fx = (x % cell) / (float)cell, fy = (y % cell) / (float)cell;
                fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
                auto v = [&](int a, int b) { return (hash2((a % n + n) % n + oct * 97, (b % n + n) % n) & 1023) / 1023.0f; };
                float a = v(gx, gy), b = v(gx + 1, gy), c = v(gx, gy + 1), d = v(gx + 1, gy + 1);
                acc[y * 64 + x] += amp * (a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy);
            }
    }
    for (int i = 0; i < 64 * 64; i++) { int v = (int)(acc[i] * 255); NOISE[i] = v < 0 ? 0 : v > 255 ? 255 : v; }
    free(acc);
    for (int i = 0; i < 1024; i++) {
        float v = 0, amp = 1;
        for (int o = 0; o < 5; o++) {
            int period = 256 >> o;
            int a = i / period, b = a + 1;
            float f = (i % period) / (float)period;
            f = f * f * (3 - 2 * f);
            int na = 1024 / period;
            float va = (hash2(a % na, o) & 1023) / 511.5f - 1, vb = (hash2(b % na, o) & 1023) / 511.5f - 1;
            v += amp * (va + (vb - va) * f);
            amp *= 0.5f;
        }
        RIDGE[i] = (int16_t)(v * 520);
    }
}
static inline int noise(int x, int y) { return NOISE[(y & 63) * 64 + (x & 63)]; }
static inline int ridge(int x) { return RIDGE[x & 1023]; }

// ---------------------------------------------------------------- themes
struct ThemeW {
    uint32_t sky0, sky1, sky2;          // top, middle, horizon
    uint32_t far, mid, near, rim;       // parallax layers, rim light on the shadow layers
    uint32_t sun, sun2;                 // celestial body, its glow
    uint8_t sky_kind;                   // 0 sun, 1 moon + stars, 2 black sun + stars, 3 cave, 4 eclipse
    uint8_t ground;                     // 0 grass, 1 obsidian rim, 2 cave stone, 3 flagstones
    uint32_t top0, top1;                // surface colours
    uint32_t soil[4];                   // body ramp, light to dark
    uint32_t stone0, stone1;            // stones in the body
    uint32_t edge;                      // outline of open sides
    uint32_t wall0, wall1, mortar;      // walls of this world (L in the Light, frames in the Shadow)
    uint32_t crys0, crys1, crys2;       // veil crystal: body, bright edge, dark
    uint32_t back0, back1;              // the wall behind
    uint32_t water;
    uint32_t glow;                      // this world's emissive accent (rims, outlines, echo)
    uint32_t ghost;                     // other world's things seen through the veil
    uint8_t ambient;                    // 255 = daylight (no light pass)
    uint8_t layers_style;               // 0 hills + trees, 1 spires, 2 stalactites, 3 towers
};

static const ThemeW THEMES[5][2] = {
    {   // 0 meadow at dawn
        {0x2c5c9c, 0x86b8e4, 0xfbd49a, 0x9cb4dc, 0x6c96b4, 0x3c7060, 0, 0xfff6d0, 0xffd890, 0, 0,
         0x9ae860, 0x52b040, {0x8a5c3c, 0x7a5034, 0x68442c, 0x563824}, 0xa4a4b4, 0x6c6c7c, 0x2a1810,
         0xc07a5c, 0x8a5240, 0x5a3c34, 0, 0, 0, 0x8a6a58, 0x6a4e44, 0x3c8ad8, 0xfff0a0, 0x9070d0, 255, 0},
        {0x030208, 0x140a2c, 0x34104a, 0x24123c, 0x170c2c, 0x0e0820, 0x6c3cc0, 0x000000, 0xb880ff, 2, 1,
         0x9ffcff, 0x3c9ce0, {0x161026, 0x120c20, 0x0e0a1a, 0x0b0714}, 0x2a2048, 0x1c1434, 0x05030a,
         0x2a1c48, 0x1c1234, 0x0a0614, 0x7a3ae0, 0xe0b0ff, 0x34126c, 0x1a1030, 0x120a24, 0x101830, 0x9ffcff, 0xff9050, 120, 1},
    },
    {   // 1 the mill at sunset
        {0x30205c, 0xd8705c, 0xffc874, 0x9a6a8c, 0x6c3c64, 0x3c2440, 0, 0xffe0a0, 0xff8a50, 0, 0,
         0xc8d064, 0x7a9a3c, {0x7c4c3c, 0x6c4234, 0x5c382c, 0x4c2e24}, 0xa08c84, 0x6c5c58, 0x24100c,
         0xa85c48, 0x7c3c30, 0x4a2c28, 0, 0, 0, 0x7a4c3c, 0x5c362c, 0x2c6ca0, 0xffd080, 0xc060a0, 255, 0},
        {0x080104, 0x24060e, 0x4a0c18, 0x3a0c1c, 0x260812, 0x16040c, 0xff6a3c, 0x000000, 0xff7040, 2, 1,
         0xffc070, 0xe0602c, {0x1e0c10, 0x180a0e, 0x14080c, 0x10060a}, 0x3c1c20, 0x281216, 0x060204,
         0x3a1418, 0x260c10, 0x0e0406, 0xc83c3c, 0xffb0a0, 0x5a1020, 0x200a0e, 0x16060a, 0x101830, 0xffc070, 0x60c0ff, 110, 1},
    },
    {   // 2 crystal caves
        {0x0c1222, 0x18243c, 0x22344e, 0x1c2a44, 0x16223a, 0x101a2e, 0, 0, 0, 3, 2,
         0x7ae0c8, 0x3c8c8c, {0x5c6c8a, 0x4c5a78, 0x3e4a66, 0x323c54}, 0x8a9ab8, 0x56627c, 0x0c1018,
         0x6c7c9c, 0x4c5a78, 0x2a3244, 0, 0, 0, 0x26304a, 0x1c2438, 0x2a7ab8, 0x80fff0, 0xff70d0, 150, 2},
        {0x06020a, 0x12061c, 0x1c0a2a, 0x1c0a2c, 0x14061e, 0x0c0414, 0xff50d0, 0, 0, 3, 1,
         0xff8ae8, 0xc03ca8, {0x180a1e, 0x14081a, 0x100616, 0x0c0412}, 0x34163c, 0x220e2a, 0x040208,
         0x2a1032, 0x1c0a22, 0x0a040e, 0xd04ab0, 0xffb0f0, 0x501050, 0x180a1e, 0x10060e, 0x101830, 0xff8ae8, 0x70ffd0, 100, 2},
    },
    {   // 3 the iron keep at night
        {0x060a1c, 0x121e44, 0x2c3c6c, 0x222e54, 0x182242, 0x0e1430, 0, 0xf0f4ff, 0x8a9cd0, 1, 3,
         0x8a94a8, 0x5c6478, {0x4c5468, 0x424a5c, 0x383f50, 0x2e3444}, 0x6c768c, 0x3c4254, 0x0a0c14,
         0x5c6680, 0x3c4458, 0x1c2030, 0, 0, 0, 0x2c3244, 0x222838, 0x22508a, 0xffd890, 0x60ff90, 170, 3},
        {0x010603, 0x041a0c, 0x0a3018, 0x082a14, 0x061e0e, 0x041408, 0x50ff80, 0x000000, 0x60ff90, 2, 1,
         0x8affa0, 0x3cc060, {0x0c1a10, 0x0a160c, 0x08120a, 0x060e08}, 0x1c3a24, 0x122a18, 0x020604,
         0x10281a, 0x0a1c10, 0x040a06, 0x30c060, 0xb0ffc0, 0x0c4a20, 0x0a1a10, 0x06120a, 0x101830, 0x8affa0, 0xffd890, 105, 3},
    },
    {   // 4 the eclipse
        {0x1c0a2c, 0x7a2c4c, 0xff9a4a, 0x6c2c4c, 0x48183a, 0x280c24, 0, 0x000000, 0xffd070, 4, 0,
         0xe0c870, 0x9a8a3c, {0x6c4434, 0x5c3a2c, 0x4c3026, 0x3c2620}, 0x9c8c8c, 0x6c5c5c, 0x1c0c08,
         0x9c5c4c, 0x6c3c30, 0x3c2420, 0, 0, 0, 0x5c3c3c, 0x442a2a, 0x3c5ca0, 0xfff0b0, 0xa0f0ff, 230, 0},
        {0xf0ece4, 0xc8c0cc, 0x9a8aa0, 0x5c5068, 0x3a3046, 0x1c1626, 0x000000, 0x000000, 0x000000, 4, 1,
         0x000000, 0x1c1424, {0x0c0810, 0x0a060e, 0x08040c, 0x06030a}, 0x241c2c, 0x18121e, 0x000000,
         0x1c1424, 0x120c18, 0x000000, 0x000000, 0x3c3044, 0x000000, 0x9a90a4, 0x8a8094, 0x101830, 0x000000, 0xffd070, 255, 1},
    },
};

// converted to RGB565 at start
struct ThemeC {
    uint16_t sky[64];   // vertical gradient, 64 steps
    uint16_t far, mid, nearc, rim, sun, sun2;
    uint16_t top0, top1, soil[4], stone0, stone1, edge, wall0, wall1, mortar, crys0, crys1, crys2, back0, back1, water, glow, ghost;
};
static ThemeC TC[5][2];
static uint16_t lerp565(uint32_t a, uint32_t b, float f)
{
    int r = (int)(((a >> 16) & 255) * (1 - f) + ((b >> 16) & 255) * f);
    int g = (int)(((a >> 8) & 255) * (1 - f) + ((b >> 8) & 255) * f);
    int bl = (int)((a & 255) * (1 - f) + (b & 255) * f);
    return C((uint32_t)r << 16 | g << 8 | bl);
}
static void make_themes()
{
    for (int t = 0; t < 5; t++)
        for (int w = 0; w < 2; w++) {
            const ThemeW &s = THEMES[t][w];
            ThemeC &c = TC[t][w];
            for (int i = 0; i < 64; i++) {
                float f = i / 63.0f;
                c.sky[i] = f < 0.55f ? lerp565(s.sky0, s.sky1, f / 0.55f) : lerp565(s.sky1, s.sky2, (f - 0.55f) / 0.45f);
            }
            c.far = C(s.far); c.mid = C(s.mid); c.nearc = C(s.near); c.rim = C(s.rim); c.sun = C(s.sun); c.sun2 = C(s.sun2);
            c.top0 = C(s.top0); c.top1 = C(s.top1);
            for (int i = 0; i < 4; i++) c.soil[i] = C(s.soil[i]);
            c.stone0 = C(s.stone0); c.stone1 = C(s.stone1); c.edge = C(s.edge);
            c.wall0 = C(s.wall0); c.wall1 = C(s.wall1); c.mortar = C(s.mortar);
            c.crys0 = C(s.crys0); c.crys1 = C(s.crys1); c.crys2 = C(s.crys2);
            c.back0 = C(s.back0); c.back1 = C(s.back1); c.water = C(s.water); c.glow = C(s.glow); c.ghost = C(s.ghost);
        }
}

// ---------------------------------------------------------------- init, caches
void render_init(Render &r, int W, int H, int world, uint16_t *fb)
{
    make_tables();
    make_themes();
    r.W = W; r.H = H; r.world = world; r.fb = fb;
    memset(r.rowshift, 0, sizeof r.rowshift);
    r.npart = 0;
}

static void tinfo_at(Render &r, int x, int y)
{
    const Level &L = *r.lv;
    if (x < 0 || y < 0 || x >= L.w || y >= L.h) return;
    auto sol = [&](int a, int b) {
        uint8_t k = L.at(a, b);
        if (k == T_GATE) return true;
        return tile_solid(k, r.world);
    };
    uint8_t e = 0;
    if (!sol(x, y - 1)) e |= 1;
    if (!sol(x, y + 1) && y + 1 < L.h) e |= 2;
    if (!sol(x - 1, y)) e |= 4;
    if (!sol(x + 1, y)) e |= 8;
    int d = 0;
    while (d < 3 && sol(x, y - 1 - d)) d++;
    r.tinfo[y * L.w + x] = e | d << 4;
}

void render_level(Render &r, const Level *lv)
{
    r.lv = lv;
    free(r.tinfo);
    r.tinfo = (uint8_t *)malloc(lv->w * lv->h);
    r.tinfo_w = lv->w; r.tinfo_h = lv->h;
    if (r.tinfo)
        for (int y = 0; y < lv->h; y++)
            for (int x = 0; x < lv->w; x++) tinfo_at(r, x, y);
    memset(r.chg_seen, 0, sizeof r.chg_seen);
    r.npart = 0;
    r.last_level = lv->idx;
    r.nlast = 0;
}

static void retile(Render &r, int x, int y)
{
    if (!r.tinfo) return;
    for (int b = y - 1; b <= y + 4; b++)
        for (int a = x - 1; a <= x + 1; a++) tinfo_at(r, a, b);
}

// ---------------------------------------------------------------- particles
enum PK : uint8_t { PK_DUST, PK_SPARK, PK_DEBRIS, PK_SOUL, PK_LEAF, PK_EMBER, PK_BUBBLE, PK_DROP, PK_SMOKE, PK_GLINT, PK_ASH };

static void spawn(Render &r, int kind, float x, float y, float vx, float vy, uint16_t col, int life)
{
    if (r.npart >= RMAX_PART) {
        // replace the oldest ambient one
        int k = (int)(frand(r) * RMAX_PART);
        r.part[k] = r.part[--r.npart];
    }
    Particle &p = r.part[r.npart++];
    p.x = x; p.y = y; p.vx = vx; p.vy = vy; p.col = col; p.kind = kind; p.life = p.max = (uint8_t)(life > 255 ? 255 : life);
}
static void burst(Render &r, int kind, float x, float y, int n, float speed, uint16_t col, int life, float up = 0)
{
    for (int i = 0; i < n; i++) {
        float a = frand(r) * 6.2831853f, s = speed * (0.3f + 0.7f * frand(r));
        spawn(r, kind, x, y, cosf(a) * s, sinf(a) * s - up, col, (int)(life * (0.6f + 0.4f * frand(r))));
    }
}

static bool solid_px(const Render &r, float x, float y)
{
    if (!r.lv) return false;
    int tx = (int)floorf(x / TS), ty = (int)floorf(y / TS);
    uint8_t k = r.lv->at(tx, ty);
    if (k == T_GATE) return !r.lv->gate_open(tx, ty);
    return tile_solid(k, r.world);
}

static void step_particles(Render &r, float dt)
{
    int f = (int)(dt * 60 + 0.5f);
    if (f < 1) f = 1;
    for (int i = 0; i < r.npart;) {
        Particle &p = r.part[i];
        if (p.life <= f) { p = r.part[--r.npart]; continue; }
        p.life -= f;
        float g = 0;
        switch (p.kind) {
            case PK_DEBRIS: case PK_DROP: g = 420; break;
            case PK_SPARK: g = 200; break;
            case PK_DUST: g = -8; p.vx *= 0.96f; p.vy *= 0.96f; break;
            case PK_SMOKE: g = -20; p.vx *= 0.97f; break;
            case PK_SOUL: g = -30; p.vx += fsin(r.t * 1.3f + i * 0.17f) * 2; p.vx *= 0.97f; break;
            case PK_LEAF: p.vx = p.vx * 0.99f + fsin(r.t * 0.6f + i * 0.31f) * 0.6f; p.vy = 14 + fsin(r.t * 1.7f + i) * 8; break;
            case PK_EMBER: p.vx = fsin(r.t * 0.8f + i * 0.21f) * 6; break;
            case PK_ASH: p.vx = fsin(r.t * 0.5f + i * 0.37f) * 5 - 3; break;
            case PK_BUBBLE: g = -60; p.vx = fsin(r.t * 3 + i) * 6; break;
            default: break;
        }
        p.vy += g * dt;
        float nx = p.x + p.vx * dt, ny = p.y + p.vy * dt;
        if ((p.kind == PK_DEBRIS || p.kind == PK_DROP || p.kind == PK_SPARK) && solid_px(r, nx, ny)) {
            if (p.kind == PK_DROP) { p.life = 0; i++; continue; }
            if (solid_px(r, p.x, ny)) { p.vy *= -0.45f; p.vx *= 0.8f; ny = p.y; }
            if (solid_px(r, nx, p.y)) { p.vx *= -0.5f; nx = p.x; }
        }
        if (p.kind == PK_BUBBLE && r.lv) {
            int tx = (int)(nx / TS), ty = (int)(ny / TS);
            if (!tile_water(r.lv->at(tx, ty))) { p.life = 0; }
        }
        p.x = nx; p.y = ny;
        i++;
    }
}

// ---------------------------------------------------------------- drawing primitives
struct Ctx {
    Render &r;
    const ThemeC &tc;
    const ThemeW &tw;
    int camx, camy;    // top-left of the screen in world pixels
    uint16_t *fb;
    int W, H;
};

static inline void pset(Ctx &c, int x, int y, uint16_t col)
{
    if ((unsigned)x < (unsigned)c.W && (unsigned)y < (unsigned)c.H) c.fb[y * c.W + x] = col;
}
static inline void padd(Ctx &c, int x, int y, uint16_t col, int l)
{
    if ((unsigned)x < (unsigned)c.W && (unsigned)y < (unsigned)c.H) c.fb[y * c.W + x] = addscaled(c.fb[y * c.W + x], col, l);
}
static inline void pblend(Ctx &c, int x, int y, uint16_t col, int a)
{
    if ((unsigned)x < (unsigned)c.W && (unsigned)y < (unsigned)c.H) c.fb[y * c.W + x] = blend(col, c.fb[y * c.W + x], a);
}
static void rect(Ctx &c, int x, int y, int w, int h, uint16_t col, int a = 32)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) {
            if (a >= 32) pset(c, i, j, col);
            else pblend(c, i, j, col, a);
        }
}
static void glow(Ctx &c, int x, int y, int rad, uint16_t col, int strength)   // additive soft disc
{
    int r2 = rad * rad;
    for (int j = -rad; j <= rad; j++)
        for (int i = -rad; i <= rad; i++) {
            int d = i * i + j * j;
            if (d >= r2) continue;
            int l = strength * (r2 - d) / r2;
            padd(c, x + i, y + j, col, l * l >> 8);
        }
}

enum BlitMode { BM_NORMAL, BM_FLASH, BM_SIL, BM_SHIMMER, BM_ECHO, BM_DISSOLVE, BM_OUTLINE_ONLY };

// draw sprite id with its top-left at (x, y) on screen
static void blit(Ctx &c, int id, int x, int y, bool flip, int mode = BM_NORMAL, uint16_t col = 0, int alpha = 32, int thr = 0)
{
    const Spr &s = SPRS[id];
    const uint8_t *px = SPR_PX + s.off;
    for (int j = 0; j < s.h; j++) {
        int sy = y + j;
        if ((unsigned)sy >= (unsigned)c.H) continue;
        for (int i = 0; i < s.w; i++) {
            int sx = x + i;
            if ((unsigned)sx >= (unsigned)c.W) continue;
            int v = px[j * s.w + (flip ? s.w - 1 - i : i)];
            uint16_t &d = c.fb[sy * c.W + sx];
            if (mode == BM_ECHO || mode == BM_OUTLINE_ONLY) {
                // outline: clear pixels next to solid ones
                if (v) continue;
                auto at = [&](int a, int b) {
                    if (a < 0 || b < 0 || a >= s.w || b >= s.h) return 0;
                    return (int)px[b * s.w + (flip ? s.w - 1 - a : a)];
                };
                if (at(i - 1, j) || at(i + 1, j) || at(i, j - 1) || at(i, j + 1)) d = blend(col, d, alpha);
                continue;
            }
            if (!v) continue;
            switch (mode) {
                case BM_NORMAL: d = SPR_PAL[v]; break;
                case BM_FLASH: d = 0xFFFF; break;
                case BM_SIL: d = blend(col, d, alpha); break;
                case BM_SHIMMER: {
                    int o = (int)(fsin(c.r.t * 2.2f + sy * 0.15f) * 2.5f);
                    int sx2 = sx + o;
                    if (sx2 < 0) sx2 = 0;
                    if (sx2 >= c.W) sx2 = c.W - 1;
                    d = add565(c.fb[sy * c.W + sx2], scale565(col, 40));
                    break;
                }
                case BM_DISSOLVE:
                    if ((int)(hash2(i, j) & 255) < thr) continue;
                    d = SPR_PAL[v];
                    break;
            }
        }
    }
    if (mode == BM_NORMAL && alpha < 32) {}
}
// a solid-pixel outline around a sprite (rim light), then the sprite
static void blit_rim(Ctx &c, int id, int x, int y, bool flip, uint16_t rim, int a)
{
    blit(c, id, x, y, flip, BM_OUTLINE_ONLY, rim, a);
    blit(c, id, x, y, flip);
}

// ---------------------------------------------------------------- the sky
static void draw_sky(Ctx &c)
{
    const ThemeC &tc = c.tc;
    int kind = c.tw.sky_kind;
    // where the vertical gradient sits: relative to the level, so climbing changes it a little
    int lh = c.r.lv ? c.r.lv->h * TS : 160;
    for (int y = 0; y < c.H; y++) {
        int wy = c.camy + y;
        int gi = (wy + 60) * 64 / (lh + 60);
        uint16_t *row = c.fb + y * c.W;
        for (int x = 0; x < c.W; x++) {
            int g = gi * 16 + BAYER4[(y & 3) * 4 + (x & 3)] - 8;   // dither between gradient steps
            int k = g >> 4;
            row[x] = tc.sky[k < 0 ? 0 : k > 63 ? 63 : k];
        }
    }
    // stars
    if (kind == 1 || kind == 2 || kind == 3) {
        int n = kind == 3 ? 0 : c.W * c.H / 40;
        for (int i = 0; i < n; i++) {
            uint32_t h = hash1(i * 7 + 13);
            int sx = (int)(h % 997) - (c.camx / 8) % 997;
            sx = ((sx % 400) + 400) % 400;
            int sy = (int)((h >> 10) % 200) - c.camy / 8;
            if (sx >= c.W || sy < 0 || sy >= c.H * 2 / 3) continue;
            int tw = (int)(fsin(c.r.t * (0.3f + (h & 7) * 0.1f) + (h & 255) / 256.0f) * 80) + 140;
            uint16_t sc = kind == 2 ? C(0xd0c0ff) : C(0xffffff);
            padd(c, sx, sy, sc, tw);
        }
    }
    // the sun / moon / black sun / eclipse
    int sx = c.W * 3 / 4 - c.camx / 40 % 40, sy = c.H / 4 - c.camy / 30;
    if (kind == 0) {
        glow(c, sx, sy, 34, tc.sun2, 90);
        glow(c, sx, sy, 14, tc.sun, 200);
        for (int j = -6; j <= 6; j++)
            for (int i = -6; i <= 6; i++)
                if (i * i + j * j <= 30) pset(c, sx + i, sy + j, tc.sun);
    } else if (kind == 1) {
        glow(c, sx, sy, 24, tc.sun2, 60);
        for (int j = -6; j <= 6; j++)
            for (int i = -6; i <= 6; i++) {
                int d = i * i + j * j;
                if (d > 36) continue;
                int crater = noise(i * 5 + 3, j * 5 + 7) > 150;
                pset(c, sx + i, sy + j, crater ? blend(tc.sun, tc.sun2, 20) : tc.sun);
            }
    } else if (kind == 2 || kind == 4) {
        // a black disc with a burning corona
        float rot = c.r.t * 0.3f;
        for (int j = -22; j <= 22; j++)
            for (int i = -22; i <= 22; i++) {
                int d2 = i * i + j * j;
                if (d2 > 22 * 22) continue;
                float d = sqrtf((float)d2);
                if (d <= 8.5f) { pset(c, sx + i, sy + j, tc.sun); continue; }
                float ang = atan2f((float)j, (float)i) / 6.2831853f;
                float flick = fsin(ang * 7 + rot) * 0.5f + fsin(ang * 13 - rot * 1.7f) * 0.5f;
                float reach = 11 + flick * 4;
                if (d < reach + 6) {
                    int l = (int)(255 * (1 - (d - 8.5f) / (reach + 6 - 8.5f)));
                    if (l > 0) padd(c, sx + i, sy + j, tc.sun2, l);
                }
            }
    }
    // clouds (light world, open sky)
    if (kind == 0 || kind == 4) {
        for (int layer = 0; layer < 2; layer++) {
            float sp = layer ? 0.25f : 0.12f;
            int ox = (int)(c.camx * sp + c.r.t * (layer ? 4 : 2));
            int y0 = layer ? 14 : 6, hgt = layer ? 22 : 16;
            uint16_t cc = blend(0xFFFF, tc.sky[24 + layer * 10], layer ? 22 : 16);
            uint16_t cs = blend(tc.sky[40], cc, 14);
            for (int y = 0; y < hgt; y++) {
                int sy2 = y0 + y - c.camy / 12;
                if (sy2 < 0 || sy2 >= c.H) continue;
                for (int x = 0; x < c.W; x++) {
                    int nx = (x + ox) / 2 + layer * 31, ny = y + layer * 17;
                    int v = noise(nx, ny / 1) + noise(nx * 2 + 5, ny * 2) / 2 - 150;
                    int edge = (y < 3 ? (3 - y) * 30 : 0) + (y > hgt - 5 ? (y - (hgt - 5)) * 25 : 0);
                    v -= edge;
                    if (v > 0) pset(c, x, sy2, v > 22 ? cc : cs);
                }
            }
        }
    }
    // aurora ribbons (shadow world)
    if (kind == 2) {
        for (int x = 0; x < c.W; x++) {
            float wx = (c.camx * 0.1f + x) * 0.02f;
            int yc = (int)(c.H * 0.22f + fsin(wx + c.r.t * 0.05f) * 8 + fsin(wx * 2.3f - c.r.t * 0.08f) * 4) - c.camy / 20;
            for (int k = 0; k < 14; k++) {
                int l = (14 - k) * 6;
                padd(c, x, yc - k, tc.rim, l * (int)(fsin(wx * 3 + c.r.t * 0.2f) * 40 + 60) >> 7);
            }
        }
    }
}

// ---------------------------------------------------------------- parallax silhouettes
static void draw_layers(Ctx &c)
{
    const ThemeC &tc = c.tc;
    int style = c.tw.layers_style;
    int lh = c.r.lv ? c.r.lv->h * TS : 160;
    const float fx[3] = {0.15f, 0.32f, 0.55f}, fy[3] = {0.25f, 0.4f, 0.6f};
    const uint16_t lc[3] = {tc.far, tc.mid, tc.nearc};
    for (int L = 0; L < 3; L++) {
        int ox = (int)(c.camx * fx[L]) + L * 300;
        // the horizon of this layer, in screen space: it moves a little as the camera climbs
        int base = (int)(c.H * (0.42f + L * 0.12f)) + (int)((lh * 0.5f - (c.camy + c.H * 0.5f)) * fy[L] * 0.5f);
        const int amp[3] = {22, 15, 10};
        for (int x = 0; x < c.W; x++) {
            int wx = x + ox;
            int h;
            if (style == 1) {   // jagged spires
                int a = ridge(wx * (2 + L)) * amp[L] / 1000, sp = (int)(hash1(wx / (6 + L * 3) + L * 1000) % 100);
                int px = wx % (6 + L * 3);
                int spike = sp > 70 ? (sp - 70) * (3 - abs(px - (3 + L))) / 2 : 0;
                h = base - a - spike;
            } else if (style == 2) {   // a cave: stalagmites rise and stalactites hang
                int a = ridge(wx * 3 + L * 77) * amp[L] / 1000;
                h = base + 10 - a;
                int top = (int)(c.H * (0.12f + L * 0.05f)) + ridge(wx * 4 + 500) * amp[L] / 1400 - (c.camy / 30);
                for (int y = 0; y < top && y < c.H; y++) c.fb[y * c.W + x] = lc[L];
            } else if (style == 3) {   // towers and battlements
                int bw = 14 + L * 6, k = wx / bw, px = wx % bw;
                int tall = (int)(hash1(k + L * 1000) % 30);
                h = base - tall + (L == 2 ? 6 : 0);
                if (px < 2 || px >= bw - 2) h += 30;
                else if ((px / 3) % 2 == 0) h -= 3;
                h += ridge(wx + L * 99) * amp[L] / 4000;
            } else {   // hills, and trees on the near one
                h = base - ridge(wx + L * 200) * amp[L] / 1000;
                if (L == 2) {
                    int cell = wx / 9, px = wx % 9 - 4;
                    uint32_t hh = hash1(cell + 7);
                    if (hh % 3) {
                        int r = 3 + (int)(hh >> 8) % 3;
                        if (abs(px) <= r) h -= 4 + (int)sqrtf((float)(r * r - px * px)) * 2;
                    }
                }
            }
            if (h < 0) h = 0;
            uint16_t col = lc[L];
            for (int y = h; y < c.H; y++) c.fb[y * c.W + x] = col;
            if (style == 1 && h < c.H && h >= 0) c.fb[h * c.W + x] = blend(tc.rim, col, 10 + L * 6);   // rim light
        }
    }
}

// ---------------------------------------------------------------- tiles
static inline uint16_t ground_px(Ctx &c, int wx, int wy, int px, int py, uint8_t info, int kind)
{
    const ThemeC &tc = c.tc;
    int open = info & 15, depth = info >> 4;
    int d = (open & 1) || depth < 3 ? depth * 8 + py : 99;   // pixels below the surface
    int n = noise(wx, wy);
    int gstyle = c.tw.ground;
    uint16_t col;
    if (gstyle == 1) {   // obsidian with a glowing rim (the Shadow world)
        if (d == 0) col = tc.top0;
        else if (d == 1) col = tc.top1;
        else if (d == 2) col = blend(tc.top1, tc.soil[0], 10);
        else {
            int v = n >> 6;
            col = tc.soil[v];
            int vein = noise(wx * 2 + 17, wy * 2 + 5);
            if (abs(vein - 128) < 5) col = tc.stone0;
            else if (abs(vein - 128) < 9) col = tc.stone1;
        }
        if (((open & 4) && px == 0) || ((open & 8) && px == 7)) col = blend(tc.top1, col, d < 3 ? 26 : 16);
        if ((open & 2) && py == 7) col = blend(tc.top1, col, 12);
        return col;
    }
    if (gstyle == 3) {   // flagstones
        int row = wy / 4, off = (row & 1) * 3;
        bool mortar = (wy % 4 == 0) || ((wx + off) % 6 == 0);
        int v = (noise(wx / 3, wy / 3) >> 6);
        col = mortar ? tc.edge : tc.soil[v];
        if (!mortar && (wy % 4 == 1)) col = blend(tc.stone0, col, 10);
        if (d < 2) col = d == 0 ? tc.top0 : tc.top1;
    } else if (gstyle == 2) {   // cave stone with crystals
        int v = n >> 6;
        col = tc.soil[v];
        int s2 = noise(wx * 3 + 11, wy * 3 + 29);
        if (s2 > 205) col = tc.stone0;
        else if (s2 > 190) col = tc.stone1;
        if (d == 0) col = tc.top0;
        else if (d == 1) col = blend(tc.top0, tc.top1, 16);
        else if (d == 2) col = tc.top1;
        // crystals poke out of the stone here and there
        uint32_t h = hash2(wx / 8, wy / 8);
        if ((h & 31) == 0 && d > 3) {
            int cx = (h >> 5) & 7, cy = (h >> 8) & 7;
            if (abs(px - cx) + abs(py - cy) < 2) col = tc.top0;
        }
    } else {   // grass on soil, stones in it
        int gl = 2 + (int)(hash1(wx) & 1);
        if (d < gl) col = d == 0 ? tc.top0 : tc.top1;
        else if (d < gl + 1) col = blend(tc.top1, tc.soil[1], 12);
        else if (d < 7) col = tc.soil[n > 150 ? 2 : 3];
        else {
            int v = n >> 6;
            col = tc.soil[v];
            int s2 = noise(wx * 2 + 41, wy * 2 + 7);
            if (s2 > 196) col = (noise(wx * 2 + 41, wy * 2 + 6) <= 196) ? tc.stone0 : tc.stone1;
        }
    }
    // dark outline on open sides
    if (((open & 4) && px == 0) || ((open & 8) && px == 7) || ((open & 2) && py == 7)) col = tc.edge;
    else if (((open & 4) && px == 1) || ((open & 8) && px == 6) || ((open & 2) && py == 6)) col = blend(tc.edge, col, 12);
    (void)kind;
    return col;
}

static inline uint16_t wall_px(Ctx &c, int wx, int wy, int px, int py, uint8_t info, bool cracked, int dmg)
{
    const ThemeC &tc = c.tc;
    int row = wy / 4, off = (row & 1) * 4;
    bool mortar = (wy & 3) == 3 || ((wx + off) & 7) == 7;
    int n = noise(wx, wy);
    uint16_t col = mortar ? tc.mortar : (n > 140 ? tc.wall0 : blend(tc.wall0, tc.wall1, 16));
    if (!mortar && (wy & 3) == 0) col = blend(0xFFFF, col, 4);
    if (cracked) {
        int cr = noise(wx * 3 + 50, wy * 3 + 9);
        int lim = 6 + dmg * 8;
        if (abs(cr - 128) < lim / 2) col = tc.edge;
    }
    int open = info & 15;
    if (((open & 4) && px == 0) || ((open & 8) && px == 7) || ((open & 2) && py == 7) || ((open & 1) && py == 0)) col = blend(tc.edge, col, 20);
    return col;
}

static void draw_tiles(Ctx &c, const um_state_t &s, bool back_only)
{
    const Level &L = *c.r.lv;
    const ThemeC &tc = c.tc;
    int w = c.r.world;
    int tx0 = c.camx >> 3, ty0 = c.camy >> 3;
    if (c.camx < 0) tx0 = (c.camx - 7) / 8;
    if (c.camy < 0) ty0 = (c.camy - 7) / 8;
    int tx1 = (c.camx + c.W + 7) >> 3, ty1 = (c.camy + c.H + 7) >> 3;
    for (int ty = ty0; ty <= ty1; ty++) {
        for (int tx = tx0; tx <= tx1; tx++) {
            uint8_t k = L.at(tx, ty);
            if (ty >= L.h || ty < 0) continue;
            if (k == T_AIR || k == T_WATER) continue;
            if (back_only != (k == T_BACK)) continue;
            int sx = tx * TS - c.camx, sy = ty * TS - c.camy;
            uint8_t info = (tx >= 0 && tx < L.w && c.r.tinfo) ? c.r.tinfo[ty * L.w + tx] : 0x30;
            bool mine = tile_solid(k, w) || k == T_ROCK;
            switch (k) {
                case T_BACK: {
                    for (int py = 0; py < 8; py++)
                        for (int px = 0; px < 8; px++) {
                            int wx = tx * 8 + px, wy = ty * 8 + py;
                            uint16_t col;
                            if (w == W_LIGHT) {
                                bool seam = (wx % 16 == 0) || (wy % 24 == 0);
                                col = seam ? tc.mortar : ((noise(wx, wy * 3) > 150) ? tc.back0 : tc.back1);
                            } else {
                                bool lat = ((wx + wy) % 12 == 0) || ((wx - wy + 600) % 12 == 0);
                                col = lat ? tc.back0 : tc.back1;
                            }
                            pset(c, sx + px, sy + py, col);
                        }
                    break;
                }
                case T_ROCK:
                case T_LWALL:
                case T_SWALL:
                case T_CRACK: {
                    bool own = tile_solid(k, w);
                    if (!own) {   // the other world's wall: a faint memory of it
                        uint16_t gc = k == T_SWALL ? (w == W_LIGHT ? C(0xb090ff) : tc.ghost) : tc.ghost;
                        int a = 6 + (int)(fsin(c.r.t * 0.5f + tx * 0.13f) * 2);
                        for (int py = 0; py < 8; py++)
                            for (int px = 0; px < 8; px++) {
                                bool edge = ((info & 4) && px == 0) || ((info & 8) && px == 7) || ((info & 1) && py == 0) || ((info & 2) && py == 7);
                                // in its own world-less view the neighbours are not solid; draw a dotted frame
                                bool e2 = (!tile_solid(L.at(tx - 1, ty), !w) && px == 0) || (!tile_solid(L.at(tx + 1, ty), !w) && px == 7) ||
                                          (!tile_solid(L.at(tx, ty - 1), !w) && py == 0) || (!tile_solid(L.at(tx, ty + 1), !w) && py == 7);
                                (void)edge;
                                if (e2 && ((px + py + (int)(c.r.t * 4)) & 1)) pblend(c, sx + px, sy + py, gc, 14);
                                else if (((px ^ py) & 3) == 0) pblend(c, sx + px, sy + py, gc, a);
                            }
                        break;
                    }
                    if (k == T_SWALL) {   // veil crystal: facets and a bright rim
                        for (int py = 0; py < 8; py++)
                            for (int px = 0; px < 8; px++) {
                                int wx = tx * 8 + px, wy = ty * 8 + py;
                                int f = ((wx * 3 + wy * 5) / 7 + (wx - wy) / 5) & 3;
                                uint16_t col = f == 0 ? tc.crys1 : f == 1 ? tc.crys0 : f == 2 ? blend(tc.crys0, tc.crys2, 16) : tc.crys2;
                                if (((info & 1) && py == 0) || ((info & 4) && px == 0) || ((info & 8) && px == 7)) col = tc.crys1;
                                if ((info & 2) && py == 7) col = tc.crys2;
                                int sh = (int)((wx + wy + c.r.t * 30)) % 40;
                                if (sh == 0 || sh == 1) col = add565(col, scale565(0xFFFF, 90));
                                pset(c, sx + px, sy + py, col);
                            }
                        break;
                    }
                    if ((k == T_LWALL || k == T_CRACK) && w == W_LIGHT) {
                        int dmg = k == T_CRACK ? L.aux[ty * L.w + tx] + 1 : 0;
                        for (int py = 0; py < 8; py++)
                            for (int px = 0; px < 8; px++)
                                pset(c, sx + px, sy + py, wall_px(c, tx * 8 + px, ty * 8 + py, px, py, info, k == T_CRACK, dmg));
                        break;
                    }
                    for (int py = 0; py < 8; py++) {
                        int yy = sy + py;
                        if ((unsigned)yy >= (unsigned)c.H) continue;
                        for (int px = 0; px < 8; px++) {
                            int xx = sx + px;
                            if ((unsigned)xx >= (unsigned)c.W) continue;
                            c.fb[yy * c.W + xx] = ground_px(c, tx * 8 + px, ty * 8 + py, px, py, info, k);
                        }
                    }
                    break;
                }
                case T_LPLAT:
                case T_SPLAT:
                case T_BPLAT: {
                    bool own = tile_oneway(k, w);
                    for (int px = 0; px < 8; px++) {
                        int wx = tx * 8 + px;
                        if (!own) {
                            if ((px + (int)(c.r.t * 3)) % 3 == 0) pblend(c, sx + px, sy, tc.ghost, 14);
                            continue;
                        }
                        if (k == T_SPLAT || (k == T_BPLAT && w == W_SHADOW)) {
                            pset(c, sx + px, sy, tc.crys1);
                            pset(c, sx + px, sy + 1, tc.crys0);
                            if ((wx & 3) != 1) pset(c, sx + px, sy + 2, tc.crys2);
                            if ((hash1(wx) & 7) == 0) pset(c, sx + px, sy + 3, tc.crys2);
                        } else {
                            uint16_t a = k == T_BPLAT ? tc.stone0 : tc.wall0, b = k == T_BPLAT ? tc.stone1 : tc.wall1;
                            pset(c, sx + px, sy, blend(0xFFFF, a, 6));
                            pset(c, sx + px, sy + 1, (wx & 7) == 0 ? tc.edge : a);
                            pset(c, sx + px, sy + 2, b);
                            pset(c, sx + px, sy + 3, tc.edge);
                            if ((wx & 15) == 3) for (int j = 4; j < 7; j++) pset(c, sx + px, sy + j, tc.edge);
                        }
                    }
                    break;
                }
                case T_SPIKE:
                case T_LSPIKE:
                case T_THORN:
                case T_WTHORN: {
                    bool own = tile_deadly(k, w);
                    if (k == T_WTHORN && w == W_LIGHT) break;   // that is water here
                    if (!own) {
                        if (k == T_THORN) for (int px = 0; px < 8; px += 2) pblend(c, sx + px, sy + 7 - (px & 3), tc.ghost, 8);
                        break;
                    }
                    if (k == T_THORN || k == T_WTHORN) {   // thorny vines: dark stems, hot tips
                        for (int py = 0; py < 8; py++)
                            for (int px = 0; px < 8; px++) {
                                int wx = tx * 8 + px, wy = ty * 8 + py;
                                int v = noise(wx * 3, wy * 3 + (int)(c.r.t * 2));
                                int hgt = 3 + (int)(hash1(wx) % 5);
                                if (7 - py < hgt && ((wx + py / 2) % 3 == 0 || v > 170)) {
                                    uint16_t col = (7 - py == hgt - 1) ? C(0xff4ad0) : (v > 200 ? C(0x7a2a8a) : C(0x2a0c34));
                                    pset(c, sx + px, sy + py, col);
                                }
                            }
                    } else {   // metal spikes
                        uint16_t hi = w == W_LIGHT ? C(0xe0e4f0) : C(0x5c4a7a), mid = w == W_LIGHT ? C(0x8890a8) : C(0x2a1c3c),
                                 tip = w == W_LIGHT ? C(0xffffff) : C(0xff3c6a);
                        for (int sp = 0; sp < 2; sp++)
                            for (int py = 0; py < 8; py++) {
                                int half = py / 2;
                                for (int px = -half; px <= half; px++) {
                                    int xx = sx + sp * 4 + 2 + px;
                                    pset(c, xx, sy + py, py == 0 ? tip : px < 0 ? hi : mid);
                                }
                            }
                    }
                    break;
                }
                case T_GATE: {
                    bool open = (s.gates >> (L.group(tx, ty) - 1)) & 1;
                    uint16_t bar = w == W_LIGHT ? C(0x7c8496) : tc.crys0, dark = w == W_LIGHT ? C(0x30343c) : tc.crys2;
                    uint16_t hi = w == W_LIGHT ? C(0xc8d0dc) : tc.crys1;
                    bool top = L.at(tx, ty - 1) != T_GATE;
                    if (open) {
                        if (top) for (int px = 0; px < 8; px++) { pset(c, sx + px, sy, dark); pset(c, sx + px, sy + 1, bar); }
                        break;
                    }
                    for (int py = 0; py < 8; py++)
                        for (int px = 0; px < 8; px++) {
                            int m = px & 3;
                            uint16_t col = 0;
                            if (m == 1) col = hi;
                            else if (m == 2) col = bar;
                            else if ((ty * 8 + py) % 6 == 0) col = dark;
                            if (col) pset(c, sx + px, sy + py, col);
                        }
                    if (top) for (int px = 0; px < 8; px++) pset(c, sx + px, sy, dark);
                    break;
                }
                default: break;
            }
            (void)mine;
        }
    }
    if (back_only || w != W_LIGHT || c.tw.ground != 0) return;
    // grass blades over the top of the ground, swaying
    for (int tx = tx0; tx <= tx1; tx++)
        for (int ty = ty0; ty <= ty1; ty++) {
            if (ty < 1 || ty >= L.h) continue;
            uint8_t k = L.at(tx, ty);
            if (k != T_ROCK) continue;
            uint8_t up = L.at(tx, ty - 1);
            if (up != T_AIR) continue;
            int sx = tx * 8 - c.camx, sy = ty * 8 - c.camy;
            for (int px = 0; px < 8; px++) {
                int wx = tx * 8 + px;
                uint32_t h = hash1(wx * 3 + 1);
                int bh = (int)(h & 3);
                if (bh == 0) continue;
                float sway = fsin(c.r.t * 0.35f + wx * 0.045f) * 1.2f;
                for (int j = 1; j <= bh; j++) {
                    int ox = j == bh ? (int)lrintf(sway) : 0;
                    pset(c, sx + px + ox, sy - j, j == bh ? c.tc.top0 : c.tc.top1);
                }
                if ((h >> 4) % 37 == 0) {   // a flower
                    uint16_t fc = ((h >> 10) & 1) ? C(0xffe060) : C(0xff7ab0);
                    int ox = (int)lrintf(sway);
                    pset(c, sx + px + ox, sy - bh - 1, fc);
                    pset(c, sx + px + ox - 1, sy - bh - 1, blend(fc, c.tc.top0, 16));
                }
            }
        }
}

// ---------------------------------------------------------------- water (the Light world)
static void draw_water(Ctx &c)
{
    const Level &L = *c.r.lv;
    const ThemeC &tc = c.tc;
    int tx0 = c.camx >> 3, ty0 = c.camy >> 3, tx1 = (c.camx + c.W) >> 3, ty1 = (c.camy + c.H) >> 3;
    if (c.camx < 0) tx0 = (c.camx - 7) / 8;
    if (c.camy < 0) ty0 = (c.camy - 7) / 8;
    uint16_t foam = blend(0xFFFF, tc.water, 20), deep = blend(0x0000, tc.water, 18);
    for (int ty = ty0; ty <= ty1; ty++)
        for (int tx = tx0; tx <= tx1; tx++) {
            uint8_t k = L.at(tx, ty);
            if (!tile_water(k) || ty < 0 || ty >= L.h) continue;
            bool surf = !tile_water(L.at(tx, ty - 1)) && !tile_solid(L.at(tx, ty - 1), W_LIGHT);
            int sx = tx * 8 - c.camx, sy = ty * 8 - c.camy;
            for (int px = 0; px < 8; px++) {
                int x = sx + px;
                if ((unsigned)x >= (unsigned)c.W) continue;
                int wx = tx * 8 + px;
                int wave = surf ? (int)lrintf(fsin(wx * 0.04f + c.r.t * 0.5f) * 1.0f + fsin(wx * 0.017f - c.r.t * 0.33f) * 0.8f) + 1 : 0;
                for (int py = 0; py < 8; py++) {
                    int y = sy + py;
                    if ((unsigned)y >= (unsigned)c.H) continue;
                    if (surf && py < wave) continue;
                    uint16_t &d = c.fb[y * c.W + x];
                    int depth = surf ? py - wave : 8;
                    if (surf && py == wave) { d = foam; continue; }
                    // a wobbly reflection of what is above the surface, near the top
                    uint16_t base = d;
                    if (surf && depth < 7) {
                        int mx = x + (int)lrintf(fsin(c.r.t * 0.8f + y * 0.3f) * 1.5f), my = sy + wave - depth - 1;
                        if ((unsigned)mx < (unsigned)c.W && (unsigned)my < (unsigned)c.H) base = blend(c.fb[my * c.W + mx], base, 12);
                    }
                    int a = 14 + (ty - ty0 > 0 && !surf ? 6 : depth);
                    if (a > 24) a = 24;
                    uint16_t wc = blend(deep, tc.water, depth > 6 ? 18 : 28);
                    d = blend(wc, base, a);
                    if (((wx + y * 3 + (int)(c.r.t * 9)) % 29) == 0 && depth > 1) d = add565(d, scale565(foam, 60));
                }
            }
        }
}

// ---------------------------------------------------------------- lights
struct Light { int x, y, r, l; };
struct Lights {
    Light l[20];
    int n = 0;
    void add(int x, int y, int r, int lv) { if (n < 20) l[n++] = {x, y, r, lv}; }
};

static void apply_lights(Ctx &c, const Lights &ls, int ambient)
{
    // a quarter-resolution light map, bilinear
    const int LW = c.W / 4 + 2, LH = c.H / 4 + 2;
    static uint16_t lm[42 * 33];
    for (int j = 0; j < LH; j++)
        for (int i = 0; i < LW; i++) {
            int x = i * 4, y = j * 4;
            int v = ambient;
            for (int k = 0; k < ls.n; k++) {
                const Light &L = ls.l[k];
                int dx = x - L.x, dy = y - L.y, d2 = dx * dx + dy * dy, r2 = L.r * L.r;
                if (d2 < r2) v += L.l * (r2 - d2) / r2;
            }
            lm[j * LW + i] = v > 256 ? 256 : v;
        }
    for (int y = 0; y < c.H; y++) {
        int j = y >> 2, fy = y & 3;
        uint16_t *row = c.fb + y * c.W;
        for (int x = 0; x < c.W; x++) {
            int i = x >> 2, fx = x & 3;
            int a = lm[j * LW + i], b = lm[j * LW + i + 1], cc = lm[(j + 1) * LW + i], d = lm[(j + 1) * LW + i + 1];
            int top = a * (4 - fx) + b * fx, bot = cc * (4 - fx) + d * fx;
            int l = (top * (4 - fy) + bot * fy) >> 4;
            if (l < 256) row[x] = scale565(row[x], l + ((BAYER4[(y & 3) * 4 + (x & 3)] - 8) >> 1));
        }
    }
}

// ---------------------------------------------------------------- beams
static void draw_beams(Ctx &c, const um_state_t &s, Lights *ls)
{
    bool sh = c.r.world == W_SHADOW;
    uint16_t core = C(0xffffff), inner = sh ? C(0xffd040) : C(0xfff0a0), outer = sh ? C(0xff6020) : C(0xffc860);
    for (int b = 0; b < s.nbeam; b++) {
        const um_beam_t &bm = s.beam[b];
        bool hz = bm.y0 == bm.y1;
        int a0 = hz ? bm.x0 : bm.y0, a1 = hz ? bm.x1 : bm.y1;
        if (a0 > a1) { int t = a0; a0 = a1; a1 = t; }
        int fixed = hz ? bm.y0 - c.camy : bm.x0 - c.camx;
        int off = hz ? c.camx : c.camy;
        for (int a = a0; a <= a1; a++) {
            int sa = a - off;
            if (sa < -2 || sa > (hz ? c.W : c.H) + 2) continue;
            int wob = sh ? (int)lrintf(fsin(a * 0.11f + c.r.t * 3.1f) * 0.8f) : 0;
            int R = sh ? 4 : 3;
            for (int d = -R; d <= R; d++) {
                int ad = abs(d + wob);
                uint16_t col;
                int l;
                if (ad <= 0) { col = core; l = sh ? 255 : 120; }
                else if (ad == 1) { col = inner; l = sh ? 230 : 90; }
                else if (ad == 2) { col = inner; l = sh ? 140 : 50; }
                else { col = outer; l = sh ? 70 : 24; }
                int fl = sh ? (int)(hash2(a, (int)(c.r.t * 20)) & 31) : 0;
                l = l - fl;
                if (l <= 0) continue;
                if (hz) padd(c, sa, fixed + d, col, l);
                else padd(c, fixed + d, sa, col, l);
            }
            // motes drifting in the light
            if (!sh && ((a * 7 + (int)(c.r.t * 12)) % 23) == 0) {
                int d = (int)(hash1(a) % 5) - 2;
                if (hz) padd(c, sa, fixed + d, core, 200); else padd(c, fixed + d, sa, core, 200);
            }
        }
        if (ls) {
            int len = a1 - a0;
            for (int k = 0; k <= len; k += 24) {
                int x = hz ? a0 + k - c.camx : bm.x0 - c.camx, y = hz ? bm.y0 - c.camy : a0 + k - c.camy;
                ls->add(x, y, sh ? 26 : 18, sh ? 200 : 90);
            }
        }
        // where it hits: a flare
        int ex = bm.x1 - c.camx, ey = bm.y1 - c.camy;
        glow(c, ex, ey, sh ? 7 : 5, inner, sh ? 200 : 120);
    }
}

// ---------------------------------------------------------------- entities
static int player_sprite(const um_state_t &s, int world)
{
    int base = world == W_LIGHT ? SP_LUMI_IDLE0 : SP_UMBRA_IDLE0;
    int f = s.pframe;
    int k;
    switch (s.panim) {
        case PA_RUN: k = 3 + (f / 5) % 4; break;
        case PA_JUMP: k = 7; break;
        case PA_FALL: k = 8; break;
        case PA_SWIM: k = (f / 12) % 2 ? 7 : 8; break;
        case PA_HURT: k = 9; break;
        case PA_PUSH: k = 10; break;
        default: k = (s.tick % 200) < 8 ? 2 : ((s.tick / 32) % 2); break;
    }
    return base + k;
}

static void draw_flame(Ctx &c, int x, int y, uint16_t c0, uint16_t c1, int size, bool emissive)
{
    for (int j = 0; j < size + 2; j++) {
        float w = (size + 2 - j) * 0.45f * (1 + fsin(c.r.t * 2.5f + j * 0.4f) * 0.15f);
        int ox = (int)lrintf(fsin(c.r.t * 1.7f + j * 0.5f) * j * 0.25f);
        for (int i = -(int)w; i <= (int)w; i++) {
            uint16_t col = abs(i) < w * 0.5f && j < size ? c1 : c0;
            if (emissive) padd(c, x + i + ox, y - j, col, 220);
            else pset(c, x + i + ox, y - j, col);
        }
    }
}

static void draw_portal(Ctx &c, int x, int y, bool sh)
{
    uint16_t a = sh ? C(0x9ffcff) : C(0xfff0a0), b = sh ? C(0x6a2ad0) : C(0xff9a40), rim = C(0xffffff);
    int cx = x, cy = y - 10;
    for (int j = -11; j <= 11; j++)
        for (int i = -7; i <= 7; i++) {
            float nx = i / 6.5f, ny = j / 10.5f, d = nx * nx + ny * ny;
            if (d > 1.15f) continue;
            if (d > 1) { padd(c, cx + i, cy + j, a, (int)((1.15f - d) * 1200)); continue; }
            float ang = atan2f(ny, nx) / 6.2831853f;
            float sw = fsin(ang * 3 + d * 2.5f - c.r.t * 0.7f);
            uint16_t col = sw > 0.3f ? a : sw > -0.2f ? b : blend(b, 0, 16);
            if (d > 0.82f) col = rim;
            pset(c, cx + i, cy + j, col);
        }
}

static void draw_entities(Ctx &c, const um_state_t &s, Lights &ls, bool emissive_pass)
{
    int w = c.r.world;
    const ThemeC &tc = c.tc;
    for (int i = 0; i < s.nent; i++) {
        const um_ent_t &e = s.ent[i];
        int ew = ent_world(e.type);
        int x = e.x - c.camx, y = e.y - c.camy;
        if (x < -24 || x > c.W + 24 || y < -8 || y > c.H + 32) continue;
        bool flip = e.flags & EF_LEFT;
        bool mine = ew == w || ew == 2;
        int mode = (e.flags & EF_FLASH) ? BM_FLASH : BM_NORMAL;
        int dissolve = (e.flags & EF_DYING) ? 255 - e.extra : 0;
        auto put = [&](int id, int bob = 0) {
            const Spr &sp = SPRS[id];
            int sx = x - sp.w / 2, sy = y - sp.h + bob;
            if (!mine) {
                if (ew == W_LIGHT) blit(c, id, sx, sy, flip, BM_SIL, tc.ghost, 9);
                else blit(c, id, sx, sy, flip, BM_SHIMMER, tc.ghost);
                return;
            }
            if (dissolve) blit(c, id, sx, sy, flip, BM_DISSOLVE, 0, 32, dissolve);
            else if (w == W_SHADOW && mode == BM_NORMAL) blit_rim(c, id, sx, sy, flip, tc.glow, 10);
            else blit(c, id, sx, sy, flip, mode);
        };
        bool emissive = e.type == E_WISP || e.type == E_SOUL || e.type == E_WHEART || e.type == E_EXIT || e.type == E_SEED;
        if (emissive != emissive_pass) {
            // lights still come from them
            if (emissive_pass) continue;
        }
        switch (e.type) {
            case E_CRATE:
                if (emissive_pass) break;
                if (w == W_LIGHT) put(SP_CRATE);
                else {   // its shadow: solid here, a block of night with a rim
                    int sx = x - 4, sy = y - 8;
                    for (int j = 0; j < 8; j++)
                        for (int k = 0; k < 8; k++) {
                            bool edge = j == 0 || k == 0 || k == 7 || j == 7;
                            uint16_t col = edge ? (j == 0 ? tc.top0 : tc.top1) : (((k + j) & 3) == 0 ? tc.soil[0] : C(0x05030a));
                            pset(c, sx + k, sy + j, col);
                        }
                }
                break;
            case E_BEETLE: if (!emissive_pass) put(SP_BEETLE0 + (e.frame / 6) % 2); break;
            case E_SPITTER: if (!emissive_pass) put(e.extra > 200 ? SP_SPITTER_OPEN : SP_SPITTER); break;
            case E_WARDEN: if (!emissive_pass) put(SP_WARDEN0 + (e.frame / 8) % 3); break;
            case E_TOTEM:
                if (!emissive_pass) {
                    put(SP_TOTEM);
                    if (mine && !(e.flags & EF_DYING)) draw_flame(c, x, y - 14, C(0x8a2ad0), C(0xe0a0ff), 4, false);
                    if (mine) ls.add(x, y - 16, 18, 120);
                }
                break;
            case E_MIRROR: if (!emissive_pass) { flip = e.flags & EF_ON; put(SP_MIRROR); } break;
            case E_EMITTER:
                if (!emissive_pass) {
                    put(SP_EMITTER0 + (e.extra & 3));
                    if (mine) ls.add(x, y - 4, 16, 140);
                }
                break;
            case E_LEVER_L: if (!emissive_pass) put((e.flags & EF_ON) ? SP_LEVER_L_ON : SP_LEVER_L_OFF); break;
            case E_LEVER_S: if (!emissive_pass) put((e.flags & EF_ON) ? SP_LEVER_S_ON : SP_LEVER_S_OFF); break;
            case E_PLATE: if (!emissive_pass) put((e.flags & EF_ON) ? SP_PLATE_DOWN : SP_PLATE_UP); break;
            case E_RECEIVER:
                if (!emissive_pass) {
                    put((e.flags & EF_ON) ? SP_RECEIVER_ON : SP_RECEIVER_OFF);
                    if (mine && (e.flags & EF_ON)) { glow(c, x, y - 6, 8, C(0xffe080), 160); ls.add(x, y - 6, 24, 200); }
                }
                break;
            case E_SEED: if (emissive_pass && mine) put(SP_SEED); break;
            case E_HEART:
                if (!emissive_pass) put(SP_HEART, (int)lrintf(fsin(c.r.t * 0.5f + i * 0.3f) * 1.5f));
                break;
            case E_WISP:
                if (mine) ls.add(x, y - 5, 22, 150);
                if (emissive_pass) {
                    if (mine) glow(c, x, y - 5, 7, C(0x40c0ff), 90);
                    put(SP_WISP0 + (e.frame / 4) % 3, (int)lrintf(fsin(c.r.t * 0.7f + i) * 1.5f));
                }
                break;
            case E_LURKER: if (!emissive_pass) put((e.flags & EF_ON) ? SP_LURKER_UP : SP_LURKER_DOWN); break;
            case E_HOLLOW:
                if (!emissive_pass) put(SP_HOLLOW0 + (e.frame / 10) % 2, (int)lrintf(fsin(c.r.t * 0.3f + i) * 2));
                if (mine) ls.add(x, y - 12, 20, 60);
                break;
            case E_WHEART:
                if (mine) ls.add(x, y - 4, 18, 160);
                if (emissive_pass) {
                    if (mine) glow(c, x, y - 4, 6 + (int)(fsin(c.r.t * 1.5f) * 2), C(0xff2a6a), 150);
                    put(SP_WHEART);
                }
                break;
            case E_SOUL:
                if (mine) ls.add(x, y - 3, 14, 140);
                if (emissive_pass && mine) {
                    int bob = (int)lrintf(fsin(c.r.t * 0.6f + i * 0.7f) * 2);
                    glow(c, x, y - 3 + bob, 6, C(0x60e0ff), 120);
                    put(SP_SOUL, bob);
                }
                break;
            case E_CHECK:
                if (!emissive_pass) {
                    put(SP_SHRINE);
                    bool lit = e.flags & EF_ON;
                    uint16_t f0 = w == W_LIGHT ? C(0xff9a30) : C(0x40a0ff), f1 = w == W_LIGHT ? C(0xfff0a0) : C(0xc0ffff);
                    if (lit) { draw_flame(c, x, y - 11, f0, f1, 4, true); ls.add(x, y - 14, 30, 200); glow(c, x, y - 14, 10, f0, 80); }
                    else draw_flame(c, x, y - 11, blend(f0, 0, 10), blend(f1, 0, 10), 1, false);
                }
                break;
            case E_EXIT:
                ls.add(x, y - 10, 40, 220);
                if (emissive_pass) { glow(c, x, y - 10, 16, w == W_LIGHT ? C(0xffc060) : C(0x6040ff), 120); draw_portal(c, x, y, w == W_SHADOW); }
                break;
            default: break;
        }
    }
}

static void draw_player(Ctx &c, const um_state_t &s, Lights &ls)
{
    if (s.mode != M_PLAY && s.mode != M_PAUSE && s.mode != M_CLEAR) return;
    if ((s.flags & SF_DEAD)) return;
    int x = (s.px >> 4) - c.camx, y = (s.py >> 4) - c.camy;
    bool here = s.world == c.r.world;
    int id = player_sprite(s, c.r.world);
    const Spr &sp = SPRS[id];
    bool flip = s.pdir;
    int sx = x - sp.w / 2, sy = y - sp.h;
    if (!here) {
        // the echo: where you would be, if you crossed
        int a = (s.flags & SF_CANPHASE) ? 18 + (int)(fsin(c.r.t * 0.8f) * 6) : 10;
        uint16_t col = (s.flags & SF_CANPHASE) ? c.tc.glow : C(0xff3040);
        blit(c, id, sx, sy, flip, BM_ECHO, col, a);
        blit(c, id, sx, sy, flip, BM_SIL, col, 5);
        return;
    }
    if ((s.flags & SF_HURT) && (s.tick / 3) % 2) return;
    if (c.r.world == W_SHADOW) blit_rim(c, id, sx, sy, flip, C(0x5ac8ff), 18);
    else blit(c, id, sx, sy, flip);
    // the lantern
    int lx = flip ? sx + 1 : sx + sp.w - 2, ly = sy + 9;
    ls.add(lx, ly, c.r.world == W_SHADOW ? 60 : 50, c.r.world == W_SHADOW ? 230 : 150);
}

static void draw_player_glow(Ctx &c, const um_state_t &s)
{
    if (s.mode != M_PLAY && s.mode != M_PAUSE) return;
    if (s.world != c.r.world || (s.flags & SF_DEAD)) return;
    int x = (s.px >> 4) - c.camx, y = (s.py >> 4) - c.camy;
    int lx = s.pdir ? x - 4 : x + 3, ly = y - 3;
    uint16_t lc = c.r.world == W_LIGHT ? C(0xffe080) : C(0xc070ff);
    glow(c, lx, ly, 7, lc, c.r.world == W_LIGHT ? 70 : 110);
}

static void draw_bullets(Ctx &c, const um_state_t &s)
{
    for (int i = 0; i < s.nbul; i++) {
        const um_bullet_t &b = s.bul[i];
        if (b.world != c.r.world) continue;
        int x = b.x - c.camx, y = b.y - c.camy;
        uint16_t core, tail;
        if (b.kind == 2) continue;
        if (c.r.world == W_LIGHT) { core = C(0xffffff); tail = b.kind == 1 ? C(0xff8040) : C(0xffd860); }
        else { core = C(0xffffff); tail = C(0xb060ff); }
        glow(c, x, y, 4, tail, 120);
        for (int k = 1; k <= 4; k++) padd(c, x - b.vx * k / 6, y - b.vy * k / 6, tail, 220 - k * 45);
        pset(c, x, y, core);
        pset(c, x + 1, y, core);
        pset(c, x, y + 1, blend(core, tail, 16));
    }
}

static void draw_particles(Ctx &c, bool emissive)
{
    Render &r = c.r;
    for (int i = 0; i < r.npart; i++) {
        const Particle &p = r.part[i];
        bool em = p.kind == PK_SPARK || p.kind == PK_SOUL || p.kind == PK_EMBER || p.kind == PK_GLINT;
        if (em != emissive) continue;
        int x = (int)p.x - c.camx, y = (int)p.y - c.camy;
        int l = p.life * 255 / p.max;
        switch (p.kind) {
            case PK_SPARK: padd(c, x, y, p.col, l); break;
            case PK_SOUL: padd(c, x, y, p.col, l); padd(c, x + 1, y, p.col, l / 3); padd(c, x, y - 1, p.col, l / 3); break;
            case PK_EMBER: padd(c, x, y, p.col, l * (int)(fsin(r.t * 2 + i) * 60 + 160) >> 8); break;
            case PK_GLINT: padd(c, x, y, p.col, l); padd(c, x - 1, y, p.col, l / 2); padd(c, x + 1, y, p.col, l / 2);
                padd(c, x, y - 1, p.col, l / 2); padd(c, x, y + 1, p.col, l / 2); break;
            case PK_DUST: case PK_SMOKE: pblend(c, x, y, p.col, l >> 4); if (p.kind == PK_SMOKE) pblend(c, x + 1, y, p.col, l >> 5); break;
            case PK_BUBBLE: pblend(c, x, y, p.col, 20); break;
            default: pset(c, x, y, p.col); break;
        }
    }
}

// ---------------------------------------------------------------- text
int text_width(const char *s, int scale)
{
    int w = 0;
    for (; *s; s++) {
        int ch = (uint8_t)*s;
        if (ch < FONT_FIRST || ch > FONT_LAST) ch = '?';
        w += (FONT_W[ch - FONT_FIRST] + 1) * scale;
    }
    return w ? w - scale : 0;
}
void draw_text(Render &r, int x, int y, const char *s, uint16_t col, int scale, int shadow)
{
    for (; *s; s++) {
        int ch = (uint8_t)*s;
        if (ch < FONT_FIRST || ch > FONT_LAST) ch = '?';
        int gw = FONT_W[ch - FONT_FIRST], off = FONT_OFF[ch - FONT_FIRST];
        for (int i = 0; i < gw; i++) {
            uint16_t bits = FONT_COL[off + i];
            for (int j = 0; j < 9; j++) {
                if (!(bits >> j & 1)) continue;
                for (int a = 0; a < scale; a++)
                    for (int b = 0; b < scale; b++) {
                        int px = x + i * scale + a, py = y + j * scale + b;
                        if (shadow) {
                            int qx = px + shadow, qy = py + shadow;
                            if ((unsigned)qx < (unsigned)r.W && (unsigned)qy < (unsigned)r.H) {
                                uint16_t &d = r.fb[qy * r.W + qx];
                                d = blend(0, d, 24);
                            }
                        }
                        if ((unsigned)px < (unsigned)r.W && (unsigned)py < (unsigned)r.H) r.fb[py * r.W + px] = col;
                    }
            }
        }
        x += (gw + 1) * scale;
    }
}
static void text_center(Render &r, int cx, int y, const char *s, uint16_t col, int scale = 1)
{
    draw_text(r, cx - text_width(s, scale) / 2, y, s, col, scale);
}
// word-wrapped, centred lines; returns the number of lines
static int wrap_lines(const char *s, int maxw, char out[4][64])
{
    int n = 0;
    const char *p = s;
    while (*p && n < 4) {
        int len = 0, best = 0;
        char line[64];
        while (p[len] && len < 63) {
            memcpy(line, p, len + 1);
            line[len + 1] = 0;
            if (text_width(line) > maxw) break;
            if (p[len + 1] == ' ' || p[len + 1] == 0) best = len + 1;
            len++;
        }
        if (!best) best = len ? len : 1;
        memcpy(out[n], p, best);
        out[n][best] = 0;
        n++;
        p += best;
        while (*p == ' ') p++;
    }
    return n;
}

// ---------------------------------------------------------------- HUD and screens
static const char *const WORLD_NAME[2] = {"LIGHT", "SHADOW"};

static void draw_hud(Ctx &c, const um_state_t &s)
{
    Render &r = c.r;
    bool sh = r.world == W_SHADOW;
    // hearts
    for (int i = 0; i < s.hpmax; i++) blit(c, i < s.hp ? SP_HEART : SP_HEART_EMPTY, 3 + i * 8, 3, false);
    // souls
    char b[24];
    snprintf(b, sizeof b, "%d", s.souls);
    int tw = text_width(b);
    blit(c, SP_ICON_SOUL, c.W - tw - 11, 4, false);
    draw_text(r, c.W - tw - 3, 3, b, C(0xd8fcff));
    // which world you are in, on the screen you are not looking at
    if (s.world != r.world) {
        const char *t = (s.flags & SF_CANPHASE) ? "J  to cross" : "blocked";
        uint16_t col = (s.flags & SF_CANPHASE) ? c.tc.glow : C(0xff5060);
        int a = (s.flags & SF_CANPHASE) ? (int)(fsin(r.t * 0.6f) * 80 + 170) : 200;
        text_center(r, c.W / 2, c.H - 10, t, scale565(col, a));
    }
    // a hint
    if (s.hint && s.hint_t > 8 && r.lv && s.world == r.world) {
        const LevelDef &d = r.lv->def();
        if (s.hint < 10) {
            const char *txt = d.hint_text[s.hint];
            int a = s.hint_t >= 16 ? 32 : s.hint_t * 2;
            if (c.W < 160) {
                // the small screen: one line that scrolls by
                int tw = text_width(txt), y0 = c.H - 13;
                rect(c, 0, y0, c.W, 12, C(0x05030c), a * 3 / 4);
                for (int k = 0; k < c.W; k++) pblend(c, k, y0, c.tc.glow, a / 3);
                int shown = (225 - s.hint_t) * 2;   // frames since it appeared
                int x = tw <= c.W - 8 ? (c.W - tw) / 2 : c.W - 4 - (shown > 40 ? (shown - 40) * 2 / 3 : 0);
                if (tw > c.W - 8 && x + tw < 4) x += ((4 - x - tw) / (tw + 40) + 1) * (tw + 40);
                draw_text(r, x, y0 + 2, txt, blend(C(0xffffff), C(0x404040), a));
            } else {
                char lines[4][64];
                int n = wrap_lines(txt, c.W - 14, lines);
                int h = n * 10 + 6, y0 = 13;
                rect(c, 4, y0, c.W - 8, h, C(0x05030c), a * 3 / 4);
                for (int k = 0; k < c.W - 8; k++) pblend(c, 4 + k, y0, c.tc.glow, a / 3);
                for (int k = 0; k < n; k++) text_center(r, c.W / 2, y0 + 4 + k * 10, lines[k], blend(C(0xffffff), C(0x404040), a));
            }
        }
    }
    (void)WORLD_NAME;
}

static void draw_logo(Ctx &c, int cy, bool sh)
{
    Render &r = c.r;
    const char *t = "UMBRA";
    int sc = r.W >= 160 ? 4 : 3;
    int w = text_width(t, sc);
    int x0 = r.W / 2 - w / 2;
    uint16_t c0 = sh ? C(0x9ffcff) : C(0xfff0b0), c1 = sh ? C(0x6a2ad0) : C(0xff7a3c);
    // glow behind
    glow(c, r.W / 2, cy + 4 * sc, w / 2 + 6, sh ? C(0x4a1a9a) : C(0xff9a40), 70);
    // the letters, with a vertical gradient
    int x = x0;
    for (const char *p = t; *p; p++) {
        int ch = (uint8_t)*p;
        int gw = FONT_W[ch - FONT_FIRST], off = FONT_OFF[ch - FONT_FIRST];
        for (int i = 0; i < gw; i++) {
            uint16_t bits = FONT_COL[off + i];
            for (int j = 0; j < 7; j++) {
                if (!(bits >> j & 1)) continue;
                for (int a = 0; a < sc; a++)
                    for (int b = 0; b < sc; b++) {
                        int yy = j * sc + b;
                        uint16_t col = blend(c1, c0, 32 - yy * 32 / (7 * sc));
                        pset(c, x + i * sc + a + 1, cy + yy + 1, 0);
                        pset(c, x + i * sc + a, cy + yy, col);
                    }
            }
        }
        x += (gw + 1) * sc;
    }
    // a reflection under it, in the other world's colours
    for (int j = 0; j < 7 * sc / 2; j++)
        for (int i = 0; i < w + 2; i++) {
            int sy = cy + 7 * sc - 1 - j * 2, dy = cy + 7 * sc + 2 + j;
            int sx = x0 + i + (int)lrintf(fsin(r.t * 0.7f + j * 0.4f) * 1.2f);
            if ((unsigned)sy >= (unsigned)c.H || (unsigned)dy >= (unsigned)c.H || (unsigned)sx >= (unsigned)c.W) continue;
            uint16_t src = c.fb[sy * c.W + sx];
            if (src == 0) continue;
            pblend(c, x0 + i, dy, sh ? C(0xffd070) : C(0x8a50ff), 10 - j * 10 / (7 * sc / 2));
        }
}

static void draw_screens(Ctx &c, const um_state_t &s)
{
    Render &r = c.r;
    bool sh = r.world == W_SHADOW, big = r.W >= 160;
    char b[64];
    switch (s.mode) {
        case M_BOOT:
        case M_TITLE: {
            draw_logo(c, big ? 24 : 6, sh);
            if (big) {
                text_center(r, r.W / 2, 64, "two worlds, one soul", C(0xffffff));
                if ((s.tick / 30) % 2) text_center(r, r.W / 2, 98, "press ENTER", C(0xffe8a0));
            } else {
                text_center(r, r.W / 2, 34, "the shadow remembers", c.tc.glow);
                if ((s.tick / 30) % 2) text_center(r, r.W / 2, 52, "ENTER", C(0xffffff));
            }
            break;
        }
        case M_SELECT: {
            if (!r.lv) break;
            const LevelDef &d = LEVELS[s.sel < NLEVELS ? s.sel : 0];
            rect(c, 0, 0, r.W, big ? 30 : 22, 0, 18);
            snprintf(b, sizeof b, "%d  %s", s.sel + 1, d.name);
            text_center(r, r.W / 2, 3, b, sh ? c.tc.glow : C(0xfff0b0));
            if (big) text_center(r, r.W / 2, 13, d.subtitle, C(0xc0c0d0));
            else text_center(r, r.W / 2, 13, "\x82 \x83   ENTER", C(0xc0c0d0));
            if (s.sel >= s.unlocked) text_center(r, r.W / 2, r.H / 2, "LOCKED", C(0xff6070), 2);
            if (big) {
                rect(c, 0, r.H - 14, r.W, 14, 0, 18);
                text_center(r, r.W / 2, r.H - 11, "\x82 \x83  choose     ENTER  play", C(0xffffff));
            }
            break;
        }
        case M_PAUSE: {
            rect(c, 0, 0, r.W, r.H, 0, 16);
            text_center(r, r.W / 2, r.H / 2 - 16, "PAUSED", C(0xffffff), 2);
            if (big) {
                const char *opt[3] = {"continue", "restart from shrine", "quit to map"};
                for (int i = 0; i < 3; i++)
                    text_center(r, r.W / 2, r.H / 2 + 6 + i * 11, opt[i], i == s.sel ? C(0xffe060) : C(0x9090a0));
            } else {
                const char *opt[3] = {"continue", "restart", "quit"};
                text_center(r, r.W / 2, r.H / 2 + 4, opt[s.sel % 3], C(0xffe060));
            }
            break;
        }
        case M_CLEAR: {
            rect(c, 0, 0, r.W, r.H, 0, 12);
            text_center(r, r.W / 2, big ? 20 : 6, "CLEARED", sh ? c.tc.glow : C(0xfff0a0), 2);
            if (r.lv) text_center(r, r.W / 2, big ? 42 : 24, r.lv->def().name, C(0xffffff));
            snprintf(b, sizeof b, "time  %d:%02d", s.time_s / 60, s.time_s % 60);
            text_center(r, r.W / 2, big ? 60 : 36, b, C(0xffffff));
            snprintf(b, sizeof b, "souls  %d / %d     falls  %d", s.souls, s.total_souls, s.deaths);
            text_center(r, r.W / 2, big ? 72 : 47, b, C(0xd8fcff));
            if ((s.tick / 30) % 2) text_center(r, r.W / 2, big ? 98 : 58, "ENTER", C(0xffe060));
            break;
        }
        case M_LOADING:
            rect(c, 0, 0, r.W, r.H, 0, 32);
            text_center(r, r.W / 2, r.H / 2 - 4, "...", C(0xffffff));
            break;
        default: break;
    }
}

// ---------------------------------------------------------------- effects from the game
static void ingest(Render &r, const um_state_t &s, Level *lv_mut)
{
    // tile changes, once each
    for (int i = 0; i < s.nchg; i++) {
        const um_chg_t &ch = s.chg[i];
        if (r.chg_seen[ch.idx >> 3] & (1 << (ch.idx & 7))) continue;
        r.chg_seen[ch.idx >> 3] |= 1 << (ch.idx & 7);
        if (lv_mut && lv_mut->idx == s.level) {
            if (ch.tile & 0x80) {   // damage to a cracked wall
                if (ch.x < lv_mut->w && ch.y < lv_mut->h) lv_mut->aux[ch.y * lv_mut->w + ch.x] = ch.tile & 0x7F;
            } else lv_mut->set(ch.x, ch.y, ch.tile);
        }
        if (r.lv) retile(r, ch.x, ch.y);
    }
    // one-shot effects
    bool sh = r.world == W_SHADOW;
    for (int i = 0; i < s.nfx; i++) {
        const um_fx_t &f = s.fx[i];
        bool seen = false;
        for (int k = 0; k < r.nlast; k++) if (r.last_fx_seq[k] == f.seq) { seen = true; break; }
        if (seen) continue;
        if (r.nlast < (int)sizeof r.last_fx_seq) r.last_fx_seq[r.nlast++] = f.seq;
        else { memmove(r.last_fx_seq, r.last_fx_seq + 1, sizeof r.last_fx_seq - 1); r.last_fx_seq[r.nlast - 1] = f.seq; }
        bool here = f.world == r.world || f.world == 2;
        float x = f.x, y = f.y;
        switch (f.kind) {
            case FX_HIT:
                if (here) burst(r, PK_SPARK, x, y, 6, 70, sh ? C(0xd090ff) : C(0xfff0a0), 14);
                break;
            case FX_SPARK:
                if (here) burst(r, PK_SPARK, x, y, 10, 110, C(0xffc060), 16);
                break;
            case FX_MUZZLE:
                if (here) burst(r, PK_SPARK, x, y, 3, 40, sh ? C(0xc080ff) : C(0xfff0a0), 6);
                break;
            case FX_DEATH_L:
                if (here) {
                    uint16_t cols[4] = {C(0x3fb070), C(0x1d6a48), C(0x8c96aa), C(0xc8407c)};
                    uint16_t col = cols[f.a & 3];
                    for (int k = 0; k < 14; k++) spawn(r, PK_DEBRIS, x, y - 4, (frand(r) - 0.5f) * 140, -frand(r) * 150 - 30, k & 1 ? col : blend(col, 0, 16), 60 + (int)(frand(r) * 40));
                    burst(r, PK_DUST, x, y - 3, 8, 30, C(0xd0c0b0), 40);
                    for (int k = 0; k < 6; k++) spawn(r, PK_SOUL, x + (frand(r) - 0.5f) * 6, y - 4, (frand(r) - 0.5f) * 10, -20 - frand(r) * 20, C(0x9ffcff), 50);
                } else {
                    // its soul arrives here
                    burst(r, PK_GLINT, x, y - 4, 10, 50, C(0x9ffcff), 40);
                }
                break;
            case FX_DEATH_S:
                if (here) {
                    burst(r, PK_SOUL, x, y - 4, 18, 70, C(0x9ffcff), 50);
                    burst(r, PK_EMBER, x, y - 4, 10, 40, C(0xc080ff), 40);
                }
                break;
            case FX_SOUL_OUT:
                if (here) burst(r, PK_GLINT, x, y, 8, 40, C(0xffffff), 24);
                break;
            case FX_SPLASH:
                if (here && !sh)
                    for (int k = 0; k < 12; k++) spawn(r, PK_DROP, x + (frand(r) - 0.5f) * 8, y, (frand(r) - 0.5f) * 80, -60 - frand(r) * 90, C(0xc8e8ff), 50);
                break;
            case FX_DUST: case FX_LAND:
                if (here) for (int k = 0; k < (f.kind == FX_LAND ? 6 : 2); k++)
                    spawn(r, PK_DUST, x + (frand(r) - 0.5f) * 6, y - 1, (frand(r) - 0.5f) * 40, -frand(r) * 12, sh ? C(0x6a4ab0) : C(0xd8c8b0), 26);
                break;
            case FX_BOOM:
                if (here) {
                    burst(r, PK_SPARK, x, y, 18, 140, C(0xffa040), 24);
                    burst(r, PK_SMOKE, x, y, 10, 30, C(0x605058), 50);
                }
                break;
            case FX_PHASE:
                burst(r, PK_GLINT, x, y - 6, 14, 70, sh ? C(0x9ffcff) : C(0xfff0a0), 26);
                r.flash = 120;
                break;
            case FX_PHASE_FAIL:
                if (here) burst(r, PK_SPARK, x, y - 6, 8, 40, C(0xff3050), 14);
                break;
            case FX_BURN:
                if (here) {
                    burst(r, PK_EMBER, x, y, 12, 50, C(0xff8030), 40);
                    burst(r, PK_SMOKE, x, y, 6, 20, C(0x30202a), 50);
                }
                break;
            case FX_CRUMBLE:
                if (here) {
                    for (int k = 0; k < 16; k++) spawn(r, PK_DEBRIS, x + (frand(r) - 0.5f) * 8, y + (frand(r) - 0.5f) * 8, (frand(r) - 0.5f) * 120, -frand(r) * 120, k & 1 ? C(0xa05c48) : C(0x5a3c34), 70);
                    burst(r, PK_DUST, x, y, 10, 30, C(0xc0a890), 50);
                }
                break;
            case FX_PICKUP:
                if (here) burst(r, PK_GLINT, x, y, 10, 50, f.a ? C(0xff6080) : C(0x9ffcff), 26);
                break;
            case FX_CHECK:
                if (here) burst(r, PK_SPARK, x, y - 12, 20, 80, sh ? C(0x80e0ff) : C(0xffd060), 30);
                break;
            case FX_GATE:
                burst(r, PK_DUST, x, y, 8, 20, sh ? C(0x6a4ab0) : C(0xa0a0a0), 40);
                break;
            case FX_HURT:
                if (here) { burst(r, PK_SPARK, x, y - 6, 10, 80, C(0xff4060), 16); }
                break;
            case FX_DIE:
                if (here) {
                    burst(r, PK_GLINT, x, y - 6, 20, 90, sh ? C(0x9ffcff) : C(0xff8060), 40);
                    burst(r, PK_SOUL, x, y - 6, 16, 60, sh ? C(0xc080ff) : C(0xffe0a0), 50);
                }
                break;
            case FX_EXIT:
                burst(r, PK_GLINT, x, y - 10, 30, 100, sh ? C(0x9ffcff) : C(0xfff0a0), 50);
                r.flash = 200;
                break;
            default: break;
        }
    }
}

// ---------------------------------------------------------------- ambient life
static void ambient(Ctx &c, float dt)
{
    Render &r = c.r;
    r.amb_t += dt;
    float every = r.world == W_SHADOW ? 0.12f : 0.3f;
    while (r.amb_t > every) {
        r.amb_t -= every;
        float x = c.camx + frand(r) * c.W, y = c.camy + frand(r) * c.H;
        if (r.world == W_SHADOW) {
            if (frand(r) < 0.6f) spawn(r, PK_EMBER, x, c.camy + c.H + 2, 0, -8 - frand(r) * 10, frand(r) < 0.5f ? c.tc.glow : c.tc.rim, 220);
            else spawn(r, PK_ASH, x, c.camy - 2, 0, 6 + frand(r) * 6, C(0x302840), 250);
        } else {
            int th = r.lv ? r.lv->theme : 0;
            if (th == 0 || th == 4) spawn(r, PK_LEAF, c.camx + c.W + 2, y * 0.6f + c.camy * 0.4f, -14 - frand(r) * 10, 10, frand(r) < 0.5f ? C(0xffc8e0) : C(0xc8f070), 250);
            else if (th == 1) spawn(r, PK_DUST, x, y, 4, -2, C(0xffd8a0), 120);
            else if (th == 2) spawn(r, PK_GLINT, x, y, 0, -2, C(0x80fff0), 50);
            else spawn(r, PK_DUST, x, y, -3, 1, C(0xa0b0d0), 120);
        }
    }
    // bubbles in water
    if (r.world == W_LIGHT && r.lv && (int)(r.t * 60) % 9 == 0) {
        float x = c.camx + frand(r) * c.W, y = c.camy + frand(r) * c.H;
        int tx = (int)(x / TS), ty = (int)(y / TS);
        if (tile_water(r.lv->at(tx, ty)) && tile_water(r.lv->at(tx, ty - 1))) spawn(r, PK_BUBBLE, x, y, 0, -10, C(0xe0f4ff), 90);
    }
}

// ---------------------------------------------------------------- the frame
void render_frame(Render &r, const um_state_t &s, float dt, Level *lv_mut)
{
    r.t += dt;
    int th = r.lv ? r.lv->theme : 0;
    if (th > 4) th = 0;
    Ctx c{r, TC[th][r.world], THEMES[th][r.world], 0, 0, r.fb, r.W, r.H};
    if (r.lv) ingest(r, s, lv_mut);
    // the camera
    int cx = (s.camx >> 4) - r.W / 2, cy = (s.camy >> 4) - r.H / 2;
    if (r.lv) {
        int lw = r.lv->w * TS, lh = r.lv->h * TS;
        if (cx > lw - r.W) cx = lw - r.W;
        if (cx < 0) cx = 0;
        if (cy > lh - r.H) cy = lh - r.H;
        if (lh < r.H) cy = lh - r.H;
        else if (cy < 0) cy = 0;
    }
    if (s.shake) {
        int a = s.shake / 64 + 1;
        cx += (int)(hash1(s.tick * 3) % (2 * a + 1)) - a;
        cy += (int)(hash1(s.tick * 5 + 1) % (2 * a + 1)) - a;
    }
    c.camx = cx; c.camy = cy;
    r.cx = cx; r.cy = cy;
    if (!r.lv) {
        for (int i = 0; i < r.W * r.H; i++) r.fb[i] = r.world == W_LIGHT ? C(0x101020) : 0;
        draw_screens(c, s);
        return;
    }
    Lights ls;
    draw_sky(c);
    draw_layers(c);
    draw_tiles(c, s, true);
    if (r.world == W_LIGHT) draw_beams(c, s, nullptr);   // the soft light falls behind things in the Light
    draw_tiles(c, s, false);
    draw_entities(c, s, ls, false);
    draw_player(c, s, ls);
    step_particles(r, dt);
    ambient(c, dt);
    draw_particles(c, false);
    if (r.world == W_LIGHT) draw_water(c);
    int amb = c.tw.ambient;
    if (amb < 255) {
        Lights *lp = &ls;
        if (r.world == W_SHADOW) {
            // beams light the darkness around them
            for (int b = 0; b < s.nbeam; b++) {
                const um_beam_t &bm = s.beam[b];
                int len = abs(bm.x1 - bm.x0) + abs(bm.y1 - bm.y0);
                for (int k = 0; k <= len; k += 20) {
                    float f = len ? k / (float)len : 0;
                    lp->add((int)(bm.x0 + (bm.x1 - bm.x0) * f) - cx, (int)(bm.y0 + (bm.y1 - bm.y0) * f) - cy, 26, 180);
                }
            }
        }
        apply_lights(c, ls, amb);
    }
    if (r.world == W_SHADOW) draw_beams(c, s, nullptr);
    draw_entities(c, s, ls, true);
    draw_player_glow(c, s);
    draw_bullets(c, s);
    draw_particles(c, true);
    // the veil: this screen shows the world you are not in
    r.veil = (s.mode == M_PLAY || s.mode == M_PAUSE) && s.world != r.world;
    if (r.veil) {
        uint16_t tint = c.tc.glow;
        for (int i = 0; i < r.W * r.H; i++) r.fb[i] = blend(tint, scale565(r.fb[i], 150), 3);
    }
    draw_player(c, s, ls);   // the echo goes over the veil (no-op for the real player, drawn above)
    // the phase ripple: a ring that sweeps out from you on both screens
    memset(r.rowshift, 0, sizeof r.rowshift);
    if (s.phase_t < 255 && (s.mode == M_PLAY)) {
        float rad = s.phase_t / 255.0f * (r.W * 0.9f);
        int px = (s.px >> 4) - cx, py = (s.py >> 4) - 6 - cy;
        for (int y = 0; y < r.H && y < 136; y++) {
            int dy = y - py;
            if (abs(dy) > rad + 6) continue;
            float inner = rad * rad - dy * dy;
            if (inner < 0) inner = 0;
            r.rowshift[y] = (int8_t)lrintf(fsin(y * 0.15f + r.t * 4) * 2.0f * (1 - s.phase_t / 255.0f));
            int xs = (int)sqrtf(inner);
            for (int side = -1; side <= 1; side += 2) {
                int x = px + side * xs;
                for (int k = -2; k <= 2; k++) padd(c, x + k, y, c.tc.glow, 180 - abs(k) * 60);
            }
        }
    }
    if (r.flash) {
        int a = r.flash / 9;
        for (int i = 0; i < r.W * r.H; i++) r.fb[i] = blend(0xFFFF, r.fb[i], a);
        int d = (int)(dt * 60 * 24);
        r.flash = r.flash > d ? r.flash - d : 0;
    }
    if (s.mode == M_PLAY || s.mode == M_PAUSE || s.mode == M_CLEAR) draw_hud(c, s);
    draw_screens(c, s);
}

// ---------------------------------------------------------------- 2x to the panel
void render_scale(const Render &r, uint16_t *out, int y0, int y1, int pw, bool swap)
{
    for (int py = y0; py < y1; py++) {
        int ly = py >> 1;
        if (ly >= r.H) ly = r.H - 1;
        const uint16_t *src = r.fb + ly * r.W;
        uint16_t *dst = out + (py - y0) * pw;
        int sh = ly < 136 ? r.rowshift[ly] : 0;
        bool dim = r.veil && (py & 1);
        for (int x = 0; x < pw; x++) {
            int lx = (x >> 1) - sh;
            if (lx < 0) lx = 0;
            if (lx >= r.W) lx = r.W - 1;
            uint16_t v = src[lx];
            if (dim) v = (v >> 1) & 0x7BEF;
            if (swap) v = (uint16_t)(v << 8 | v >> 8);
            dst[x] = v;
        }
    }
}
