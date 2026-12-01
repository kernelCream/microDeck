// SUNCOAST, the CYD's 3D: the city around the camera in voxel style. Everything that stands up is a
// box (buildings with their windows, palms, people, cars), flat-lit by a low evening sun and fogged
// into a warm haze; the ground (streets with their markings, sidewalks, lawns, sand, the sea) is cast
// row by row. Drawn a band of rows at a time (the two cores take alternate bands). Plain C++: the PC
// tests draw the same frames to image files.
#pragma once
#include <stdint.h>
#include "sc.h"

#define SCR_W 320
#define SCR_H 240

namespace rnd {
bool init();                       // the buffers (false: not enough memory)
// a frame: everything in it becomes triangles
void frame(const ScState &s, const ScCar *cars, const ScPed *peds, float t);
// rows [y0, y1) into col (big-endian RGB565, SCR_W wide), with z as scratch (same size)
void band(uint16_t *col, uint32_t *zb, int y0, int y1);
void detail(float d);              // 0.45..1: how far and how fine
int tris();
int dropped();
int capacity();
}
