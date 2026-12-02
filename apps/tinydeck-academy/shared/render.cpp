#include "render.h"
#include "wr.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

namespace rnd {

static stbtt_fontinfo F[12];
static bool s_ok[12];
static const uint8_t *s_items;
static int s_n;
static uint16_t s_bg;
static struct { int x, y, w, h; uint16_t c; bool on; } s_cur;

// ---------------------------------------------------------------- the glyph cache
struct Glyph { uint32_t key; int32_t off; int16_t xo, yo; uint8_t w, h; };
static const int HSIZE = 2048;
static Glyph *s_tab;
static uint8_t *s_pool;
static int s_pool_n, s_pool_used;
static uint8_t s_gamma[256];

bool init(const uint8_t *const ttf[12], int cache_bytes)
{
    bool all = true;
    for (int i = 0; i < 12; i++) {
        s_ok[i] = ttf[i] && stbtt_InitFont(&F[i], ttf[i], stbtt_GetFontOffsetForIndex(ttf[i], 0));
        all &= s_ok[i];
    }
    s_tab = (Glyph *)calloc(HSIZE, sizeof(Glyph));
    s_pool = (uint8_t *)malloc(cache_bytes);
    s_pool_n = cache_bytes;
    // dark text on a light page: thin strokes a little stronger (there is no hinting)
    for (int i = 0; i < 256; i++) s_gamma[i] = (uint8_t)lroundf(powf(i / 255.0f, 0.78f) * 255.0f);
    return all && s_tab && s_pool;
}
static void cache_flush()
{
    memset(s_tab, 0, HSIZE * sizeof(Glyph));
    s_pool_used = 0;
}
static const Glyph *glyph(int face, int size16, uint8_t ch, int phase)
{
    uint32_t key = 0x80000000u | (uint32_t)face << 26 | (uint32_t)(size16 & 0x3FFF) << 12 | (uint32_t)ch << 4 | (uint32_t)phase;
    uint32_t h = (key * 2654435761u) >> 21;
    for (int k = 0; k < 16; k++) {
        Glyph &g = s_tab[(h + k) & (HSIZE - 1)];
        if (g.key == key) return &g;
        if (!g.key) break;
    }
    if (!s_ok[face]) return nullptr;
    stbtt_fontinfo &f = F[face];
    float scale = stbtt_ScaleForMappingEmToPixels(&f, size16 / 16.0f);
    int gi = stbtt_FindGlyphIndex(&f, (int)cp_to_uni(ch));
    float sx = phase / 4.0f;
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBoxSubpixel(&f, gi, scale, scale, sx, 0, &x0, &y0, &x1, &y1);
    int w = x1 - x0, hh = y1 - y0;
    if (w > 255 || hh > 255) return nullptr;
    if (w < 0) w = 0;
    if (hh < 0) hh = 0;
    if (s_pool_used + w * hh > s_pool_n) cache_flush();
    if (w * hh > s_pool_n) return nullptr;
    // a slot
    Glyph *slot = nullptr;
    for (int k = 0; k < 16; k++) {
        Glyph &g = s_tab[(h + k) & (HSIZE - 1)];
        if (!g.key) { slot = &g; break; }
    }
    if (!slot) { cache_flush(); slot = &s_tab[h & (HSIZE - 1)]; }
    slot->key = key;
    slot->off = s_pool_used;
    slot->xo = (int16_t)x0;
    slot->yo = (int16_t)y0;
    slot->w = (uint8_t)w;
    slot->h = (uint8_t)hh;
    if (w && hh) {
        stbtt_MakeGlyphBitmapSubpixel(&f, s_pool + s_pool_used, w, hh, w, scale, scale, sx, 0, gi);
        uint8_t *p = s_pool + s_pool_used;
        for (int i = 0; i < w * hh; i++) p[i] = s_gamma[p[i]];
    }
    s_pool_used += w * hh;
    return slot;
}
static float advance(int face, float size_px, uint8_t ch)
{
    if (!s_ok[face]) return size_px * 0.5f;
    stbtt_fontinfo &f = F[face];
    int adv, lsb;
    stbtt_GetCodepointHMetrics(&f, (int)cp_to_uni(ch), &adv, &lsb);
    return adv * stbtt_ScaleForMappingEmToPixels(&f, size_px);
}
float text_width(int face, float size_px, const char *s, int n)
{
    float w = 0;
    for (int i = 0; i < n; i++) w += advance(face, size_px, (uint8_t)s[i]);
    return w;
}

void set_list(const uint8_t *items, int n, uint16_t bg) { s_items = items; s_n = n; s_bg = bg; }
void set_cursor(int x, int y, int w, int h, uint16_t c, bool on) { s_cur = {x, y, w, h, c, on}; }

// ---------------------------------------------------------------- pixels
static inline uint16_t blend(uint16_t fg, uint16_t bg, int a)   // a 0..255
{
    a = (a + 4) >> 3;   // 0..32
    uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81F, b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81F;
    uint32_t r = (b + (((f - b) * (uint32_t)a) >> 5)) & 0x07E0F81F;
    return (uint16_t)(r | (r >> 16));
}
static inline int16_t rd16(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }

struct Band { uint16_t *px; int y0, y1; };
static void fill(const Band &b, int x, int y, int w, int h, uint16_t c)
{
    int xa = x < 0 ? 0 : x, xb = x + w > WR_W ? WR_W : x + w;
    int ya = y < b.y0 ? b.y0 : y, yb = y + h > b.y1 ? b.y1 : y + h;
    for (int yy = ya; yy < yb; yy++) {
        uint16_t *r = b.px + (yy - b.y0) * WR_W;
        for (int xx = xa; xx < xb; xx++) r[xx] = c;
    }
}
static void shade(const Band &b, int x, int y, int w, int h, uint16_t c, int a)
{
    int xa = x < 0 ? 0 : x, xb = x + w > WR_W ? WR_W : x + w;
    int ya = y < b.y0 ? b.y0 : y, yb = y + h > b.y1 ? b.y1 : y + h;
    for (int yy = ya; yy < yb; yy++) {
        uint16_t *r = b.px + (yy - b.y0) * WR_W;
        for (int xx = xa; xx < xb; xx++) r[xx] = blend(c, r[xx], a);
    }
}
static void draw_text(const Band &b, const uint8_t *p, int *len)
{
    float x = rd16(p) / 4.0f;
    int by = rd16(p + 2);
    int face = p[4] % 12;
    int s16 = (uint16_t)rd16(p + 5);
    uint16_t c = (uint16_t)rd16(p + 7);
    uint8_t fl = p[9];
    float wsp = rd16(p + 10) / 16.0f;
    int n = p[12];
    const uint8_t *s = p + 13;
    *len = 13 + n;
    float size = s16 / 16.0f;
    // above and below the band: nothing to do (but the width for the lines)
    bool vis = !(by + size * 0.45f + 3 < b.y0 || by - size * 1.1f - 1 > b.y1);
    float x0 = x;
    if (vis && s_ok[face]) {
        stbtt_fontinfo &f = F[face];
        float scale = stbtt_ScaleForMappingEmToPixels(&f, size);
        for (int i = 0; i < n; i++) {
            uint8_t ch = s[i];
            int adv, lsb;
            stbtt_GetCodepointHMetrics(&f, (int)cp_to_uni(ch), &adv, &lsb);
            float a = adv * scale;
            if (ch != ' ' && x < WR_W && x + a > 0) {
                int ix = (int)floorf(x);
                int phase = (int)((x - ix) * 4) & 3;
                const Glyph *g = glyph(face, s16, ch, phase);
                if (g && g->w) {
                    int gx = ix + g->xo, gy = by + g->yo;
                    int ya = gy < b.y0 ? b.y0 : gy, yb = gy + g->h > b.y1 ? b.y1 : gy + g->h;
                    const uint8_t *bm = s_pool + g->off;
                    for (int yy = ya; yy < yb; yy++) {
                        uint16_t *r = b.px + (yy - b.y0) * WR_W;
                        const uint8_t *src = bm + (yy - gy) * g->w;
                        for (int k = 0; k < g->w; k++) {
                            int xx = gx + k;
                            if ((unsigned)xx >= WR_W) continue;
                            uint8_t al = src[k];
                            if (al) r[xx] = al >= 250 ? c : blend(c, r[xx], al);
                        }
                    }
                }
            }
            x += a;
            if (ch == ' ') x += wsp;
        }
    } else {
        for (int i = 0; i < n; i++) x += advance(face, size, s[i]) + (s[i] == ' ' ? wsp : 0);
    }
    if (fl & (TF_UNDER | TF_DUNDER | TF_STRIKE)) {
        int th = size >= 21 ? (int)lroundf(size / 14) : 1;
        int w = (int)lroundf(x - x0);
        if (fl & (TF_UNDER | TF_DUNDER)) {
            int uy = by + (int)lroundf(size * 0.12f) + (size < 9 ? 0 : 1);
            fill(b, (int)floorf(x0), uy, w, th, c);
            if (fl & TF_DUNDER) fill(b, (int)floorf(x0), uy + th + 1, w, th, c);
        }
        if (fl & TF_STRIKE) fill(b, (int)floorf(x0), by - (int)lroundf(size * 0.27f), w, th, c);
    }
}

void band(uint16_t *px, int y0, int y1)
{
    Band b = {px, y0, y1};
    for (int i = 0; i < (y1 - y0) * WR_W; i++) px[i] = s_bg;
    const uint8_t *p = s_items, *e = s_items + s_n;
    while (p < e) {
        uint8_t t = *p++;
        switch (t) {
            case IT_RECT: fill(b, rd16(p), rd16(p + 2), rd16(p + 4), rd16(p + 6), (uint16_t)rd16(p + 8)); p += 10; break;
            case IT_FRAME: {
                int x = rd16(p), y = rd16(p + 2), w = rd16(p + 4), h = rd16(p + 6);
                uint16_t c = (uint16_t)rd16(p + 8);
                fill(b, x, y, w, 1, c); fill(b, x, y + h - 1, w, 1, c);
                fill(b, x, y, 1, h, c); fill(b, x + w - 1, y, 1, h, c);
                p += 10;
                break;
            }
            case IT_SHADE: shade(b, rd16(p), rd16(p + 2), rd16(p + 4), rd16(p + 6), (uint16_t)rd16(p + 8), p[10]); p += 11; break;
            case IT_DASH: {
                int x = rd16(p), y = rd16(p + 2), w = rd16(p + 4);
                uint16_t c = (uint16_t)rd16(p + 6);
                for (int k = 0; k < w; k += 6) fill(b, x + k, y, k + 3 < w ? 3 : w - k, 1, c);
                p += 8;
                break;
            }
            case IT_WAVE: {
                int x = rd16(p), y = rd16(p + 2), w = rd16(p + 4);
                uint16_t c = (uint16_t)rd16(p + 6);
                for (int k = 0; k < w; k++) {
                    int ph = k & 3;
                    int dy = ph == 0 ? 1 : ph == 2 ? -1 : 0;
                    fill(b, x + k, y + 1 + dy, 1, 1, c);
                }
                p += 8;
                break;
            }
            case IT_TEXT: { int len; draw_text(b, p, &len); p += len; break; }
            default: p = e;
        }
    }
    if (s_cur.on) fill(b, s_cur.x, s_cur.y, s_cur.w, s_cur.h, s_cur.c);
}

// ---------------------------------------------------------------- what changed
static inline uint32_t mixh(uint32_t h, const uint8_t *p, int n)
{
    for (int i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
void hashes(uint32_t out[NBANDS])
{
    for (int i = 0; i < NBANDS; i++) out[i] = 2166136261u ^ s_bg;
    const uint8_t *p = s_items, *e = s_items + s_n;
    while (p < e) {
        const uint8_t *start = p;
        uint8_t t = *p++;
        int ya = 0, yb = 0, len = 0;
        switch (t) {
            case IT_RECT: case IT_FRAME: ya = rd16(p + 2); yb = ya + rd16(p + 6); len = 10; break;
            case IT_SHADE: ya = rd16(p + 2); yb = ya + rd16(p + 6); len = 11; break;
            case IT_DASH: case IT_WAVE: ya = rd16(p + 2) - 1; yb = ya + 4; len = 8; break;
            case IT_TEXT: {
                int by = rd16(p + 2);
                float size = (uint16_t)rd16(p + 5) / 16.0f;
                ya = by - (int)(size * 1.1f) - 2;
                yb = by + (int)(size * 0.45f) + 4;
                len = 13 + p[12];
                break;
            }
            default: p = e; continue;
        }
        p += len;
        int b0 = ya / BAND, b1 = (yb - 1) / BAND;
        if (b0 < 0) b0 = 0;
        if (b1 >= NBANDS) b1 = NBANDS - 1;
        for (int k = b0; k <= b1; k++) out[k] = mixh(out[k] * 31 + 7, start, (int)(p - start));
    }
}
void cursor_bands(int *b0, int *b1)
{
    *b0 = s_cur.y / BAND;
    *b1 = (s_cur.y + s_cur.h - 1) / BAND;
    if (*b0 < 0) *b0 = 0;
    if (*b1 >= NBANDS) *b1 = NBANDS - 1;
}

}  // namespace rnd
