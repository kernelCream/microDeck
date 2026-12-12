// The CYD-C5 for TinyDeck Home: the board (cyd_c5_board.h, shared with the apps' C5 halves) under the
// names lgfx_cyd.h gives the classic CYD's (tft, touchXY, touch_begin, prefs ...).
#pragma once
#include "cyd_c5_board.h"
#define CYD_W C5_W
#define CYD_H C5_H
#define CYD_ROTATION C5_ROTATION
#define CYD_BOARD_NAME "CYD-C5 (NiceMCU C5 2.8 IPS)"
#define CYD_BACKLIGHT(pct) C5_BACKLIGHT(pct)
#define CYD_DOUBLE_FRAME 1   // bands sent by DMA while the next is drawn (gfx.h Screen::begin_double)
#define DISPLAY_HZ C5_DISPLAY_HZ

typedef LGFX_C5 LGFX;
static LGFX tft;
static uint32_t displayHz = DISPLAY_HZ;
static const char *displayCheckLog80 = "-", *displayCheckLog40 = "-";
static void pickDisplaySpeed() {}
static Preferences prefs;
static bool calOk;

static void touch_begin() { calOk = c5_touch_begin(); }
static bool touchXY(int *x, int *y) { return c5_touch_read(x, y); }
