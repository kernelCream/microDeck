// Band rendering, used for every UI screen on both panels: a screen is described by one draw function
// with absolute coordinates, rendered a band of rows at a time into a small sprite and pushed. A band
// whose pixels hash the same as last time is not sent again, so redrawing a whole screen to change one
// number costs one band on the wire (this matters on the 2 Mbaud CYD link).
#pragma once
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <functional>
#include <stdint.h>
#include <string.h>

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

static inline int text_w(LGFX_Sprite *s, const char *t, const IFont *f)
{
    s->setFont(f);
    return s->textWidth(t);
}

// A whole frame's own way to the panel (the Cardputer: in step with the panel's refresh, so nothing is
// shown half-drawn). Returns false to leave it to the usual push. Unset everywhere else.
typedef bool (*GfxFramePusher)(LGFX_Device *dev, const void *px, int w, int h);
inline GfxFramePusher &gfx_frame_pusher()
{
    static GfxFramePusher f = nullptr;
    return f;
}

// Called with every band a Screen sends (rows y .. y + h, panel byte order): a test build keeps a copy
// of the screen with it (the CYD-C5's screenshots over USB). Unset everywhere else.
typedef void (*GfxPushHook)(int y, int w, int h, const void *px);
inline GfxPushHook &gfx_push_hook()
{
    static GfxPushHook f = nullptr;
    return f;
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
    // Bands by DMA, double-buffered (the CYD-C5, one core): a band goes to the panel by DMA from one
    // internal buffer while the next is drawn into the other, so drawing and sending overlap. Unchanged
    // bands are not sent. The caller holds the bus (dev->startWrite()) for good.
    bool begin_double(LGFX_Device *dev, int band = 48)
    {
        _dev = dev;
        for (auto &sp : _two) {
            sp.setColorDepth(16);
            sp.setPsram(false);
            if (!sp.createSprite(_w, band)) return begin(dev);
        }
        _spr.setColorDepth(16);
        _spr.setBuffer(_two[0].getBuffer(), _w, band, 16);   // sprite() for callers that measure text
        _band = _small = band;
        _double = true;
        return true;
    }
    // Whole frames (the CYD-S3, two cores and 8 MB of PSRAM). Drawing stays in a fast internal strip (PSRAM is
    // ~3.5x slower to draw into); each strip that differs from what the frame being built holds is copied into
    // it (two full frames, a and b, in PSRAM). When the frame is done, sink(frame, mask, band) sends the strips
    // in mask (those that differ from the panel) and returns at once: the other core sends them. It must first
    // wait for the frame before to be sent, so the one built next is free. The panel only ever gets whole
    // frames: never half of one and half of the next.
    typedef void (*FrameSink)(const uint16_t *frame, uint32_t mask, int band);
    bool begin_frames(LGFX_Device *dev, void *a, void *b, FrameSink sink, int band = 48)
    {
        _dev = dev;
        _spr.setColorDepth(16);
        _spr.setPsram(false);
        if (!_spr.createSprite(_w, band)) return false;
        _band = _small = band;
        _frame[0] = (uint16_t *)a, _frame[1] = (uint16_t *)b;
        _sink = sink;
        return true;
    }
    // the frame on the panel now (whole-frame mode), for screenshots; null otherwise
    const uint16_t *shown() const { return _sink && _sent ? _frame[_back ^ 1] : nullptr; }
    // switch between the whole frame and bands (a page that needs the memory asks for bands)
    bool set_full(bool full)
    {
        if (_double || _sink) return true;
        if (full == (_band == _h) && _spr.getBuffer()) return true;
        _spr.deleteSprite();
        invalidate();
        return alloc(full);
    }
    bool full() const { return _band == _h; }
    void end() { _spr.deleteSprite(); invalidate(); }
    void invalidate() { for (auto &h : _hash) h = 0; }   // (the frames' own copies stay: they are what they say)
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
        if (_sink) {
            uint16_t *fr = _frame[_back];
            uint32_t mask = 0;
            for (int b = 0; b * _band < _h && b < MAXB; b++) {
                int by = b * _band, bh = by + _band > _h ? _h - by : _band;
                _spr.fillScreen(col::BG);
                Gfx g{&_spr, by};
                draw(g);
                uint32_t hv = hash(bh);
                if (_held[_back][b] != hv) {   // this frame's copy of the strip is out of date
                    memcpy(fr + by * _w, _spr.getBuffer(), (size_t)_w * bh * 2);
                    _held[_back][b] = hv;
                }
                if (force || _hash[b] != hv) mask |= 1u << b, _hash[b] = hv;
            }
            if (!mask) return 0;   // nothing new for the panel: this frame stays the one to build
            _sink(fr, mask, _band);
            _back ^= 1;
            _sent = true;
            return __builtin_popcount(mask);
        }
        if (_double) {
            int sent = 0;
            for (int b = 0; b * _band < _h; b++) {
                int by = b * _band, bh = by + _band > _h ? _h - by : _band;
                // the buffer not being sent: its own last DMA was waited for before the other was sent
                LGFX_Sprite &sp = _two[_back];
                sp.fillScreen(col::BG);
                Gfx g{&sp, by};
                draw(g);
                uint32_t hv = hash_of(sp.getBuffer(), bh);
                if (!force && b < MAXB && _hash[b] == hv) continue;
                if (b < MAXB) _hash[b] = hv;
                if (lock) lock();
                _dev->waitDMA();
                _dev->pushImageDMA(0, by, _w, bh, (const lgfx::swap565_t *)sp.getBuffer());
                if (unlock) unlock();
                if (gfx_push_hook()) gfx_push_hook()(by, _w, bh, sp.getBuffer());
                _back ^= 1;
                sent++;
            }
            return sent;
        }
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
            if (gfx_push_hook()) gfx_push_hook()(by, _w, bh, _spr.getBuffer());
            if (unlock) unlock();
            sent++;
        }
        return sent;
    }

private:
    static const int MAXB = 32;
    uint32_t hash(int rows) { return hash_of(_spr.getBuffer(), rows); }
    uint32_t hash_of(const void *buf, int rows)
    {
        const uint32_t *p = (const uint32_t *)buf;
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
    LGFX_Sprite _two[2];
    int _back = 0;
    bool _double = false;
    FrameSink _sink = nullptr;
    bool _sent = false;
    uint16_t *_frame[2] = {};
    uint32_t _held[2][MAXB] = {};   // per frame: the hash of each strip it holds
    LGFX_Device *_dev = nullptr;
    LGFX_Sprite _spr;
    uint32_t _hash[MAXB] = {};
};
