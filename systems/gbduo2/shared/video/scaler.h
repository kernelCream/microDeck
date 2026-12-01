// The CYD's picture: the Game Boy's 160x144 frame scaled to the panel, a row at a time, straight into
// the DMA band buffers. Header only and plain C++, so the PC preview and the QEMU bench run the same code.
//
//   Smooth   266x240  bilinear, the shape kept (5/3)
//   Sharp    266x240  "sharp bilinear": hard pixels, only their edges blended (no uneven pixel sizes)
//   1.5x     240x216  sharp bilinear, smaller and faster (for a 40 MHz panel)
//   Full     320x240  bilinear, stretched to the whole panel
//
// Colours are blended "spread": RGB565 as 0x07E0F81F-masked 32-bit words (G in the high half), so one
// multiply blends all three channels. Each source row is spread and widened once (cached), then two
// widened rows are blended for every output row.
#pragma once
#include <stdint.h>
#include <string.h>

#if defined(ESP_PLATFORM)
#include "esp_attr.h"
#define SCALER_HOT IRAM_ATTR
#else
#define SCALER_HOT
#endif

namespace scaler {

enum Mode : uint8_t { SMOOTH = 0, SHARP = 1, X15 = 2, FULL = 3, MODES = 4 };
constexpr int SW = 160, SH = 144, PW = 320, PH = 240;

struct Plan {
    uint8_t mode = 0xFF;
    int ox, oy, ow, oh;            // where the picture sits on the panel
    uint16_t xs[PW];               // per output column: left source pixel, weight of the right one (0..32)
    uint8_t xw[PW];
    uint8_t ys[PH], yw[PH];        // per output row: top source row, weight of the one below
    // the output rows each source row reaches (to redraw only what changed)
    uint8_t row_lo[SH], row_hi[SH];
};

// weight 0..32 of the next source pixel for output pixel i of n over src
static inline void axis(int n, int src, bool sharp, uint16_t *idx16, uint8_t *idx8, uint8_t *w)
{
    for (int i = 0; i < n; i++) {
        // centre of the output pixel in source pixels, x256
        int c = (int)(((2 * i + 1) * (int64_t)src * 256) / (2 * n)) - 128;
        if (c < 0) c = 0;
        int k = c >> 8, f = c & 255;
        if (k >= src - 1) { k = src - 1; f = 0; }
        int wt;
        if (!sharp) wt = (f + 4) >> 3;
        else {
            // sharp: only within half an output pixel of a source edge is there a blend
            int scale256 = n * 256 / src;            // output pixels per source pixel x256
            int d = ((f - 128) * scale256) >> 8;      // distance from the source edge, output px x256
            wt = (d + 128) >> 3;
        }
        if (wt < 0) wt = 0;
        if (wt > 32) wt = 32;
        if (wt == 32) { if (k + 1 < src) { k++; wt = 0; } else wt = 0; }
        if (idx16) idx16[i] = (uint16_t)k;
        if (idx8) idx8[i] = (uint8_t)k;
        w[i] = (uint8_t)wt;
    }
}

static inline void make(Plan &p, int mode)
{
    if (p.mode == mode) return;
    p.mode = (uint8_t)mode;
    bool sharp = mode == SHARP || mode == X15;
    switch (mode) {
        case X15: p.ow = 240; p.oh = 216; break;
        case FULL: p.ow = 320; p.oh = 240; break;
        default: p.ow = 266; p.oh = 240; break;
    }
    p.ox = (PW - p.ow) / 2;
    p.oy = (PH - p.oh) / 2;
    axis(p.ow, SW, sharp, p.xs, nullptr, p.xw);
    axis(p.oh, SH, sharp, nullptr, p.ys, p.yw);
    for (int y = 0; y < SH; y++) { p.row_lo[y] = 255; p.row_hi[y] = 0; }
    for (int o = 0; o < p.oh; o++) {
        int a = p.ys[o], b = p.yw[o] ? a + 1 : a;
        for (int y = a; y <= b; y++) {
            if (o < p.row_lo[y]) p.row_lo[y] = (uint8_t)o;
            if (o > p.row_hi[y]) p.row_hi[y] = (uint8_t)o;
        }
    }
}

// A big-endian pixel's two bytes, each to its share of the spread word (2 x 1 KB of tables).
struct SpreadTab {
    uint32_t lo[256], hi[256];   // lo: the first byte on the wire (R + top of G), hi: the second
    SpreadTab()
    {
        for (int b = 0; b < 256; b++) {
            uint32_t c = (uint32_t)b << 8;   // native high byte
            lo[b] = (c | c << 16) & 0x07E0F81Fu;
            c = (uint32_t)b;                 // native low byte
            hi[b] = (c | c << 16) & 0x07E0F81Fu;
        }
    }
};
static inline const SpreadTab &spread_tab()
{
    static SpreadTab t;
    return t;
}

// widened source rows, spread, and (made when first asked) packed; a few kept, since neighbouring
// output rows share them
struct Rows {
    uint32_t h[3][PW];
    uint16_t pk[3][PW];
    int y[3] = {-1, -1, -1};
    int pky[3] = {-1, -1, -1};
    int next = 0;
    void reset() { for (int i = 0; i < 3; i++) y[i] = pky[i] = -1; }
};

static SCALER_HOT int hrow_slot(const Plan &p, Rows &r, const uint16_t *fb, int sy)
{
    for (int i = 0; i < 3; i++)
        if (r.y[i] == sy) return i;
    int i = r.next;
    r.next = (r.next + 1) % 3;
    r.y[i] = sy;
    r.pky[i] = -1;
    const SpreadTab &t = spread_tab();
    uint32_t s[SW + 1];
    const uint8_t *src = (const uint8_t *)(fb + sy * SW);
    for (int x = 0; x < SW; x++, src += 2) s[x] = t.lo[src[0]] | t.hi[src[1]];
    s[SW] = s[SW - 1];
    uint32_t *__restrict d = r.h[i];
    const uint16_t *xs = p.xs;
    const uint8_t *xw = p.xw;
    for (int x = 0, n = p.ow; x < n; x++) {
        uint32_t w = xw[x];
        const uint32_t *a = s + xs[x];
        d[x] = w ? ((a[0] * (32 - w) + a[1] * w) >> 5) & 0x07E0F81Fu : a[0];
    }
    return i;
}

static inline uint32_t pack2(uint32_t c0, uint32_t c1)   // two spread pixels -> two big-endian ones
{
    uint32_t v = ((c0 | c0 >> 16) & 0xFFFF) | (c1 | c1 >> 16) << 16;
    return ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
}

// Output row oy (0..oh-1) of the picture, big-endian, ow pixels (ow is even, dst 4-byte aligned).
static SCALER_HOT void row(const Plan &p, Rows &r, const uint16_t *fb, int oy, uint16_t *dst, bool dim)
{
    const int sy = p.ys[oy], n = p.ow;
    const uint32_t w = p.yw[oy];
    uint32_t *__restrict d2 = (uint32_t *)dst;
    const int ia = hrow_slot(p, r, fb, sy);
    const uint32_t *a = r.h[ia];
    if (dim) {
        const uint32_t *b = w ? r.h[hrow_slot(p, r, fb, sy + 1)] : a;
        const uint32_t iw = 32 - w;
        for (int x = 0; x < n; x += 2) {
            uint32_t c0 = ((a[x] * iw + b[x] * w) >> 5) & 0x07E0F81Fu;
            uint32_t c1 = ((a[x + 1] * iw + b[x + 1] * w) >> 5) & 0x07E0F81Fu;
            c0 = (c0 >> 1) & 0x03E0780Fu;   // half brightness, still spread
            c1 = (c1 >> 1) & 0x03E0780Fu;
            *d2++ = pack2(c0, c1);
        }
        return;
    }
    if (!w) {   // exactly on a source row: pack it once, copy it after
        if (r.pky[ia] != sy) {
            uint32_t *pk = (uint32_t *)r.pk[ia];
            for (int x = 0; x < n; x += 2) pk[x / 2] = pack2(a[x], a[x + 1]);
            r.pky[ia] = sy;
        }
        memcpy(dst, r.pk[ia], n * 2);
        return;
    }
    // (a + b) / 2 needs no multiply
    const uint32_t *b = r.h[hrow_slot(p, r, fb, sy + 1)];
    a = r.h[ia];   // (the slot may not move, but say it again for the compiler)
    if (w == 16) {
        for (int x = 0; x < n; x += 2) {
            uint32_t c0 = ((a[x] + b[x]) >> 1) & 0x07E0F81Fu;
            uint32_t c1 = ((a[x + 1] + b[x + 1]) >> 1) & 0x07E0F81Fu;
            *d2++ = pack2(c0, c1);
        }
        return;
    }
    const uint32_t iw = 32 - w;
    for (int x = 0; x < n; x += 2) {
        uint32_t c0 = ((a[x] * iw + b[x] * w) >> 5) & 0x07E0F81Fu;
        uint32_t c1 = ((a[x + 1] * iw + b[x + 1] * w) >> 5) & 0x07E0F81Fu;
        *d2++ = pack2(c0, c1);
    }
}

}  // namespace scaler
