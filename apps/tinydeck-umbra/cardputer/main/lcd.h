// The Cardputer ADV's panel (ST7789V2 240x135) through LovyanGFX, set up as M5GFX does it.
#pragma once
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
namespace lcd {
void init();
LGFX_Device &dev();
void lock();
void unlock();
void brightness(int pct);
}
