#include "draw2d.h"
#include "font5x7.h"
#include "render.h"
#include <math.h>
#include <string.h>

HOT uint16_t mix565(uint16_t a, uint16_t b, int t)
{
    uint32_t A = (a | (uint32_t)a << 16) & 0x07E0F81F, B = (b | (uint32_t)b << 16) & 0x07E0F81F;
    uint32_t C = ((A * (32 - t) + B * t) >> 5) & 0x07E0F81F;
    return (uint16_t)(C | C >> 16);
}

static inline int ifl(float v) { int i = (int)v; return v < i ? i - 1 : i; }

void d2_rect(const Band &b, int x, int y, int w, int h, uint16_t c)
{
    int xa = x < b.x0 ? b.x0 : x, xb = x + w > b.x1 ? b.x1 : x + w;
    int ya = y < b.y0 ? b.y0 : y, yb = y + h > b.y0 + b.h ? b.y0 + b.h : y + h;
    for (int yy = ya; yy < yb; yy++) {
        uint16_t *r = b.buf + (yy - b.y0) * b.stride;
        for (int xx = xa; xx < xb; xx++) r[xx] = c;
    }
}

// scanline fill of a convex polygon; mode 0 = fill, 1 = darken by k
static void spans(const Band &b, const float *xs, const float *ys, int n, uint16_t c, int mode, int k)
{
    float ymin = 1e9f, ymax = -1e9f, xmin = 1e9f, xmax = -1e9f;
    for (int i = 0; i < n; i++) {
        if (ys[i] < ymin) ymin = ys[i];
        if (ys[i] > ymax) ymax = ys[i];
        if (xs[i] < xmin) xmin = xs[i];
        if (xs[i] > xmax) xmax = xs[i];
    }
    if (xmax < b.x0 || xmin >= b.x1) return;   // not in these columns
    int ya = ifl(ymin), yb = ifl(ymax) + 1;
    if (ya < b.y0) ya = b.y0;
    if (yb > b.y0 + b.h) yb = b.y0 + b.h;
    float kk[8];   // each edge's dx/dy, once
    for (int i = 0; i < n && i < 8; i++) {
        int j = (i + 1) % n;
        float dy = ys[j] - ys[i];
        kk[i] = dy > 1e-4f || dy < -1e-4f ? (xs[j] - xs[i]) / dy : 0;
    }
    for (int y = ya; y < yb; y++) {
        float yc = y + 0.5f, xl = 1e9f, xr = -1e9f;
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            float a = ys[i], bb = ys[j];
            if ((yc < a && yc < bb) || (yc >= a && yc >= bb)) continue;
            float xx = xs[i] + (yc - a) * kk[i];
            if (xx < xl) xl = xx;
            if (xx > xr) xr = xx;
        }
        if (xr < xl) continue;
        int xa = -ifl(-(xl - 0.5f)), xe = ifl(xr - 0.5f);
        if (xa < b.x0) xa = b.x0;
        if (xe >= b.x1) xe = b.x1 - 1;
        uint16_t *r = b.buf + (y - b.y0) * b.stride;
        if (mode == 0) for (int x = xa; x <= xe; x++) r[x] = c;
        else for (int x = xa; x <= xe; x++) r[x] = mix565(0, r[x], k);
    }
}

void d2_poly(const Band &b, const float *xs, const float *ys, int n, uint16_t c) { spans(b, xs, ys, n, c, 0, 0); }
void d2_darken(const Band &b, const float *xs, const float *ys, int n, int k) { spans(b, xs, ys, n, 0, 1, k); }

void d2_tri(const Band &b, float x0, float y0, float x1, float y1, float x2, float y2, uint16_t c)
{
    float xs[3] = {x0, x1, x2}, ys[3] = {y0, y1, y2};
    spans(b, xs, ys, 3, c, 0, 0);
}

void d2_line(const Band &b, float x0, float y0, float x1, float y1, float w, uint16_t c)
{
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (l < 0.01f) { d2_circle(b, x0, y0, w * 0.5f, c); return; }
    float nx = -dy / l * w * 0.5f, ny = dx / l * w * 0.5f;
    float xs[4] = {x0 + nx, x1 + nx, x1 - nx, x0 - nx}, ys[4] = {y0 + ny, y1 + ny, y1 - ny, y0 - ny};
    spans(b, xs, ys, 4, c, 0, 0);
}

void d2_ring(const Band &b, float cx, float cy, float r0, float r1, uint16_t c)
{
    int ya = ifl(cy - r1), yb = ifl(cy + r1) + 1;
    if (ya < b.y0) ya = b.y0;
    if (yb > b.y0 + b.h) yb = b.y0 + b.h;
    for (int y = ya; y < yb; y++) {
        float dy = y + 0.5f - cy;
        if (fabsf(dy) > r1) continue;
        float xo = sqrtf(r1 * r1 - dy * dy), xi = fabsf(dy) < r0 ? sqrtf(r0 * r0 - dy * dy) : -1;
        uint16_t *r = b.buf + (y - b.y0) * b.stride;
        int a = (int)(cx - xo + 0.5f), e = (int)(cx + xo - 0.5f);
        for (int x = a < b.x0 ? b.x0 : a; x <= e && x < b.x1; x++) {
            if (xi > 0 && fabsf(x + 0.5f - cx) < xi) continue;
            r[x] = c;
        }
    }
}

void d2_circle(const Band &b, float cx, float cy, float r, uint16_t c) { d2_ring(b, cx, cy, 0, r, c); }

void d2_text(const Band &b, int x, int y, const char *s, uint16_t c, int scale)
{
    if (y > b.y0 + b.h || y + 7 * scale < b.y0) return;
    for (; *s; s++, x += 6 * scale) {
        int ch = *s;
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        if (ch < 32 || ch > 95) continue;
        const uint8_t *g = FONT5X7 + (ch - 32) * 5;
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 7; row++)
                if ((g[col] >> row) & 1) d2_rect(b, x + col * scale, y + row * scale, scale, scale, c);
    }
}

int d2_text_w(const char *s, int scale) { return (int)strlen(s) * 6 * scale - scale; }
