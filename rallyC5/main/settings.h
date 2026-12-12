// This board's own settings (the game's are in game::S): kept in NVS next to them.
#pragma once
#include <stdint.h>

struct C5Settings {
    uint8_t version;
    uint8_t flip;        // the screen turned 180 degrees
    uint8_t sound;
    uint8_t tilt_axis;   // 0: the sensor's x axis runs across the screen, 1: its y axis
};
extern C5Settings cfg;
void cfg_load();
void cfg_save();
