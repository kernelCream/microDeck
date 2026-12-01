// The Cardputer's 240x135 screen: a framebuffer, the interface fonts, shapes.
#pragma once
#include <stdint.h>
#include "code_font.h"

namespace gfx {
constexpr int W = 240, H = 135;
extern uint16_t *fb;
static inline uint16_t rgb(uint32_t c) { return (uint16_t)(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)); }
static inline uint16_t mix(uint16_t fg, uint16_t bg, int a)   // a 0..32
{
    uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81F, b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81F;
    uint32_t r = (b + (((f - b) * (uint32_t)a) >> 5)) & 0x07E0F81F;
    return (uint16_t)(r | (r >> 16));
}
void init();
void clear(uint16_t c);
void rect(int x, int y, int w, int h, uint16_t c);
void rect_a(int x, int y, int w, int h, uint16_t c, int a);
void frame(int x, int y, int w, int h, uint16_t c);
void pset(int x, int y, uint16_t c);
void line(int x0, int y0, int x1, int y1, uint16_t c);
void circle(int cx, int cy, int r, uint16_t c, bool fill);
void tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c);
// interface text, y = baseline; font 0 S (10), 1 M (12), 2 B (bold 10); hl: characters to draw in hlcol
int text(int x, int y, const char *s, uint16_t c, int font = 0, int maxw = 9999, uint32_t hl = 0, uint16_t hlcol = 0);
int text_w(const char *s, int font = 0);
int text_right(int xr, int y, const char *s, uint16_t c, int font = 0);
// code text: 6x12 cells, y = top
void mono(int x, int y, const char *s, int n, uint16_t c, int scale = 1);
void push();
}
