// Drawing into a band buffer (native RGB565, before the byte swap), clipped to the band and to a
// column range (each core draws its half). Portable: the host tests use it too.
#pragma once
#include <stdint.h>

struct Band {
    uint16_t *buf;
    int y0, h, x0, x1;   // rows y0..y0+h-1, columns x0..x1-1 (screen coordinates)
    int stride;
};

uint16_t mix565(uint16_t a, uint16_t b, int t);   // t 0..32
void d2_rect(const Band &b, int x, int y, int w, int h, uint16_t c);
void d2_circle(const Band &b, float cx, float cy, float r, uint16_t c);
void d2_ring(const Band &b, float cx, float cy, float r0, float r1, uint16_t c);
void d2_poly(const Band &b, const float *xs, const float *ys, int n, uint16_t c);
void d2_tri(const Band &b, float x0, float y0, float x1, float y1, float x2, float y2, uint16_t c);
void d2_line(const Band &b, float x0, float y0, float x1, float y1, float w, uint16_t c);
void d2_text(const Band &b, int x, int y, const char *s, uint16_t c, int scale = 1);   // top-left
int d2_text_w(const char *s, int scale = 1);
void d2_darken(const Band &b, const float *xs, const float *ys, int n, int k);    // multiply by k/32 (shadows)
