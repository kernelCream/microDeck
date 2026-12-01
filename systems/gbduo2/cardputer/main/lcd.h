#pragma once
#include "gfx.h"
#include "settings.h"

namespace lcd {
void init();
LGFX_Device &dev();
void lock();     // the display task and the menus share the panel
void unlock();
void brightness(int pct);
void set_mode(int mode);
int game_x();    // where the picture sits in the current mode
int game_w();
void present(const uint16_t *fb, int mode);   // fb: 160x144, panel byte order
void present_box(const uint16_t *fb, int x, int y, int w, int h);   // smooth, into a box
}
