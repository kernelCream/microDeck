#pragma once
#include "gfx.h"

namespace qui {
void draw_beep(Gfx &g, int x, int y, int mood, bool talking);   // mood: 0 normal, 1 sad, 2 happy
bool draw_bubble(Gfx &g, int x, int y, int w, int h, const char *text);
void skip_typing();
void draw_home(Gfx &g);
void draw_map(Gfx &g);
void draw_coach(Gfx &g);
void draw_done(Gfx &g);
int home_sel();
void home_move(int d);
}
