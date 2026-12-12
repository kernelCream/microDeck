// The screensaver on the CYD: a desk clock (big time, the date, a small battery), grey on black.
// The Cardputer's screen is off meanwhile. The digits are glyphs rendered on the PC (clock_font.h,
// tools/mkclock.py), blended straight into the band, so they are crisp and have no seams between
// bands; the CYD only redraws the clock when something on it changes.
#pragma once
#include "ui_common.h"
#include "clock_font.h"

namespace saver {

inline const clockfont::Glyph *glyph(char ch)
{
    for (const auto &g : clockfont::GLYPHS) if (g.ch == ch) return &g;
    return nullptr;
}

// draws one glyph with its pen at x and the digits' top at y, in colour c (band rows only)
inline void glyph_draw(Gfx &g, const clockfont::Glyph &gl, int x, int y, uint16_t c)
{
    uint16_t *buf = (uint16_t *)g.s->getBuffer();
    if (!buf) return;
    const int W = g.s->width(), BH = g.s->height();
    const int gx = x + gl.x0, gy = y + gl.y0 - g.oy;   // the glyph's box in the band
    if (gy >= BH || gy + gl.h <= 0) return;
    const uint16_t cs = (uint16_t)((c >> 8) | (c << 8));
    const int cr = c >> 11, cg = (c >> 5) & 63, cb = c & 31;
    const uint8_t *p = clockfont::DATA + gl.off;
    const int n = gl.w * gl.h;
    int i = 0;
    auto put = [&](int k, int a) {   // pixel k of the glyph at alpha a (1..15)
        int row = gy + k / gl.w, col = gx + k % gl.w;
        if (row < 0 || row >= BH || col < 0 || col >= W) return;
        uint16_t &d = buf[row * W + col];
        if (a == 15) { d = cs; return; }
        uint16_t q = (uint16_t)((d >> 8) | (d << 8));
        int r = q >> 11, gg = (q >> 5) & 63, b = q & 31;
        r += (cr - r) * a / 15, gg += (cg - gg) * a / 15, b += (cb - b) * a / 15;
        uint16_t o = (uint16_t)((r << 11) | (gg << 5) | b);
        d = (uint16_t)((o >> 8) | (o << 8));
    };
    const int last = (BH - gy) * gl.w;   // nothing after this pixel is in the band
    while (i < n && i < last) {
        uint8_t v = *p++;
        if (v < 0x40) i += v + 1;
        else if (v < 0x80) { int e = i + (v & 0x3F) + 1; for (; i < e; i++) put(i, 15); }
        else put(i++, v & 15);
    }
}

// what's on the saver; the CYD redraws only when this changes
inline uint32_t signature(const Status &st)
{
    uint32_t m = st.epoch ? st.epoch / 60 : 0;
    return m * 2654435761u ^ (uint32_t)(uint8_t)st.battery << 8 ^ st.charging;
}

}  // namespace saver

// A screen that stays up for hours drifts a few pixels each minute (too slowly to notice), round a
// small loop, so no edge sits in one place on the glass: an IPS panel keeps a faint copy of a picture
// that never moves.
inline void burn_shift(uint32_t minutes, int *dx, int *dy)
{
    static const int8_t P[12][2] = {{0, 0}, {3, 1}, {6, 2}, {7, 5}, {6, 8}, {3, 9}, {0, 8}, {-3, 7}, {-6, 5}, {-7, 2}, {-6, -1}, {-3, -1}};
    const int8_t *p = P[minutes % 12];
    *dx = p[0], *dy = p[1] - 4;
}

inline void cyd_draw_saver(Gfx &g, const Status &st, int dx = 0, int dy = 0)
{
    g.fill(0, 0, 320, 240, th::BG);
    char hm[8], date[40];
    fmt_clock(st, hm, sizeof hm, date, sizeof date);
    // the time: four digits on a grid around the colon, each centred in its cell
    const int CELL = clockfont::HEIGHT * 68 / 100, COLON = clockfont::HEIGHT * 30 / 100, Y = 46 + dy;
    const int x0 = 160 + dx - (4 * CELL + COLON) / 2;
    const int cells[5] = {x0, x0 + CELL, x0 + 2 * CELL, x0 + 2 * CELL + COLON, x0 + 3 * CELL + COLON};
    const char chars[5] = {hm[0], hm[1], ':', hm[3], hm[4]};
    for (int i = 0; i < 5; i++) {
        const clockfont::Glyph *gl = saver::glyph(chars[i]);
        if (!gl) continue;
        int w = i == 2 ? COLON : CELL;
        saver::glyph_draw(g, *gl, cells[i] + (w - gl->adv) / 2, Y, i == 2 ? th::DIM : th::TEXT);
    }
    // the date
    g.text(160 + dx, 172 + dy, date, th::f_title(), th::DIM, lgfx::middle_center);
    // the battery: a slim glyph and the percentage, faint, at the foot
    if (st.battery >= 0) {
        char b[8];
        snprintf(b, sizeof b, "%d%%", st.battery);
        int tw = g.textw(b, th::f_small()), w = 22 + 6 + tw, x = 160 + dx - w / 2;
        battery_glyph(g, x, 201 + dy, st.battery, st.charging);
        g.text(x + 28, 206 + dy, b, th::f_small(), th::FAINT, lgfx::middle_left);
    }
}
