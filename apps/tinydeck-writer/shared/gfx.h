// The Cardputer's 240x135 screen: a framebuffer, the interface fonts, shapes.
#pragma once
#include <stdint.h>
#include "ui_font.h"

namespace gfx {
constexpr int W = 240, H = 135;
extern uint16_t *fb;
enum Font { S = 0, B = 1, M = 2, T = 3, I = 4, R = 5, CN = 6 };
static inline uint16_t rgb(uint32_t c) { return (uint16_t)(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)); }
static inline uint16_t mix(uint16_t fg, uint16_t bg, int a)   // a 0..32
{
    uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81F, b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81F;
    uint32_t r = (b + (((f - b) * (uint32_t)a) >> 5)) & 0x07E0F81F;
    return (uint16_t)(r | (r >> 16));
}
void init();
void clip(int x, int y, int w, int h);   // drawing stays inside (clip(0,0,W,H) to end)
void clear(uint16_t c);
void rect(int x, int y, int w, int h, uint16_t c);
void rect_a(int x, int y, int w, int h, uint16_t c, int a);
void frame(int x, int y, int w, int h, uint16_t c);
void round_rect(int x, int y, int w, int h, uint16_t fill, uint16_t border);
void pset(int x, int y, uint16_t c);
void hline(int x, int y, int w, uint16_t c);
void vline(int x, int y, int h, uint16_t c);
void line(int x0, int y0, int x1, int y1, uint16_t c);
void tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c);
// text, y = baseline; stops before maxw; returns the x after it
int text(int x, int y, const char *s, uint16_t c, int font = S, int maxw = 9999);
int textn(int x, int y, const char *s, int n, uint16_t c, int font = S);
int text_w(const char *s, int font = S);
int textn_w(const char *s, int n, int font = S);
int ascent(int font);
int text_right(int xr, int y, const char *s, uint16_t c, int font = S);
int text_center(int cx, int y, const char *s, uint16_t c, int font = S);
// a string cut to fit maxw, with an ellipsis
const char *fit(const char *s, int maxw, int font = S);
void push();
}
