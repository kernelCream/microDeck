// X-Ray: one window, six pages (app_xray.cpp). Each page is made when it's turned to and gone when it's left, with
// whatever it was listening to.
#pragma once
#include "wm.h"
#include "port.h"
#include <math.h>
#include <string.h>
#include <memory>

namespace xr {

// The film: always dark, whatever the windows are
constexpr Color BG = hex(0x03070C), PANEL = hex(0x0B141D), CARD = hex(0x14212D), PRESS = hex(0x22384A), LINE = hex(0x1C2C3A);
constexpr Color TEXT = hex(0xEAF4FC), DIM = hex(0x8CA2B4), FAINT = hex(0x4C6072);
constexpr Color BLUE = hex(0x64D2FF), AMBER = hex(0xFFB340), PINK = hex(0xFF5FA2), GREEN = hex(0x5FE08A), VIOLET = hex(0xA98BFF), RED = hex(0xFF5148);

// The two screens as they sit on the deck, in mm from the top screen's middle and its upper edge
constexpr float TOP_PX = 320 / 57.6f, LOW_PX = 240 / 26.4f, TOP_H = 43.2f, GAP = 20, LOW_X = -6.5f;
inline float top_x(float mm) { return 160 + mm * TOP_PX; }
inline float low_x(float mm) { return 120 + (mm - LOW_X) * LOW_PX; }

struct Rnd { uint32_t s = 0x9E3779B9; uint32_t operator()() { s ^= s << 13, s ^= s >> 17, s ^= s << 5; return s; } float f() { return (float)((*this)() >> 8) / 16777216.0f; } };

struct Page {
    wm::App &app;
    Ui &ui;
    explicit Page(wm::App &a) : app(a), ui(a.ui) {}
    virtual ~Page() { if (strip_) port::big_free(strip_); }
    virtual void view(Rect r) = 0;                     // both passes, as App::view; r is painted by nobody else
    virtual void tick(uint32_t now) {}                 // 20 times a second
    virtual void lower(Gfx &g) = 0;                    // Core 1's screen: all of it
    virtual bool touch(const Event &e) { return false; }   // a finger in the picture (not on the tabs): true when it was for it
    virtual std::vector<wm::Hint> hints() = 0;
    virtual int lower_every() { return 80; }

    // Paints r in strips in the chip's own memory: f(g) draws all of it, once for each strip.
    template <class F> void paint(Rect r, F f)
    {
        constexpr int H = 24;
        if (!strip_ || strip_w_ < ui.w) { if (strip_) port::big_free(strip_); strip_ = (Color *)port::fast_alloc((size_t)ui.w * H * 2), strip_w_ = ui.w; }
        r = r.meet(ui.body());
        if (!strip_) { Rect was = ui.g.clip; ui.g.clip = r; f(ui.g); ui.g.clip = was; return; }
        for (int y = r.y; y < r.b(); y += H) {
            const int n = std::min(H, r.b() - y);
            Gfx g = ui.g;
            g.px = (Color *)((intptr_t)strip_ - (intptr_t)y * ui.w * 2), g.stride = ui.w, g.clip = {r.x, y, r.w, n};
            f(g);
            for (int k = 0; k < n; k++) memcpy(ui.g.px + (y + k) * ui.g.stride + r.x, strip_ + k * ui.w + r.x, (size_t)r.w * 2);
        }
    }
    // A button for a finger: the key beside it does the same, so the keys never stop on it
    bool press(Rect r, const char *id, const std::string &label, Icon ic = I_NONE, bool on = false, bool enabled = true)
    {
        const auto h = ui.hit(ui.id(id), r, false);
        if (ui.drawing) {
            const Color c = !enabled ? FAINT : on ? BLUE : TEXT;
            const int tw = text_w(label, F12), iw = ic == I_NONE ? 0 : label.empty() ? 16 : r.w > tw + 28 ? 20 : 0, x = r.x + (r.w - tw - iw) / 2;
            ui.g.round(r, 6, h.down && enabled ? PRESS : on ? mix(CARD, BLUE, 7) : CARD);
            if (iw) ui.g.icon(x, r.cy() - 8, ic, c);
            ui.g.text(x + iw, r.y + (r.h - F12.h) / 2, label, F12, c, r.w - iw - 4);
        }
        return h.click && enabled;
    }

private:
    Color *strip_ = nullptr;
    int strip_w_ = 0;
};

inline Color grey(Color c, int t) { return mix(BG, c, t); }       // c, t of 32 as bright
inline void head(Gfx &g, Icon ic, const std::string &t, const std::string &right, Color c)   // the top of Core 1's screen
{
    g.icon(6, 3, ic, c);
    const int w = right.empty() ? 0 : text_w(right, F10) + 8;
    g.text_in({26, 0, wm::LW - 32 - w, 22}, t, F12B, TEXT);
    if (w) g.text_in({wm::LW - w - 6, 0, w, 22}, right, F10, DIM, RIGHT);
}
inline void bar(Gfx &g, Rect r, float v, Color c)
{
    g.round(r, r.h / 2, CARD);
    const int w = (int)((float)r.w * (v < 0 ? 0 : v > 1 ? 1 : v));
    if (w >= r.h) g.round({r.x, r.y, w, r.h}, r.h / 2, c);
}

Page *make_inside(wm::App &a);
Page *make_link(wm::App &a);
Page *make_threads(wm::App &a);
Page *make_memory(wm::App &a);
Page *make_air(wm::App &a);
Page *make_fractal(wm::App &a);

}  // namespace xr
