// The life in the tank: every creature's behaviour, the food, the day. Runs on the Cardputer (plain C++:
// the PC harness runs the very same code).
#pragma once
#include <stdint.h>
#include "aqua.h"
#include "aqua_scene.h"

namespace aqsim {

void init(const Scene &s);
void step(float dt, float daylight);     // daylight 0 night .. 1 day
void feed(float x);                      // a pinch of flakes at the surface around x
void tap(float x, float y);              // a knock on the glass there
void snapshot(aq_state_t &st);           // creatures and food into the state
int food_count();
// for the sound: things that happened since last asked (bits): 1 a fish took food, 2 a fish broke the surface
uint32_t take_events();

}  // namespace aqsim
