// The apps' icons in colour, and the wallpapers. The data is art.cpp, made by tools/mkart.py; drawing them is tile.cpp, wall.cpp.
#pragma once
#include "assets.h"
struct AppArt { Icon icon; const uint16_t *px[4]; const uint8_t *alpha[4]; };   // 40, 32, 24 and 18 pixels; alpha: 4 bits each
extern const AppArt ART[];
extern const int ART_N;
struct Picture { const char *name; const uint8_t *jpg; uint32_t size; const uint16_t *small; };   // 320 x 240; small: 66 x 50
extern const Picture PICTURES[];
extern const int PICTURE_N;
constexpr int SMALL_W = 66, SMALL_H = 50;
