// The Cardputer ADV's panel (ST7789V2, 240x135 landscape) on its own SPI bus: just what this
// firmware needs (the settings are M5GFX's board_M5CardputerADV, worked out by LovyanGFX).
#pragma once
#include <stdint.h>
namespace lcd {
void init();
void brightness(int pct);
// rows [y, y + h) of the full width, big-endian RGB565
void push(const uint16_t *be, int y, int h);
}
