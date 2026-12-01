#pragma once
#include "gfx.h"

class GlLeader;

namespace cyd {
bool probe();                 // HELLO; on an answer the panel is (re)initialised
bool connected();
bool has_lockstep();          // its firmware runs the game itself (GBDuo 2)
bool uart_ready();            // the UART and its reader are up (the game link needs no probe)
void write(const uint8_t *p, int n);   // one game-link frame
void set_leader(GlLeader *l);    // where game-link frames from the CYD go
LGFX_Device *dev();
void set_rotation(bool turned);
void backlight(int pct);
void poll();
bool take_reset();            // the CYD restarted or lost a frame: redraw everything
bool touch_raw(int *rx, int *ry);
bool touch(int *x, int *y);   // calibrated screen pixels
bool calibrate(const int sx[3], const int sy[3], const int rx[3], const int ry[3]);
}
