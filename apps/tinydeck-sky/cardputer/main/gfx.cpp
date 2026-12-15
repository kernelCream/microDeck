#include "gfx.h"
#include "lcd.h"
#include "esp_heap_caps.h"

namespace gfx {
uint16_t *fb;
bool red;

static const SkyFont &F(int f) { return f == 0 ? FONT_S : f == 1 ? FONT_M : FONT_L; }

void clear(uint16_t c)
{
    if (!fb) fb = (uint16_t *)heap_caps_malloc(W * H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    for (int i = 0; i < W * H; i++) fb[i] = c;
}
void rect(int x, int y, int w, int h, uint16_t c, int a)
{
    for (int j = y < 0 ? 0 : y; j < y + h && j < H; j++)
        for (int i = x < 0 ? 0 : x; i < x + w && i < W; i++) fb[j * W + i] = a >= 32 ? c : mix(c, fb[j * W + i], a);
}
void hline(int x, int y, int w, uint16_t c, int a) { rect(x, y, w, 1, c, a); }

static int glyph_index(int ch) { return ch >= 32 && ch <= 127 ? ch - 32 : ch >= 128 && ch < 152 ? 96 + (ch - 128) : '?' - 32; }

int text_w(const char *s, int font)
{
    const SkyFont &fn = F(font);
    int w = 0;
    for (; *s; s++) w += fn.g[glyph_index((uint8_t)*s)].adv;
    return w;
}
int text(int x, int y, const char *s, uint16_t c, int font)
{
    const SkyFont &fn = F(font);
    y -= fn.ascent;   // y is the baseline (the glyphs' offsets are from the top of the line)
    for (; *s; s++) {
        const SkyGlyph &g = fn.g[glyph_index((uint8_t)*s)];
        for (int j = 0; j < g.h; j++) {
            int yy = y + g.yo + j;
            if ((unsigned)yy >= (unsigned)H) continue;
            for (int i = 0; i < g.w; i++) {
                int k = j * g.w + i;
                int a = (fn.bits[g.off + (k >> 1)] >> ((k & 1) ? 0 : 4)) & 15;
                int xx = x + g.xo + i;
                if (!a || (unsigned)xx >= (unsigned)W) continue;
                fb[yy * W + xx] = mix(c, fb[yy * W + xx], a * 2 + (a >> 3));
            }
        }
        x += g.adv;
    }
    return x;
}
int text_right(int xr, int y, const char *s, uint16_t c, int font) { return text(xr - text_w(s, font), y, s, c, font); }

void disc(int cx, int cy, int r, uint16_t c)
{
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++) {
            int d = i * i + j * j;
            if (d > r * r + r) continue;
            int x = cx + i, y = cy + j;
            if ((unsigned)x < W && (unsigned)y < H) fb[y * W + x] = d > r * r - r ? mix(c, fb[y * W + x], 16) : c;
        }
}

void push()
{
    if (red)
        for (int i = 0; i < W * H; i++) {
            uint16_t c = fb[i];
            int l = ((c >> 11) * 2 + ((c >> 5) & 63) + (c & 31) * 2) >> 2;
            fb[i] = (uint16_t)((l > 31 ? 31 : l) << 11);
        }
    for (int i = 0; i < W * H; i++) fb[i] = (uint16_t)(fb[i] << 8 | fb[i] >> 8);
    LGFX_Device &d = lcd::dev();
    d.waitDMA();
    d.pushImageDMA(0, 0, W, H, (const lgfx::swap565_t *)fb);
    d.waitDMA();
}
}  // namespace gfx
