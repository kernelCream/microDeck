#pragma once
namespace aqsnd {
enum Kind { BUBBLE, POP, PLOP, GULP, KNOCK, CLICK };
void start();
void play(Kind k, float vol = 1, float var = 0.5f);
void level(float v);   // overall, 0..1 (quieter at night)
}
