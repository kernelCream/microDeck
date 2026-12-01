// CURBSIDE, the CYD's picture: the lot from above, 12 pixels to the metre.
//
// A level's still part (the ground and its paint, kerbs, lawns, buildings, the parked cars, the trees,
// their shadows, the light) is painted once into a background when the level loads. Each frame then
// takes that background a band of rows at a time and draws what moves over it: the bay's glow, the
// cones, the car (its shadow, its wheels turning, the body rocking on its springs, its lights), and the
// words. Plain C++: the PC tests draw the same frames.
#pragma once
#include <stdint.h>
#include "pk.h"

namespace scene {
constexpr int W = 320, H = 240, BAND = 20, NB = H / BAND;

bool init();                                  // the memory (false: not enough)
// builds level `level` for car `car` and paints its background; scratch: 9600 bytes to work in
void load(int level, int car, uint8_t *scratch);
// the same in three steps, so two cores can share the middle one: load_strips(0, 2, a) on one and
// load_strips(1, 2, b) on the other (each with its own 9600 bytes)
void load_begin(int level, int car);
void load_strips(int part, int parts, uint8_t *scratch);
void load_end();
int level();
int car();
// this frame: the state, the cones, the time (s, for the glow)
void prepare(const PkState &s, const PkCone *cones, float t);
// rows [y0, y1) into px (big-endian RGB565, W wide)
void band(uint16_t *px, int y0, int y1);
}
