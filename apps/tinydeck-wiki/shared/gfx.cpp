#include "gfx.h"
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "lcd.h"
#include "esp_heap_caps.h"
#endif

namespace gfx {
uint16_t *fb;
static int cx0 = 0, cy0 = 0, cx1 = W, cy1 = H;

void init()
{
#ifdef ESP_PLATFORM
    if (!fb) fb = (uint16_t *)heap_caps_malloc(W * H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
#else
    if (!fb) fb = (uint16_t *)malloc(W * H * 2);
#endif
}
void clip(int x, int y, int w, int h)
{
    cx0 = x < 0 ? 0 : x; cy0 = y < 0 ? 0 : y;
    cx1 = x + w > W ? W : x + w; cy1 = y + h > H ? H : y + h;
}
void clear(uint16_t c) { for (int i = 0; i < W * H; i++) fb[i] = c; }
void rect(int x, int y, int w, int h, uint16_t c)
{
    int xa = x < cx0 ? cx0 : x, xb = x + w > cx1 ? cx1 : x + w, ya = y < cy0 ? cy0 : y, yb = y + h > cy1 ? cy1 : y + h;
    for (int j = ya; j < yb; j++)
        for (int i = xa; i < xb; i++) fb[j * W + i] = c;
}
void rect_a(int x, int y, int w, int h, uint16_t c, int a)
{
    int xa = x < cx0 ? cx0 : x, xb = x + w > cx1 ? cx1 : x + w, ya = y < cy0 ? cy0 : y, yb = y + h > cy1 ? cy1 : y + h;
    for (int j = ya; j < yb; j++)
        for (int i = xa; i < xb; i++) fb[j * W + i] = mix(c, fb[j * W + i], a);
}
void hline(int x, int y, int w, uint16_t c) { rect(x, y, w, 1, c); }
void vline(int x, int y, int h, uint16_t c) { rect(x, y, 1, h, c); }
void frame(int x, int y, int w, int h, uint16_t c) { rect(x, y, w, 1, c); rect(x, y + h - 1, w, 1, c); rect(x, y, 1, h, c); rect(x + w - 1, y, 1, h, c); }
void round_rect(int x, int y, int w, int h, uint16_t fill, uint16_t border)
{
    rect(x + 1, y + 1, w - 2, h - 2, fill);
    rect(x + 1, y, w - 2, 1, border); rect(x + 1, y + h - 1, w - 2, 1, border);
    rect(x, y + 1, 1, h - 2, border); rect(x + w - 1, y + 1, 1, h - 2, border);
}
void pset(int x, int y, uint16_t c) { if (x >= cx0 && x < cx1 && y >= cy0 && y < cy1) fb[y * W + x] = c; }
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
static void hl(int x0, int x1, int y, uint16_t c) { if (x0 > x1) { int t = x0; x0 = x1; x1 = t; } rect(x0, y, x1 - x0 + 1, 1, c); }
void tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c)
{
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; t = x0; x0 = x1; x1 = t; }
    if (y0 > y2) { int t = y0; y0 = y2; y2 = t; t = x0; x0 = x2; x2 = t; }
    if (y1 > y2) { int t = y1; y1 = y2; y2 = t; t = x1; x1 = x2; x2 = t; }
    if (y2 == y0) { hl(x0, x2, y0, c); hl(x0, x1, y0, c); return; }
    for (int y = y0; y <= y2; y++) {
        int xa = x0 + (x2 - x0) * (y - y0) / (y2 - y0);
        int xb = y < y1 ? (y1 == y0 ? x1 : x0 + (x1 - x0) * (y - y0) / (y1 - y0)) : (y2 == y1 ? x1 : x1 + (x2 - x1) * (y - y1) / (y2 - y1));
        hl(xa, xb, y, c);
    }
}
static const UFont &F(int f)
{
    switch (f) {
        case B: return UF_B;
        case M: return UF_M;
        case T: return UF_T;
        case I: return UF_I;
        case R: return UF_R;
        case CN: return UF_C;
        default: return UF_S;
    }
}
int ascent(int font) { return F(font).ascent; }
int textn_w(const char *s, int n, int font)
{
    const UFont &fn = F(font);
    int w = 0;
    for (int i = 0; i < n && s[i]; i++) w += fn.g[ufont_index((uint8_t)s[i])].adv;
    return w;
}
int text_w(const char *s, int font) { return textn_w(s, 1 << 30, font); }
int textn(int x, int y, const char *s, int n, uint16_t c, int font)
{
    const UFont &fn = F(font);
    for (int k = 0; k < n && s[k]; k++) {
        const UGlyph &g = fn.g[ufont_index((uint8_t)s[k])];
        int top = y - fn.ascent + g.yo;
        for (int j = 0; j < g.h; j++) {
            int yy = top + j;
            if (yy < cy0 || yy >= cy1) continue;
            for (int i = 0; i < g.w; i++) {
                int q = j * g.w + i;
                int a = (fn.bits[g.off + (q >> 1)] >> ((q & 1) ? 0 : 4)) & 15;
                int xx = x + g.xo + i;
                if (!a || xx < cx0 || xx >= cx1) continue;
                fb[yy * W + xx] = mix(c, fb[yy * W + xx], a * 2 + (a >> 3));
            }
        }
        x += g.adv;
    }
    return x;
}
int text(int x, int y, const char *s, uint16_t c, int font, int maxw)
{
    if (maxw >= 9999) return textn(x, y, s, 1 << 30, c, font);
    return textn(x, y, fit(s, maxw, font), 1 << 30, c, font);
}
int text_right(int xr, int y, const char *s, uint16_t c, int font) { return text(xr - text_w(s, font), y, s, c, font); }
int text_center(int cx, int y, const char *s, uint16_t c, int font) { return text(cx - text_w(s, font) / 2, y, s, c, font); }
const char *fit(const char *s, int maxw, int font)
{
    static char buf[256];
    if (text_w(s, font) <= maxw) return s;
    int ell = text_w("\x85", font);
    int n = 0, w = 0;
    const UFont &fn = F(font);
    while (s[n] && n < 250) {
        int a = fn.g[ufont_index((uint8_t)s[n])].adv;
        if (w + a + ell > maxw) break;
        w += a;
        n++;
    }
    memcpy(buf, s, n);
    buf[n] = (char)0x85;
    buf[n + 1] = 0;
    return buf;
}
#ifdef ESP_PLATFORM
static uint16_t *s_out;
void push()
{
    if (!s_out) s_out = (uint16_t *)heap_caps_malloc(W * 2 * 27, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    for (int s = 0; s < 5; s++) {
        const uint16_t *src = fb + s * 27 * W;
        for (int i = 0; i < 27 * W; i++) s_out[i] = (uint16_t)(src[i] << 8 | src[i] >> 8);
        lcd::push(s_out, s * 27, 27);
    }
}
#else
void push() {}
#endif
}  // namespace gfx
