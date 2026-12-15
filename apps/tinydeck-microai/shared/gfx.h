// Band rendering, used for every UI screen on both panels: a screen is described by one draw function
// with absolute coordinates, rendered a band of rows at a time into a small sprite and pushed. A band
// whose pixels hash the same as last time is not sent again, so redrawing a whole screen to change one
// number costs one band on the wire (this matters on the 2 Mbaud CYD link).
#pragma once
#ifndef LGFX_USE_V1
#define LGFX_USE_V1
#endif
#include <LovyanGFX.hpp>
#include <functional>
#include <stdint.h>

using lgfx::IFont;
namespace F = lgfx::fonts;

static inline uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return lgfx::color565(r, g, b); }

// Palette shared by both screens (dark, rounded cards, one accent per console).
namespace col {
static const uint16_t BG = 0x10A3;       // #141418
static const uint16_t CARD = 0x2124;     // #202428
static const uint16_t CARD2 = 0x31A6;    // #303430
static const uint16_t LINE = 0x4228;
static const uint16_t TEXT = 0xEF5D;
static const uint16_t DIM = 0x9CD3;
static const uint16_t FAINT = 0x6B4D;
static const uint16_t ACCENT = 0x7C1F;   // violet (Color)
static const uint16_t GB = 0x8E28;       // pea green (DMG)
static const uint16_t RED = 0xF206;
static const uint16_t YEL = 0xFE44;
static const uint16_t BLUE = 0x3C5F;
static const uint16_t GRN = 0x3EA8;
static const uint16_t ORA = 0xFC80;
}  // namespace col

struct Gfx {
    LGFX_Sprite *s;
    int oy;   // the band's first row on the screen
    int w() const { return s->width(); }
    bool rows(int y, int h) const { return y + h > oy && y < oy + s->height(); }
    void fill(int x, int y, int w, int h, uint16_t c) { if (rows(y, h)) s->fillRect(x, y - oy, w, h, c); }
    void round(int x, int y, int w, int h, int r, uint16_t c) { if (rows(y, h)) s->fillRoundRect(x, y - oy, w, h, r, c); }
    void frame(int x, int y, int w, int h, int r, uint16_t c) { if (rows(y, h)) s->drawRoundRect(x, y - oy, w, h, r, c); }
    void hline(int x, int y, int w, uint16_t c) { if (rows(y, 1)) s->drawFastHLine(x, y - oy, w, c); }
    void vline(int x, int y, int h, uint16_t c) { if (rows(y, h)) s->drawFastVLine(x, y - oy, h, c); }
    void line(int x0, int y0, int x1, int y1, uint16_t c) { s->drawLine(x0, y0 - oy, x1, y1 - oy, c); }
    void tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) { s->fillTriangle(x0, y0 - oy, x1, y1 - oy, x2, y2 - oy, c); }
    void circle(int x, int y, int r, uint16_t c) { if (rows(y - r, 2 * r + 1)) s->fillCircle(x, y - oy, r, c); }
    // Transparent text. datum: lgfx textdatum (top_left, middle_center, ...)
    void text(int x, int y, const char *t, const IFont *f, uint16_t c, lgfx::textdatum_t d = lgfx::top_left)
    {
        s->setFont(f);
        int h = s->fontHeight();
        int top = y;
        if (d & lgfx::middle_left) top = y - h / 2;
        if (d & lgfx::bottom_left) top = y - h;
        if (!rows(top - 2, h + 4)) return;
        s->setTextDatum(d);
        s->setTextColor(c);
        s->drawString(t, x, y - oy);
    }
    // anti-aliased shapes (smooth edges look much better on these small screens)
    void sround(int x, int y, int w, int h, int r, uint16_t c) { if (rows(y, h)) s->fillSmoothRoundRect(x, y - oy, w, h, r, c); }
    void scircle(int x, int y, int r, uint16_t c) { if (rows(y - r - 1, 2 * r + 3)) s->fillSmoothCircle(x, y - oy, r, c); }
    void wline(float x0, float y0, float x1, float y1, float w, uint16_t c)
    {
        float t = (y0 < y1 ? y0 : y1) - w, b = (y0 > y1 ? y0 : y1) + w;
        if (rows((int)t, (int)(b - t) + 2)) s->drawWideLine(x0, y0 - oy, x1, y1 - oy, w, c);
    }
    void arc(int x, int y, int r0, int r1, float a0, float a1, uint16_t c) { if (rows(y - r1 - 1, 2 * r1 + 3)) s->fillArc(x, y - oy, r0, r1, a0, a1, c); }
    void ring(int x, int y, int r, int w, uint16_t c) { if (rows(y - r - 1, 2 * r + 3)) s->fillArc(x, y - oy, r - w, r, 0, 360, c); }
    void vgrad(int x, int y, int w, int h, uint16_t c0, uint16_t c1)
    {
        int y0 = y < oy ? oy : y, y1 = y + h > oy + s->height() ? oy + s->height() : y + h;
        for (int yy = y0; yy < y1; yy++) s->fillRect(x, yy - oy, w, 1, th_mix(c0, c1, (yy - y) / (float)(h > 1 ? h - 1 : 1)));
    }
    static uint16_t th_mix(uint16_t a, uint16_t b, float t)
    {
        int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31, br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
        return (uint16_t)(((int)(ar + (br - ar) * t) << 11) | ((int)(ag + (bg - ag) * t) << 5) | (int)(ab + (bb - ab) * t));
    }
    int textw(const char *t, const IFont *f) { s->setFont(f); return s->textWidth(t); }
    // Pixels already in panel byte order.
    void image(int x, int y, int w, int h, const uint16_t *px)
    {
        if (!rows(y, h)) return;
        s->pushImage(x, y - oy, w, h, (const lgfx::swap565_t *)px);
    }
};

// counts frames (each Screen::render call), so drawing code can tell a size that holds from one that animates
inline uint32_t &gfx_frame() { static uint32_t f = 0; return f; }

// A whole frame's own way to the panel (the CYD-S3: turned and in step with the refresh, so nothing is shown
// half old, half new). Returns false to leave it to the usual push. Unset everywhere else.
typedef bool (*GfxFramePusher)(LGFX_Device *dev, const void *px, int w, int h);
inline GfxFramePusher &gfx_frame_pusher()
{
    static GfxFramePusher f = nullptr;
    return f;
}

static inline int text_w(LGFX_Sprite *s, const char *t, const IFont *f)
{
    s->setFont(f);
    return s->textWidth(t);
}

class Screen {
public:
    Screen(int w, int h, int band) : _w(w), _h(h), _band(band), _small(band) {}
    // full: try to hold the whole frame (drawn once, sent in one go: no tearing between bands);
    // if there isn't the memory, fall back to bands
    bool begin(LGFX_Device *dev, bool full = false)
    {
        _dev = dev;
        if (_spr.getBuffer()) return true;
        _spr.setColorDepth(16);
        _spr.setPsram(false);
        return alloc(full);
    }
    // switch between the whole frame and bands (a page that needs the memory asks for bands)
    bool set_full(bool full)
    {
        if (full == (_band == _h) && _spr.getBuffer()) return true;
        _spr.deleteSprite();
        invalidate();
        return alloc(full);
    }
    bool full() const { return _band == _h; }
    void end() { _spr.deleteSprite(); invalidate(); }
    void invalidate() { for (auto &h : _hash) h = 0; }
    LGFX_Sprite *sprite() { return &_spr; }
    LGFX_Device *device() { return _dev; }
    int width() const { return _w; }
    int height() const { return _h; }
    // Renders rows [y0, y1) (whole bands). Returns the number of bands sent.
    int render(const std::function<void(Gfx &)> &draw, int y0 = 0, int y1 = 0x7FFF, bool force = false,
               const std::function<void()> &lock = nullptr, const std::function<void()> &unlock = nullptr)
    {
        if (!_dev || !_spr.getBuffer()) return 0;
        gfx_frame()++;
        if (y1 > _h) y1 = _h;
        int sent = 0;
        for (int b = (y0 / _band); b * _band < y1; b++) {
            int by = b * _band;
            int bh = by + _band > _h ? _h - by : _band;
            _spr.fillScreen(col::BG);
            Gfx g{&_spr, by};
            draw(g);
            uint32_t hv = hash(bh);
            if (!force && b < MAXB && _hash[b] == hv) continue;
            if (b < MAXB) _hash[b] = hv;
            if (lock) lock();
            if (bh == _h && gfx_frame_pusher() && gfx_frame_pusher()(_dev, _spr.getBuffer(), _w, bh)) {}
            else if (bh == _band) _spr.pushSprite(_dev, 0, by);
            else _dev->pushImage(0, by, _w, bh, (const lgfx::swap565_t *)_spr.getBuffer());
            if (unlock) unlock();
            sent++;
        }
        return sent;
    }

private:
    static const int MAXB = 32;
    uint32_t hash(int rows)
    {
        const uint32_t *p = (const uint32_t *)_spr.getBuffer();
        int n = _w * rows / 2;
        uint32_t h = 2166136261u;
        for (int i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
        return h | 1;
    }
    bool alloc(bool full)
    {
        if (full && _spr.createSprite(_w, _h)) { _band = _h; return true; }
        _band = _small;
        return _spr.createSprite(_w, _band) != nullptr;
    }
    int _w, _h, _band, _small = 15;
    LGFX_Device *_dev = nullptr;
    LGFX_Sprite _spr;
    uint32_t _hash[MAXB] = {};
};
