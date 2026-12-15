// An app going into both cores (P_INSTALL): each screen shows its own core as a dial, and while Core 1
// streams Core 2's half up the link the data is seen leaving the bottom screen and arriving in the top one,
// lined up with the real screens (their fit, in mm: Rollaway's calibration).
//
// Everything is blended straight into the band's buffer with its own anti-aliasing (no LovyanGFX wide lines:
// they leave seams where bands meet), only over the pixels it covers, so a frame stays cheap.
#pragma once
#include "gfx.h"
#include "theme.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

namespace inst {

// ---------------------------------------------------------------- the deck, in mm
constexpr float TOP_W_MM = 57.6f, BOT_W_MM = 26.4f;
constexpr float TOP_PX_MM = 320 / TOP_W_MM;   // 5.56 px a mm
constexpr float BOT_PX_MM = 240 / BOT_W_MM;   // 9.09 px a mm
struct Fit {
    float off = 6.5f;    // the bottom screen's centre this far left of the top one's
    float gap = 20.0f;   // from the top screen's lower edge to the bottom screen's upper edge
};

// where things sit
constexpr int C2X = 160, C2Y = 110, C2R = 62, C2W = 7;   // Core 2's dial (top screen)
constexpr int C1Y = 80, C1R = 40, C1W = 5;               // Core 1's dial (bottom screen); its x from the fit
// Core 1's dial right under Core 2's: the top screen's centre, seen from the bottom screen
inline int c1x(const Fit &f)
{
    int x = (int)lroundf(120 + f.off * BOT_PX_MM);
    return x < 150 ? 150 : x > 240 - C1R - 6 ? 240 - C1R - 6 : x;
}

// what one screen shows
enum : uint8_t { CV_WAIT, CV_BUSY, CV_READY, CV_NONE, CV_FAIL };
struct View {
    const char *name = "";        // the app
    uint16_t accent = th::INFO;
    uint8_t state = CV_WAIT;      // this core
    float pct = 0;                // 0..1, as shown (smoothed by the caller)
    const char *doing = "";       // what this core is doing
    const char *detail = "";      // a line under it (bytes, the error)
    const char *rate = "";        // the link's speed, when data moves ("" otherwise)
    const char *rate_sub = "";    // under it
    float flow = 0;               // 0..1: data crossing now
    float t = 0;                  // seconds, for the movement
    Fit fit;
};

// ---------------------------------------------------------------- blending into the band
struct Px {
    uint16_t *buf;
    int w, h, oy;
    explicit Px(Gfx &g) : buf((uint16_t *)g.s->getBuffer()), w(g.s->width()), h(g.s->height()), oy(g.oy) {}
    // c: plain RGB565, a: 0..1
    inline void blend(int x, int y, uint16_t c, float a)
    {
        y -= oy;
        if ((unsigned)x >= (unsigned)w || (unsigned)y >= (unsigned)h || a <= 0.004f) return;
        uint16_t &q = buf[y * w + x];
        if (a >= 0.996f) { q = (uint16_t)((c >> 8) | (c << 8)); return; }
        int k = (int)(a * 256);
        uint16_t p = (uint16_t)((q >> 8) | (q << 8));
        int r = p >> 11, g = (p >> 5) & 63, b = p & 31;
        r += (((c >> 11) - r) * k) >> 8, g += ((((c >> 5) & 63) - g) * k) >> 8, b += (((c & 31) - b) * k) >> 8;
        uint16_t o = (uint16_t)((r << 11) | (g << 5) | b);
        q = (uint16_t)((o >> 8) | (o << 8));
    }
    int y0() const { return oy; }
    int y1() const { return oy + h; }
};
inline float sat(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
// atan2, good to ~0.3 degrees (enough for an edge under a round cap), in turns from 12 o'clock, clockwise
inline float turns(float dy, float dx)
{
    float ax = fabsf(dx), ay = fabsf(dy), mn = ax < ay ? ax : ay, mx = ax < ay ? ay : ax;
    float a = mx > 0 ? mn / mx : 0, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (dx < 0) r = 3.14159274f - r;
    if (dy < 0) r = -r;
    float f = (r + 1.57079637f) * (1 / 6.28318531f);   // 0 at the top
    return f < 0 ? f + 1 : f >= 1 ? f - 1 : f;
}

// a ring from turn f0 to f1 (0 = 12 o'clock, clockwise), w thick inside radius R, with round ends
inline void ring(Gfx &g, float cx, float cy, float R, float w, float f0, float f1, uint16_t c, float alpha = 1)
{
    if (f1 - f0 <= 0.0005f || alpha <= 0) return;
    Px P(g);
    bool full = f1 - f0 >= 0.9995f;
    float ri = R - w, rm = R - w / 2, hw = w / 2;
    float a0 = f0 * 6.2831853f - 1.5707963f, a1 = f1 * 6.2831853f - 1.5707963f;
    float e0x = cx + rm * cosf(a0), e0y = cy + rm * sinf(a0), e1x = cx + rm * cosf(a1), e1y = cy + rm * sinf(a1);
    int ya = (int)floorf(cy - R - 1), yb = (int)ceilf(cy + R + 1);
    if (ya < P.y0()) ya = P.y0();
    if (yb > P.y1()) yb = P.y1();
    for (int y = ya; y < yb; y++) {
        float dy = y + 0.5f - cy;
        float o2 = (R + 1) * (R + 1) - dy * dy;
        if (o2 <= 0) continue;
        float xo = sqrtf(o2), xi = 0;
        float i2 = (ri - 1) * (ri - 1) - dy * dy;
        if (ri > 1 && i2 > 0) xi = sqrtf(i2);
        for (int side = 0; side < 2; side++) {
            int xa = side ? (int)floorf(cx + xi) : (int)floorf(cx - xo), xb = side ? (int)ceilf(cx + xo) : (int)ceilf(cx - xi);
            if (!side && xi == 0) xb = (int)ceilf(cx + xo);   // no hole on this row: one span
            if (side && xi == 0) break;
            for (int x = xa; x <= xb; x++) {
                float dx = x + 0.5f - cx, d = sqrtf(dx * dx + dy * dy);
                float cov = sat(R - d + 0.5f) * sat(d - ri + 0.5f);
                if (!full) {
                    float f = turns(dy, dx);
                    if (f < f0 || f > f1) cov = 0;
                    float q0 = hw + 0.5f - sqrtf((x + 0.5f - e0x) * (x + 0.5f - e0x) + (y + 0.5f - e0y) * (y + 0.5f - e0y));
                    float q1 = hw + 0.5f - sqrtf((x + 0.5f - e1x) * (x + 0.5f - e1x) + (y + 0.5f - e1y) * (y + 0.5f - e1y));
                    cov = fmaxf(cov, fmaxf(sat(q0), sat(q1)));
                }
                if (cov > 0) P.blend(x, y, c, cov * alpha);
            }
        }
    }
}

// a soft light: strongest in the middle, gone at r
inline void glow(Gfx &g, float cx, float cy, float r, uint16_t c, float alpha)
{
    if (alpha <= 0.01f) return;
    Px P(g);
    int ya = (int)floorf(cy - r), yb = (int)ceilf(cy + r);
    if (ya < P.y0()) ya = P.y0();
    if (yb > P.y1()) yb = P.y1();
    for (int y = ya; y < yb; y++)
        for (int x = (int)floorf(cx - r); x <= (int)ceilf(cx + r); x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy, k = 1 - sqrtf(dx * dx + dy * dy) / r;
            if (k > 0) P.blend(x, y, c, alpha * k * k);
        }
}

// a vertical bar from y0 (top) to y1, w wide, centred on x: alpha a1 at the top fading to a0 at the bottom
inline void bar(Gfx &g, float x, float y0, float y1, float w, uint16_t c, float a0, float a1)
{
    if (y1 <= y0) return;
    Px P(g);
    int ya = (int)floorf(y0), yb = (int)ceilf(y1);
    if (ya < P.y0()) ya = P.y0();
    if (yb > P.y1()) yb = P.y1();
    float l = x - w / 2, r = x + w / 2;
    for (int y = ya; y < yb; y++) {
        float cy = sat(fminf(y + 1, y1) - fmaxf(y, y0));   // how much of the row it covers
        float t = (y + 0.5f - y0) / (y1 - y0);
        float a = (a1 + (a0 - a1) * sat(t)) * cy;
        for (int px = (int)floorf(l); px < (int)ceilf(r); px++) P.blend(px, y, c, a * sat(fminf(px + 1, r) - fmaxf(px, l)));
    }
}

// a tick: done
inline void tick(Gfx &g, float cx, float cy, float s, float th_, uint16_t c, float alpha = 1)
{
    Px P(g);
    float ax = cx - s * 0.42f, ay = cy + s * 0.02f, bx = cx - s * 0.12f, by = cy + s * 0.3f, ex = cx + s * 0.46f, ey = cy - s * 0.3f;
    auto seg = [](float px, float py, float ax, float ay, float bx, float by) {
        float vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
        float t = sat((wx * vx + wy * vy) / (vx * vx + vy * vy));
        float dx = wx - vx * t, dy = wy - vy * t;
        return sqrtf(dx * dx + dy * dy);
    };
    int ya = (int)floorf(cy - s * 0.5f), yb = (int)ceilf(cy + s * 0.5f);
    if (ya < P.y0()) ya = P.y0();
    if (yb > P.y1()) yb = P.y1();
    for (int y = ya; y < yb; y++)
        for (int x = (int)floorf(cx - s * 0.6f); x <= (int)ceilf(cx + s * 0.6f); x++) {
            float d = fminf(seg(x + 0.5f, y + 0.5f, ax, ay, bx, by), seg(x + 0.5f, y + 0.5f, bx, by, ex, ey));
            P.blend(x, y, c, alpha * sat(th_ / 2 + 0.5f - d));
        }
}

// text cut to a width (with "...")
inline void text_fit(Gfx &g, int x, int y, const char *t, const IFont *f, uint16_t c, int maxw, lgfx::textdatum_t d)
{
    if (g.textw(t, f) <= maxw) { g.text(x, y, t, f, c, d); return; }
    char b[64];
    int n = (int)strlen(t);
    if (n > 60) n = 60;
    while (n > 0) {
        snprintf(b, sizeof b, "%.*s...", n, t);
        if (g.textw(b, f) <= maxw) break;
        n--;
    }
    g.text(x, y, b, f, c, d);
}

// ---------------------------------------------------------------- the data between the screens
// One lane in mm, v measured up from the bottom screen's upper edge: packets of different lengths and
// brightness travel up it at a steady speed. Each screen draws the part of the lane it shows, so the
// stream leaves one screen and comes into the other across the real gap.
constexpr float LANE_SP = 2.6f;    // mm from one packet to the next
constexpr float LANE_V = 34.0f;    // mm a second
inline uint32_t mixu(uint32_t k)
{
    k ^= k >> 16, k *= 0x7feb352d, k ^= k >> 15, k *= 0x846ca68b, k ^= k >> 16;
    return k;
}
// the lane between v0 and v1 (mm), drawn at screen x; to_y maps mm to this screen's rows; px_mm its scale
template <class ToY>
inline void lane(Gfx &g, float x, float v0, float v1, float px_mm, ToY to_y, const View &v)
{
    // the track: faint, a little lit while data moves
    uint16_t tc = th::mix(th::LINE, v.accent, 0.35f * v.flow);
    float ya = to_y(v1), yb = to_y(v0);
    bar(g, x, ya, yb, 1.0f, tc, 0.55f, 0.55f);
    if (v.flow <= 0.01f) return;
    float run = v.t * LANE_V;
    long k0 = (long)floorf((v0 - run) / LANE_SP) - 1, k1 = (long)ceilf((v1 - run) / LANE_SP) + 1;
    for (long k = k0; k <= k1; k++) {
        uint32_t h = mixu((uint32_t)k * 2654435761u);
        if (h % 7 == 0) continue;   // a gap: it reads as packets, not a conveyor
        float len = 0.7f + (h >> 8 & 255) / 255.0f * 1.3f, br = 0.55f + (h >> 16 & 255) / 255.0f * 0.45f;
        float lo = k * LANE_SP + run, hi = lo + len;   // mm
        if (hi < v0 || lo > v1) continue;
        float fade = sat((lo - v0) / 3.0f) * sat((v1 - hi) / 3.0f) * v.flow * br;
        if (fade <= 0.01f) continue;
        float clo = lo < v0 ? v0 : lo, chi = hi > v1 ? v1 : hi;
        bar(g, x, to_y(chi), to_y(clo), 0.6f * px_mm, v.accent, 0.15f * fade, fade);
    }
}

// ---------------------------------------------------------------- a dial
inline void dial(Gfx &g, int cx, int cy, int R, int w, const View &v, const char *label, bool big)
{
    const IFont *fn = big ? th::f_disp() : th::f_head();
    bool fail = v.state == CV_FAIL, none = v.state == CV_NONE;
    ring(g, cx, cy, R, w, 0, 1, fail ? th::mix(th::CARD2, th::BAD, 0.45f) : th::CARD2);
    if (!fail && !none && v.pct > 0.002f) {
        float p = v.pct > 1 ? 1 : v.pct;
        // the light at the head, then the arc over it
        float a = p * 6.2831853f - 1.5707963f, rm = R - w / 2.0f;
        if (p < 0.999f && v.state == CV_BUSY) glow(g, cx + rm * cosf(a), cy + rm * sinf(a), w * 2.4f, v.accent, 0.35f);
        ring(g, cx, cy, R, w, 0, p, v.accent);
    }
    int ny = cy - (big ? 6 : 5);
    if (v.state == CV_READY && v.pct >= 0.999f) tick(g, cx, ny, big ? 30 : 20, big ? 4.2f : 3.2f, v.accent);
    else if (fail) g.text(cx, ny, "!", fn, th::BAD, lgfx::middle_center);
    else if (none) bar(g, cx, ny - 1.5f, ny + 1.5f, big ? 22 : 16, th::FAINT, 1, 1);
    else {
        char b[8];
        snprintf(b, sizeof b, "%d", (int)(v.pct * 100 + 0.5f) > 100 ? 100 : (int)(v.pct * 100 + 0.5f));
        int nw = g.textw(b, fn), pw = g.textw("%", th::f_small());
        int x = cx - (nw + pw + 1) / 2;
        g.text(x, ny, b, fn, v.state == CV_WAIT ? th::DIM : th::TEXT, lgfx::middle_left);
        g.text(x + nw + 1, ny - (big ? 6 : 3), "%", th::f_small(), th::DIM, lgfx::middle_left);
    }
    g.text(cx, cy + (big ? 22 : 15), label, th::f_small(), th::DIM, lgfx::middle_center);
}

// ---------------------------------------------------------------- the screens
// the bottom screen (240 x 135): Core 1
inline void draw_core1(Gfx &g, const View &v)
{
    int cx = c1x(v.fit);
    int left = cx - C1R - 14;   // the text's room
    // the lane: from the dial up and off the top edge
    float v0 = -(C1Y - C1R - 3) / BOT_PX_MM, v1 = 1.0f;
    lane(g, cx, v0, v1, BOT_PX_MM, [](float mm) { return -mm * BOT_PX_MM; }, v);
    glow(g, cx, C1Y - C1R - 1, 12, v.accent, 0.22f * v.flow);
    dial(g, cx, C1Y, C1R, C1W, v, "Core 1", false);
    text_fit(g, 10, 22, v.name, th::f_name(), th::TEXT, left - 10, lgfx::middle_left);
    text_fit(g, 10, 40, v.doing, th::f_small(), v.state == CV_FAIL ? th::BAD : th::DIM, left - 10, lgfx::middle_left);
    if (v.detail[0]) text_fit(g, 10, 54, v.detail, th::f_small(), th::FAINT, left - 10, lgfx::middle_left);
    if (v.rate[0]) {
        g.text(10, 106, v.rate, th::f_body(), th::TEXT, lgfx::middle_left);
        g.text(10, 121, v.rate_sub, th::f_small(), th::FAINT, lgfx::middle_left);
    }
}

// the top screen (320 x 240): Core 2
inline void draw_core2(Gfx &g, const View &v)
{
    // the lane: in at the bottom edge, up into the dial (v: mm above the bottom screen)
    float gap = v.fit.gap;
    auto to_y = [gap](float mm) { return 240 - (mm - gap) * TOP_PX_MM; };
    float v0 = gap - 1.0f, v1 = gap + (240 - (C2Y + C2R + 3)) / TOP_PX_MM;
    // the lane sits 0.5 mm left of the dial's centre (2.8 px, rounded to 3 so it stays as sharp), to line up
    // with the bottom screen's lane
    const float lx = C2X - 3;
    lane(g, lx, v0, v1, TOP_PX_MM, to_y, v);
    glow(g, lx, C2Y + C2R + 1, 16, v.accent, 0.22f * v.flow);
    dial(g, C2X, C2Y, C2R, C2W, v, "Core 2", true);
    text_fit(g, 160, 22, v.name, th::f_name(), th::TEXT, 300, lgfx::middle_center);
    // what it's doing on the left of the lane, how fast on the right
    text_fit(g, 80, 210, v.doing, th::f_body(), v.state == CV_FAIL ? th::BAD : th::TEXT, 140, lgfx::middle_center);
    text_fit(g, 80, 227, v.detail, th::f_small(), th::DIM, 150, lgfx::middle_center);
    if (v.rate[0]) {
        g.text(240, 210, v.rate, th::f_body(), th::TEXT, lgfx::middle_center);
        g.text(240, 227, v.rate_sub, th::f_small(), th::DIM, lgfx::middle_center);
    }
}

// "486 KB/s" and "5 Mbaud link"
inline void rate_text(char *rate, int rn, char *sub, int sn, uint32_t bytes_s, uint32_t baud)
{
    snprintf(rate, rn, "%u KB/s", (unsigned)((bytes_s + 512) / 1024));
    if (baud % 1000000 == 0) snprintf(sub, sn, "%u Mbaud link", (unsigned)(baud / 1000000));
    else snprintf(sub, sn, "%.1f Mbaud link", baud / 1e6);
}
inline void size_text(char *b, int n, const char *verb, uint32_t done, uint32_t total)
{
    if (total >= 1024 * 1024) snprintf(b, n, "%s%.2f of %.2f MB", verb, done / 1048576.0, total / 1048576.0);
    else snprintf(b, n, "%s%u of %u KB", verb, (unsigned)(done / 1024), (unsigned)((total + 1023) / 1024));
}

}  // namespace inst
