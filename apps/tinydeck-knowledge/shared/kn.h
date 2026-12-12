// MicroKnowledge: an offline research station on two screens. The Cardputer is the computer (search,
// typing, lists, every decision); the CYD above shows the page (articles, guides, lessons, notes as you
// write them, flash cards) and the home dashboard. Portable: the firmware and the PC simulation drive it.
#pragma once
#include <stdint.h>
#include "kbd.h"
#include "gfx.h"

namespace plat {
void send(uint8_t type, const void *p, int n);   // a frame to the CYD
uint32_t ms();
uint32_t now();                                  // local time in seconds, 0: the clock isn't set
int battery();                                   // %, -1 unknown
bool charging();
const char *root();                              // "/sd"
}

namespace kn {
void init();
void key(const kbd::Event &e);
void frame(uint8_t type, const uint8_t *p, int n);   // a frame from the CYD
void tick();
bool dirty();
void draw(Gfx &g);                               // the Cardputer's screen, 240 x 135
void before_home();                              // TinyDeck Home is next: save everything
}
