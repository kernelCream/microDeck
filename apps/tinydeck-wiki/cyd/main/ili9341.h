// The CYD's panel (ILI9341, 320x240 landscape the way TinyDeck holds it) on its own SPI bus, with DMA.
// Same panel settings as the LovyanGFX ones the other TinyDeck CYD apps use (rotation 3, BGR).
#pragma once
#include <stdint.h>

namespace lcd {
void init();
uint32_t write_hz();                        // 80 MHz if the panel passed the read-back check, else 40
void backlight(int pct);                    // 0..100
// a full screen: set the window once, then send bands of rows (big-endian RGB565) in order
void frame_begin();
void rows_begin(int y0, int y1);             // a window of whole rows, then band() as for a frame
void band(const uint16_t *px, int rows);    // queued by DMA; the buffer must stay untouched until wait()
void wait();                                // the last band has been sent
void fill(uint16_t be_color);
}
