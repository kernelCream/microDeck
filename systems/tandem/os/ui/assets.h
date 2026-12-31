// Made by tools/mkassets.py. Do not edit.
#pragma once
#include <stdint.h>

struct Glyph { uint32_t off; uint8_t w, h; int8_t x, y; uint8_t adv; };   // 4-bit alpha, rows packed end to end
struct Font { const uint16_t *cps; const Glyph *g; const uint8_t *bits; uint16_t n; uint8_t h, asc; };   // h: line height
extern const Font F10;
extern const Font F12;
extern const Font F12B;
extern const Font F12I;
extern const Font F16;
extern const Font F20;
extern const Font F34;
extern const Font F48;
extern const Font F72;
extern const uint8_t NOISE[64 * 64];   // blue noise, 0..255: gradients are dithered with it (art/noise.py)

enum Icon : uint8_t { I_NONE, I_TERMINAL, I_FILES, I_EDITOR, I_SETTINGS, I_MONITOR, I_SCAN, I_PACKETS, I_GPS, I_GROOVE, I_HELP, I_KEYS, I_WIFI0, I_WIFI1, I_WIFI2, I_WIFI3, I_WIFI_OFF, I_VOLUME, I_MUTE, I_SUN, I_MOON, I_BELL, I_POWER, I_LOCK, I_SEARCH, I_CLOSE, I_CHECK, I_LEFT, I_RIGHT, I_UP, I_DOWN, I_PLUS, I_MINUS, I_TRASH, I_COPY, I_CUT, I_PASTE, I_REFRESH, I_PLAY, I_STOP, I_RECORD, I_PAUSE, I_FILE, I_TEXT, I_IMAGE, I_MUSIC, I_ARCHIVE, I_CHIP, I_CARD, I_GLOBE, I_DEVICE, I_PHONE, I_ROUTER, I_SHIELD, I_KEY, I_INFO, I_WARNING, I_CLOCK, I_MENU, I_MORE, I_MAX, I_RESTORE, I_HOME, I_DOWNLOAD, I_EYE, I_FILTER, I_SAVE, I_STAR, I_DICE, I_USER, I_APPS, I_BOLT, I_SAT, I_COMPASS, I_CAMERA, I_LINK, I_EDIT, I_FLAG, I_MAP, I_LOCATE, I_TRAIL, I_TENT, I_DOCK, I_CAR, I_MEDAL, I_TREE, I_SNOW, I_LEVEL, I_ACADEMY, I_BOOK, I_FLASK, I_PILLAR, I_SIGMA, I_SPEECH, I_SPARK, I_SEND, I_XRAY, I_COUNT };
extern const uint8_t ICON16[I_COUNT][128], ICON24[I_COUNT][288], ICON32[I_COUNT][512];   // 4-bit alpha
extern const char *const ICON_NAMES[I_COUNT];
