// The CYD's panel (ILI9341, 320x240 landscape the way the deck holds it) on its own SPI bus, with DMA.
// Two users: the game (windows of rows sent from band buffers) and the panel link, through which the
// Cardputer draws the library screens itself (its LovyanGFX sends commands and pixels; they are
// written here as they come).
#pragma once
#include <stdint.h>

namespace lcd {
constexpr int W = 320, H = 240;
void init();
uint32_t write_hz();                        // 80 MHz if the panel passed the read-back check, else 40
void backlight(int pct);                    // 0..100
void set_rotation(bool turned);             // the game's own orientation (the link sends its own)
// a window, then its pixels (big-endian RGB565) in row order, band by band
void window_begin(int x, int y, int w, int h);
void band(const uint16_t *px, int npix);    // queued by DMA; the buffer must stay untouched until wait()
void wait();                                // everything queued has been sent (CS goes high)
void fill(int x, int y, int w, int h, uint16_t be_color);

// panel link passthrough (CS stays low between link frames)
void link_cmd(uint8_t c);
void link_data(const uint8_t *p, int n);
void link_repeat(const uint8_t *pattern, int plen, uint32_t count);
void link_end();
}
