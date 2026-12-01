#include "scene.h"
#include "level.h"
#include "carart.h"
#include "game.h"
#include "ui.h"
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define BIG_ALLOC(n) heap_caps_malloc(n, MALLOC_CAP_8BIT)
#else
#define BIG_ALLOC(n) malloc(n)
#endif

namespace scene {
using namespace cb;

namespace {

Level s_L;
int s_level = -1, s_car = -1;
uint16_t *s_bg[NB];
Tex s_tex;                       // the player's car
constexpr int TEXMAX = 7400;     // the biggest car's texels (a pickup), also the bake's scratch
uint16_t *s_tc;
uint8_t *s_ta;

struct C3 { float r, g, b; };
inline C3 rgb(uint32_t c) { return {((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f}; }
inline C3 mul(C3 c, float k) { return {c.r * k, c.g * k, c.b * k}; }
inline C3 mul3(C3 c, C3 k) { return {c.r * k.r, c.g * k.g, c.b * k.b}; }
inline C3 lerp(C3 a, C3 b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
inline float cover_m(float d) { return clampf(0.5f - d * PPM, 0, 1); }   // a distance in metres -> pixel coverage

inline float vnoise(float x, float y, uint32_t seed)
{
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - ix, fy = y - iy;
    float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    float a = (hash2(ix, iy, seed) & 0xFFFF) / 32767.5f - 1, b = (hash2(ix + 1, iy, seed) & 0xFFFF) / 32767.5f - 1;
    float c = (hash2(ix, iy + 1, seed) & 0xFFFF) / 32767.5f - 1, d = (hash2(ix + 1, iy + 1, seed) & 0xFFFF) / 32767.5f - 1;
    float top = a + (b - a) * sx, bot = c + (d - c) * sx;
    return top + (bot - top) * sy;
}
inline float grain(int x, int y, uint32_t seed) { return (hash2(x, y, seed) & 255) / 255.0f - 0.5f; }

// ---------------------------------------------------------------- the light over the whole lot
C3 s_grade = {1, 1, 1}, s_pool_tint = {1, 0.9f, 0.7f};
float s_sun_x = 0.26f, s_sun_y = 0.34f, s_shadow = 0.42f;

int s_light[16], s_nlight;   // the lamps' pools (prim numbers)
float pools(float wx, float wy)   // the lamps' pools of light: 0 none .. 1 under one
{
    float k = 0;
    for (int j = 0; j < s_nlight; j++) {
        const Prim &p = s_L.p[s_light[j]];
        float dx = (wx - p.x) / (p.hx + 0.01f), dy = (wy - p.y) / (p.hy + 0.01f);
        float q = dx * dx + dy * dy;
        if (q < 1) k += (1 - q) * (1 - q);
    }
    return fmn(k, 1);
}
C3 light_at(int x, int y)   // what the light does to a colour at this pixel
{
    float nx = (x - W / 2.0f) / (W / 2.0f), ny = (y - H / 2.0f) / (H / 2.0f);
    float vig = 1 - 0.085f * (nx * nx + ny * ny) - 0.04f * (nx * nx * ny * ny);
    float p = pools((x + 0.5f) / PPM, (y + 0.5f) / PPM);
    C3 g = mul(s_grade, vig);
    if (p > 0) g = {g.r + p * 0.42f * s_pool_tint.r, g.g + p * 0.42f * s_pool_tint.g, g.b + p * 0.42f * s_pool_tint.b};
    return g;
}

struct Box { int x0, y0, x1, y1; };
Box s_box[MAXPRIM];   // each prim's pixels (with its shadow)

// the prim's footprint as a rounded box (for shadows): false if it has none
float height_of(const Prim &p)
{
    switch (p.kind) {
        case P_CAR: return p.model == M_VAN ? 1.9f : p.model == M_SUV ? 1.65f : 1.4f;
        case P_WALL: return 2.6f;
        case P_PILLAR: return 0;
        case P_HEDGE: return 1.1f;
        case P_BIN: return 1.0f;
        case P_AREA: return p.mat == MAT_ROOF ? 6.0f : -1;
        case P_CURB: return 0.12f;
        default: return -1;
    }
}
float footprint(const Prim &p, float lx, float ly)
{
    switch (p.kind) {
        case P_CAR: return sd_box(lx, ly, p.hx - 0.05f, p.hy - 0.05f, 0.35f);
        case P_HEDGE: return sd_box(lx, ly, p.hx, p.hy, 0.2f);
        case P_BIN: return sd_box(lx, ly, p.hx, p.hy, 0.05f);
        case P_PILLAR: return sd_box(lx, ly, p.hx, p.hy, 0.04f);
        default: return sd_box(lx, ly, p.hx, p.hy, p.r);
    }
}

// ---------------------------------------------------------------- phase 1: the ground, into a strip (RGB888)
// (a strip is ten rows; the two cores can paint different ones at once)
struct Strip {
uint8_t *S;
int sy0, sy1;
inline uint8_t *at(int x, int y) { return S + ((y - sy0) * W + x) * 3; }
inline C3 get(int x, int y) { uint8_t *p = at(x, y); return {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f}; }
inline void set(int x, int y, C3 c)
{
    uint8_t *p = at(x, y);
    p[0] = (uint8_t)(clampf(c.r, 0, 1) * 255 + 0.5f);
    p[1] = (uint8_t)(clampf(c.g, 0, 1) * 255 + 0.5f);
    p[2] = (uint8_t)(clampf(c.b, 0, 1) * 255 + 0.5f);
}
inline void blend(int x, int y, C3 c, float a)
{
    if (a <= 0) return;
    if (a >= 1) { set(x, y, c); return; }
    set(x, y, lerp(get(x, y), c, a));
}
inline void darken(int x, int y, float k) { if (k < 1) set(x, y, mul(get(x, y), k)); }

void ground_px(int x, int y)
{
    float wx = (x + 0.5f) / PPM, wy = (y + 0.5f) / PPM;
    C3 g = rgb(s_L.ground);
    float n = vnoise(wx * 0.45f, wy * 0.45f, 11) * 0.045f + vnoise(wx * 1.9f, wy * 1.9f, 12) * 0.025f + grain(x, y, 13) * 0.07f;
    uint32_t h = hash2(x, y, 14);
    if ((h & 31) == 0) n += 0.06f;
    if (((h >> 5) & 63) == 0) n -= 0.05f;
    set(x, y, mul(g, 1 + n));
}

C3 mat_color(const Prim &p, int idx, int x, int y, float wx, float wy, float lx, float ly, float sd, float &alpha)
{
    switch (p.mat) {
        case MAT_GRASS: {
            C3 c = rgb(0x557F3E);
            float n = vnoise(wx * 0.8f, wy * 0.8f, 21) * 0.08f + vnoise(wx * 3.5f, wy * 3.5f, 22) * 0.06f + grain(x, y, 23) * 0.12f;
            c = mul(c, 1 + n);
            c.r += vnoise(wx * 0.35f, wy * 0.35f, 24) * 0.03f;
            return c;
        }
        case MAT_PAVE: {
            C3 c = rgb(0xB2AFA7);
            float u = lx + 50, v = ly + 50;
            int iu = (int)(u / 0.9f), iv = (int)(v / 0.9f);
            float fu = u - iu * 0.9f, fv = v - iv * 0.9f;
            float slab = ((hash2(iu, iv, idx) & 255) / 255.0f - 0.5f) * 0.05f;
            float joint = fmn(fmn(fu, 0.9f - fu), fmn(fv, 0.9f - fv));
            float k = 1 + slab + grain(x, y, 31) * 0.05f + vnoise(wx * 1.3f, wy * 1.3f, 32) * 0.03f;
            if (joint < 0.035f) k *= 0.83f;
            return mul(c, k);
        }
        case MAT_CONCRETE: {
            C3 c = p.rgb ? rgb(p.rgb) : rgb(0x9D9B95);
            float u = lx + 60, v = ly + 60;
            float fu = fmodf(u, 3.0f), fv = fmodf(v, 3.0f);
            float k = 1 + grain(x, y, 41) * 0.05f + vnoise(wx * 0.9f, wy * 0.9f, 42) * 0.04f;
            if (fmn(fu, 3 - fu) < 0.03f || fmn(fv, 3 - fv) < 0.03f) k *= 0.86f;
            return mul(c, k);
        }
        case MAT_HATCH: {
            float u = (lx + ly) * 0.7071f + 40;
            float f = fmodf(u, 0.75f);
            float stripe = clampf((0.16f - f) * PPM + 0.5f, 0, 1) * clampf(f * PPM + 0.5f, 0, 1);
            float border = clampf((sd + 0.1f) * PPM + 0.5f, 0, 1);
            alpha *= fmx(stripe, border) * (0.78f + 0.15f * vnoise(wx * 3, wy * 3, 51));
            return rgb(p.rgb);
        }
        case MAT_DARK: {
            C3 c = rgb(0x3A332C);
            float k = 1 + grain(x, y, 61) * 0.2f;
            float g = fmodf(lx + ly + 20, 0.16f);
            if (g < 0.04f && sd < -0.08f) k *= 1.25f;   // the grate
            if (sd > -0.06f) c = rgb(0x6F6C66);
            return mul(c, k);
        }
        case MAT_GRAVEL: return mul(rgb(0x8E8577), 1 + grain(x, y, 71) * 0.25f);
        default: return mul(rgb(0x3B3E43), 1 + grain(x, y, 81) * 0.06f);
    }
}

void roof_px(const Prim &p, int idx, int x, int y, float wx, float wy, float lx, float ly, float sd, float a)
{
    C3 c = p.rgb ? rgb(p.rgb) : rgb(0x8A8378);
    float k = 1 + grain(x, y, 90 + idx) * 0.10f + vnoise(wx * 0.6f, wy * 0.6f, 91) * 0.05f;
    if (sd > -0.32f) k *= 1.13f;                                       // the parapet
    else if (sd > -0.40f) k *= 0.72f;                                  // its shadow inside
    // a plant room or two
    Rng r(idx * 131 + 7);
    for (int u = 0; u < 2; u++) {
        float ux = r.r(-0.6f, 0.6f) * fmx(p.hx - 1.5f, 0), uy = r.r(-0.6f, 0.6f) * fmx(p.hy - 1.5f, 0);
        float d = sd_box(lx - ux, ly - uy, 0.7f, 0.5f, 0.05f);
        float ds = sd_box(lx - ux - 0.25f, ly - uy - 0.32f, 0.7f, 0.5f, 0.1f);
        if (p.hx < 1.6f || p.hy < 1.6f) continue;
        if (d < 0) {
            c = rgb(0xC6C8C9);
            k = 1 + grain(x, y, 95) * 0.04f;
            if (fmodf(lx - ux + 10, 0.14f) < 0.05f && fabsf(ly - uy) < 0.35f) k *= 0.7f;
            if (d > -0.04f) k *= 0.8f;
        } else if (ds < 0.05f) k *= 0.78f;
    }
    blend(x, y, mul(c, k), a);
}

// the things that stand on the ground (no textures): kerbs, walls, columns, hedges, posts, bins
void object_px(const Prim &p, int idx, int x, int y, float wx, float wy, float lx, float ly)
{
    switch (p.kind) {
        case P_CURB: {
            float sd = sd_box(lx, ly, p.hx, p.hy, p.r);
            float a, t;
            if (p.flags == 1) {   // a ring round an island, 0.2 m wide inside its edge
                a = cover_m(sd) * clampf((sd + 0.2f) * PPM + 0.5f, 0, 1);
                t = clampf(-sd / 0.2f, 0, 1);
            } else {
                a = cover_m(sd);
                t = clampf((ly + p.hy) / (2 * p.hy), 0, 1);
            }
            if (a <= 0) return;
            C3 c = rgb(0xC5C2BA);
            float k = 1.04f - 0.2f * t * t + grain(x, y, 101) * 0.05f;
            if (sd > -0.03f) k *= 0.7f;
            blend(x, y, mul(c, k), a);
            return;
        }
        case P_WALL: {
            float sd = sd_box(lx, ly, p.hx, p.hy, 0);
            float a = cover_m(sd);
            if (a <= 0) return;
            C3 c = p.rgb ? rgb(p.rgb) : rgb(0x9E9C96);
            float k = 1 + grain(x, y, 111) * 0.05f + vnoise(wx * 1.5f, wy * 1.5f, 112) * 0.04f;
            if (sd > -0.08f) k *= 1.1f;
            blend(x, y, mul(c, k), a);
            return;
        }
        case P_PILLAR: {
            float sd = sd_box(lx, ly, p.hx, p.hy, 0.04f);
            float a = cover_m(sd);
            if (a <= 0) return;
            C3 c = rgb(0xB8B5AD);
            float k = 1 + grain(x, y, 121) * 0.04f;
            if (sd > -0.1f) {
                float s = fmodf((lx + ly + 10) * 3.2f, 1.0f);
                c = s < 0.5f ? rgb(0xE6B42C) : rgb(0x2A2A2C);
            }
            blend(x, y, mul(c, k), a);
            return;
        }
        case P_HEDGE: {
            float sd = sd_box(lx, ly, p.hx, p.hy, 0.2f) + vnoise(wx * 5, wy * 5, 131) * 0.05f;
            float a = cover_m(sd);
            if (a <= 0) return;
            C3 c = rgb(0x375F33);
            float k = 1 + vnoise(wx * 4.5f, wy * 4.5f, 132) * 0.2f + grain(x, y, 133) * 0.14f;
            k *= 0.8f + 0.25f * smooth(0, 0.35f, -sd);
            k *= 1 - 0.1f * (lx / (p.hx + 0.1f) + ly / (p.hy + 0.1f)) * 0.5f;
            blend(x, y, mul(c, k), a);
            return;
        }
        case P_POST: {
            float dx = wx - p.x, dy = wy - p.y, d = sqrtf(dx * dx + dy * dy) - p.r;
            float a = cover_m(d);
            if (a <= 0) return;
            float hl = expf(-((dx + p.r * 0.35f) * (dx + p.r * 0.35f) + (dy + p.r * 0.35f) * (dy + p.r * 0.35f)) / (p.r * p.r * 0.3f));
            C3 c = lerp(rgb(0xD9A520), rgb(0xFFF2C0), hl * 0.7f);
            if (d > -0.03f) c = mul(c, 0.55f);
            blend(x, y, c, a);
            return;
        }
        case P_BIN: {
            float sd = sd_box(lx, ly, p.hx, p.hy, 0.05f);
            float a = cover_m(sd);
            if (a <= 0) return;
            C3 c = rgb(p.rgb);
            float k = 1 + grain(x, y, 141) * 0.05f;
            if (fabsf(lx - p.hx * 0.55f) < 0.03f) k *= 0.6f;
            if (lx > p.hx * 0.55f) k *= 0.8f;
            if (sd > -0.04f) k *= 0.7f;
            blend(x, y, mul(c, k), a);
            return;
        }
        default: return;
    }
}

void paint_strip()
{
    const Level &L = s_L;
    for (int y = sy0; y < sy1; y++)
        for (int x = 0; x < W; x++) ground_px(x, y);
    // the ground: areas, paint, stains, drains, in order
    for (int i = 0; i < L.np; i++) {
        const Prim &p = L.p[i];
        const Box &b = s_box[i];
        if (b.y1 < sy0 || b.y0 >= sy1) continue;
        bool ground = (p.kind == P_AREA && p.mat != MAT_ROOF && p.mat != MAT_LIGHT) || p.kind == P_LINE || p.kind == P_ARROW ||
                      p.kind == P_STAIN || p.kind == P_DRAIN;
        if (!ground) continue;
        Frame f(p.x, p.y, p.a);
        int ya = b.y0 > sy0 ? b.y0 : sy0, yb = b.y1 < sy1 ? b.y1 : sy1;
        for (int y = ya; y < yb; y++)
            for (int x = b.x0; x < b.x1; x++) {
                float wx = (x + 0.5f) / PPM, wy = (y + 0.5f) / PPM;
                V2 l = f.to_local(wx, wy);
                switch (p.kind) {
                    case P_AREA: {
                        float sd = sd_box(l.x, l.y, p.hx, p.hy, p.r);
                        float a = cover_m(sd);
                        if (a <= 0) break;
                        C3 c = mat_color(p, i, x, y, wx, wy, l.x, l.y, sd, a);
                        blend(x, y, c, a);
                        break;
                    }
                    case P_LINE: {
                        float d = sd_seg(wx, wy, p.x, p.y, p.x2, p.y2) - p.w / 2;
                        float a = cover_m(d);
                        if (a <= 0) break;
                        if (p.hx > 0) {
                            float dx = p.x2 - p.x, dy = p.y2 - p.y, ll = sqrtf(dx * dx + dy * dy);
                            float s = ((wx - p.x) * dx + (wy - p.y) * dy) / ll + 40 * (p.hx + p.hy);
                            float m = fmodf(s, p.hx + p.hy);
                            a *= clampf((p.hx - m) * PPM + 0.5f, 0, 1) * clampf(m * PPM + 0.5f, 0, 1);
                        }
                        a *= 0.8f + 0.16f * vnoise(wx * 3.1f, wy * 3.1f, 151) + grain(x, y, 152) * 0.1f;
                        blend(x, y, rgb(p.rgb), a);
                        break;
                    }
                    case P_ARROW: {
                        float h = p.hx / 2;
                        float shaft = sd_box(l.x + 0.375f, l.y, h - 0.375f, 0.11f, 0);
                        float head = fmx((h - 0.75f) - l.x, (fabsf(l.y) - 0.42f * (h - l.x) / 0.75f) * 0.87f);
                        head = fmx(head, l.x - h);
                        float a = cover_m(fmn(shaft, head)) * (0.78f + 0.16f * vnoise(wx * 3, wy * 3, 161));
                        blend(x, y, rgb(p.rgb), a);
                        break;
                    }
                    case P_STAIN: {
                        float qx = l.x / p.hx, qy = l.y / p.hy;
                        float q = sqrtf(qx * qx + qy * qy) + vnoise(wx * 2.5f, wy * 2.5f, 171 + i) * 0.3f;
                        float a = (1 - smooth(0.35f, 1.0f, q)) * 0.42f;
                        if (a > 0) set(x, y, mul3(get(x, y), {1 - a * 0.62f, 1 - a * 0.6f, 1 - a * 0.52f}));
                        break;
                    }
                    case P_DRAIN: {
                        float sd = sd_box(l.x, l.y, p.hx, p.hy, p.flags ? p.hx : 0.03f);
                        float a = cover_m(sd);
                        if (a <= 0) break;
                        C3 c = rgb(0x2E3033);
                        if (sd > -0.04f) c = rgb(0x6B6D70);
                        else if (fmodf(l.x + 10, 0.09f) < 0.035f) c = rgb(0x161718);
                        blend(x, y, c, a);
                        break;
                    }
                }
            }
    }
    // the shadows (and the dark where things meet the ground)
    for (int i = 0; i < L.np; i++) {
        const Prim &p = L.p[i];
        const Box &b = s_box[i];
        if (b.y1 < sy0 || b.y0 >= sy1) continue;
        float h = p.kind == P_TREE ? 4.0f : p.kind == P_BUSH ? 0.7f : p.kind == P_POST ? 1.0f : height_of(p);
        if (h < 0) continue;
        float ox = s_sun_x * h, oy = s_sun_y * h;
        if (p.kind == P_AREA && p.mat == MAT_ROOF) ox = fmn(ox, 2.2f), oy = fmn(oy, 2.6f);
        float blur = 0.12f + 0.06f * h;
        Frame f(p.x, p.y, p.a);
        int ya = b.y0 > sy0 ? b.y0 : sy0, yb = b.y1 < sy1 ? b.y1 : sy1;
        for (int y = ya; y < yb; y++)
            for (int x = b.x0; x < b.x1; x++) {
                float wx = (x + 0.5f) / PPM, wy = (y + 0.5f) / PPM;
                float a_sh = 0, a_ao = 0;
                if (p.kind == P_TREE || p.kind == P_BUSH) {
                    float cr = p.kind == P_TREE ? p.hx * 0.88f : p.r;
                    float dx = wx - p.x - ox, dy = wy - p.y - oy, d = sqrtf(dx * dx + dy * dy) - cr;
                    a_sh = (1 - smooth(-0.5f, 0.45f, d)) * (s_shadow * 0.92f);
                } else if (p.kind == P_POST) {
                    float d = sd_seg(wx, wy, p.x, p.y, p.x + ox * 2.4f, p.y + oy * 2.4f) - p.r * 0.7f;
                    a_sh = (1 - smooth(-0.06f, 0.1f, d)) * s_shadow * 0.8f;
                    float d0 = sqrtf((wx - p.x) * (wx - p.x) + (wy - p.y) * (wy - p.y)) - p.r;
                    if (d0 > 0) a_ao = (1 - smooth(0, 0.18f, d0)) * 0.3f;
                } else {
                    V2 l = f.to_local(wx - ox, wy - oy);
                    float d = footprint(p, l.x, l.y);
                    a_sh = (1 - smooth(-blur, blur, d)) * s_shadow;
                    V2 l0 = f.to_local(wx, wy);
                    float d0 = footprint(p, l0.x, l0.y);
                    if (d0 > 0) a_ao = (1 - smooth(0, p.kind == P_CURB ? 0.08f : 0.3f, d0)) * (p.kind == P_CURB ? 0.25f : 0.36f);
                    else a_sh = 0;   // under it: drawn over anyway
                    if (p.kind == P_CURB) a_sh = 0;
                }
                float k = (1 - a_sh) * (1 - a_ao);
                darken(x, y, k);
            }
    }
    // what stands on the ground
    for (int i = 0; i < L.np; i++) {
        const Prim &p = L.p[i];
        const Box &b = s_box[i];
        if (b.y1 < sy0 || b.y0 >= sy1) continue;
        bool roof = p.kind == P_AREA && p.mat == MAT_ROOF;
        if (!roof && p.kind != P_CURB && p.kind != P_WALL && p.kind != P_PILLAR && p.kind != P_HEDGE && p.kind != P_POST && p.kind != P_BIN)
            continue;
        Frame f(p.x, p.y, p.a);
        int ya = b.y0 > sy0 ? b.y0 : sy0, yb = b.y1 < sy1 ? b.y1 : sy1;
        for (int y = ya; y < yb; y++)
            for (int x = b.x0; x < b.x1; x++) {
                float wx = (x + 0.5f) / PPM, wy = (y + 0.5f) / PPM;
                V2 l = f.to_local(wx, wy);
                if (roof) {
                    float sd = sd_box(l.x, l.y, p.hx, p.hy, 0);
                    float a = cover_m(sd);
                    if (a > 0) roof_px(p, i, x, y, wx, wy, l.x, l.y, sd, a);
                } else object_px(p, i, x, y, wx, wy, l.x, l.y);
            }
    }
    // the light
    for (int y = sy0; y < sy1; y++)
        for (int x = 0; x < W; x++) set(x, y, mul3(get(x, y), light_at(x, y)));
}

// strip (RGB888) -> background (big-endian RGB565), ordered dither
void store_strip()
{
    static const uint8_t BAYER[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    for (int y = sy0; y < sy1; y++) {
        uint16_t *row = s_bg[y / BAND] + (y % BAND) * W;
        for (int x = 0; x < W; x++) {
            const uint8_t *p = at(x, y);
            int t = BAYER[(y & 3) * 4 + (x & 3)];
            int r = (p[0] + (t >> 1)) >> 3, g = (p[1] + (t >> 2)) >> 2, b = (p[2] + (t >> 1)) >> 3;
            if (r > 31) r = 31;
            if (g > 63) g = 63;
            if (b > 31) b = 31;
            row[x] = ui::be((uint16_t)(r << 11 | g << 5 | b));
        }
    }
}

};  // struct Strip

// ---------------------------------------------------------------- straight into the background (565)
inline uint16_t &bgpx(int x, int y) { return s_bg[y / BAND][(y % BAND) * W + x]; }
inline C3 from565(uint16_t be)
{
    uint16_t c = ui::be(be);
    return {(c >> 11) / 31.0f, ((c >> 5) & 63) / 63.0f, (c & 31) / 31.0f};
}
inline uint16_t to565(C3 c)
{
    int r = (int)(clampf(c.r, 0, 1) * 31 + 0.5f), g = (int)(clampf(c.g, 0, 1) * 63 + 0.5f), b = (int)(clampf(c.b, 0, 1) * 31 + 0.5f);
    return ui::be((uint16_t)(r << 11 | g << 5 | b));
}
inline void bg_blend(int x, int y, C3 c, float a)
{
    if (a <= 0 || (unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H) return;
    uint16_t &d = bgpx(x, y);
    d = to565(a >= 1 ? c : lerp(from565(d), c, a));
}

// a car texture over a pixel: four samples, averaged (the texture is twice the screen's resolution)
inline bool sample_car(const Tex &t, const Frame &f, float px, float py, float bx, float by, C3 &out, float &alpha)
{
    static const float OFF[4][2] = {{-0.25f, -0.125f}, {0.125f, -0.25f}, {0.25f, 0.125f}, {-0.125f, 0.25f}};
    int r = 0, g = 0, b = 0, a = 0;
    for (auto &o : OFF) {
        V2 l = f.to_local((px + 0.5f + o[0]) / PPM, (py + 0.5f + o[1]) / PPM);
        uint16_t c;
        int al;
        if (t.at(l.x - bx, l.y - by, c, al)) {
            r += (c >> 11) * al, g += ((c >> 5) & 63) * al, b += (c & 31) * al;
            a += al;
        }
    }
    if (!a) return false;
    out = {r / (31.0f * a), g / (63.0f * a), b / (31.0f * a)};
    alpha = a / (4 * 255.0f);
    return true;
}

void paint_cars()
{
    Tex t;
    t.c = s_tc, t.a = s_ta;
    for (int i = 0; i < s_L.np; i++) {
        const Prim &p = s_L.p[i];
        if (p.kind != P_CAR) continue;
        make_car(t, p.model, p.rgb, 24);
        Frame f(p.x, p.y, p.a);
        float r = (p.hx + 0.25f) * PPM;
        int x0 = (int)(p.x * PPM - r), x1 = (int)(p.x * PPM + r) + 1, y0 = (int)(p.y * PPM - r), y1 = (int)(p.y * PPM + r) + 1;
        for (int y = y0 > 0 ? y0 : 0; y < (y1 < H ? y1 : H); y++)
            for (int x = x0 > 0 ? x0 : 0; x < (x1 < W ? x1 : W); x++) {
                C3 c;
                float a;
                if (sample_car(t, f, (float)x, (float)y, 0, 0, c, a)) bg_blend(x, y, mul3(c, light_at(x, y)), a);
            }
    }
}

void crown(const Prim &p, bool tree)
{
    float R = tree ? p.hx : p.r;
    V2 cc[7];
    float cr[7];
    int n = tree ? 7 : 4;
    Rng r((uint32_t)(p.x * 100 + p.y * 7));
    cc[0] = V2(p.x, p.y), cr[0] = R * 0.62f;
    for (int k = 1; k < n; k++) {
        float a = p.a + k * 2 * PI / (n - 1) + r.r(-0.3f, 0.3f);
        float d = R * r.r(0.38f, 0.5f);
        cc[k] = V2(p.x + cosf(a) * d, p.y + sinf(a) * d);
        cr[k] = R * r.r(0.42f, 0.55f);
    }
    static const uint32_t TREE_C[3] = {0x41693A, 0x4D7A3B, 0x5E7B3A};
    C3 base = tree ? rgb(TREE_C[p.model % 3]) : rgb(0x4B7A40);
    float rr = R + 0.2f;
    int x0 = (int)((p.x - rr) * PPM), x1 = (int)((p.x + rr) * PPM) + 1, y0 = (int)((p.y - rr) * PPM), y1 = (int)((p.y + rr) * PPM) + 1;
    for (int y = y0 > 0 ? y0 : 0; y < (y1 < H ? y1 : H); y++)
        for (int x = x0 > 0 ? x0 : 0; x < (x1 < W ? x1 : W); x++) {
            float wx = (x + 0.5f) / PPM, wy = (y + 0.5f) / PPM;
            float best = 1e9f;
            int bk = 0;
            for (int k = 0; k < n; k++) {
                float dx = wx - cc[k].x, dy = wy - cc[k].y, d = sqrtf(dx * dx + dy * dy) - cr[k];
                if (d < best) best = d, bk = k;
            }
            best += vnoise(wx * 4, wy * 4, 201) * 0.08f;
            float a = cover_m(best);
            if (a <= 0) continue;
            float nx = (wx - cc[bk].x) / cr[bk], ny = (wy - cc[bk].y) / cr[bk];
            float l = 0.66f + 0.34f * (-0.55f * nx - 0.65f * ny);
            l += vnoise(wx * 3.3f, wy * 3.3f, 202) * 0.13f + grain(x, y, 203) * 0.1f;
            l *= 0.74f + 0.26f * smooth(0, 0.3f, -best);
            C3 c = mul(base, l);
            if (!tree && (hash2(x, y, 204) & 127) == 0) c = rgb(0xF2D7E4);   // a flower
            bg_blend(x, y, mul3(c, light_at(x, y)), a * 0.97f);
        }
}

void bake_begin()
{
    const Level &L = s_L;
    s_nlight = 0;
    for (int i = 0; i < L.np && s_nlight < 16; i++)
        if (L.p[i].kind == P_AREA && L.p[i].mat == MAT_LIGHT) s_light[s_nlight++] = i;
    // where each prim is (with its shadow), in pixels
    for (int i = 0; i < L.np; i++) {
        const Prim &p = L.p[i];
        float r;
        float cx = p.x, cy = p.y;
        if (p.kind == P_LINE) {
            cx = (p.x + p.x2) / 2, cy = (p.y + p.y2) / 2;
            r = sqrtf((p.x2 - p.x) * (p.x2 - p.x) + (p.y2 - p.y) * (p.y2 - p.y)) / 2 + p.w;
        } else if (p.kind == P_TREE) r = p.hx + 1.6f;
        else if (p.kind == P_BUSH) r = p.r + 0.6f;
        else if (p.kind == P_POST) r = 1.2f;
        else if (p.kind == P_ARROW) r = p.hx / 2 + 0.5f;
        else if (p.kind == P_STAIN || p.kind == P_DRAIN) r = fmx(p.hx, p.hy) * 1.6f + 0.2f;
        else r = sqrtf(p.hx * p.hx + p.hy * p.hy) + 0.4f;
        float h = height_of(p);
        float ex = h > 0 ? fmn(s_sun_x * h, 2.2f) + 0.4f : 0, ey = h > 0 ? fmn(s_sun_y * h, 2.6f) + 0.4f : 0;
        if (ex < 0) ex = 0;
        Box &b = s_box[i];
        b.x0 = (int)floorf((cx - r + (s_sun_x < 0 ? s_sun_x * fmx(h, 0) - 0.4f : 0)) * PPM), b.x1 = (int)ceilf((cx + r + ex) * PPM);
        b.y0 = (int)floorf((cy - r) * PPM), b.y1 = (int)ceilf((cy + r + ey) * PPM);
        if (b.x0 < 0) b.x0 = 0;
        if (b.y0 < 0) b.y0 = 0;
        if (b.x1 > W) b.x1 = W;
        if (b.y1 > H) b.y1 = H;
    }
}

void bake_strips(int part, int parts, uint8_t *scratch)
{
    Strip st;
    st.S = scratch;
    for (int k = part; k * 10 < H; k += parts) {
        st.sy0 = k * 10, st.sy1 = k * 10 + 10;
        st.paint_strip();
        st.store_strip();
    }
}

void bake_end()
{
    const Level &L = s_L;
    paint_cars();
    for (int i = 0; i < L.np; i++)
        if (L.p[i].kind == P_BUSH) crown(L.p[i], false);
    for (int i = 0; i < L.np; i++)
        if (L.p[i].kind == P_TREE) crown(L.p[i], true);
}

// ---------------------------------------------------------------- the frame
PkState s_st;
PkCone s_cones[MAXCONE];
float s_t;
Frame s_cf;          // the car
C3 s_car_light;      // the light where the car is
V2 s_skid_last[4];
bool s_skid_on[4];

inline void blend565(uint16_t &d, uint32_t rgbv, int a)   // a 0..256
{
    if (a <= 0) return;
    uint16_t c = ui::be(d);
    int r = c >> 11, g = (c >> 5) & 63, b = c & 31;
    int R = (rgbv >> 19) & 31, G = (rgbv >> 10) & 63, B = (rgbv >> 3) & 31;
    if (a >= 256) { d = ui::be((uint16_t)(R << 11 | G << 5 | B)); return; }
    r += ((R - r) * a) >> 8, g += ((G - g) * a) >> 8, b += ((B - b) * a) >> 8;
    d = ui::be((uint16_t)(r << 11 | g << 5 | b));
}
inline void darken565(uint16_t &d, int keep)   // keep 0..256
{
    uint16_t c = ui::be(d);
    int r = ((c >> 11) * keep) >> 8, g = (((c >> 5) & 63) * keep) >> 8, b = ((c & 31) * keep) >> 8;
    d = ui::be((uint16_t)(r << 11 | g << 5 | b));
}
inline void add565(uint16_t &d, float r, float g, float b)   // add light (0..1 a channel)
{
    uint16_t c = ui::be(d);
    int R = (c >> 11) + (int)(r * 31), G = ((c >> 5) & 63) + (int)(g * 63), B = (c & 31) + (int)(b * 31);
    d = ui::be((uint16_t)((R > 31 ? 31 : R) << 11 | (G > 63 ? 63 : G) << 5 | (B > 31 ? 31 : B)));
}

const uint32_t ACCENT = 0x30D158, AMBER = 0xFF9F0A, RED = 0xFF453A, GOLD = 0xFFD60A;

void draw_bay(const Surf &s)
{
    const Bay &b = s_L.bay;
    Frame f(b.x, b.y, b.a);
    float r = sqrtf(b.hl * b.hl + b.hw * b.hw) + 0.3f;
    int x0 = (int)((b.x - r) * PPM), x1 = (int)((b.x + r) * PPM) + 1;
    int y0 = (int)((b.y - r) * PPM), y1 = (int)((b.y + r) * PPM) + 1;
    if (y0 < s.y0) y0 = s.y0;
    if (y1 > s.y1) y1 = s.y1;
    if (x0 < 0) x0 = 0;
    if (x1 > W) x1 = W;
    if (y0 >= y1) return;
    bool inside = s_st.flags & PF_INBAY, right = s_st.flags & PF_RIGHTWAY;
    uint32_t col = inside && !right ? AMBER : ACCENT;
    float pulse = 0.5f + 0.5f * sinf(s_t * 3.2f);
    int fill_a = inside ? (right ? 64 : 44) : (int)(20 + 14 * pulse);
    float hold = s_st.hold / 255.0f;
    bool show_dir = b.need == NEED_FWD || b.need == NEED_REV;
    float dsign = b.need == NEED_REV ? -1 : 1;   // the chevron points where the nose should
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float wx = (x + 0.5f) / PPM, wy = (y + 0.5f) / PPM;
            V2 l = f.to_local(wx, wy);
            float sd = sd_box(l.x, l.y, b.hl, b.hw, 0.18f);
            if (sd > 0.15f) continue;
            uint16_t &d = s.px(x, y);
            float in = clampf(0.5f - sd * PPM, 0, 1);
            if (in > 0) blend565(d, col, (int)(fill_a * in));
            // the edge: 2 px inside it
            float e = fabsf(sd + 1.0f / PPM) - 1.0f / PPM;
            float ea = clampf(0.5f - e * PPM, 0, 1);
            if (ea > 0) {
                // how far round the edge (from the open end's middle, both ways at once)
                float ang = atan2f(l.y / b.hw, -l.x / b.hl);
                float frac = fabsf(ang) / PI;
                bool lit = hold > 0 && frac < hold;
                blend565(d, lit ? 0xFFFFFF : col, (int)(ea * (lit ? 250 : 200 + 40 * pulse * !inside)));
            }
            // the chevron in the middle: which way the nose goes
            if (show_dir) {
                float cx = l.x * dsign, cy = fabsf(l.y);
                float t = cx - 0.55f + cy * 0.9f;
                float cd = fmx(fabsf(t) - 0.09f, cy - 0.5f);
                float ca = clampf(0.5f - cd * PPM, 0, 1);
                if (ca > 0) blend565(d, col, (int)(ca * (inside ? 150 : 110)));
            }
        }
}

void draw_cone(const Surf &s, const PkCone &c)
{
    float cx = c.x / 100.0f, cy = c.y / 100.0f, a = c.a * (2 * PI / 256);
    int x0 = (int)((cx - 0.8f) * PPM), x1 = (int)((cx + 0.9f) * PPM), y0 = (int)((cy - 0.8f) * PPM), y1 = (int)((cy + 0.9f) * PPM);
    if (y0 < s.y0) y0 = s.y0;
    if (y1 > s.y1) y1 = s.y1;
    if (x0 < 0) x0 = 0;
    if (x1 > W) x1 = W;
    Frame f(cx, cy, a);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float wx = (x + 0.5f) / PPM, wy = (y + 0.5f) / PPM;
            uint16_t &d = s.px(x, y);
            if (!c.down) {
                float dx = wx - cx, dy = wy - cy, r = sqrtf(dx * dx + dy * dy);
                // the shadow, the square foot, the cone with its white band, the tip
                float sh = sd_seg(wx, wy, cx, cy, cx + 0.32f, cy + 0.42f) - 0.1f;
                float sa = (1 - smooth(-0.06f, 0.1f, sh)) * 0.4f;
                if (sa > 0) darken565(d, (int)(256 * (1 - sa)));
                float base = sd_box(f.to_local(wx, wy).x, f.to_local(wx, wy).y, 0.19f, 0.19f, 0.04f);
                float ba = clampf(0.5f - base * PPM, 0, 1);
                if (ba > 0) blend565(d, 0xB8420E, (int)(ba * 256));
                float ca = clampf(0.5f - (r - 0.15f) * PPM, 0, 1);
                if (ca > 0) {
                    uint32_t col = (r > 0.065f && r < 0.105f) ? 0xF4F4F0 : r < 0.035f ? 0xFFB070 : 0xFF6A1A;
                    blend565(d, col, (int)(ca * 256));
                }
            } else {
                V2 l = f.to_local(wx, wy);
                float sh = sd_seg(wx - 0.12f, wy - 0.16f, cx - cosf(a) * 0.2f, cy - sinf(a) * 0.2f, cx + cosf(a) * 0.28f, cy + sinf(a) * 0.28f) - 0.12f;
                float sa = (1 - smooth(-0.06f, 0.1f, sh)) * 0.35f;
                if (sa > 0) darken565(d, (int)(256 * (1 - sa)));
                float body = fmx(fabsf(l.y) - (0.03f + 0.12f * clampf((0.3f - l.x) / 0.5f, 0, 1)), fabsf(l.x - 0.05f) - 0.25f);
                float foot = sd_box(l.x + 0.22f, l.y, 0.04f, 0.19f, 0.02f);
                float a1 = clampf(0.5f - fmn(body, foot) * PPM, 0, 1);
                if (a1 > 0) {
                    uint32_t col = foot < body ? 0xB8420E : (l.x > 0.0f && l.x < 0.1f) ? 0xF4F4F0 : 0xFF6A1A;
                    blend565(d, col, (int)(a1 * 256));
                }
            }
        }
}

void draw_car(const Surf &s)
{
    const CarSpec &cs = PLAYER[s_car];
    const Frame &f = s_cf;
    float r = cs.hl + 1.1f;
    float cx = s_st.x, cy = s_st.y;
    int x0 = (int)((cx - r) * PPM), x1 = (int)((cx + r) * PPM) + 1, y0 = (int)((cy - r) * PPM), y1 = (int)((cy + r) * PPM) + 1;
    if (y0 < s.y0) y0 = s.y0;
    if (y1 > s.y1) y1 = s.y1;
    if (x0 < 0) x0 = 0;
    if (x1 > W) x1 = W;
    if (y0 >= y1) return;
    float of = s_st.of / 1000.0f * 1.6f, orr = s_st.or_ / 1000.0f * 1.6f;   // the body's sway, a little more than life
    float wa[2] = {s_st.wa0 * (PI / 360), s_st.wa1 * (PI / 360)};
    float xf = cs.ax + cs.wb / 2, xr = cs.ax - cs.wb / 2, tr = cs.track / 2;
    V2 wp[4] = {{xf, -tr}, {xf, tr}, {xr, -tr}, {xr, tr}};
    float wc[4] = {cosf(wa[0]), cosf(wa[1]), 1, 1}, ws[4] = {sinf(wa[0]), sinf(wa[1]), 0, 0};
    bool brake = s_st.flags & PF_BRAKE, rev = s_st.flags & PF_REVERSE;
    const float SHX = 0.42f, SHY = 0.56f;
    Frame sf(cx + SHX, cy + SHY, s_st.a);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float wx = (x + 0.5f) / PPM, wy = (y + 0.5f) / PPM;
            V2 l = f.to_local(wx, wy);
            float d0 = sd_box(l.x, l.y, cs.hl, cs.hw, 0.35f);
            if (d0 > 1.0f) {
                // only the shadow and the glow reach this far
                V2 ls = sf.to_local(wx, wy);
                if (sd_box(ls.x, ls.y, cs.hl, cs.hw, 0.35f) > 0.35f && !(brake || rev)) continue;
            }
            uint16_t &d = s.px(x, y);
            // the lights on the ground behind
            if ((brake || rev) && l.x < -cs.hl + 0.4f) {
                float g = 0;
                for (int k = -1; k <= 1; k += 2) {
                    float dx = l.x + cs.hl + 0.05f, dy = l.y - k * cs.hw * 0.72f;
                    float q = (dx * dx) / 0.5f + (dy * dy) / 0.25f;
                    if (q < 1) g += (1 - q) * (1 - q);
                }
                if (g > 0 && d0 > -0.02f) {
                    g = fmn(g, 1);
                    if (rev) add565(d, 0.32f * g, 0.32f * g, 0.3f * g);
                    else add565(d, 0.42f * g, 0.03f * g, 0.03f * g);
                }
            }
            // the shadow
            V2 ls = sf.to_local(wx, wy);
            float ds = sd_box(ls.x, ls.y, cs.hl - 0.08f, cs.hw - 0.05f, 0.4f);
            float sa = (1 - smooth(-0.22f, 0.3f, ds)) * 0.45f;
            if (d0 > 0) sa = 1 - (1 - sa) * (1 - (1 - smooth(0, 0.25f, d0)) * 0.3f);
            if (sa > 0.004f) darken565(d, (int)(256 * (1 - sa)));
            if (d0 > 0.25f) continue;
            // the tyres
            for (int k = 0; k < 4; k++) {
                float tx = l.x - wp[k].x, ty = l.y - wp[k].y;
                float ux = tx * wc[k] + ty * ws[k], uy = -tx * ws[k] + ty * wc[k];
                float td = sd_box(ux, uy, 0.31f, 0.105f, 0.05f);
                float ta = clampf(0.5f - td * PPM, 0, 1);
                if (ta > 0) blend565(d, fabsf(ux) < 0.2f && uy * (k & 1 ? 1 : -1) > 0.02f ? 0x2A2A2D : 0x161618, (int)(ta * 256));
            }
            // the body
            C3 c;
            float a;
            if (sample_car(s_tex, f, (float)x, (float)y, of, orr, c, a)) {
                c = mul3(c, s_car_light);
                if (brake && l.x < -cs.hl + 0.12f && fabsf(l.y) > cs.hw * 0.45f) c = lerp(c, {1, 0.25f, 0.2f}, 0.75f);
                if (rev && l.x < -cs.hl + 0.1f && fabsf(l.y) > cs.hw * 0.35f && fabsf(l.y) < cs.hw * 0.55f) c = {1, 1, 0.95f};
                blend565(d, (uint32_t)(clampf(c.r, 0, 1) * 255) << 16 | (uint32_t)(clampf(c.g, 0, 1) * 255) << 8 | (uint32_t)(clampf(c.b, 0, 1) * 255), (int)(a * 256));
            }
        }
}

void fmt_time(char *o, int cs)   // 12.4
{
    int ds = cs / 10;
    int s = ds / 10, t = ds % 10;
    char b[12];
    int n = 0;
    do { b[n++] = (char)('0' + s % 10); s /= 10; } while (s);
    while (n) *o++ = b[--n];
    *o++ = '.';
    *o++ = (char)('0' + t);
    *o = 0;
}
char *put_int(char *o, int v)
{
    char b[12];
    int n = 0;
    if (v < 0) *o++ = '-', v = -v;
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *o++ = b[--n];
    *o = 0;
    return o;
}
char *put_str(char *o, const char *s) { while (*s) *o++ = *s++; *o = 0; return o; }

const char *why_text(int w)
{
    switch (w) {
        case WHY_CAR: return "You hit a car";
        case WHY_WALL: return "You hit the wall";
        case WHY_PILLAR: return "You hit a column";
        case WHY_HEDGE: return "Into the hedge";
        case WHY_TREE: return "You hit a tree";
        case WHY_POST: return "You hit a post";
        case WHY_BIN: return "You hit a bin";
        case WHY_OUT: return "You left the lot";
        default: return "Crashed";
    }
}

void stars_row(const Surf &s, int cx, int cy, int n, float r, float since, bool animate)
{
    for (int k = 0; k < 3; k++) {
        float x = cx + (k - 1) * r * 2.7f;
        bool on = k < n;
        float pop = 1;
        if (animate && on) {
            float t = since - 0.55f - k * 0.28f;
            if (t < 0) on = false;
            else if (t < 0.25f) pop = 1 + 0.45f * sinf(t / 0.25f * PI);
        }
        if (on) ui::star(s, x, (float)cy, r * pop, GOLD);
        else ui::star(s, x, (float)cy, r, 0x4A4D52, 256, true);
    }
}

void overlay(const Surf &s)
{
    const PkState &st = s_st;
    float since = st.since_cs / 100.0f;
    char buf[48];
    if (st.flags & PF_TITLE) {   // before the Cardputer speaks
        ui::dim(s, 0, 0, W, H, 150);
        ui::text_c(s, W / 2, 112, "CURBSIDE", 0xFFFFFF, ui::F_XL);
        ui::text_c(s, W / 2, 140, "Park it like you mean it", 0xB8BCC2, ui::F_M);
        return;
    }
    // the card: the level's number and name, and its stars or its hint
    float card = 0;
    if (st.phase == PH_MENU || st.phase == PH_READY) card = 1;
    else if (st.phase == PH_DRIVE) card = clampf(1 - (since - 1.2f) / 0.5f, 0, 1);
    if (card > 0 && s.y1 > 172) {
        for (int y = s.y0 > 168 ? s.y0 : 168; y < s.y1; y++) ui::dim(s, 0, y, W, 1, 256 - (int)(card * clampf((y - 168) / 40.0f, 0, 1) * 150));
        int a = (int)(card * 256);
        char *o = put_str(buf, "LEVEL ");
        put_int(o, st.level_no);
        ui::text_sh(s, 14, 198, buf, 0xA7ABB2, ui::F_SB, a);
        ui::text_sh(s, 14, 222, s_L.name, 0xFFFFFF, ui::F_L, a);
        if (st.phase == PH_MENU) {
            if (st.flags & PF_LOCKED) {
                o = put_str(buf, "Park level ");
                o = put_int(o, st.need_stars);
                put_str(o, " first");
                ui::text_r(s, W - 14, 222, buf, 0xA7ABB2, ui::F_S, a);
            } else stars_row(s, W - 50, 213, st.best_stars, 8.5f, 0, false);
        } else if (s.y1 > 226) ui::text_sh(s, 14, 236, s_L.hint, 0xC9CDD3, ui::F_S, a);
    }
    if (st.phase == PH_MENU && s.y0 < 30) ui::text_sh(s, 14, 22, "CURBSIDE", 0xFFFFFF, ui::F_SB, 220);
    // the clock, while driving
    if ((st.phase == PH_DRIVE || st.phase == PH_READY) && s.y0 < 30) {
        fmt_time(buf, st.t_cs);
        bool over = st.t_cs / 100 > st.par_s;
        int x = ui::text_w(buf, ui::F_M);
        char par[16];
        char *o = put_str(par, "  par ");
        put_int(o, st.par_s);
        int pw = ui::text_w(par, ui::F_S);
        ui::text_sh(s, W - 12 - pw - x, 22, buf, over ? AMBER : 0xFFFFFF, ui::F_M);
        ui::text_sh(s, W - 12 - pw, 22, par, 0xB0B4BA, ui::F_S);
    }
    // a crash: a red flash, then what happened
    if (st.phase == PH_CRASHED) {
        float fl = clampf(1 - since / 0.35f, 0, 1) * (0.25f + 0.5f * st.crash / 255.0f);
        if (fl > 0) ui::fill(s, 0, s.y0, W, s.y1 - s.y0, RED, (int)(fl * 140));
    }
    bool panel = (st.phase == PH_PARKED && since > 0.35f) || (st.phase == PH_CRASHED && since > 0.7f);
    if (!panel) return;
    float k = clampf((since - (st.phase == PH_PARKED ? 0.35f : 0.7f)) / 0.25f, 0, 1);
    ui::dim(s, 0, s.y0, W, s.y1 - s.y0, 256 - (int)(k * 110));
    const int px = 40, py = 50, pw = 240, ph = 140;
    if (s.y1 < py || s.y0 > py + ph) return;
    ui::rrect(s, px, py + (1 - k) * 12, pw, ph, 16, 0x111316, (int)(k * 236));
    int a = (int)(k * 256);
    int yo = (int)((1 - k) * 12);
    if (st.phase == PH_PARKED) {
        bool perfect = st.acc10 >= 950;
        ui::text_c(s, W / 2, py + 44 + yo, perfect ? "Perfect" : "Parked", perfect ? ACCENT : 0xFFFFFF, ui::F_XL, a);
        stars_row(s, W / 2, py + 72 + yo, st.stars, 12, since, true);
        char *o = put_int(buf, st.acc10 / 10);
        o = put_str(o, "%   ");
        fmt_time(o, st.time_cs);
        o += strlen(o);
        o = put_str(o, " s   par ");
        o = put_int(o, st.par_s);
        put_str(o, " s");
        ui::text_c(s, W / 2, py + 104 + yo, buf, 0xB8BCC2, ui::F_S, a);
        if (st.curbs || st.cones) {
            o = buf;
            if (st.curbs) { o = put_int(o, st.curbs); o = put_str(o, st.curbs == 1 ? " kerb" : " kerbs"); }
            if (st.curbs && st.cones) o = put_str(o, ", ");
            if (st.cones) { o = put_int(o, st.cones); o = put_str(o, st.cones == 1 ? " cone" : " cones"); }
            ui::text_c(s, W / 2, py + 124 + yo, buf, AMBER, ui::F_S, a);
        } else if (st.flags & PF_NEWBEST) ui::text_c(s, W / 2, py + 124 + yo, "New best", ACCENT, ui::F_SB, a);
        else if (st.stars == 2 && st.time_cs / 100.0f > st.par_s) ui::text_c(s, W / 2, py + 124 + yo, "Clean. Quicker for the third star", 0x8A8E95, ui::F_S, a);
        else if (st.stars == 2) ui::text_c(s, W / 2, py + 124 + yo, "Clean. Straighter for the third star", 0x8A8E95, ui::F_S, a);
        else ui::text_c(s, W / 2, py + 124 + yo, "Clean", 0x8A8E95, ui::F_S, a);
    } else {
        ui::text_c(s, W / 2, py + 50 + yo, "Crashed", RED, ui::F_XL, a);
        ui::text_c(s, W / 2, py + 82 + yo, why_text(st.why), 0xFFFFFF, ui::F_M, a);
        ui::text_c(s, W / 2, py + 112 + yo, "Enter to try again", 0x8A8E95, ui::F_S, a);
    }
}

}  // namespace

bool init()
{
    for (int i = 0; i < NB; i++) {
        s_bg[i] = (uint16_t *)BIG_ALLOC(W * BAND * 2);
        if (!s_bg[i]) return false;
        memset(s_bg[i], 0, W * BAND * 2);
    }
    s_tc = (uint16_t *)BIG_ALLOC(TEXMAX * 2);
    s_ta = (uint8_t *)BIG_ALLOC(TEXMAX);
    return s_tc && s_ta;
}

int level() { return s_level; }
int car() { return s_car; }

void load_begin(int lv, int car)
{
    s_level = lv, s_car = car;
    build_level(lv, car, s_L);
    switch (s_L.theme) {
        case T_GARAGE: s_grade = {0.80f, 0.82f, 0.87f}, s_pool_tint = {1.0f, 0.96f, 0.86f}, s_sun_x = s_sun_y = 0, s_shadow = 0.3f; break;
        case T_EVENING: s_grade = {0.80f, 0.74f, 0.82f}, s_pool_tint = {1.0f, 0.78f, 0.5f}, s_sun_x = -0.42f, s_sun_y = 0.30f, s_shadow = 0.38f; break;
        default: s_grade = {1.02f, 1.0f, 0.97f}, s_pool_tint = {1, 0.9f, 0.7f}, s_sun_x = 0.26f, s_sun_y = 0.34f, s_shadow = 0.42f; break;
    }
    bake_begin();
}
void load_strips(int part, int parts, uint8_t *scratch) { bake_strips(part, parts, scratch); }
void load_end()
{
    bake_end();
    // the player's car (made last: the bake used its memory for the parked ones)
    s_tex.c = s_tc, s_tex.a = s_ta;
    make_car(s_tex, PLAYER[s_car].model, PLAYER[s_car].paint, 24);
    for (auto &b : s_skid_on) b = false;
}
void load(int lv, int car, uint8_t *scratch)
{
    load_begin(lv, car);
    load_strips(0, 1, scratch);
    load_end();
}

void prepare(const PkState &st, const PkCone *cones, float t)
{
    s_st = st;
    int n = st.ncone < MAXCONE ? st.ncone : MAXCONE;
    s_st.ncone = (uint8_t)n;
    memcpy(s_cones, cones, n * sizeof(PkCone));
    s_t = t;
    s_cf = Frame(st.x, st.y, st.a);
    s_car_light = light_at((int)clampf(st.x * PPM, 0, W - 1), (int)clampf(st.y * PPM, 0, H - 1));
    // skid marks, into the background for good
    const CarSpec &cs = PLAYER[s_car < 0 ? 0 : s_car];
    float xf = cs.ax + cs.wb / 2, xr = cs.ax - cs.wb / 2, tr = cs.track / 2;
    V2 wp[4] = {s_cf.to_world(xf, -tr), s_cf.to_world(xf, tr), s_cf.to_world(xr, -tr), s_cf.to_world(xr, tr)};
    for (int k = 0; k < 4; k++) {
        float sk = st.skid[k] / 255.0f;
        if (sk < 0.2f || st.phase == PH_MENU) { s_skid_on[k] = false; continue; }
        if (s_skid_on[k]) {
            V2 a = s_skid_last[k], b = wp[k];
            int x0 = (int)(fmn(a.x, b.x) * PPM) - 2, x1 = (int)(fmx(a.x, b.x) * PPM) + 3;
            int y0 = (int)(fmn(a.y, b.y) * PPM) - 2, y1 = (int)(fmx(a.y, b.y) * PPM) + 3;
            for (int y = y0 > 0 ? y0 : 0; y < (y1 < H ? y1 : H); y++)
                for (int x = x0 > 0 ? x0 : 0; x < (x1 < W ? x1 : W); x++) {
                    float d = sd_seg((x + 0.5f) / PPM, (y + 0.5f) / PPM, a.x, a.y, b.x, b.y) - 0.09f;
                    float al = cover_m(d) * sk * 0.18f;
                    if (al > 0) darken565(bgpx(x, y), (int)(256 * (1 - al)));
                }
        }
        s_skid_last[k] = wp[k];
        s_skid_on[k] = true;
    }
}

void band(uint16_t *px, int y0, int y1)
{
    for (int y = y0; y < y1; y++) memcpy(px + (y - y0) * W, s_bg[y / BAND] + (y % BAND) * W, W * 2);
    Surf s{px, W, y0, y1};
    if (s_level < 0) return;
    draw_bay(s);
    for (int i = 0; i < s_st.ncone; i++) draw_cone(s, s_cones[i]);
    draw_car(s);
    overlay(s);
}

}  // namespace scene
