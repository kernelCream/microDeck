#include "ui.h"
#include "code_font.h"
#include <math.h>
#include <string.h>

namespace ui {
uint16_t c565(uint32_t c) { return (uint16_t)(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)); }
static inline uint16_t sw(uint16_t c) { return (uint16_t)(c << 8 | c >> 8); }
static inline uint16_t mix(uint16_t fg, uint16_t bg, int a)   // native, a 0..32
{
    if (a <= 0) return bg;
    if (a >= 32) return fg;
    uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81F, b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81F;
    uint32_t r = (b + (((f - b) * (uint32_t)a) >> 5)) & 0x07E0F81F;
    return (uint16_t)(r | (r >> 16));
}
static inline void put(const Surf &s, int x, int y, uint16_t c, int a)
{
    if (!s.in(x, y)) return;
    uint16_t &d = s.px(x, y);
    if (a >= 32) { d = s.be ? sw(c) : c; return; }
    uint16_t bg = s.be ? sw(d) : d;
    uint16_t m = mix(c, bg, a);
    d = s.be ? sw(m) : m;
}
static inline int gi(int c) { return c >= 32 && c < 32 + MONO_N ? c - 32 : '?' - 32; }
static const CFont &F(int f) { return f == 0 ? FONT_S : f == 1 ? FONT_M : FONT_B; }
int font_h(int f) { return F(f).height; }
int text_w(const char *s, int font, int sc)
{
    int w = 0;
    for (; *s; s++) w += F(font).g[gi((uint8_t)*s)].adv;
    return w * sc;
}
static int text1(const Surf &b, int x, int y, const char *s, uint16_t col, int font, int sc, int alpha)
{
    const CFont &fn = F(font);
    for (; *s; s++) {
        const CGlyph &g = fn.g[gi((uint8_t)*s)];
        int top = y - fn.ascent * sc + g.yo * sc;
        if (top + g.h * sc >= b.y0 && top < b.y1)
            for (int j = 0; j < g.h; j++)
                for (int i = 0; i < g.w; i++) {
                    int q = j * g.w + i;
                    int a = (fn.bits[g.off + (q >> 1)] >> ((q & 1) ? 0 : 4)) & 15;
                    if (!a) continue;
                    int aa = (a * 2 + (a >> 3)) * alpha / 32;
                    for (int v = 0; v < sc; v++)
                        for (int u = 0; u < sc; u++) put(b, x + (g.xo + i) * sc + u, top + j * sc + v, col, aa);
                }
        x += g.adv * sc;
    }
    return x;
}
int text(const Surf &s, int x, int y, const char *t, uint32_t rgb, int font, int sc, bool outline, int alpha)
{
    uint16_t c = c565(rgb);
    if (outline) {
        int o = sc > 1 ? sc - 1 : 1;
        for (int dy = -o; dy <= o; dy += o)
            for (int dx = -o; dx <= o; dx += o)
                if (dx || dy) text1(s, x + dx, y + dy, t, c565(0x18141C), font, sc, alpha * 22 / 32);
    }
    return text1(s, x, y, t, c, font, sc, alpha);
}
void text_c(const Surf &s, int cx, int y, const char *t, uint32_t rgb, int font, int sc, bool outline) { text(s, cx - text_w(t, font, sc) / 2, y, t, rgb, font, sc, outline); }
void fill(const Surf &s, int x, int y, int w, int h, uint32_t rgb)
{
    uint16_t c = c565(rgb);
    if (s.be) c = sw(c);
    int xa = x < 0 ? 0 : x, xb = x + w > s.W ? s.W : x + w, ya = y < s.y0 ? s.y0 : y, yb = y + h > s.y1 ? s.y1 : y + h;
    for (int j = ya; j < yb; j++) for (int i = xa; i < xb; i++) s.px(i, j) = c;
}
void dim(const Surf &s, int x, int y, int w, int h, int k)
{
    int xa = x < 0 ? 0 : x, xb = x + w > s.W ? s.W : x + w, ya = y < s.y0 ? s.y0 : y, yb = y + h > s.y1 ? s.y1 : y + h;
    for (int j = ya; j < yb; j++)
        for (int i = xa; i < xb; i++) {
            uint16_t c = s.be ? sw(s.px(i, j)) : s.px(i, j);
            int r = ((c >> 11) * k) >> 8, g = (((c >> 5) & 63) * k) >> 8, b = ((c & 31) * k) >> 8;
            uint16_t o = (uint16_t)(r << 11 | g << 5 | b);
            s.px(i, j) = s.be ? sw(o) : o;
        }
}
void blend(const Surf &s, int x, int y, int w, int h, uint32_t rgb, int a)
{
    uint16_t c = c565(rgb);
    int xa = x < 0 ? 0 : x, xb = x + w > s.W ? s.W : x + w, ya = y < s.y0 ? s.y0 : y, yb = y + h > s.y1 ? s.y1 : y + h;
    for (int j = ya; j < yb; j++) for (int i = xa; i < xb; i++) put(s, i, j, c, a);
}
void rrect(const Surf &s, int x, int y, int w, int h, int r, uint32_t rgb, int a)
{
    uint16_t c = c565(rgb);
    int ya = y < s.y0 ? s.y0 : y, yb = y + h > s.y1 ? s.y1 : y + h;
    for (int j = ya; j < yb; j++) {
        int inset = 0;
        int dy = j < y + r ? y + r - j : j >= y + h - r ? j - (y + h - r - 1) : 0;
        if (dy > 0) inset = r - (int)sqrtf((float)(r * r - dy * dy));
        int xa = x + inset, xb = x + w - inset;
        for (int i = xa < 0 ? 0 : xa; i < (xb > s.W ? s.W : xb); i++) put(s, i, j, c, a);
    }
}
void disc(const Surf &s, int cx, int cy, int r, uint32_t rgb, int a)
{
    uint16_t c = c565(rgb);
    for (int j = -r; j <= r; j++) {
        int y = cy + j;
        if (y < s.y0 || y >= s.y1) continue;
        int w = (int)sqrtf((float)(r * r - j * j));
        for (int i = -w; i <= w; i++) put(s, cx + i, y, c, a);
    }
}
void star(const Surf &s, int cx, int cy, int r, uint32_t rgb)
{
    uint16_t c = c565(rgb);
    for (int j = -r; j <= r; j++) {
        if (cy + j < s.y0 || cy + j >= s.y1) continue;
        for (int i = -r; i <= r; i++) {
            float a = atan2f((float)j, (float)i), d = sqrtf((float)(i * i + j * j));
            float rr = r * (0.48f + 0.52f * powf(fabsf(cosf(a * 2.5f + 1.5708f)), 3));
            if (d <= rr) put(s, cx + i, cy + j, c, 32);
            else if (d <= rr + 1) put(s, cx + i, cy + j, c, 12);
        }
    }
}
void ring(const Surf &s, int cx, int cy, int r0, int r1, float frac, uint32_t on, uint32_t off)
{
    uint16_t a = c565(on), b = c565(off);
    for (int j = -r1; j <= r1; j++) {
        int y = cy + j;
        if (y < s.y0 || y >= s.y1) continue;
        for (int i = -r1; i <= r1; i++) {
            float d = sqrtf((float)(i * i + j * j));
            if (d > r1 + 0.5f || d < r0 - 0.5f) continue;
            float ang = atan2f((float)i, (float)-j);
            if (ang < 0) ang += 6.2831853f;
            int edge = d > r1 - 0.5f || d < r0 + 0.5f ? 16 : 32;
            put(s, cx + i, y, ang <= frac * 6.2831853f ? a : b, edge);
        }
    }
}
}  // namespace ui
