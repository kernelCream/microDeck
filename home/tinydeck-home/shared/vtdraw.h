// Drawing a vt::Term row into an RGB565 pixel buffer (shared by the CYD and the Cardputer screen).
#pragma once
#include "vt.h"
#include "fonts.h"

namespace vt {

struct Palette {
    uint16_t c[256];
    uint16_t def_fg, def_bg, cursor;
    bool swap_bytes = true;   // most SPI panels want big-endian RGB565 in memory
    static uint16_t to565(uint32_t rgb) { return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F)); }
    void init(uint32_t fg = 0xd0d0d0, uint32_t bg = 0x000000, uint32_t cur = 0xe0e0e0)
    {
        for (int i = 0; i < 256; i++) c[i] = fix(to565(Term::rgb_of((uint8_t)i)));
        def_fg = fix(to565(fg));
        def_bg = fix(to565(bg));
        cursor = fix(to565(cur));
    }
    uint16_t fix(uint16_t v) const { return swap_bytes ? (uint16_t)(v << 8 | v >> 8) : v; }
};

// out: (cols * font.w) x font.h pixels, row stride `stride` pixels. cursor_col < 0: no cursor on this row.
inline void draw_row(Term &t, int r, const TermFont &f, const Palette &pal, uint16_t *out, int stride, int col0, int ncols, int cursor_col, bool cursor_block)
{
    const Cell *row = t.row(r);
    for (int c = 0; c < ncols; c++) {
        int cc = col0 + c;
        Cell cl = cc < t.cols ? row[cc] : Cell{0, A_DEFFG | A_DEFBG, 7, 0};
        uint8_t a = cl.attr;
        uint16_t fg, bg;
        if (a & A_DEFFG) fg = (a & A_BOLD) ? pal.c[15] : pal.def_fg;
        else fg = pal.c[(a & A_BOLD) && cl.fg < 8 ? cl.fg + 8 : cl.fg];
        bg = (a & A_DEFBG) ? pal.def_bg : pal.c[cl.bg];
        if (a & A_DIM) {
            // halve the foreground
            uint16_t v = pal.swap_bytes ? (uint16_t)(fg << 8 | fg >> 8) : fg;
            v = (uint16_t)((v >> 1) & 0x7BEF);
            fg = pal.fix(v);
        }
        bool rev = (a & A_REV) != 0;
        if (t.reverse_screen) rev = !rev;
        bool cur = cc == cursor_col;
        if (cur && cursor_block) rev = !rev;
        if (rev) { uint16_t tmp = fg; fg = bg; bg = tmp; }
        if (a & A_INVIS) fg = bg;
        const uint8_t *g = f.bits + (size_t)cl.ch * f.h;
        uint16_t *px = out + c * f.w;
        for (int y = 0; y < f.h; y++) {
            uint8_t bits = g[y];
            if ((a & A_UNDER) && y == f.h - 1) bits = 0xff;
            if (cur && !cursor_block && y >= f.h - 2) bits = 0xff;
            uint16_t *p = px + y * stride;
            for (int x = 0; x < f.w; x++) p[x] = (bits & (0x80 >> x)) ? fg : bg;
        }
    }
}

}  // namespace vt
