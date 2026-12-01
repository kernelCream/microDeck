// TinyDeck Writer, the Cardputer's side: the document, the menus and toolbars on this screen, the
// page on the CYD. Portable: the firmware (cardputer/main/main.cpp) and the PC (tools/host) give it
// keys, touches and time, and take its frames for the CYD.
#pragma once
#include <stdint.h>
#include <string>
#include "kbd.h"

namespace plat {
void send(uint8_t type, const void *p, int n);   // a frame to the CYD
uint32_t ms();
void brightness(int pct);
void go_home();
int battery();                                   // percent, -1 unknown
bool card();
bool storage(uint64_t *total, uint64_t *free_bytes);
const char *root();                              // "/sd"
size_t free_ram();
}

namespace app {
void init();
void key(const kbd::Event &e);
void touch(int state, int x, int y);              // from the CYD: 0 up, 1 down, 2 held/moved
void cyd_hello();                                 // the CYD (re)started: everything again
void cyd_need();                                  // the CYD lost a picture
void tick();                                      // every 20 ms or so
void before_home();                               // G0 held: keep the work safe
bool screen_dirty();
void draw();                                      // this screen, into gfx::fb
}
