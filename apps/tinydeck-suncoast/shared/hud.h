// SUNCOAST, the Cardputer's screen (240 x 135): the map of the city round you, turning with you, the
// cars and the people on it; where you are, the time, your speed, what you can do. Draws into a
// framebuffer (big-endian RGB565), so the PC tests draw the same screen.
#pragma once
#include <stdint.h>

namespace hud {
constexpr int W = 240, H = 135;
void init();
void draw(uint16_t *fb, int cyd_fps);   // reads sim::W
extern int g_cyd_build, g_cyd_frame, g_cyd_detail, g_cyd_tris;   // the CYD's timings (ms), detail %, triangles
}
