// TinyDeck Keeper: the land and the sea floor, procedural and the same on both chips.
#pragma once
#include <stdint.h>

enum { IM_SEA, IM_SAND, IM_ROCK, IM_GRASS, IM_MEADOW, IM_EARTH, IM_FOREST, IM_SNOW, IM_COUNT };   // 3 bits

struct IslandSample {
    float ground;   // metres; below 0 is sea floor
    uint8_t mat;    // IM_*
};

void island_init();                                    // the noise table (16 KB), once
float island_noise(float x, float z);                  // smooth value noise 0..1, repeats every 128
float island_ground(float x, float z);                 // height of the land or sea floor (m)
void island_sample(float x, float z, float cell, IslandSample *s);
