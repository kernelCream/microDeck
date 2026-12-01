#include "gfx.h"
#include "lcd.h"
#include "esp_heap_caps.h"
#include <stdlib.h>
#include <string.h>

namespace gfx {
uint16_t *fb;
static uint16_t *s_out;

void init()
{
    if (!fb) fb = (uint16_t *)heap_caps_malloc(W * H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
}
void clear(uint16_t c) { for (int i = 0; i < W * H; i++) fb[i] = c; }
void rect(int x, int y, int w, int h, uint16_t c)
{
    int xa = x < 0 ? 0 : x, xb = x + w > W ? W : x + w, ya = y < 0 ? 0 : y, yb = y + h > H ? H : y + h;
    for (int j = ya; j < yb; j++)
        for (int i = xa; i < xb; i++) fb[j * W + i] = c;
}
void rect_a(int x, int y, int w, int h, uint16_t c, int a)
{
    int xa = x < 0 ? 0 : x, xb = x + w > W ? W : x + w, ya = y < 0 ? 0 : y, yb = y + h > H ? H : y + h;
    for (int j = ya; j < yb; j++)
        for (int i = xa; i < xb; i++) fb[j * W + i] = mix(c, fb[j * W + i], a);
}
void frame(int x, int y, int w, int h, uint16_t c) { rect(x, y, w, 1, c); rect(x, y + h - 1, w, 1, c); rect(x, y, 1, h, c); rect(x + w - 1, y, 1, h, c); }
void pset(int x, int y, uint16_t c) { if ((unsigned)x < W && (unsigned)y < H) fb[y * W + x] = c; }
void line(int x0, int y0, int x1, int y1, uint16_t c)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (int k = 0; k < 1000; k++) {
        pset(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}
static void hl(int x0, int x1, int y, uint16_t c)
{
    if ((unsigned)y >= H) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (x0 < 0) x0 = 0;
    if (x1 >= W) x1 = W - 1;
    for (int x = x0; x <= x1; x++) fb[y * W + x] = c;
}
void circle(int cx, int cy, int r, uint16_t c, bool fill)
{
    if (r < 0) return;
    int x = r, y = 0, e = 1 - r;
    while (x >= y) {
        if (fill) { hl(cx - x, cx + x, cy + y, c); hl(cx - x, cx + x, cy - y, c); hl(cx - y, cx + y, cy + x, c); hl(cx - y, cx + y, cy - x, c); }
        else {
            pset(cx + x, cy + y, c); pset(cx - x, cy + y, c); pset(cx + x, cy - y, c); pset(cx - x, cy - y, c);
            pset(cx + y, cy + x, c); pset(cx - y, cy + x, c); pset(cx + y, cy - x, c); pset(cx - y, cy - x, c);
        }
        y++;
        if (e < 0) e += 2 * y + 1;
        else { x--; e += 2 * (y - x) + 1; }
    }
}
void tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c)
{
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; t = x0; x0 = x1; x1 = t; }
    if (y0 > y2) { int t = y0; y0 = y2; y2 = t; t = x0; x0 = x2; x2 = t; }
    if (y1 > y2) { int t = y1; y1 = y2; y2 = t; t = x1; x1 = x2; x2 = t; }
    if (y2 == y0) { hl(x0, x2, y0, c); hl(x0, x1, y0, c); return; }
    for (int y = y0 < 0 ? 0 : y0; y <= y2 && y < H; y++) {
        int xa = x0 + (x2 - x0) * (y - y0) / (y2 - y0);
        int xb = y < y1 ? (y1 == y0 ? x1 : x0 + (x1 - x0) * (y - y0) / (y1 - y0)) : (y2 == y1 ? x1 : x1 + (x2 - x1) * (y - y1) / (y2 - y1));
        hl(xa, xb, y, c);
    }
}
static const CFont &F(int f) { return f == 0 ? FONT_S : f == 1 ? FONT_M : FONT_B; }
static inline int gi(int c) { return c >= 32 && c < 32 + MONO_N ? c - 32 : '?' - 32; }
int text_w(const char *s, int font)
{
    const CFont &fn = F(font);
    int w = 0;
    for (; *s; s++) w += fn.g[gi((uint8_t)*s)].adv;
    return w;
}
int text(int x, int y, const char *s, uint16_t c, int font, int maxw, uint32_t hlb, uint16_t hlcol)
{
    const CFont &fn = F(font);
    int x0 = x;
    for (int k = 0; s[k]; k++) {
        const CGlyph &g = fn.g[gi((uint8_t)s[k])];
        if (x + g.adv - x0 > maxw) break;
        uint16_t col = (k < 32 && ((hlb >> k) & 1)) ? hlcol : c;
        int top = y - fn.ascent + g.yo;
        for (int j = 0; j < g.h; j++) {
            int yy = top + j;
            if ((unsigned)yy >= H) continue;
            for (int i = 0; i < g.w; i++) {
                int q = j * g.w + i;
                int a = (fn.bits[g.off + (q >> 1)] >> ((q & 1) ? 0 : 4)) & 15;
                int xx = x + g.xo + i;
                if (!a || (unsigned)xx >= W) continue;
                fb[yy * W + xx] = mix(col, fb[yy * W + xx], a * 2 + (a >> 3));
            }
        }
        x += g.adv;
    }
    return x;
}
int text_right(int xr, int y, const char *s, uint16_t c, int font) { return text(xr - text_w(s, font), y, s, c, font); }
void mono(int x, int y, const char *s, int n, uint16_t c, int scale)
{
    for (int k = 0; k < n; k++, x += MONO_W * scale) {
        const uint8_t *g = mono_cell(s[k]);
        for (int j = 0; j < MONO_H; j++)
            for (int i = 0; i < MONO_W; i++) {
                int q = j * MONO_W + i;
                int a = (g[q >> 1] >> ((q & 1) ? 0 : 4)) & 15;
                if (!a) continue;
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++) {
                        int xx = x + i * scale + sx, yy = y + j * scale + sy;
                        if ((unsigned)xx < W && (unsigned)yy < H) fb[yy * W + xx] = scale > 1 ? (a > 6 ? c : fb[yy * W + xx]) : mix(c, fb[yy * W + xx], a * 2 + (a >> 3));
                    }
            }
    }
}
void push()
{
    if (!s_out) s_out = (uint16_t *)heap_caps_malloc(W * 2 * 27, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    // in five strips, byte-swapped on the way (the framebuffer stays as drawn)
    for (int s = 0; s < 5; s++) {
        const uint16_t *src = fb + s * 27 * W;
        for (int i = 0; i < 27 * W; i++) s_out[i] = (uint16_t)(src[i] << 8 | src[i] >> 8);
        lcd::push(s_out, s * 27, 27);
    }
}
}  // namespace gfx
