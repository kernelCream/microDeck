// The lower screen: the flippers and the bottom of the table, drawn only where something changed.
#pragma once
#include <stdint.h>
#include "pinball.h"

namespace lower {
struct View {
    float bx[PB_MAXBALLS], by[PB_MAXBALLS];   // world units
    float bvx[PB_MAXBALLS], bvy[PB_MAXBALLS]; // units a second (for the motion trail)
    uint8_t bon[PB_MAXBALLS];
    float fa[2];                              // flipper angles (radians)
    uint8_t lamp[LAMP_COUNT];
    uint8_t gi;                               // 0..15
    float ox, oy;                             // where this screen sits in the world
    uint8_t cal;                              // the screen-fitting pattern
    uint8_t pad[3];
};
void init();
int frame(const View &v);       // the changes since the last frame: returns pixels sent
void redraw();                  // everything, next frame
void text(const char *line1, const char *line2);   // a message box over the table (nullptr: none)
}
