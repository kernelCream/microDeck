#include "wall.h"
#include "art.h"
#include "jpeg.h"
#include "wm.h"
#include "port.h"
#include <math.h>
#include <string.h>
#include <vector>

namespace wall {
using wm::SW;
using wm::SH;
int count() { return PICTURE_N + 1; }
const char *name(int i) { return i >= 0 && i < PICTURE_N ? PICTURES[i].name : "Colour"; }

static Color *s_sharp, *s_soft;
const Color *sharp() { return s_sharp; }
const Color *soft() { return s_soft; }

namespace {
struct C { float r, g, b; };
C c(uint32_t v) { return {(float)(v >> 16 & 255), (float)(v >> 8 & 255), (float)(v & 255)}; }
C lerp(C a, C b, float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
float smooth(float a, float b, float x) { x = (x - a) / (b - a); x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
void put(Color *to, int x, int y, C k)   // 565 on its own would tint the greys and show steps
{
    const uint8_t *n = NOISE + (y & 63) * 64;
    const auto q = [&](float v, int most, int dx) { const int i = (int)(v * (float)most / 255 + ((float)n[(x + dx) & 63] + 0.5f) / 256); return i < 0 ? 0 : i > most ? most : i; };
    to[y * SW + x] = (Color)(q(k.r, 31, 21) << 11 | q(k.g, 63, 0) << 5 | q(k.b, 31, 43));
}

// The accent, lit from two corners.
void colour(Color *to, int w, int h, uint32_t accent)
{
    const C a = c(accent), deep = lerp(a, {6, 8, 40}, 0.80f), warm = lerp(a, {255, 90, 200}, 0.30f), cool = lerp(a, {60, 220, 255}, 0.22f);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const float X = ((float)x + 0.5f) * SW / (float)w, Y = ((float)y + 0.5f) * SH / (float)h;
            const float d = hypotf((X - 285) / 1.35f, Y - 40), f = hypotf((X - 10) / 1.6f, Y - 235);
            const C k = lerp(lerp(deep, cool, 0.85f * (1 - smooth(0, 235, d))), warm, 0.75f * (1 - smooth(0, 180, f)));
            const uint8_t *n = NOISE + (y & 63) * 64;
            if (w == SW) put(to, x, y, k);
            else to[y * w + x] = (Color)((int)(k.r * 31 / 255 + (float)n[(x + 21) & 63] / 256) << 11 | (int)(k.g * 63 / 255 + (float)n[x & 63] / 256) << 5 | (int)(k.b * 31 / 255 + (float)n[(x + 43) & 63] / 256));
        }
}

// Down to an eighth, smoothed, and back up: a wide blur for little work.
void blur(bool dk)
{
    constexpr int K = 8, W = SW / K, H = SH / K;
    std::vector<C> a((size_t)(W * H)), b((size_t)(W * H));
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            C s = {0, 0, 0};
            for (int j = 0; j < K; j += 2) for (int i = 0; i < K; i += 2) { const Color p = s_sharp[(y * K + j) * SW + x * K + i]; s.r += (float)(p >> 11) * 8.226f, s.g += (float)(p >> 5 & 63) * 4.048f, s.b += (float)(p & 31) * 8.226f; }
            a[(size_t)(y * W + x)] = {s.r / 16, s.g / 16, s.b / 16};
        }
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                C s = {0, 0, 0};
                float n = 0;
                for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
                    const int u = x + i < 0 ? 0 : x + i >= W ? W - 1 : x + i, v = y + j < 0 ? 0 : y + j >= H ? H - 1 : y + j;
                    const C &p = a[(size_t)(v * W + u)];
                    s.r += p.r, s.g += p.g, s.b += p.b, n++;
                }
                b[(size_t)(y * W + x)] = {s.r / n, s.g / n, s.b / n};
            }
        a.swap(b);
    }
    const C tone = dk ? C{14, 14, 26} : C{255, 255, 255};
    for (int y = 0; y < SH; y++) {
        const float v = ((float)y + 0.5f) / K - 0.5f;
        const int y0 = v < 0 ? 0 : (int)v, y1 = y0 + 1 < H ? y0 + 1 : H - 1;
        const float fy = v < 0 ? 0 : v - (float)y0;
        for (int x = 0; x < SW; x++) {
            const float u = ((float)x + 0.5f) / K - 0.5f;
            const int x0 = u < 0 ? 0 : (int)u, x1 = x0 + 1 < W ? x0 + 1 : W - 1;
            const float fx = u < 0 ? 0 : u - (float)x0;
            const C k = lerp(lerp(a[(size_t)(y0 * W + x0)], a[(size_t)(y0 * W + x1)], fx), lerp(a[(size_t)(y1 * W + x0)], a[(size_t)(y1 * W + x1)], fx), fy);
            put(s_soft, x, y, lerp(k, tone, dk ? 0.52f : 0.55f));
        }
    }
}
}  // namespace

void paint(int kind, bool dk, uint32_t accent)
{
    static int was_kind = -1;
    static bool was_dark;
    static uint32_t was_accent;
    if (kind < 0 || kind >= count()) kind = 0;
    const bool own = kind == PICTURE_N;
    if (kind == was_kind && dk == was_dark && (!own || accent == was_accent)) return;
    if (!s_sharp) s_sharp = (Color *)port::big_alloc(SW * SH * 2), s_soft = (Color *)port::big_alloc(SW * SH * 2);
    if (!s_sharp || !s_soft) return;
    if (own) colour(s_sharp, SW, SH, accent);
    else if (kind != was_kind) {
        const jpeg::Sink to = {SW, SH, nullptr, [](void *, int y, const uint8_t *p) { for (int x = 0; x < SW; x++, p += 3) put(s_sharp, x, y, {(float)p[0], (float)p[1], (float)p[2]}); }};
        if (!jpeg::read(PICTURES[kind].jpg, PICTURES[kind].size, to)) colour(s_sharp, SW, SH, accent);
    }
    was_kind = kind, was_dark = dk, was_accent = accent;
    blur(dk);
}

void little(Gfx &g, Rect r, int kind, uint32_t accent)
{
    static Color own[SMALL_W * SMALL_H];
    static uint32_t of;
    if (kind >= PICTURE_N && of != accent) of = accent, colour(own, SMALL_W, SMALL_H, accent);
    const Color *s = kind < PICTURE_N ? PICTURES[kind].small : own;
    g.round_blit(r, 7, s - r.y * SMALL_W - r.x, SMALL_W);
}
}  // namespace wall
