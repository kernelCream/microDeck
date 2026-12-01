#pragma once
#include "draw2d.h"
#include "flight.h"
void cockpit_init();                                              // builds the static mask (38 KB)
void cockpit_draw(const Band &b, const fl_state_t &s, float look_yaw);
// true when the cockpit (looking ahead) completely covers the 4x4 block (bx, by); false off-screen
bool cockpit_hides(int bx, int by);
// per column: rows above cockpit_ceil and from cockpit_floor down are covered by the cockpit (looking ahead)
int cockpit_ceil(int x);
int cockpit_floor(int x);
