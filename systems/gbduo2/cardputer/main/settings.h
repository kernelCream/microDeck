#pragma once
#include <stdint.h>

enum Scale : uint8_t { SC_SMOOTH, SC_SHARP, SC_CROP, SC_STRETCH, SC_COUNT };

struct Settings {
    uint32_t version;
    uint8_t scale;
    uint8_t palette;      // DMG games: 0 = auto (Game Boy Color style), then palettes.cpp's list
    uint8_t volume;       // 0..10
    uint8_t lcd_bright;   // 10..100
    uint8_t cyd_bright;   // 10..100
    uint8_t cyd_rot;      // 0 = normal, 1 = turned 180
    uint8_t frameskip;    // 0 = auto, 1 = never
    uint8_t cyd_on;       // use the second screen when found
    uint8_t cal_ok;
    int32_t cal[6];       // touch: x = (c0*rx + c1*ry + c2) >> 16, y = (c3*rx + c4*ry + c5) >> 16
    char last_rom[160];
};

extern Settings g_set;
void settings_load();
void settings_save();
