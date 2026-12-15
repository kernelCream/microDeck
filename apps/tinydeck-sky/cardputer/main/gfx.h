// Drawing on the Cardputer's 240x135 screen: a framebuffer, the anti-aliased fonts, a few shapes.
#pragma once
#include <stdint.h>
#include <string.h>
#include "sky_font.h"

namespace gfx {
constexpr int W = 240, H = 135;
extern uint16_t *fb;
extern bool red;   // night mode: everything in reds

static inline uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }
static inline uint16_t mix(uint16_t fg, uint16_t bg, int a)   // a 0..32
{
    uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81F, b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81F;
    uint32_t r = (b + (((f - b) * (uint32_t)a) >> 5)) & 0x07E0F81F;
    return (uint16_t)(r | (r >> 16));
}
void clear(uint16_t c);
void rect(int x, int y, int w, int h, uint16_t c, int a = 32);
void hline(int x, int y, int w, uint16_t c, int a = 32);
// text at a baseline y: returns the x after it. font 0 small, 1 medium, 2 large
int text(int x, int y, const char *s, uint16_t c, int font = 1);
int text_w(const char *s, int font = 1);
int text_right(int xr, int y, const char *s, uint16_t c, int font = 1);
void disc(int cx, int cy, int r, uint16_t c);
void push();   // to the panel
}
