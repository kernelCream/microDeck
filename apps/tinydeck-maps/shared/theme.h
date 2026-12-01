// TinyDeck Home: the look shared by both screens, after Apple's dark appearance: true black, layered
// grey cards, system colours, bold Helvetica-like headings, clean type for everything else.
#pragma once
#include <stdint.h>
#include <math.h>
#include <LovyanGFX.hpp>

namespace th {

constexpr uint16_t c565(uint8_t r, uint8_t g, uint8_t b) { return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)); }
struct RGB { uint8_t r, g, b; };
inline uint16_t mix(uint16_t a, uint16_t b, float t)
{
    if (t <= 0) return a;
    if (t >= 1) return b;
    int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31, br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)(((int)(ar + (br - ar) * t) << 11) | ((int)(ag + (bg - ag) * t) << 5) | (int)(ab + (bb - ab) * t));
}
inline uint16_t dim(uint16_t c, float k) { return mix(0, c, k); }
// the colour drained toward its own grey by k (0 = as it is, 1 = fully grey)
inline uint16_t gray(uint16_t c, float k)
{
    if (k <= 0) return c;
    int r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
    int y = (r * 77 + g * 150 + b * 29) >> 8;
    return mix(c, c565(y, y, y), k);
}

// surfaces (the dark appearance of Apple's interfaces: true black, layered greys)
constexpr uint16_t BG = c565(0, 0, 0);
constexpr uint16_t BG2 = c565(14, 14, 16);
constexpr uint16_t CARD = c565(28, 28, 30);
constexpr uint16_t CARD2 = c565(44, 44, 46);
constexpr uint16_t LINE = c565(56, 56, 58);
// text
constexpr uint16_t TEXT = c565(255, 255, 255);
constexpr uint16_t DIM = c565(152, 152, 159);
constexpr uint16_t FAINT = c565(99, 99, 102);
// signals
constexpr uint16_t GOOD = c565(48, 209, 88);
constexpr uint16_t WARN = c565(255, 159, 10);
constexpr uint16_t BAD = c565(255, 69, 58);
constexpr uint16_t INFO = c565(10, 132, 255);

// the accents the user can choose for the system itself (Settings > Theme)
constexpr uint16_t ACCENTS[6] = {c565(10, 132, 255), c565(191, 90, 242), c565(255, 55, 95), c565(255, 159, 10), c565(102, 212, 207), c565(152, 152, 157)};
constexpr const char *ACCENT_NAMES[6] = {"Blue", "Purple", "Pink", "Orange", "Mint", "Graphite"};

namespace F = lgfx::fonts;
inline const lgfx::IFont *f_small() { return &F::DejaVu9; }
inline const lgfx::IFont *f_body() { return &F::DejaVu12; }
inline const lgfx::IFont *f_title() { return &F::DejaVu18; }
inline const lgfx::IFont *f_big() { return &F::DejaVu24; }
inline const lgfx::IFont *f_huge() { return &F::DejaVu40; }
// headings and names: a Helvetica-like bold
inline const lgfx::IFont *f_name() { return &F::FreeSansBold9pt7b; }
inline const lgfx::IFont *f_head() { return &F::FreeSansBold12pt7b; }
inline const lgfx::IFont *f_disp() { return &F::FreeSansBold18pt7b; }

// easing for the animations
inline float approach(float v, float target, float rate, float dt)
{
    float k = 1 - expf(-rate * dt);
    return v + (target - v) * k;
}
inline float ease_out(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return 1 - (1 - t) * (1 - t) * (1 - t); }

}  // namespace th
