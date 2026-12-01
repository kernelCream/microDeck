#pragma once
#include "gfx.h"

namespace cyd {
bool probe();                 // HELLO; on an answer the panel is (re)initialised
bool connected();
bool has_stream();            // its firmware can show the game (GBDuo stream)
LGFX_Device *dev();
void set_rotation(bool turned);
void backlight(int pct);
void poll();
// GBDuo game stream frame (A5 7C): buf = 5 header bytes, n payload bytes, 2 spare.
void send_game(uint8_t type, uint8_t *buf, size_t n);
bool take_reset();            // the CYD restarted or lost a frame: redraw everything
bool touch_raw(int *rx, int *ry);
bool touch(int *x, int *y);   // calibrated screen pixels
bool calibrate(const int sx[3], const int sy[3], const int rx[3], const int ry[3]);
}
