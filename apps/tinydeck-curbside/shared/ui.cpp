#include "ui.h"
#include "font_data.h"
#include "geom.h"
#include <string.h>

using namespace fontdata;

namespace ui {
namespace {

struct FontRef { const Glyph *g; const uint8_t *b; int asc; };
const FontRef FONTS[] = {{S_G, S_B, S_ASC}, {SB_G, SB_B, SB_ASC}, {M_G, M_B, M_ASC}, {L_G, L_B, L_ASC}, {XL_G, XL_B, XL_ASC}};

inline const Glyph &glyph(const FontRef &f, char ch)
{
    int c = (uint8_t)ch;
    if (c < 32 || c > 126) c = '?';
    return f.g[c - 32];
}

// coverage of a distance field (pixels) -> 0..256
inline int cover(float d)
{
    float a = 0.5f - d;
    return a <= 0 ? 0 : a >= 1 ? 256 : (int)(a * 256);
}

inline void rows(const Surf &s, float y0, float y1, int &a, int &b)
{
    a = (int)floorf(y0), b = (int)ceilf(y1);
    if (a < s.y0) a = s.y0;
    if (b > s.y1) b = s.y1;
}
inline void cols(const Surf &s, float x0, float x1, int &a, int &b)
{
    a = (int)floorf(x0), b = (int)ceilf(x1);
    if (a < 0) a = 0;
    if (b > s.W) b = s.W;
}

}  // namespace

uint32_t mixrgb(uint32_t a, uint32_t b, float t)
{
    int r = (int)(((a >> 16) & 255) + (((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * t));
    int g = (int)(((a >> 8) & 255) + (((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * t));
    int bl = (int)((a & 255) + (((int)(b & 255) - (int)(a & 255)) * t));
    return (uint32_t)(r << 16 | g << 8 | bl);
}

void blend_px(const Surf &s, int x, int y, uint32_t rgb, int a)
{
    if (a <= 0 || (unsigned)x >= (unsigned)s.W || y < s.y0 || y >= s.y1) return;
    uint16_t &d = s.px(x, y);
    if (a >= 256) { d = be(c565(rgb)); return; }
    uint16_t c = be(d);
    int r = c >> 11, g = (c >> 5) & 63, b = c & 31;
    int R = (rgb >> 19) & 31, Gg = (rgb >> 10) & 63, B = (rgb >> 3) & 31;
    r += ((R - r) * a) >> 8;
    g += ((Gg - g) * a) >> 8;
    b += ((B - b) * a) >> 8;
    d = be((uint16_t)(r << 11 | g << 5 | b));
}

int ascent(int font) { return FONTS[font].asc; }

int text_w(const char *t, int font)
{
    int w = 0;
    for (; *t; t++) w += glyph(FONTS[font], *t).adv;
    return w;
}

int text(const Surf &s, int x, int y, const char *t, uint32_t rgb, int font, int alpha)
{
    const FontRef &f = FONTS[font];
    for (; *t; t++) {
        const Glyph &g = glyph(f, *t);
        int top = y + g.dy;
        if (g.w && top < s.y1 && top + g.h > s.y0) {
            for (int j = 0; j < g.h; j++) {
                int yy = top + j;
                if (yy < s.y0 || yy >= s.y1) continue;
                for (int i = 0; i < g.w; i++) {
                    int q = j * g.w + i;
                    int a = (f.b[g.off + (q >> 1)] >> ((q & 1) ? 4 : 0)) & 15;
                    if (a) blend_px(s, x + g.dx + i, yy, rgb, a * 17 * alpha >> 8);
                }
            }
        }
        x += g.adv;
    }
    return x;
}
void text_c(const Surf &s, int cx, int y, const char *t, uint32_t rgb, int font, int alpha) { text(s, cx - text_w(t, font) / 2, y, t, rgb, font, alpha); }
void text_r(const Surf &s, int rx, int y, const char *t, uint32_t rgb, int font, int alpha) { text(s, rx - text_w(t, font), y, t, rgb, font, alpha); }
void text_sh(const Surf &s, int x, int y, const char *t, uint32_t rgb, int font, int alpha)
{
    text(s, x + 1, y + 1, t, 0x000000, font, alpha * 150 >> 8);
    text(s, x, y + 1, t, 0x000000, font, alpha * 70 >> 8);
    text(s, x, y, t, rgb, font, alpha);
}

void fill(const Surf &s, int x, int y, int w, int h, uint32_t rgb, int alpha)
{
    int ya, yb, xa, xb;
    rows(s, (float)y, (float)(y + h), ya, yb);
    cols(s, (float)x, (float)(x + w), xa, xb);
    if (alpha >= 256) {
        uint16_t c = be(c565(rgb));
        for (int yy = ya; yy < yb; yy++)
            for (int xx = xa; xx < xb; xx++) s.px(xx, yy) = c;
        return;
    }
    for (int yy = ya; yy < yb; yy++)
        for (int xx = xa; xx < xb; xx++) blend_px(s, xx, yy, rgb, alpha);
}

void dim(const Surf &s, int x, int y, int w, int h, int keep)
{
    int ya, yb, xa, xb;
    rows(s, (float)y, (float)(y + h), ya, yb);
    cols(s, (float)x, (float)(x + w), xa, xb);
    for (int yy = ya; yy < yb; yy++)
        for (int xx = xa; xx < xb; xx++) {
            uint16_t c = be(s.px(xx, yy));
            int r = ((c >> 11) * keep) >> 8, g = (((c >> 5) & 63) * keep) >> 8, b = ((c & 31) * keep) >> 8;
            s.px(xx, yy) = be((uint16_t)(r << 11 | g << 5 | b));
        }
}

void rrect(const Surf &s, float x, float y, float w, float h, float r, uint32_t rgb, int alpha)
{
    int ya, yb, xa, xb;
    rows(s, y, y + h, ya, yb);
    cols(s, x, x + w, xa, xb);
    float cx = x + w / 2, cy = y + h / 2;
    for (int yy = ya; yy < yb; yy++)
        for (int xx = xa; xx < xb; xx++) {
            float d = cb::sd_box(xx + 0.5f - cx, yy + 0.5f - cy, w / 2, h / 2, r);
            int a = cover(d);
            if (a) blend_px(s, xx, yy, rgb, a * alpha >> 8);
        }
}

void rrect_line(const Surf &s, float x, float y, float w, float h, float r, float t, uint32_t rgb, int alpha)
{
    int ya, yb, xa, xb;
    rows(s, y - 1, y + h + 1, ya, yb);
    cols(s, x - 1, x + w + 1, xa, xb);
    float cx = x + w / 2, cy = y + h / 2;
    for (int yy = ya; yy < yb; yy++)
        for (int xx = xa; xx < xb; xx++) {
            float d = cb::sd_box(xx + 0.5f - cx, yy + 0.5f - cy, w / 2, h / 2, r);
            int a = cover(fabsf(d + t / 2) - t / 2);
            if (a) blend_px(s, xx, yy, rgb, a * alpha >> 8);
        }
}

void disc(const Surf &s, float cx, float cy, float r, uint32_t rgb, int alpha)
{
    int ya, yb, xa, xb;
    rows(s, cy - r - 1, cy + r + 1, ya, yb);
    cols(s, cx - r - 1, cx + r + 1, xa, xb);
    for (int yy = ya; yy < yb; yy++)
        for (int xx = xa; xx < xb; xx++) {
            float dx = xx + 0.5f - cx, dy = yy + 0.5f - cy;
            int a = cover(sqrtf(dx * dx + dy * dy) - r);
            if (a) blend_px(s, xx, yy, rgb, a * alpha >> 8);
        }
}

void ring(const Surf &s, float cx, float cy, float r, float t, uint32_t rgb, int alpha)
{
    int ya, yb, xa, xb;
    rows(s, cy - r - 1, cy + r + 1, ya, yb);
    cols(s, cx - r - 1, cx + r + 1, xa, xb);
    for (int yy = ya; yy < yb; yy++)
        for (int xx = xa; xx < xb; xx++) {
            float dx = xx + 0.5f - cx, dy = yy + 0.5f - cy;
            int a = cover(fabsf(sqrtf(dx * dx + dy * dy) - r + t / 2) - t / 2);
            if (a) blend_px(s, xx, yy, rgb, a * alpha >> 8);
        }
}

void arc(const Surf &s, float cx, float cy, float r, float t, float a0, float a1, uint32_t rgb, int alpha)
{
    int ya, yb, xa, xb;
    rows(s, cy - r - 1, cy + r + 1, ya, yb);
    cols(s, cx - r - 1, cx + r + 1, xa, xb);
    float mid = (a0 + a1) / 2, half = (a1 - a0) / 2;
    for (int yy = ya; yy < yb; yy++)
        for (int xx = xa; xx < xb; xx++) {
            float dx = xx + 0.5f - cx, dy = yy + 0.5f - cy;
            float l = sqrtf(dx * dx + dy * dy);
            float d = fabsf(l - r + t / 2) - t / 2;
            float da = fabsf(cb::wrap(atan2f(dy, dx) - mid)) - half;   // past the ends, in radians
            d = cb::fmx(d, da * l);
            int a = cover(d);
            if (a) blend_px(s, xx, yy, rgb, a * alpha >> 8);
        }
}

void line(const Surf &s, float x0, float y0, float x1, float y1, float w, uint32_t rgb, int alpha)
{
    int ya, yb, xa, xb;
    rows(s, cb::fmn(y0, y1) - w - 1, cb::fmx(y0, y1) + w + 1, ya, yb);
    cols(s, cb::fmn(x0, x1) - w - 1, cb::fmx(x0, x1) + w + 1, xa, xb);
    for (int yy = ya; yy < yb; yy++)
        for (int xx = xa; xx < xb; xx++) {
            int a = cover(cb::sd_seg(xx + 0.5f, yy + 0.5f, x0, y0, x1, y1) - w / 2);
            if (a) blend_px(s, xx, yy, rgb, a * alpha >> 8);
        }
}

void star(const Surf &s, float cx, float cy, float r, uint32_t rgb, int alpha, bool hollow)
{
    int ya, yb, xa, xb;
    rows(s, cy - r - 1, cy + r + 1, ya, yb);
    cols(s, cx - r - 1, cx + r + 1, xa, xb);
    const float k1x = 0.809016994f, k1y = -0.587785252f, k2x = -k1x, k2y = k1y, rf = 0.45f;
    for (int yy = ya; yy < yb; yy++)
        for (int xx = xa; xx < xb; xx++) {
            float px = fabsf(xx + 0.5f - cx), py = -(yy + 0.5f - cy) - r * 0.08f;   // up is up
            float d1 = px * k1x + py * k1y;
            if (d1 > 0) px -= 2 * d1 * k1x, py -= 2 * d1 * k1y;
            float d2 = px * k2x + py * k2y;
            if (d2 > 0) px -= 2 * d2 * k2x, py -= 2 * d2 * k2y;
            px = fabsf(px);
            py -= r;
            float bax = rf * -k1y, bay = rf * k1x - 1;
            float h = cb::clampf((px * bax + py * bay) / (bax * bax + bay * bay), 0, r);
            float ex = px - bax * h, ey = py - bay * h;
            float d = sqrtf(ex * ex + ey * ey) * ((py * bax - px * bay) > 0 ? 1 : -1);
            d -= 0.6f;   // rounder points
            int a = hollow ? cover(fabsf(d + 0.8f) - 0.8f) : cover(d);
            if (a) blend_px(s, xx, yy, rgb, a * alpha >> 8);
        }
}

}  // namespace ui
