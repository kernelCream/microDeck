// CURBSIDE's sound, made 32000 times a second on core 1: the engine (an everyday four, idling and
// pulling), the tyres when they slide, the parking sensors' beeps, and the moments: a gear going in,
// a kerb, a cone, a crash, the chime when you're parked, the stars, the menus' clicks.
#pragma once
#include <stdint.h>

namespace sound {
enum Ev : uint8_t { E_CLICK, E_SELECT, E_DENY, E_GEAR, E_CURB, E_CONE, E_CRASH, E_PARKED, E_PERFECT, E_STAR, E_HORN, E_START };
struct Live {
    float rpm, load, speed, skid;   // the engine, the tyres
    bool engine;                    // running (not in the menus)
    float beep;                     // the sensors: seconds between beeps (0: quiet, < 0: one long tone)
    int volume;                     // 0..10
};
void start();
void set(const Live &l);
void post(Ev e, float strength = 1);
}
