// 2D drawing for both screens: words (the DejaVu interface fonts, scaled up for big ones), panels,
// stars, rings. Works on a band of rows [y0, y1) of a screen W wide, so the CYD can draw over its
// 3D bands and the Cardputer over its whole framebuffer. Pixels are big-endian RGB565 when be is set.
#pragma once
#include <stdint.h>

struct Surf {
    uint16_t *p;
    int W, y0, y1;
    bool be;
    inline bool in(int x, int y) const { return (unsigned)x < (unsigned)W && y >= y0 && y < y1; }
    inline uint16_t &px(int x, int y) const { return p[(y - y0) * W + x]; }
};

namespace ui {
uint16_t c565(uint32_t rgb);
int text_w(const char *s, int font, int sc = 1);                 // font 0 small, 1 medium, 2 bold-ish big
int font_h(int font);
// y is the baseline. outline: a dark edge so it reads over anything
int text(const Surf &s, int x, int y, const char *t, uint32_t rgb, int font, int sc = 1, bool outline = false, int alpha = 32);
void text_c(const Surf &s, int cx, int y, const char *t, uint32_t rgb, int font, int sc = 1, bool outline = false);   // centred
void fill(const Surf &s, int x, int y, int w, int h, uint32_t rgb);
void dim(const Surf &s, int x, int y, int w, int h, int k);     // k 0..256 kept
void blend(const Surf &s, int x, int y, int w, int h, uint32_t rgb, int a);   // a 0..32
void rrect(const Surf &s, int x, int y, int w, int h, int r, uint32_t rgb, int a = 32);
void star(const Surf &s, int cx, int cy, int r, uint32_t rgb);
void ring(const Surf &s, int cx, int cy, int r0, int r1, float frac, uint32_t on, uint32_t off);   // a gauge, clockwise from the top
void disc(const Surf &s, int cx, int cy, int r, uint32_t rgb, int a = 32);
}
