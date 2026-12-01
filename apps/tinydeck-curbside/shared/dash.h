// CURBSIDE, the Cardputer's screen (240 x 135): the levels and the cars to choose from; while you
// drive, the car's own parking camera (a bird's-eye view round the car, which always points up, with
// the sensors' warnings and, in reverse, the guide lines bending with the wheel) beside the clock, the
// gear, the steering wheel and the speed; then how it went. Draws into a framebuffer (big-endian
// RGB565), so the PC tests draw the same screens.
#pragma once
#include <stdint.h>
#include "game.h"

namespace dash {
constexpr int W = 240, H = 135;

enum Mode { MODE_MENU, MODE_PLAY, MODE_RESULT };

struct Progress {
    uint8_t stars[cb::NLEVELS];
    uint16_t best_cs[cb::NLEVELS];   // best time, centiseconds (0: none)
    uint8_t best_acc[cb::NLEVELS];
    int total() const;
    bool open(int level) const;      // playable
    int need(int level) const;       // stars still needed to open it (0: open)
};

struct View {
    int mode;
    const cb::Game *g;
    const Progress *pr;
    int sel;                 // the level picked in the menu
    int car;                 // the car picked
    bool new_best;
    int volume;              // 0..10
    bool beeps;              // parking sensor beeps on
    const char *toast;       // a word for a moment (volume...), or null
    int cyd_fps;             // -1: the CYD isn't there
    float t;                 // seconds, for the blinking
};

void init();                         // the car icons
void draw(uint16_t *fb, const View &v);
}
