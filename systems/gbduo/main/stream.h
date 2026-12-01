// The game picture to the CYD, through the GBDuo game stream its firmware understands (A5 7C):
// palette indices, only the 16-pixel segments of rows that changed, run-length coded.
#pragma once
#include <stdint.h>

namespace stream {
void begin(int mode, bool turned);   // next frame goes whole, in this scaling mode
void force_full();                   // the CYD lost the picture (restart, bad frame)
void frame(const uint16_t *fb);      // display task: 160x144, panel byte order
uint32_t bytes_sent();
}
