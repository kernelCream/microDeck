// The weather's little picture and its numbers, for both screens (the data comes in the Status).
#pragma once
#include "ui_common.h"
#include <math.h>

namespace wx {

// ---------------------------------------------------------------- the weather's picture
inline void wx_icon(Gfx &g, int code, bool day, int cx, int cy, int s, uint16_t bg)
{
    const uint16_t SUN = th::c565(255, 204, 0), CLOUD = th::c565(235, 235, 240), GREY = th::c565(174, 174, 178), RAIN = th::c565(90, 200, 250);
    auto sun = [&](int x, int y, int r) {
        for (int k = 0; k < 8; k++) {
            float a = k * 0.785398f;
            g.wline(x + cosf(a) * r * 1.45f, y + sinf(a) * r * 1.45f, x + cosf(a) * r * 1.9f, y + sinf(a) * r * 1.9f, r * 0.28f + 0.8f, SUN);
        }
        g.scircle(x, y, r, SUN);
    };
    auto moon = [&](int x, int y, int r) {
        g.scircle(x, y, r, th::c565(240, 240, 250));
        g.scircle(x + r / 2, y - r / 3, (int)(r * 0.85f), bg);
    };
    auto cloud = [&](int x, int y, int w, uint16_t c) {
        g.scircle(x - w * 22 / 100, y + w * 4 / 100, w * 18 / 100, c);
        g.scircle(x + w * 2 / 100, y - w * 6 / 100, w * 24 / 100, c);
        g.scircle(x + w * 22 / 100, y + w * 6 / 100, w * 16 / 100, c);
        g.sround(x - w * 38 / 100, y + w * 2 / 100, w * 76 / 100, w * 21 / 100, w * 10 / 100, c);
    };
    int c = code;
    if (c == 0) { if (day) sun(cx, cy, s * 24 / 100); else moon(cx, cy, s * 30 / 100); return; }
    if (c <= 2) {   // a few clouds
        if (day) sun(cx - s / 6, cy - s / 7, s * 18 / 100); else moon(cx - s / 7, cy - s / 7, s * 22 / 100);
        cloud(cx + s / 10, cy + s / 8, s * 70 / 100, CLOUD);
        return;
    }
    if (c == 3) { cloud(cx, cy, s * 86 / 100, GREY); return; }
    if (c == 45 || c == 48) { for (int k = 0; k < 3; k++) g.wline(cx - s * 0.36f + k * 3, cy - s * 0.18f + k * s * 0.18f, cx + s * 0.36f - k * 3, cy - s * 0.18f + k * s * 0.18f, s * 0.07f + 1, GREY); return; }
    bool snow = (c >= 71 && c <= 77) || c == 85 || c == 86, storm = c >= 95;
    cloud(cx, cy - s / 8, s * 80 / 100, storm ? th::c565(120, 120, 128) : GREY);
    if (storm) {
        int x0 = cx, y0 = cy + s / 10;
        g.tri(x0 + s / 12, y0, x0 - s / 10, y0 + s / 4, x0 + s / 40, y0 + s / 4, SUN);
        g.tri(x0 + s / 40, y0 + s / 5, x0 + s / 8, y0 + s / 5, x0 - s / 16, y0 + s * 45 / 100, SUN);
        return;
    }
    for (int k = 0; k < 3; k++) {
        float x = cx - s * 0.2f + k * s * 0.2f, y = cy + s * 0.2f;
        if (snow) g.scircle((int)x, (int)(y + (k & 1) * s * 0.08f), s / 16 + 1, CLOUD);
        else g.wline(x, y, x - s * 0.07f, y + s * 0.2f, s * 0.06f + 1, RAIN);
    }
}
inline const char *wx_words(int c)
{
    if (c == 0) return "Clear";
    if (c <= 2) return "Partly Cloudy";
    if (c == 3) return "Cloudy";
    if (c == 45 || c == 48) return "Fog";
    if (c >= 51 && c <= 57) return "Drizzle";
    if ((c >= 61 && c <= 67) || (c >= 80 && c <= 82)) return "Rain";
    if ((c >= 71 && c <= 77) || c == 85 || c == 86) return "Snow";
    if (c >= 95) return "Thunderstorm";
    return "";
}
inline void fmt_temp(char *o, int n, int16_t t10, bool f)
{
    float c = t10 / 10.0f;
    snprintf(o, n, "%d", (int)lrintf(f ? c * 9 / 5 + 32 : c));
}
// a temperature with its degree sign (the fonts have none: a small ring), right- or left-aligned at x
inline void temp_text(Gfx &g, int x, int y, int16_t t10, bool f, const IFont *fn, uint16_t c, bool right)
{
    char b[8];
    fmt_temp(b, sizeof b, t10, f);
    int w = g.textw(b, fn), r = fn == th::f_disp() ? 3 : fn == th::f_head() ? 2 : 1;
    int x0 = right ? x - w - r * 2 - 2 : x;
    g.text(x0, y, b, fn, c, lgfx::middle_left);
    int hh = fn == th::f_disp() ? 11 : fn == th::f_head() ? 8 : 4;
    g.ring(x0 + w + r + 1, y - hh, r + 1, 1, c);
}
inline void chevron(Gfx &g, int x, int y, int s, uint16_t c)   // pointing right, x,y its tip
{
    g.wline(x - s, y - s, x, y, 1.4f, c);
    g.wline(x, y, x - s, y + s, 1.4f, c);
}


}  // namespace wx
