// Drawing into 16-bit surfaces: antialiased text and icons, blends, soft shapes. Everything on both screens is
// drawn with this, on Core 2 and on the PC. Colours are plain RGB565 (the screen drivers swap the bytes).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
#include "assets.h"
#include "fonts.h"

using Color = uint16_t;
constexpr Color rgb(int r, int g, int b) { return (Color)((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3); }
constexpr Color hex(uint32_t v) { return rgb(v >> 16 & 255, v >> 8 & 255, v & 255); }
// a towards b, t 0..32
inline Color mix(Color a, Color b, int t)
{
    uint32_t x = (a | (uint32_t)a << 16) & 0x07E0F81F, y = (b | (uint32_t)b << 16) & 0x07E0F81F;
    uint32_t v = (x + (((y - x) * (uint32_t)t + 0x02008010) >> 5)) & 0x07E0F81F;
    return (Color)(v | v >> 16);
}

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    int r() const { return x + w; }
    int b() const { return y + h; }
    int cx() const { return x + w / 2; }
    int cy() const { return y + h / 2; }
    bool has(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    bool empty() const { return w <= 0 || h <= 0; }
    Rect in(int d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
    Rect in(int dx, int dy) const { return {x + dx, y + dy, w - 2 * dx, h - 2 * dy}; }
    Rect meet(const Rect &o) const
    {
        int x0 = x > o.x ? x : o.x, y0 = y > o.y ? y : o.y, x1 = r() < o.r() ? r() : o.r(), y1 = b() < o.b() ? b() : o.b();
        return {x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0};
    }
    // layout: slice a piece off this rectangle
    Rect top(int n) { Rect c = {x, y, w, n}; y += n; h -= n; return c; }
    Rect bottom(int n) { h -= n; return {x, y + h, w, n}; }
    Rect left(int n) { Rect c = {x, y, n, h}; x += n; w -= n; return c; }
    Rect right(int n) { w -= n; return {x + w, y, n, h}; }
};

enum Align : uint8_t { LEFT, CENTER, RIGHT };

struct Gfx {
    Color *px = nullptr;
    int w = 0, h = 0, stride = 0;
    Rect clip;

    Gfx() {}
    Gfx(Color *p, int w_, int h_, int s = 0) : px(p), w(w_), h(h_), stride(s ? s : w_), clip{0, 0, w_, h_} {}

    void fill(Rect r, Color c);
    void fill(Color c) { fill({0, 0, w, h}, c); }
    void tint(Rect r, Color c, int t);                       // blend a colour over, t 0..32
    void hline(int x, int y, int n, Color c) { fill({x, y, n, 1}, c); }
    void vline(int x, int y, int n, Color c) { fill({x, y, 1, n}, c); }
    void box(Rect r, Color c);                               // a one-pixel outline
    void round(Rect r, int rad, Color c, int t = 32);        // a filled rounded rectangle, antialiased
    void round_box(Rect r, int rad, Color line, Color inside);
    void round_grad(Rect r, int rad, uint32_t top, uint32_t bottom);                 // 24-bit colours, dithered
    void round_blit(Rect r, int rad, const Color *src, int sstride);                 // a rounded window onto another picture
    void tile(Rect r, Icon i, uint32_t rgb, bool dim = false);                       // an app's icon in its colours (art.h), or any other sign in white on a coloured tile
    void circle(float cx, float cy, float r, Color c);
    void ring(float cx, float cy, float r, float width, Color c, float a0 = 0, float a1 = 360);   // degrees clockwise from the top
    void line(float x0, float y0, float x1, float y1, float width, Color c);
    void tri(float x0, float y0, float x1, float y1, float x2, float y2, Color c);
    void vgrad(Rect r, Color a, Color b);                    // top to bottom, dithered
    void shadow(Rect r, int rad, int spread);                // under a floating thing

    // text: y is the top of the line; ends in "..." when it is wider than maxw. Returns the width drawn.
    int text(int x, int y, const char *s, const Font &f, Color c, int maxw = 10000);
    int text(int x, int y, const std::string &s, const Font &f, Color c, int maxw = 10000) { return text(x, y, s.c_str(), f, c, maxw); }
    void text_in(Rect r, const char *s, const Font &f, Color c, Align a = LEFT);   // one line, centred top to bottom
    void text_in(Rect r, const std::string &s, const Font &f, Color c, Align a = LEFT) { text_in(r, s.c_str(), f, c, a); }
    // text over several lines, broken at spaces; returns the height used
    int wrap(Rect r, const char *s, const Font &f, Color c, bool draw = true);
    int wrap(Rect r, const std::string &s, const Font &f, Color c, bool draw = true) { return wrap(r, s.c_str(), f, c, draw); }
    void mask4(int x, int y, const uint8_t *bits, int mw, int mh, Color c);         // 4-bit alpha, rows end to end
    int mono(int x, int y, const char *s, int n, const TermFont &f, Color c);
    int mono(int x, int y, const std::string &s, const TermFont &f, Color c) { return mono(x, y, s.data(), (int)s.size(), f, c); }
    void mono_glyph(int x, int y, uint8_t glyph, const TermFont &f, Color fg, Color bg, bool bold = false);   // opaque cell

    void icon(int x, int y, Icon i, Color c, int size = 16);   // 16, 24 or 32
    void icon_in(Rect r, Icon i, Color c, int size = 16) { icon(r.x + (r.w - size) / 2, r.y + (r.h - size) / 2, i, c, size); }
    void blit(int x, int y, const Color *src, int sw, int sh, int sstride);

    void dot(int x, int y, Color c, int t)
    {
        if (t <= 0 || !clip.has(x, y)) return;
        Color &p = px[y * stride + x];
        p = t >= 32 ? c : mix(p, c, t);
    }

private:
    void glyph(int &x, int base, uint32_t cp, const Font &f, Color c, bool draw);
};

int text_w(const char *s, const Font &f);
int letter_w(uint32_t cp, const Font &f);
bool has_letter(uint32_t cp, const Font &f);
inline int text_w(const std::string &s, const Font &f) { return text_w(s.c_str(), f); }
uint32_t utf8_next(const char *&p);          // the next code point (0 at the end)
std::string fit_text(const std::string &s, const Font &f, int w);
const TermFont &mono_font(int which);        // 0: 4x6, 1: 4x8, 2: 5x8, 3: 6x10, 4: 6x13
