// Menus, drawn on both screens from the same MenuView: compact rows with a sliding highlight on the
// Cardputer; big touchable rows on the CYD.
#pragma once
#include "view_home.h"
#include "link.h"

inline void toggle_glyph(Gfx &g, int x, int y, bool on, uint16_t acc)   // x,y: left, middle; 20 x 11
{
    g.sround(x, y - 5, 20, 11, 5, on ? acc : th::LINE);
    g.scircle(on ? x + 14 : x + 5, y, 4, on ? 0xFFFF : th::DIM);
}

// hl: the animated position of the highlight (a row index, fractional while moving)
inline void cp_draw_menu(Gfx &g, const Status &st, const MenuView &m, float hl, uint16_t acc, int icon = -1)
{
    g.fill(0, 0, 240, 135, th::BG);
    cp_status_bar(g, st, nullptr, acc);
    // the title, with the tool's icon
    int tx = 8;
    if (icon >= 0) { draw_icon(g, icon, 15, 25, 13, acc, th::BG); tx = 26; }
    g.text(tx, 25, m.title, th::f_body(), th::TEXT, lgfx::middle_left);
    if (m.n > 6) {   // a scroll position
        char b[12];
        snprintf(b, sizeof b, "%d/%d", m.sel + 1, m.n);
        g.text(232, 25, b, th::f_small(), th::FAINT, lgfx::middle_right);
    }
    const int Y0 = 36, RH = 16, ROWS = 6;
    float hy = Y0 + (hl - m.top) * RH;
    if (hy > Y0 - RH && hy < Y0 + ROWS * RH) g.sround(4, (int)hy, 232, RH - 1, 6, th::mix(th::CARD, acc, 0.28f));
    for (int r = 0; r < ROWS && m.top + r < m.n; r++) {
        const MenuView::Item &it = m.items[m.top + r];
        int y = Y0 + r * RH + RH / 2;
        bool on = m.top + r == m.sel;
        if (it.flags & MI_HEADER) {
            g.text(10, y, it.label, th::f_small(), th::mix(th::FAINT, acc, 0.45f), lgfx::middle_left);
            continue;
        }
        uint16_t c = (it.flags & MI_DISABLED) ? th::FAINT : (it.flags & MI_DANGER) ? th::BAD : on ? th::TEXT : th::mix(th::DIM, th::TEXT, 0.4f);
        g.text(12, y, it.label, th::f_body(), c, lgfx::middle_left);
        if (it.value[0] == '\x01' || it.value[0] == '\x02') toggle_glyph(g, 210, y, it.value[0] == '\x01', acc);
        else if (it.value[0]) g.text(228, y, it.value, th::f_small(), on ? acc : th::DIM, lgfx::middle_right);
        else if (on && !(it.flags & MI_DISABLED)) g.text(228, y, ">", th::f_small(), acc, lgfx::middle_right);
    }
}

// the CYD: the header shows the tool, the rows are 28 px tall so a thumb can hit them
inline void cyd_draw_menu(Gfx &g, const Status &st, const MenuView &m, float hl, uint16_t acc, int icon, float t)
{
    // the same header as every tool page: back chevron, the tool's tile, its name, the time
    g.vgrad(0, 0, 320, 240, th::mix(th::BG, acc, 0.08f), th::BG);
    g.text(14, 26, "<", th::f_title(), th::FAINT, lgfx::middle_center);
    g.sround(26, 10, 32, 32, 9, acc);
    if (icon >= 0) draw_icon(g, icon, 42, 26, 20, 0xFFFF, acc);
    g.text(66, 27, m.title, th::f_title(), th::TEXT, lgfx::middle_left);
    char hm[8];
    fmt_clock(st, hm, sizeof hm, nullptr, 0);
    g.text(306, 26, hm, th::f_body(), th::DIM, lgfx::middle_right);
    const int Y0 = 56, RH = 29, ROWS = 6;
    // keep the selection in view, a row of context above it when there is one
    int top = m.sel - 1 > 0 ? m.sel - 1 : 0;
    if (top > m.n - ROWS) top = m.n - ROWS > 0 ? m.n - ROWS : 0;
    float hy = Y0 + (hl - top) * RH;
    if (hy > Y0 - RH && hy < Y0 + ROWS * RH) {
        g.sround(10, (int)hy + 1, 300, RH - 3, 9, th::mix(th::CARD, acc, 0.3f));
        g.sround(10, (int)hy + 1, 4, RH - 3, 2, acc);
    }
    for (int r = 0; r < ROWS && top + r < m.n; r++) {
        const MenuView::Item &it = m.items[top + r];
        int y = Y0 + r * RH + RH / 2;
        bool on = top + r == m.sel;
        if (it.flags & MI_HEADER) {
            g.text(20, y + 2, it.label, th::f_small(), th::mix(th::FAINT, acc, 0.45f), lgfx::middle_left);
            g.hline(20 + g.textw(it.label, th::f_small()) + 8, y + 2, 270 - g.textw(it.label, th::f_small()), th::LINE);
            continue;
        }
        if (!on) g.hline(22, y + RH / 2, 276, th::mix(th::BG2, th::LINE, 0.5f));
        uint16_t c = (it.flags & MI_DISABLED) ? th::FAINT : (it.flags & MI_DANGER) ? th::BAD : on ? th::TEXT : th::DIM;
        g.text(24, y, it.label, th::f_body(), c, lgfx::middle_left);
        if (it.value[0] == '\x01' || it.value[0] == '\x02') {
            bool v = it.value[0] == '\x01';
            g.sround(262, y - 8, 32, 17, 8, v ? acc : th::LINE);
            g.scircle(v ? 285 : 271, y, 6, v ? 0xFFFF : th::DIM);
        } else if (it.value[0]) g.text(298, y, it.value, th::f_body(), on ? acc : th::DIM, lgfx::middle_right);
        else if (!(it.flags & MI_DISABLED)) g.text(298, y, ">", th::f_body(), on ? acc : th::FAINT, lgfx::middle_right);
    }
    // a scroll bar when it doesn't all fit
    if (m.n > ROWS) {
        int h = ROWS * RH * ROWS / m.n, y = Y0 + (ROWS * RH - h) * top / (m.n - ROWS);
        g.sround(313, y, 3, h, 1, th::LINE);
    }
    (void)t;
}
