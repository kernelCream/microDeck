// CURBSIDE: 2D drawing for both screens, on a band of rows [y0, y1) of a screen W wide, in big-endian
// RGB565 (what the panels take). Text in Ubuntu Sans (font_data.h); shapes are anti-aliased from their
// distance fields, so they look the same cut into bands as drawn whole.
#pragma once
#include <stdint.h>

struct Surf {
    uint16_t *p;
    int W, y0, y1;
    inline uint16_t &px(int x, int y) const { return p[(y - y0) * W + x]; }
};

namespace ui {
enum Font { F_S, F_SB, F_M, F_L, F_XL };

inline uint16_t c565(uint32_t c) { return (uint16_t)(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)); }
inline uint16_t be(uint16_t c) { return (uint16_t)(c << 8 | c >> 8); }
uint32_t mixrgb(uint32_t a, uint32_t b, float t);     // a -> b
void blend_px(const Surf &s, int x, int y, uint32_t rgb, int a);   // a 0..256

int text_w(const char *t, int font);
int ascent(int font);
// y is the baseline; returns the x after the text
int text(const Surf &s, int x, int y, const char *t, uint32_t rgb, int font, int alpha = 256);
void text_c(const Surf &s, int cx, int y, const char *t, uint32_t rgb, int font, int alpha = 256);
void text_r(const Surf &s, int rx, int y, const char *t, uint32_t rgb, int font, int alpha = 256);
// text with a soft dark edge, to read over the map
void text_sh(const Surf &s, int x, int y, const char *t, uint32_t rgb, int font, int alpha = 256);

void fill(const Surf &s, int x, int y, int w, int h, uint32_t rgb, int alpha = 256);
void dim(const Surf &s, int x, int y, int w, int h, int keep);   // keep 0..256
void rrect(const Surf &s, float x, float y, float w, float h, float r, uint32_t rgb, int alpha = 256);
void rrect_line(const Surf &s, float x, float y, float w, float h, float r, float t, uint32_t rgb, int alpha = 256);
void disc(const Surf &s, float cx, float cy, float r, uint32_t rgb, int alpha = 256);
void ring(const Surf &s, float cx, float cy, float r, float t, uint32_t rgb, int alpha = 256);
void line(const Surf &s, float x0, float y0, float x1, float y1, float w, uint32_t rgb, int alpha = 256);
void star(const Surf &s, float cx, float cy, float r, uint32_t rgb, int alpha = 256, bool hollow = false);
// an arc of a ring, from angle a0 to a1 (radians, 0 = right, clockwise)
void arc(const Surf &s, float cx, float cy, float r, float t, float a0, float a1, uint32_t rgb, int alpha = 256);
}
