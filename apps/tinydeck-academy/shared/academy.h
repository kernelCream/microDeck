// TinyDeck Academy: free courses offline (every book of Wikibooks on the SD card). The Cardputer
// finds them (subjects, search, your courses) and holds the lesson; the CYD shows it like a book's
// page, figures and formulas too. Portable: the firmware and the PC drive it.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "kbd.h"

namespace plat {
void send(uint8_t type, const void *p, int n);   // a frame to the CYD
uint32_t ms();
uint32_t random32();
void brightness(int pct);
void go_home();
const char *root();                              // "/sd"
size_t free_ram();
void present();                                 // show the Cardputer's screen now
}

namespace academy {
void init();
void key(const kbd::Event &e);
void touch(int state, int x, int y);
void cyd_hello();
void cyd_need();
void cyd_pictures(const uint32_t *ids, int n);   // the CYD asks for these pictures
void tick();
void before_home();
bool screen_dirty();
void draw();
}
