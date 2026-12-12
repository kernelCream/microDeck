// The icons: anti-aliased vector drawings, so one set serves a 13 px header glyph and a 92 px tile.
#pragma once
#include "gfx.h"
#include "apps.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

// ---- the drawing engine: each icon is a signed distance field on a 24 x 24 grid (negative inside),
// sampled once per pixel with anti-aliased edges and blended over what is already there. Strokes keep
// their true width at any size, and holes are real holes (they show the tile, gradient and all).
namespace sdf {
inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float circle(float x, float y, float cx, float cy, float r) { return hypotf(x - cx, y - cy) - r; }
// distance to the segment a-b (a capsule once its half-width is taken off)
inline float seg(float x, float y, float ax, float ay, float bx, float by)
{
    float px = x - ax, py = y - ay, ex = bx - ax, ey = by - ay;
    float t = clampf((px * ex + py * ey) / (ex * ex + ey * ey + 1e-6f), 0, 1);
    return hypotf(px - ex * t, py - ey * t);
}
// a rounded rectangle: top-left (x0, y0), size w x h, corner radius r
inline float box(float x, float y, float x0, float y0, float w, float h, float r)
{
    float qx = fabsf(x - (x0 + w / 2)) - (w / 2 - r), qy = fabsf(y - (y0 + h / 2)) - (h / 2 - r);
    return hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - r;
}
// a box along the segment a-b, half-width hw, corners rounded by r
inline float obox(float x, float y, float ax, float ay, float bx, float by, float hw, float r)
{
    float ex = bx - ax, ey = by - ay, l = hypotf(ex, ey);
    ex /= l, ey /= l;
    float px = x - (ax + bx) / 2, py = y - (ay + by) / 2;
    float qx = fabsf(px * ex + py * ey) - (l / 2 - r), qy = fabsf(-px * ey + py * ex) - (hw - r);
    return hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - r;
}
// distance to an arc of radius R around (cx, cy), from angle a0 to a1 (degrees, clockwise from +x)
inline float arc(float x, float y, float cx, float cy, float R, float a0, float a1)
{
    float dx = x - cx, dy = y - cy;
    float a = atan2f(dy, dx) * 57.29578f;
    while (a < a0) a += 360;
    while (a >= a0 + 360) a -= 360;
    if (a <= a1) return fabsf(hypotf(dx, dy) - R);
    float r0 = a0 / 57.29578f, r1 = a1 / 57.29578f;
    return fminf(hypotf(dx - R * cosf(r0), dy - R * sinf(r0)), hypotf(dx - R * cosf(r1), dy - R * sinf(r1)));
}
// any simple polygon, n points as x, y pairs
inline float poly(float x, float y, const float *v, int n)
{
    float d = (x - v[0]) * (x - v[0]) + (y - v[1]) * (y - v[1]), s = 1;
    for (int i = 0, j = n - 1; i < n; j = i, i++) {
        float ex = v[2 * j] - v[2 * i], ey = v[2 * j + 1] - v[2 * i + 1];
        float wx = x - v[2 * i], wy = y - v[2 * i + 1];
        float t = clampf((wx * ex + wy * ey) / (ex * ex + ey * ey), 0, 1);
        float bx = wx - ex * t, by = wy - ey * t;
        d = fminf(d, bx * bx + by * by);
        bool c1 = y >= v[2 * i + 1], c2 = y < v[2 * j + 1], c3 = ex * wy > ey * wx;
        if ((c1 && c2 && c3) || (!c1 && !c2 && !c3)) s = -s;
    }
    return s * sqrtf(d);
}
inline float U(float a, float b) { return fminf(a, b); }    // union
inline float S(float a, float b) { return fmaxf(a, -b); }   // a with b cut out

// ---- glyph masks: an icon's field is sampled once per size into an 8-bit coverage mask and kept in
// a small cache, so a frame only blends bytes into the band (the field itself is far too slow to
// evaluate per frame on the ESP32, and the CYD draws every frame as 16 bands).
struct Mask {
    int16_t icon = -1, s4 = 0;   // which icon, its box in quarter pixels
    uint8_t fx = 0, fy = 0;      // the centre's fraction of a pixel, in quarters
    int16_t x0 = 0, y0 = 0, w = 0, h = 0;   // the mask's corner relative to floor(centre)
    uint32_t used = 0;
    uint8_t *a = nullptr;
};
// the CYD-C5 keeps every mask it will need (made once at start: no FPU there, so making one is slow), in PSRAM
#ifndef SDF_CACHE_N
#define SDF_CACHE_N 96
#endif
#ifndef SDF_CACHE_BYTES
#define SDF_CACHE_BYTES (24 * 1024)
#endif
#ifdef SDF_MASKS_IN_PSRAM
}  // namespace sdf
#include "esp_heap_caps.h"
namespace sdf {
inline void *mask_alloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
#else
inline void *mask_alloc(size_t n) { return malloc(n); }
#endif
constexpr int CACHE_N = SDF_CACHE_N;
constexpr int CACHE_BYTES = SDF_CACHE_BYTES;
struct Cache { Mask m[CACHE_N]; int bytes = 0; uint32_t tick = 0; };
inline Cache &cache() { static Cache c; return c; }

template <class Fn> inline Mask *mask_for(int icon, float cx, float cy, float s, Fn f)
{
    Cache &C = cache();
    int s4 = (int)lroundf(s * 4);
    uint8_t fx = (uint8_t)((int)lroundf((cx - floorf(cx)) * 4) & 3), fy = (uint8_t)((int)lroundf((cy - floorf(cy)) * 4) & 3);
    Mask *free_slot = nullptr;
    for (Mask &m : C.m) {
        if (m.a && m.icon == icon && m.s4 == s4 && m.fx == fx && m.fy == fy) { m.used = ++C.tick; return &m; }
        if (!m.a && !free_slot) free_slot = &m;
    }
    // make it: the box the icon may reach, with its centre where the caller's falls within a pixel
    float sq = s4 / 4.0f, u = sq / 24.0f, half = sq * 0.56f, ofx = fx / 4.0f, ofy = fy / 4.0f;
    int x0 = (int)floorf(ofx - half), y0 = (int)floorf(ofy - half);
    int w = (int)ceilf(ofx + half) - x0, h = (int)ceilf(ofy + half) - y0;
    int need = w * h;
    // room: drop the least recently used until it fits
    while (!free_slot || C.bytes + need > CACHE_BYTES) {
        Mask *old = nullptr;
        for (Mask &m : C.m) if (m.a && (!old || m.used < old->used)) old = &m;
        if (!old) break;
        free(old->a); old->a = nullptr; C.bytes -= old->w * old->h;
        if (!free_slot) free_slot = old;
    }
    uint8_t *buf = (uint8_t *)mask_alloc(need);
    if (!free_slot || !buf) { free(buf); return nullptr; }
    // 4 x 4 blocks: one sample at the block's centre settles a block that is wholly outside or inside
    // (every field here is a true distance or a lower bound on it); only blocks on an edge go per pixel
    for (int bj = 0; bj < h; bj += 4)
        for (int bi = 0; bi < w; bi += 4) {
            int bw = bi + 4 > w ? w - bi : 4, bh = bj + 4 > h ? h - bj : 4;
            float d = f((x0 + bi + bw * 0.5f - ofx) / u + 12, (y0 + bj + bh * 0.5f - ofy) / u + 12) * u;
            if (fabsf(d) > 3.4f) {
                uint8_t v = d > 0 ? 0 : 255;
                for (int j = 0; j < bh; j++) memset(buf + (bj + j) * w + bi, v, bw);
                continue;
            }
            for (int j = bj; j < bj + bh; j++) {
                float gy = (y0 + j + 0.5f - ofy) / u + 12;
                for (int i = bi; i < bi + bw; i++) {
                    float cov = 0.5f - f((x0 + i + 0.5f - ofx) / u + 12, gy) * u;
                    buf[j * w + i] = cov <= 0 ? 0 : cov >= 1 ? 255 : (uint8_t)(cov * 255 + 0.5f);
                }
            }
        }
    Mask &m = *free_slot;
    m.icon = (int16_t)icon, m.s4 = (int16_t)s4, m.fx = fx, m.fy = fy;
    m.x0 = (int16_t)x0, m.y0 = (int16_t)y0, m.w = (int16_t)w, m.h = (int16_t)h;
    m.a = buf, m.used = ++C.tick;
    C.bytes += need;
    return &m;
}

// blends a mask in colour c straight into the band's buffer (16-bit, bytes swapped as the panel wants)
inline void blit(Gfx &g, const Mask &m, float cx, float cy, uint16_t c)
{
    uint16_t *buf = (uint16_t *)g.s->getBuffer();
    if (!buf) return;
    int W = g.s->width(), H = g.s->height();
    int bx = (int)floorf(cx) + m.x0, by = (int)floorf(cy) + m.y0 - g.oy;
    int j0 = by < 0 ? -by : 0, j1 = by + m.h > H ? H - by : m.h;
    int i0 = bx < 0 ? -bx : 0, i1 = bx + m.w > W ? W - bx : m.w;
    if (j0 >= j1 || i0 >= i1) return;
    const uint16_t cs = (uint16_t)((c >> 8) | (c << 8));
    const int cr = c >> 11, cg = (c >> 5) & 63, cb = c & 31;
    for (int j = j0; j < j1; j++) {
        const uint8_t *ma = m.a + j * m.w;
        uint16_t *row = buf + (by + j) * W + bx;
        for (int i = i0; i < i1; i++) {
            int a = ma[i];
            if (!a) continue;
            if (a == 255) { row[i] = cs; continue; }
            uint16_t p = (uint16_t)((row[i] >> 8) | (row[i] << 8));
            int k = a + (a >> 7);   // 0..256
            int r = (p >> 11), gg = (p >> 5) & 63, b = p & 31;
            r += ((cr - r) * k) >> 8, gg += ((cg - gg) * k) >> 8, b += ((cb - b) * k) >> 8;
            uint16_t o = (uint16_t)((r << 11) | (gg << 5) | b);
            row[i] = (uint16_t)((o >> 8) | (o << 8));
        }
    }
}

// a mask drawn at another size (bilinear): for icons that are growing or shrinking, so an animation
// never waits on a new mask
inline void blit_scaled(Gfx &g, const Mask &m, float cx, float cy, float s, uint16_t c)
{
    uint16_t *buf = (uint16_t *)g.s->getBuffer();
    if (!buf) return;
    int W = g.s->width(), H = g.s->height();
    float k = (m.s4 / 4.0f) / s;   // mask pixels per screen pixel
    float half = s * 0.56f, mfx = m.fx / 4.0f - m.x0 - 0.5f, mfy = m.fy / 4.0f - m.y0 - 0.5f;
    int x0 = (int)floorf(cx - half), x1 = (int)ceilf(cx + half), y0 = (int)floorf(cy - half), y1 = (int)ceilf(cy + half);
    if (y0 < g.oy) y0 = g.oy;
    if (y1 > g.oy + H) y1 = g.oy + H;
    if (x0 < 0) x0 = 0;
    if (x1 > W) x1 = W;
    const uint16_t cs = (uint16_t)((c >> 8) | (c << 8));
    const int cr = c >> 11, cg = (c >> 5) & 63, cb = c & 31;
    auto at = [&](int i, int j) -> int { return (i < 0 || j < 0 || i >= m.w || j >= m.h) ? 0 : m.a[j * m.w + i]; };
    for (int y = y0; y < y1; y++) {
        float my = (y + 0.5f - cy) * k + mfy;
        int j = (int)floorf(my);
        int ty = (int)((my - j) * 256);
        uint16_t *row = buf + (y - g.oy) * W;
        for (int x = x0; x < x1; x++) {
            float mx = (x + 0.5f - cx) * k + mfx;
            int i = (int)floorf(mx);
            int tx = (int)((mx - i) * 256);
            int top = at(i, j) * (256 - tx) + at(i + 1, j) * tx, bot = at(i, j + 1) * (256 - tx) + at(i + 1, j + 1) * tx;
            int a = (top * (256 - ty) + bot * ty) >> 16;
            if (a <= 0) continue;
            if (a >= 255) { row[x] = cs; continue; }
            uint16_t p = (uint16_t)((row[x] >> 8) | (row[x] << 8));
            int kk = a + (a >> 7);
            int r = (p >> 11), gg = (p >> 5) & 63, b = p & 31;
            r += ((cr - r) * kk) >> 8, gg += ((cg - gg) * kk) >> 8, b += ((cb - b) * kk) >> 8;
            uint16_t o = (uint16_t)((r << 11) | (gg << 5) | b);
            row[x] = (uint16_t)((o >> 8) | (o << 8));
        }
    }
}

inline Mask *find_mask(int icon, int s4, uint8_t fx, uint8_t fy)
{
    Cache &C = cache();
    for (Mask &m : C.m)
        if (m.a && m.icon == icon && m.s4 == s4 && m.fx == fx && m.fy == fy) { m.used = ++C.tick; return &m; }
    return nullptr;
}
// the best stand-in for an icon at size s4: the smallest mask at least as big, else the biggest
inline Mask *nearest_mask(int icon, int s4)
{
    Mask *best = nullptr;
    for (Mask &m : cache().m) {
        if (!m.a || m.icon != icon) continue;
        if (!best) { best = &m; continue; }
        bool mb = m.s4 >= s4, bb = best->s4 >= s4;
        if (mb && (!bb || m.s4 < best->s4)) best = &m;
        else if (!mb && !bb && m.s4 > best->s4) best = &m;
    }
    return best;
}

// while set, draw_icon draws nothing and only makes sure the icon's exact mask is in the cache
inline bool &prewarming() { static bool p = false; return p; }

// draws the field f (grid units) centred at (cx, cy) in an s x s box, in colour c
template <class Fn> inline void render(Gfx &g, int icon, float cx, float cy, float s, uint16_t c, Fn f)
{
    if (prewarming()) {
        int s4 = (int)lroundf(s * 4);
        uint8_t fx = (uint8_t)((int)lroundf((cx - floorf(cx)) * 4) & 3), fy = (uint8_t)((int)lroundf((cy - floorf(cy)) * 4) & 3);
        if (!find_mask(icon, s4, fx, fy)) mask_for(icon, cx, cy, s, f);
        return;
    }
    // nothing to do in bands the icon does not reach (and no need to make its mask yet)
    if (!g.rows((int)floorf(cy - s * 0.56f) - 1, (int)(s * 1.12f) + 3)) return;
    int s4 = (int)lroundf(s * 4);
    uint8_t fx = (uint8_t)((int)lroundf((cx - floorf(cx)) * 4) & 3), fy = (uint8_t)((int)lroundf((cy - floorf(cy)) * 4) & 3);
    if (Mask *m = find_mask(icon, s4, fx, fy)) { blit(g, *m, cx, cy, c); return; }
    // a big icon at a new size: if it is only passing through (an animation), scale one we have; make
    // the exact mask once the size has held for a frame
    static struct { int16_t s4; uint32_t frame; } pend[32] = {};
    Mask *near = s > 16 && icon >= 0 && icon < 32 ? nearest_mask(icon, s4) : nullptr;
    if (near) {
        auto &p = pend[icon];
        bool held = p.s4 == s4 && gfx_frame() != p.frame;
        if (!held) {
            if (p.s4 != s4) p.s4 = (int16_t)s4, p.frame = gfx_frame();
            blit_scaled(g, *near, cx, cy, s, c);
            return;
        }
    }
    if (Mask *m = mask_for(icon, cx, cy, s, f)) blit(g, *m, cx, cy, c);
}
}  // namespace sdf

// draw_icon(g, id, cx, cy, s, c): centred at (cx, cy), fitting an s x s box, in colour c.
// Minimal glyphs after Material Symbols: one stroke weight (2 units, never under ~1.3 px), round ends.
inline void draw_icon(Gfx &g, int id, float cx, float cy, float s, uint16_t c, uint16_t bg = 0)
{
    (void)bg;
    using namespace sdf;
    float u = s / 24.0f;
    const float W = fmaxf(2.0f, 1.3f / u), R = W / 2;   // stroke width and its half
    switch (id) {
        case I_PLANE:     // an airliner from above
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                static const float wing[] = {12, 8.6f, 21.4f, 14.2f, 21.4f, 16.1f, 12, 13.6f, 2.6f, 16.1f, 2.6f, 14.2f};
                static const float tail[] = {12, 17.2f, 16.2f, 20, 16.2f, 21.3f, 12, 20.2f, 7.8f, 21.3f, 7.8f, 20};
                float d = seg(x, y, 12, 3.6f, 12, 19.6f) - 1.8f;
                d = U(d, poly(x, y, wing, 6) - 0.3f);
                return U(d, poly(x, y, tail, 6) - 0.25f);
            });
            break;
        case I_GROOVE:    // an equaliser
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                static const float hl[4] = {3.5f, 8, 5.5f, 2};
                float d = 1e9f, r = fmaxf(R, 1.35f);
                for (int k = 0; k < 4; k++) { float bx = 4 + k * 5.333f; d = U(d, seg(x, y, bx, 12 - hl[k], bx, 12 + hl[k]) - r); }
                return d;
            });
            break;
        case I_CAR:       // a steering wheel
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = fabsf(circle(x, y, 12, 12, 8.8f)) - R;
                d = U(d, circle(x, y, 12, 12.6f, 2.6f));
                d = U(d, seg(x, y, 3.5f, 11.4f, 20.5f, 11.4f) - R);
                return U(d, seg(x, y, 12, 12.6f, 12, 20.5f) - R);
            });
            break;
        case I_MOON:      // light and shadow: a disc half filled
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = fabsf(circle(x, y, 12, 12, 9)) - R;
                return U(d, fmaxf(circle(x, y, 12, 12, 9), x - 12));
            });
            break;
        case I_CODE:      // </>
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = seg(x, y, 8, 7, 3, 12);
                d = U(d, seg(x, y, 3, 12, 8, 17));
                d = U(d, seg(x, y, 16, 7, 21, 12));
                d = U(d, seg(x, y, 21, 12, 16, 17));
                d = U(d, seg(x, y, 14, 4.5f, 10, 19.5f));
                return d - R;
            });
            break;
        case I_SNAKE:     // an S-curved snake: tail at the bottom, a round head with an eye at the top
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = arc(x, y, 12, 7.8f, 4.3f, 90, 320);
                d = U(d, arc(x, y, 12, 16.4f, 4.3f, -90, 150));
                d -= R;
                const float hx = 12 + 4.3f * 0.766f, hy = 7.8f - 4.3f * 0.643f;   // the head, at the curve's end
                d = U(d, circle(x, y, hx + 0.6f, hy - 0.2f, R + 1.4f));
                if (u > 1.7f) d = S(d, circle(x, y, hx + 1.1f, hy - 0.7f, 0.75f));   // the eye, where it can be seen
                return d;
            });
            break;
        case I_TERM:      // a window with a prompt cut out of it
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = box(x, y, 2, 4, 20, 16, 3);
                float cut = U(seg(x, y, 6.5f, 9, 9.5f, 12), seg(x, y, 9.5f, 12, 6.5f, 15));
                cut = U(cut, seg(x, y, 12, 15, 17, 15));
                return S(d, cut - R * 0.85f);
            });
            break;
        case I_WIFI:
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = circle(x, y, 12, 18.6f, 2.1f);
                d = U(d, arc(x, y, 12, 18.6f, 7, 222, 318) - R);
                return U(d, arc(x, y, 12, 18.6f, 12.5f, 222, 318) - R);
            });
            break;
        case I_BT:        // the rune
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = seg(x, y, 12, 2.5f, 12, 21.5f);
                d = U(d, seg(x, y, 12, 2.5f, 17.2f, 7.4f));
                d = U(d, seg(x, y, 17.2f, 7.4f, 6.5f, 16.8f));
                d = U(d, seg(x, y, 12, 21.5f, 17.2f, 16.6f));
                d = U(d, seg(x, y, 17.2f, 16.6f, 6.5f, 7.2f));
                return d - R;
            });
            break;
        case I_IR:        // a remote and its signal
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = S(box(x, y, 7.5f, 10.5f, 9, 12.5f, 2.4f), circle(x, y, 12, 15, 1.8f));
                d = U(d, arc(x, y, 12, 10, 3.6f, 230, 310) - R);
                return U(d, arc(x, y, 12, 10, 7.6f, 230, 310) - R);
            });
            break;
        case I_SSH:       // a padlock
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = arc(x, y, 12, 8.6f, 4.2f, 180, 360);
                d = U(d, seg(x, y, 7.8f, 8.6f, 7.8f, 11));
                d = U(d, seg(x, y, 16.2f, 8.6f, 16.2f, 11));
                d -= R;
                return U(d, S(box(x, y, 5, 10.5f, 14, 11.5f, 2.6f), circle(x, y, 12, 16.2f, 1.8f)));
            });
            break;
        case I_LEVEL:     // a vial with its bubble
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = fabsf(seg(x, y, 7, 12, 17, 12) - 4.6f) - R;
                return U(d, circle(x, y, 12, 12, 1.9f));
            });
            break;
        case I_CHART:     // a live line
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = seg(x, y, 2.5f, 17, 8.5f, 11);
                d = U(d, seg(x, y, 8.5f, 11, 13, 15));
                d = U(d, seg(x, y, 13, 15, 21.5f, 6.5f));
                return d - R;
            });
            break;
        case I_SD:        // a memory card with its contacts
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = box(x, y, 5, 2, 14, 20, 2.2f);
                d = fmaxf(d, (12.8f - (x + y)) * 0.7071f);   // the clipped corner
                for (int k = 0; k < 3; k++) d = S(d, box(x, y, 9.4f + k * 2.9f, 4.6f, 1.6f, 4.6f, 0.8f));
                return d;
            });
            break;
        case I_FOLDER:    // a folder: its tab, its body
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = box(x, y, 2.5f, 6.5f, 19, 13.5f, 2.2f);
                return U(d, box(x, y, 2.5f, 4.5f, 8.2f, 4, 1.6f));
            });
            break;
        case I_DOC:       // a page with its corner folded and two lines of text
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = box(x, y, 5, 2.5f, 14, 19, 2);
                d = fmaxf(d, (x - y - 10.5f) * 0.7071f);   // the folded corner
                d = S(d, box(x, y, 8, 11.2f, 8, 1.6f, 0.8f));
                return S(d, box(x, y, 8, 15, 6, 1.6f, 0.8f));
            });
            break;
        case I_CHIP:      // a chip with its pins
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = fabsf(box(x, y, 6, 6, 12, 12, 2)) - R;
                for (int k = 0; k < 3; k++) {
                    float p = 8.5f + k * 3.5f;
                    d = U(d, seg(x, y, p, 2.5f, p, 5) - R * 0.9f);
                    d = U(d, seg(x, y, p, 19, p, 21.5f) - R * 0.9f);
                    d = U(d, seg(x, y, 2.5f, p, 5, p) - R * 0.9f);
                    d = U(d, seg(x, y, 19, p, 21.5f, p) - R * 0.9f);
                }
                return d;
            });
            break;
        case I_MAP:       // a folded map: three panels, the middle one raised
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                static const float a[] = {3, 5.5f, 9, 3.5f, 9, 18.5f, 3, 20.5f};
                static const float b[] = {9.8f, 3.5f, 14.2f, 5.5f, 14.2f, 20.5f, 9.8f, 18.5f};
                static const float d2[] = {15, 5.5f, 21, 3.5f, 21, 18.5f, 15, 20.5f};
                float d = poly(x, y, a, 4) - 0.3f;
                d = U(d, poly(x, y, b, 4) - 0.3f);
                return U(d, poly(x, y, d2, 4) - 0.3f);
            });
            break;
        case I_NOTE:      // a note: a page with three lines
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = box(x, y, 4.5f, 3, 15, 18, 2.4f);
                for (int k = 0; k < 3; k++) d = S(d, box(x, y, 7.5f, 7.5f + k * 4, k == 2 ? 6 : 9, 1.6f, 0.8f));
                return d;
            });
            break;
        case I_BOOK:      // an open book: two pages from the spine
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                static const float l[] = {2.5f, 5, 11, 7, 11, 20, 2.5f, 18};
                static const float r[] = {13, 7, 21.5f, 5, 21.5f, 18, 13, 20};
                return U(poly(x, y, l, 4) - 0.3f, poly(x, y, r, 4) - 0.3f);
            });
            break;
        case I_CHAT:      // a speech bubble with its tail
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = box(x, y, 3, 4, 18, 12.5f, 4);
                static const float t[] = {6.5f, 14, 12, 14, 6.5f, 20};
                return U(d, poly(x, y, t, 3) - 0.2f);
            });
            break;
        case I_PAD:       // a game pad: the body, a cross, two buttons
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = box(x, y, 2, 6.5f, 20, 11, 5.5f);
                d = S(d, box(x, y, 5, 11.2f, 6, 1.6f, 0.6f));
                d = S(d, box(x, y, 7.2f, 9, 1.6f, 6, 0.6f));
                d = S(d, circle(x, y, 15.5f, 13.4f, 1.3f));
                return S(d, circle(x, y, 18, 10.8f, 1.3f));
            });
            break;
        case I_GRID:      // More Apps: nine rounded squares
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = 1e9f;
                for (int j = 0; j < 3; j++)
                    for (int k = 0; k < 3; k++) d = U(d, box(x, y, 3 + k * 6.6f, 3 + j * 6.6f, 4.8f, 4.8f, 1.5f));
                return d;
            });
            break;
        case I_GEAR:
            render(g, id, cx, cy, s, c, [&](float x, float y) {
                float d = circle(x, y, 12, 12, 7.4f);
                for (int k = 0; k < 6; k++) {
                    float a = k * 1.0472f, ca = cosf(a), sa = sinf(a);
                    d = U(d, obox(x, y, 12 + ca * 5, 12 + sa * 5, 12 + ca * 10.4f, 12 + sa * 10.4f, 2.3f, 0.8f));
                }
                return S(d, circle(x, y, 12, 12, 3.1f));
            });
            break;
    }
}

// a filled app tile: a rounded square in the app's colour (flat, a breath lighter at the top), its glyph in white
// sat < 1 drains the colour toward grey (the CYD dock's resting icons)
inline void draw_tile_icon(Gfx &g, int icon, int cx, int cy, int size, uint16_t accent, float bright = 1, float sat = 1)
{
    int r = size * 24 / 100;
    int x = cx - size / 2, y = cy - size / 2;
    accent = th::gray(accent, 1 - sat);
    uint16_t top = th::mix(accent, 0xFFFF, 0.08f), bot = th::dim(accent, 0.86f);
    if (bright < 1) top = th::mix(th::BG, top, bright), bot = th::mix(th::BG, bot, bright);
    g.sround(x, y, size, size, r, bot);
    g.sround(x, y, size, size / 2 + r, r, top);
    g.vgrad(x, y + r, size, size - 2 * r, top, bot);
    draw_icon(g, icon, cx, cy, size * 0.54f, th::mix(th::BG, 0xFFFF, bright));
}
// makes an icon's mask ahead of need (in idle time), for a tile of this size centred on whole pixels
inline void prewarm_tile(int icon, int size)
{
    Gfx none{nullptr, 0};
    sdf::prewarming() = true;
    draw_icon(none, icon, 0, 0, size * 0.54f, 0);
    sdf::prewarming() = false;
}
// a home-list row's tile (a tool or an SD app)
inline void draw_tile(Gfx &g, int i, int cx, int cy, int size, uint16_t accent, float bright = 1, float sat = 1)
{
    draw_tile_icon(g, home_app(i).icon, cx, cy, size, accent, bright, sat);
}
