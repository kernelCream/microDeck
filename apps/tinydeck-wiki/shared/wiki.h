// TinyDeck Wiki: Wikipedia offline. The Cardputer finds things (search, topics, history) and holds
// the article; the CYD shows it as Wikipedia does. Portable: the firmware and the PC drive it.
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
void present();                                 // show the Cardputer's screen now (while Ask thinks)
}

namespace wiki {
void init();
void key(const kbd::Event &e);
void touch(int state, int x, int y);
void cyd_hello();
void cyd_need();
void tick();
void before_home();
bool screen_dirty();
void draw();
}
