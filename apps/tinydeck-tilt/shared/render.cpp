#include "render.h"
#include "art.h"
#include "code_font.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// ---------------------------------------------------------------- colour
static inline uint16_t C(uint32_t c) { return (uint16_t)(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)); }
static inline uint16_t mix(uint16_t fg, uint16_t bg, int a)   // a 0..32
{
    if (a <= 0) return bg;
    if (a >= 32) return fg;
    uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81F, b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81F;
    uint32_t r = (b + (((f - b) * (uint32_t)a) >> 5)) & 0x07E0F81F;
    return (uint16_t)(r | (r >> 16));
}
static inline uint16_t scale(uint16_t c, int k)   // k 0..256 (darker), up to 512 (brighter)
{
    int r = ((c >> 11) * k) >> 8, g = (((c >> 5) & 63) * k) >> 8, b = ((c & 31) * k) >> 8;
    return (uint16_t)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (b > 31 ? 31 : b));
}
static inline uint16_t add(uint16_t a, uint16_t b, int k)   // a + b*k/256
{
    int r = (a >> 11) + (((b >> 11) * k) >> 8), g = ((a >> 5) & 63) + ((((b >> 5) & 63) * k) >> 8), bl = (a & 31) + (((b & 31) * k) >> 8);
    return (uint16_t)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (bl > 31 ? 31 : bl));
}
static inline uint16_t rgbf(float r, float g, float b)
{
    int R = (int)r, G = (int)g, B = (int)b;
    R = R < 0 ? 0 : R > 255 ? 255 : R; G = G < 0 ? 0 : G > 255 ? 255 : G; B = B < 0 ? 0 : B > 255 ? 255 : B;
    return (uint16_t)((R >> 3) << 11 | (G >> 2) << 5 | (B >> 3));
}
static inline float cl(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

// ---------------------------------------------------------------- a band of the screen
struct Bd {
    uint16_t *p;
    int W, y0, y1;
    inline bool in(int x, int y) const { return (unsigned)x < (unsigned)W && y >= y0 && y < y1; }
    inline uint16_t &px(int x, int y) const { return p[(y - y0) * W + x]; }
};
static void fill(const Bd &b, int x, int y, int w, int h, uint16_t c)
{
    int xa = x < 0 ? 0 : x, xb = x + w > b.W ? b.W : x + w, ya = y < b.y0 ? b.y0 : y, yb = y + h > b.y1 ? b.y1 : y + h;
    for (int j = ya; j < yb; j++) for (int i = xa; i < xb; i++) b.px(i, j) = c;
}
static void darken(const Bd &b, int x, int y, int w, int h, int k)
{
    int xa = x < 0 ? 0 : x, xb = x + w > b.W ? b.W : x + w, ya = y < b.y0 ? b.y0 : y, yb = y + h > b.y1 ? b.y1 : y + h;
    for (int j = ya; j < yb; j++) for (int i = xa; i < xb; i++) b.px(i, j) = scale(b.px(i, j), k);
}
static void tex(const Bd &b, int x, int y, const uint16_t *t)
{
    for (int j = 0; j < 16; j++) {
        int yy = y + j;
        if (yy < b.y0 || yy >= b.y1) continue;
        const uint16_t *row = t + j * 16;
        for (int i = 0; i < 16; i++) { int xx = x + i; if ((unsigned)xx < (unsigned)b.W) b.px(xx, yy) = row[i]; }
    }
}

// ---------------------------------------------------------------- text (the interface fonts, and big letters made of them)
static inline int gi(int c) { return c >= 32 && c < 32 + MONO_N ? c - 32 : '?' - 32; }
static const CFont &F(int f) { return f == 0 ? FONT_S : f == 1 ? FONT_M : FONT_B; }
static int text_w(const char *s, int font, int sc = 1)
{
    int w = 0;
    for (; *s; s++) w += F(font).g[gi((uint8_t)*s)].adv;
    return w * sc;
}
// y = baseline. sc > 1: each pixel becomes sc x sc (big words)
static int text(const Bd &b, int x, int y, const char *s, uint16_t col, int font, int sc = 1, int alpha = 32)
{
    const CFont &fn = F(font);
    for (; *s; s++) {
        const CGlyph &g = fn.g[gi((uint8_t)*s)];
        int top = y - fn.ascent * sc + g.yo * sc;
        for (int j = 0; j < g.h; j++)
            for (int i = 0; i < g.w; i++) {
                int q = j * g.w + i;
                int a = (fn.bits[g.off + (q >> 1)] >> ((q & 1) ? 0 : 4)) & 15;
                if (!a) continue;
                int aa = (a * 2 + (a >> 3)) * alpha / 32;
                for (int v = 0; v < sc; v++)
                    for (int u = 0; u < sc; u++) {
                        int xx = x + (g.xo + i) * sc + u, yy = top + j * sc + v;
                        if (b.in(xx, yy)) b.px(xx, yy) = mix(col, b.px(xx, yy), aa);
                    }
            }
        x += g.adv * sc;
    }
    return x;
}
// words with a dark outline (readable over anything)
static void text_o(const Bd &b, int x, int y, const char *s, uint16_t col, int font, int sc = 1)
{
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
            if (dx || dy) text(b, x + dx * sc, y + dy * sc, s, 0, font, sc, 20);
    text(b, x, y, s, col, font, sc);
}

// ---------------------------------------------------------------- particles
void Scene::spawn(int kind, int board, float x, float y, int strength)
{
    const ThemeCol &c = THEMES[w && w->L ? w->L->theme : 0].c;
    int n = kind == EV_HIT ? 2 + strength / 40 : kind == EV_GEM ? 14 : kind == EV_GOAL ? 40 : kind == EV_FALL ? 12 : kind == EV_BUMP ? 10 : 18;
    for (int i = 0; i < n && npart < MAXPART; i++) {
        Particle &p = part[npart++];
        float a = (float)rand() / RAND_MAX * 6.2831853f, v = 20 + (float)rand() / RAND_MAX * (kind == EV_GOAL ? 140 : kind == EV_HIT ? 40 + strength : 90);
        p.x = x; p.y = y; p.vx = cosf(a) * v; p.vy = sinf(a) * v;
        p.max = p.life = 0.35f + (float)rand() / RAND_MAX * (kind == EV_GOAL ? 1.2f : 0.5f);
        p.board = (uint8_t)board;
        p.kind = (uint8_t)kind;
        static const uint32_t CONF[6] = {0xFF5577, 0xFFD040, 0x50E0FF, 0x80FF70, 0xC070FF, 0xFFFFFF};
        p.col = kind == EV_GEM ? c.gem : kind == EV_GOAL ? CONF[rand() % 6] : kind == EV_FALL ? 0x202020 : kind == EV_PORTAL ? 0xC080FF
              : kind == EV_GOAL_OPEN ? c.glow : kind == EV_SWITCH ? c.accent : 0xFFF0C0;
    }
}
void Scene::step(float dt)
{
    int k = 0;
    for (int i = 0; i < npart; i++) {
        Particle &p = part[i];
        p.life -= dt;
        if (p.life <= 0) continue;
        p.x += p.vx * dt; p.y += p.vy * dt;
        float drag = p.kind == EV_GOAL ? 1.5f : 4.0f;
        p.vx -= p.vx * drag * dt; p.vy -= p.vy * drag * dt;
        if (p.kind == EV_GOAL) p.vy += 60 * dt;
        part[k++] = p;
    }
    npart = k;
}

// ---------------------------------------------------------------- the pieces of a board
static inline uint32_t hash(int x, int y, int b) { uint32_t h = (uint32_t)(x * 73856093) ^ (uint32_t)(y * 19349663) ^ (uint32_t)(b * 83492791); return h ^ (h >> 13); }

static void floor_tile(const Bd &b, int x, int y, uint8_t t, const Theme &th, int tx, int ty, int board, float time, bool gates)
{
    const uint16_t *tx16 = t == T_ICE ? th.ice : t == T_SAND ? th.sand : th.floor[hash(tx, ty, board) & 3];
    tex(b, x, y, tx16);
    if (t == T_CONV_R || t == T_CONV_L || t == T_CONV_U || t == T_CONV_D) {
        // a belt: darker, chevrons running the way it pushes
        darken(b, x, y, 16, 16, 150);
        int ph = (int)(time * 24) & 7;
        uint16_t ch = C(th.c.accent);
        for (int j = 0; j < 16; j++)
            for (int i = 0; i < 16; i++) {
                int u = i, v = j;   // u along the belt, v across
                if (t == T_CONV_L) u = 15 - i;
                if (t == T_CONV_D) { u = j; v = i; }
                if (t == T_CONV_U) { u = 15 - j; v = i; }
                int across = abs(v - 8);
                int k = (u - ph - across + 64) & 7;
                if (k < 2 && across < 6 && b.in(x + i, y + j)) b.px(x + i, y + j) = mix(ch, b.px(x + i, y + j), 22);
            }
    } else if (t == T_SWITCH) {
        // a round button, lit once pressed
        uint16_t c = gates ? C(0x60FF80) : C(th.c.accent);
        for (int j = 0; j < 16; j++)
            for (int i = 0; i < 16; i++) {
                float dx = i - 7.5f, dy = j - 7.5f, d = sqrtf(dx * dx + dy * dy);
                if (!b.in(x + i, y + j)) continue;
                if (d < 5) b.px(x + i, y + j) = gates ? scale(c, 230) : scale(c, 200 + (int)((dy < 0) * 50));
                else if (d < 6.5f) b.px(x + i, y + j) = scale(b.px(x + i, y + j), 120);
            }
    } else if (t == T_GATE && gates) {
        // an open gate: slots in the floor where the bars went
        for (int k = 3; k < 16; k += 5) darken(b, x + k, y + 1, 2, 14, 90);
    } else if (t == T_START) {
        for (int j = 0; j < 16; j++)
            for (int i = 0; i < 16; i++) {
                float dx = i - 7.5f, dy = j - 7.5f, d = sqrtf(dx * dx + dy * dy);
                if (d > 5.2f && d < 6.4f && b.in(x + i, y + j)) b.px(x + i, y + j) = scale(b.px(x + i, y + j), 170);
            }
    }
}

// a pit: round, deep, a lit rim; lava in Ember
static void hole(const Bd &b, int x, int y, const Theme &th, int theme, float time, int tx, int ty)
{
    const float R = 7.2f;
    uint16_t pit = C(th.c.pit), rim = C(th.c.rim);
    float pulse = 0.5f + 0.5f * sinf(time * 3 + tx * 0.7f + ty * 1.3f);
    for (int j = -1; j < 17; j++)
        for (int i = -1; i < 17; i++) {
            int xx = x + i, yy = y + j;
            if (!b.in(xx, yy)) continue;
            float dx = i - 7.5f, dy = j - 7.5f, d = sqrtf(dx * dx + dy * dy);
            if (d > R + 1.2f) continue;
            uint16_t &p = b.px(xx, yy);
            if (d > R) { p = mix(rim, p, (int)((R + 1.2f - d) * 14)); continue; }   // the lit edge
            float k = d / R;
            if (theme == 2) {   // lava: bright in the middle, glowing
                float hot = (1 - k * k) * (0.75f + 0.25f * pulse);
                p = rgbf(120 + 135 * hot, 30 + 150 * hot * hot, 10 + 40 * hot * hot * hot);
            } else if (theme == 3) {   // the void, with a star or two
                p = (hash(i + tx * 16, j + ty * 16, 9) % 97 == 0) ? C(0xC0C0FF) : C(0x000004);
                if (k > 0.75f) p = mix(C(th.c.rim), p, (int)((k - 0.75f) * 60));
            } else {
                // depth: the far (lower right) wall lit, the near one in shadow
                float side = (dx + dy) / (R * 1.4f);
                float lit = cl(0.15f + 0.6f * k * k * (0.5f + side), 0, 1);
                p = mix(scale(rim, 160), pit, (int)(lit * 32));
            }
        }
}

// the goal: a swirl, grey until every gem is in
static void swirl(const Bd &b, int cx, int cy, float R, uint32_t c1, uint32_t c2, float time, bool live)
{
    for (int j = (int)(-R - 2); j <= (int)(R + 2); j++)
        for (int i = (int)(-R - 2); i <= (int)(R + 2); i++) {
            int xx = cx + i, yy = cy + j;
            if (!b.in(xx, yy)) continue;
            float dx = i + 0.5f, dy = j + 0.5f, d = sqrtf(dx * dx + dy * dy);
            if (d > R + 1.5f) continue;
            uint16_t &p = b.px(xx, yy);
            if (!live) {
                if (d > R - 1.5f) p = mix(C(0x808080), p, 20);
                else p = scale(p, 150);
                continue;
            }
            float a = atan2f(dy, dx);
            float s = sinf(a * 3 - d * 0.9f + time * 6) * 0.5f + 0.5f;
            uint16_t c = mix(C(c1), C(c2), (int)(s * 32));
            float edge = d > R ? (R + 1.5f - d) / 1.5f : 1;
            float glow = 1 - d / (R + 1.5f);
            p = mix(add(c, C(0xFFFFFF), (int)(glow * glow * 200)), p, (int)(edge * 30));
        }
}

static void gem(const Bd &b, int cx, int cy, const Theme &th, float time, int id)
{
    float bob = sinf(time * 3 + id) * 1.3f;
    cy += (int)lrintf(bob);
    uint16_t c = C(th.c.gem);
    // a soft shadow
    for (int i = -4; i <= 4; i++) if (b.in(cx + i, cy + 7 - (int)bob)) b.px(cx + i, cy + 7 - (int)bob) = scale(b.px(cx + i, cy + 7 - (int)bob), 170);
    for (int j = -6; j <= 5; j++)
        for (int i = -5; i <= 5; i++) {
            int xx = cx + i, yy = cy + j;
            if (!b.in(xx, yy)) continue;
            // a cut stone: the crown above, the pavilion below
            bool in = j < -1 ? (abs(i) <= 5 - (-1 - j) && j >= -4) : (abs(i) * 5 <= (5 - j) * 5 / 1 && j <= 5 && abs(i) <= 5 - j);
            if (j < -4 || !in) continue;
            int shade = j < -1 ? (i < 0 ? 330 : 260) : (i < 0 ? 210 : 150);
            if (j == -2) shade = 380;
            b.px(xx, yy) = scale(c, shade);
        }
    // the glint
    float tw = sinf(time * 4 + id * 1.7f);
    if (tw > 0.6f) {
        int L = tw > 0.9f ? 4 : 2;
        for (int k = -L; k <= L; k++) {
            if (b.in(cx - 2 + k, cy - 3)) b.px(cx - 2 + k, cy - 3) = 0xFFFF;
            if (b.in(cx - 2, cy - 3 + k)) b.px(cx - 2, cy - 3 + k) = 0xFFFF;
        }
    }
}

// a raised block (wall, closed gate, moving block): its shadow, its sides, its top
struct Block { float x, y, w, h; uint8_t kind, open; };   // kind 0 wall, 1 gate, 2 mover; open: sides facing the floor (1 N, 2 S, 4 W, 8 E)
static void block_shadow(const Bd &b, const Block &k, int by0)
{
    darken(b, (int)k.x + 3, (int)k.y + by0 + 4, (int)k.w, (int)k.h, 150);
}
static void block_body(const Bd &b, const Block &k, int by0, int ox, int oy, const Theme &th, int theme)
{
    int x = (int)lrintf(k.x), y = (int)lrintf(k.y) + by0, w = (int)k.w, h = (int)k.h;
    uint16_t s1 = C(k.kind == 2 ? th.c.accent : th.c.side), s2 = C(th.c.side2);
    if (k.kind == 2) s1 = scale(s1, 150), s2 = scale(C(th.c.accent), 90);
    int n = abs(ox) > abs(oy) ? abs(ox) : abs(oy);
    for (int s = 0; s < n; s++) {
        int dx = n ? ox * s / n : 0, dy = n ? oy * s / n : 0;
        fill(b, x + dx, y + dy, w, h, s < n / 2 ? s2 : s1);
    }
}
static void block_top(const Bd &b, const Block &k, int by0, int ox, int oy, const Theme &th, int theme, float time)
{
    int x = (int)lrintf(k.x) + ox, y = (int)lrintf(k.y) + by0 + oy, w = (int)k.w, h = (int)k.h;
    if (k.kind == 1) {   // a closed gate: bars
        fill(b, x, y, w, h, scale(C(th.c.side2), 200));
        for (int i = 2; i < w; i += 5) fill(b, x + i, y, 2, h, C(th.c.accent));
        fill(b, x, y, w, 1, scale(C(th.c.accent), 300));
        return;
    }
    if (k.kind == 2) {   // a moving block: the accent colour, glowing edge
        uint16_t c = C(th.c.accent);
        fill(b, x, y, w, h, scale(c, 170));
        fill(b, x + 2, y + 2, w - 4, h - 4, scale(c, 120));
        float p = 0.5f + 0.5f * sinf(time * 5);
        fill(b, x, y, w, 1, scale(c, 300 + (int)(p * 100)));
        fill(b, x, y, 1, h, scale(c, 260));
        return;
    }
    for (int ty = 0; ty < h; ty += 16)
        for (int tx = 0; tx < w; tx += 16) tex(b, x + tx, y + ty, th.wall);
    // the edges that face the floor: lit toward the light (up, left), dark away from it; neon glows
    if (theme == 3) {
        uint16_t g = C(th.c.accent), g2 = scale(C(th.c.accent), 110);
        if (k.open & 1) { fill(b, x, y, w, 1, g); fill(b, x, y + 1, w, 1, g2); }
        if (k.open & 2) { fill(b, x, y + h - 1, w, 1, g); fill(b, x, y + h - 2, w, 1, g2); }
        if (k.open & 4) { fill(b, x, y, 1, h, g); fill(b, x + 1, y, 1, h, g2); }
        if (k.open & 8) { fill(b, x + w - 1, y, 1, h, g); fill(b, x + w - 2, y, 1, h, g2); }
        return;
    }
    auto shade_row = [&](int yy, int k2) { for (int i = 0; i < w; i++) if (b.in(x + i, yy)) b.px(x + i, yy) = scale(b.px(x + i, yy), k2); };
    auto shade_col = [&](int xx, int k2) { for (int j = 0; j < h; j++) if (b.in(xx, y + j)) b.px(xx, y + j) = scale(b.px(xx, y + j), k2); };
    if (k.open & 1) { shade_row(y, 380); shade_row(y + 1, 310); }
    if (k.open & 4) { shade_col(x, 350); }
    if (k.open & 2) { shade_row(y + h - 1, 150); }
    if (k.open & 8) { shade_col(x + w - 1, 170); }
}

// the marble: a lit sphere whose stripe turns with it
static void marble(const Bd &b, float cx, float cy, float R, const int16_t *q16, int theme, const Theme &th, float dim)
{
    float qx = q16[0] / 16384.0f, qy = q16[1] / 16384.0f, qz = q16[2] / 16384.0f, qw = q16[3] / 16384.0f;
    // the inverse rotation (world -> marble), as a matrix
    float m[9] = {1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy + qz * qw), 2 * (qx * qz - qy * qw),
                  2 * (qx * qy - qz * qw), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz + qx * qw),
                  2 * (qx * qz + qy * qw), 2 * (qy * qz - qx * qw), 1 - 2 * (qx * qx + qy * qy)};
    static const float BASE[4][3] = {{205, 208, 218}, {215, 238, 255}, {52, 44, 48}, {30, 30, 52}};
    uint32_t sc = th.c.accent;
    float sr = (sc >> 16) & 255, sg = (sc >> 8) & 255, sb = sc & 255;
    const float Lx = -0.45f, Ly = -0.6f, Lz = 0.66f;
    for (int j = (int)floorf(cy - R - 1); j <= (int)ceilf(cy + R + 1); j++)
        for (int i = (int)floorf(cx - R - 1); i <= (int)ceilf(cx + R + 1); i++) {
            if (!b.in(i, j)) continue;
            float dx = i + 0.5f - cx, dy = j + 0.5f - cy, d2 = dx * dx + dy * dy;
            if (d2 > (R + 0.6f) * (R + 0.6f)) continue;
            float cov = cl(R + 0.5f - sqrtf(d2), 0, 1);
            float nx = dx / R, ny = dy / R, nz = sqrtf(fmaxf(0, 1 - nx * nx - ny * ny));
            // where this point is on the marble itself
            float px = m[0] * nx + m[1] * ny + m[2] * nz, py = m[3] * nx + m[4] * ny + m[5] * nz, pz = m[6] * nx + m[7] * ny + m[8] * nz;
            float r = BASE[theme][0], g = BASE[theme][1], bl = BASE[theme][2];
            if (fabsf(pz) < 0.3f) { r = sr; g = sg; bl = sb; }       // the band round its middle
            else if (px > 0.8f) { r *= 0.35f; g *= 0.35f; bl *= 0.35f; }   // a spot, to see it spin
            (void)py;
            float diff = fmaxf(0, nx * Lx + ny * Ly + nz * Lz);
            float hz = nz + 1, hx = nx + Lx, hy = ny + Ly;   // half vector toward the viewer
            float hl = 1 / sqrtf(hx * hx + hy * hy + hz * hz);
            float spec = powf(fmaxf(0, (nx * hx + ny * hy + nz * hz) * hl), 28);
            float k = (0.32f + 0.75f * diff) * dim;
            if (theme == 3 && fabsf(pz) < 0.3f) k = 1.2f * dim;    // neon glows
            uint16_t c = rgbf(r * k + 255 * spec * dim, g * k + 255 * spec * dim, bl * k + 255 * spec * dim);
            b.px(i, j) = mix(c, b.px(i, j), (int)(cov * 32));
        }
}

void render_board(const Scene &sc, int board, uint16_t *out, int W, int y0, int y1, int by0, bool swap)
{
    Bd b{out, W, y0, y1};
    const World &w = *sc.w;
    const Theme &th = THEMES[w.L->theme];
    int theme = w.L->theme;
    const TlState &s = sc.s;
    int BW = World::W(board), BH = World::H(board);
    bool gates = s.flags & 2, goal_open = s.flags & 1;
    // the margins around the board
    for (int y = y0; y < y1; y++)
        if (y < by0 || y >= by0 + BH * TILE) fill(b, 0, y, W, 1, scale(C(th.c.side2), 110));
    int r0 = (y0 - by0) / TILE - 1, r1 = (y1 - 1 - by0) / TILE + 1;
    if (r0 < 0) r0 = 0;
    if (r1 > BH - 1) r1 = BH - 1;
    // 1. floors
    for (int ty = r0; ty <= r1; ty++)
        for (int tx = 0; tx < BW; tx++) floor_tile(b, tx * TILE, ty * TILE + by0, w.at(board, tx, ty), th, tx, ty, board, sc.t, gates);
    // 2. pits, the goal, the portals
    for (int ty = r0; ty <= r1; ty++)
        for (int tx = 0; tx < BW; tx++) {
            uint8_t t = w.at(board, tx, ty);
            int x = tx * TILE, y = ty * TILE + by0;
            if (t == T_HOLE) hole(b, x, y, th, theme, sc.t, tx, ty);
            else if (t == T_GOAL) swirl(b, x + 8, y + 8, 7.0f, th.c.glow, th.c.gem, sc.t, goal_open);
            else if (t == T_PORTAL_A || t == T_PORTAL_B) swirl(b, x + 8, y + 8, 6.5f, t == T_PORTAL_A ? 0xB070FF : 0x40E0C0, 0x2010A0, sc.t * -1.3f, true);
        }
    // 3. what stands up: walls, closed gates, moving blocks, bumpers
    int ox = (int)lrintf(s.tx * 3 / 100.0f), oy = (int)lrintf(s.ty * 3 / 100.0f);
    static Block bl[TOP_W * TOP_H + 8];
    int nb = 0;
    for (int ty = r0 - 1 < 0 ? 0 : r0 - 1; ty <= (r1 + 1 < BH ? r1 + 1 : BH - 1); ty++)
        for (int tx = 0; tx < BW; tx++) {
            uint8_t t = w.at(board, tx, ty);
            if (t == T_WALL || (t == T_GATE && !gates)) {
                auto st = [&](int x2, int y2) { return x2 < 0 || y2 < 0 || x2 >= BW || y2 >= BH || w.solid(board, x2, y2, gates); };
                uint8_t open = (uint8_t)((!st(tx, ty - 1) ? 1 : 0) | (!st(tx, ty + 1) ? 2 : 0) | (!st(tx - 1, ty) ? 4 : 0) | (!st(tx + 1, ty) ? 8 : 0));
                bl[nb++] = {(float)tx * TILE, (float)ty * TILE, TILE, TILE, (uint8_t)(t == T_GATE), open};
            }
        }
    for (int i = 0; i < w.L->nmoves; i++)
        if (w.L->moves[i].board == board) { Block k; w.block(i, s.t_ms, &k.x, &k.y, &k.w, &k.h); k.kind = 2; k.open = 15; bl[nb++] = k; }
    for (int i = 0; i < nb; i++) block_shadow(b, bl[i], by0);
    // bumpers: a shadow, a short cylinder, a lit cap
    for (int ty = r0; ty <= r1; ty++)
        for (int tx = 0; tx < BW; tx++)
            if (w.at(board, tx, ty) == T_BUMPER) {
                int cx = tx * TILE + 8, cy = ty * TILE + 8 + by0;
                for (int j = -9; j <= 10; j++)
                    for (int i = -9; i <= 10; i++) {
                        int xx = cx + i, yy = cy + j;
                        if (!b.in(xx, yy)) continue;
                        float d0 = sqrtf((i - 3.f) * (i - 3.f) + (j - 4.f) * (j - 4.f));
                        if (d0 < 6.5f) b.px(xx, yy) = scale(b.px(xx, yy), 150);
                    }
                uint16_t bc = C(th.c.bump);
                for (int j = -9; j <= 9; j++)
                    for (int i = -9; i <= 9; i++) {
                        int xx = cx + i + ox, yy = cy + j + oy;
                        if (!b.in(xx, yy)) continue;
                        float d = sqrtf((float)(i * i + j * j));
                        if (d > 6.5f) continue;
                        float k = d < 4 ? 1.0f : 0.7f;
                        if (d >= 4 && d < 5) k = 1.3f;
                        if (i + j < -4 && d < 4) k = 1.4f;
                        b.px(xx, yy) = scale(bc, (int)(k * 256 * (0.8f + 0.2f * sinf(sc.t * 8))));
                    }
            }
    for (int i = 0; i < nb; i++) block_body(b, bl[i], by0, ox, oy, th, theme);
    for (int i = 0; i < nb; i++) block_top(b, bl[i], by0, ox, oy, th, theme, sc.t);
    // 4. gems still to take
    for (int ty = r0; ty <= r1; ty++)
        for (int tx = 0; tx < BW; tx++) {
            int g = w.gem(board, tx, ty);
            if (g >= 0 && !((s.gems >> g) & 1)) gem(b, tx * TILE + 8, ty * TILE + 8 + by0, th, sc.t, g);
        }
    // 5. the marble
    if ((s.flags & 4) && s.screen == board) {
        float bx = s.x / 16.0f, by = s.y / 16.0f + by0;
        float R = BALL_R, dim = 1;
        if (s.fall) { float f = s.fall / 255.0f; R *= 1 - 0.75f * f; dim = 1 - 0.8f * f; }
        // its shadow, a little down and right
        for (int j = -7; j <= 8; j++)
            for (int i = -7; i <= 8; i++) {
                int xx = (int)bx + i + 2, yy = (int)by + j + 3;
                if (!b.in(xx, yy)) continue;
                float d = sqrtf((float)(i * i + j * j));
                if (d < R + 1.5f) b.px(xx, yy) = scale(b.px(xx, yy), 110 + (int)(d * 15));
            }
        marble(b, bx + s.tx * 1.2f / 100, by + s.ty * 1.2f / 100, R, s.q, theme, th, dim);
    }
    // 6. sparks
    for (int i = 0; i < sc.npart; i++) {
        const Particle &p = sc.part[i];
        if (p.board != board) continue;
        int x = (int)p.x, y = (int)p.y + by0;
        int a = (int)(p.life / p.max * 256);
        uint16_t c = C(p.col);
        if (p.kind == EV_FALL) { if (b.in(x, y)) b.px(x, y) = scale(b.px(x, y), 160); continue; }
        if (b.in(x, y)) b.px(x, y) = add(b.px(x, y), c, a);
        if (p.kind == EV_GOAL || p.kind == EV_GEM) {
            if (b.in(x + 1, y)) b.px(x + 1, y) = add(b.px(x + 1, y), c, a / 2);
            if (b.in(x, y + 1)) b.px(x, y + 1) = add(b.px(x, y + 1), c, a / 2);
        }
    }
    if (swap) for (int i = 0; i < W * (y1 - y0); i++) out[i] = (uint16_t)(out[i] << 8 | out[i] >> 8);
}

// ---------------------------------------------------------------- the bar above the CYD's board
static void fmt_time(char *o, int n, uint32_t ms) { snprintf(o, n, "%u:%02u.%u", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60), (unsigned)(ms / 100 % 10)); }

void render_bar(const Scene &sc, uint16_t *out, int y0, int y1, bool swap)
{
    Bd b{out, 320, y0, y1};
    const World &w = *sc.w;
    const Theme &th = THEMES[w.L->theme];
    for (int y = y0; y < y1 && y < TOP_Y0; y++) fill(b, 0, y, 320, 1, mix(C(th.c.side2), 0, 12 + y));
    if (y0 < TOP_Y0) {
        char t[48];
        snprintf(t, sizeof t, "%d-%d", w.idx / 4 + 1, w.idx % 4 + 1);
        int x = text(b, 4, 12, t, C(th.c.accent), 2);
        text(b, x + 5, 12, w.L->name, C(0xF0F0F0), 0);
        // gems
        int got = 0;
        for (int i = 0; i < w.ngems; i++) got += (sc.s.gems >> i) & 1;
        snprintf(t, sizeof t, "%d/%d", got, w.ngems);
        int gx = 176;
        uint16_t gc = C(th.c.gem);
        for (int j = 0; j < 9; j++) for (int i = -4; i <= 4; i++) if (abs(i) <= (j < 3 ? 2 + j : 8 - j) && b.in(gx + i, 3 + j)) b.px(gx + i, 3 + j) = j < 3 ? scale(gc, 320) : gc;
        text(b, gx + 7, 12, t, got == w.ngems ? C(0x80FF90) : C(0xF0F0F0), 2);
        // the clock, and the stars it is still worth
        fmt_time(t, sizeof t, sc.s.t_ms);
        uint32_t ms = sc.s.t_ms;
        int stars = ms <= w.L->par3 * 1000u ? 3 : ms <= w.L->par2 * 1000u ? 2 : 1;
        int tx = 316 - text_w(t, 1);
        text(b, tx, 12, t, C(0xFFFFFF), 1);
        for (int k = 0; k < 3; k++) {
            int cx = 236 + k * 9, cy = 7;
            uint16_t c = k < stars ? C(0xFFD040) : C(0x505050);
            for (int j = -3; j <= 3; j++) for (int i = -3; i <= 3; i++) if (abs(i) + abs(j) <= 3 && b.in(cx + i, cy + j)) b.px(cx + i, cy + j) = c;
        }
    }
    if (swap) for (int i = 0; i < 320 * (y1 - y0); i++) out[i] = (uint16_t)(out[i] << 8 | out[i] >> 8);
}

// ---------------------------------------------------------------- words over everything
void render_banner(const Scene &sc, uint16_t *out, int W, int H, int y0, int y1, bool swap)
{
    Bd b{out, W, y0, y1};
    const World &w = *sc.w;
    const Theme &th = THEMES[w.L->theme];
    const TlState &s = sc.s;
    char t[64];
    auto centre = [&](int y, const char *str, uint16_t c, int font, int scl) { text_o(b, (W - text_w(str, font, scl)) / 2, y, str, c, font, scl); };
    if (s.mode == MODE_TITLE) {
        // the name, breathing
        float p = 0.5f + 0.5f * sinf(sc.t * 2);
        darken(b, 0, H / 2 - 44, W, 70, 120);
        centre(H / 2 - 6, "TILT WORLDS", scale(C(th.c.accent), 300 + (int)(p * 120)), 2, 3);
        centre(H / 2 + 16, "tilt the microDeck to roll the marble", C(0xE0E0E0), 0, 1);
        if (fmodf(sc.t, 1.2f) < 0.8f) centre(H - 14, "Enter: play", C(0xFFFFFF), 2, 1);
    } else if (s.mode == MODE_SELECT) {
        darken(b, 0, H - 46, W, 46, 90);
        snprintf(t, sizeof t, "%s  %d-%d", th.name, w.idx / 4 + 1, w.idx % 4 + 1);
        centre(H - 30, t, C(th.c.accent), 2, 1);
        centre(H - 10, w.L->name, C(0xFFFFFF), 1, 2);
    } else if (s.mode == MODE_READY) {
        darken(b, 0, H / 2 - 30, W, 60, 160);
        if (s.ready_count) { snprintf(t, sizeof t, "%d", s.ready_count); centre(H / 2 + 18, t, C(0xFFFFFF), 2, 4); }
        else centre(H / 2 + 12, "ROLL!", C(th.c.accent), 2, 3);
        centre(H / 2 - 18, "hold it the way you like to play", C(0xD0D0D0), 0, 1);
    } else if (s.mode == MODE_PAUSE) {
        darken(b, 0, y0, W, y1 - y0, 140);
        centre(H / 2 - 4, "PAUSED", C(0xFFFFFF), 2, 3);
        centre(H / 2 + 18, "Enter resume  R restart  C level here  Esc menu", C(0xC0C0C0), 0, 1);
    } else if (s.mode == MODE_WON) {
        darken(b, 0, H / 2 - 50, W, 100, 140);
        centre(H / 2 - 26, "CLEAR!", C(th.c.accent), 2, 3);
        // the stars, popping in one after another
        for (int k = 0; k < 3; k++) {
            int cx = W / 2 - 36 + k * 36, cy = H / 2 + 2;
            bool lit = k < s.stars;
            int r = 12;
            uint16_t c = lit ? C(0xFFD040) : C(0x404040);
            for (int j = -r; j <= r; j++)
                for (int i = -r; i <= r; i++) {
                    float a = atan2f((float)j, (float)i), d = sqrtf((float)(i * i + j * j));
                    float rr = r * (0.55f + 0.45f * fabsf(cosf(a * 2.5f + 1.57f)));
                    if (d <= rr && b.in(cx + i, cy + j)) b.px(cx + i, cy + j) = d < rr - 1.5f ? (lit && i + j < 0 ? scale(c, 300) : c) : scale(c, 160);
                }
        }
        fmt_time(t, sizeof t, s.t_ms);
        centre(H / 2 + 34, t, C(0xFFFFFF), 1, 1);
        centre(H / 2 + 48, "Enter next   R again", C(0xC0C0C0), 0, 1);
    }
    if (swap) for (int i = 0; i < W * (y1 - y0); i++) out[i] = (uint16_t)(out[i] << 8 | out[i] >> 8);
}

// ---------------------------------------------------------------- for the Cardputer's menus
int ui_width(const char *s, int font, int sc) { return text_w(s, font, sc); }
void ui_text(uint16_t *fb, int W, int H, int x, int y, const char *s, uint32_t rgb, int font, int sc, bool outline)
{
    Bd b{fb, W, 0, H};
    if (outline) text_o(b, x, y, s, C(rgb), font, sc);
    else text(b, x, y, s, C(rgb), font, sc);
}
void ui_dim(uint16_t *fb, int W, int H, int x, int y, int w, int h, int k) { Bd b{fb, W, 0, H}; darken(b, x, y, w, h, k); }
void ui_fill(uint16_t *fb, int W, int H, int x, int y, int w, int h, uint32_t rgb) { Bd b{fb, W, 0, H}; fill(b, x, y, w, h, C(rgb)); }
void ui_star(uint16_t *fb, int W, int H, int cx, int cy, int r, bool lit)
{
    Bd b{fb, W, 0, H};
    uint16_t c = lit ? C(0xFFD040) : C(0x505050);
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++) {
            float a = atan2f((float)j, (float)i), d = sqrtf((float)(i * i + j * j));
            float rr = r * (0.5f + 0.5f * fabsf(cosf(a * 2.5f + 1.57f)));
            if (d <= rr && b.in(cx + i, cy + j)) b.px(cx + i, cy + j) = c;
        }
}
