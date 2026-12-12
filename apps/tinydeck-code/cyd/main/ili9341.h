// The CYD's panel (ILI9341, 320x240 landscape the way TinyDeck holds it) on its own SPI bus, with DMA.
// Same panel settings as the LovyanGFX ones the other TinyDeck CYD apps use (rotation 3, BGR).
#pragma once
#include <stdint.h>
#include "sdkconfig.h"

namespace lcd {
void init();
#if CONFIG_IDF_TARGET_ESP32S3
void set_flip(bool flip);                   // the CYD-S3 turned round (Home's "flip"): before init()
void set_vcom(uint8_t v);                   // this panel's VCOM (Home's tuning): before init()
#endif
uint32_t write_hz();                        // 80 MHz if the panel passed the read-back check, else 40
void backlight(int pct);                    // 0..100
// a full screen: set the window once, then send bands of rows (big-endian RGB565) in order
void frame_begin();
void band(const uint16_t *px, int rows);    // queued by DMA; the buffer must stay untouched until wait()
void wait();                                // the last band has been sent
void fill(uint16_t be_color);
}
