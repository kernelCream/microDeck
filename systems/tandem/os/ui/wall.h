// The wallpapers: pictures of our own (tools/mkart.py), and one worked out from the accent. The same by day and by night;
// what "glass" shows of them is light or dark.
#pragma once
#include "gfx.h"

namespace wall {
int count();
const char *name(int i);
void paint(int kind, bool dark, uint32_t accent);   // only does the work when something changed
const Color *sharp();                               // 320 x 240
const Color *soft();                                // the same, blurred and toned: what "glass" shows
void little(Gfx &g, Rect r, int kind, uint32_t accent);   // 66 x 50, to choose from; call it from one thread only
}
