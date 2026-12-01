// Drawing a board (and the CYD's bar), band by band, RGB565.
#pragma once
#include "world.h"

struct Particle { float x, y, vx, vy, life, max; uint32_t col; uint8_t board, kind; };
#define MAXPART 96
struct Scene {
    const World *w;
    TlState s;
    float t;                      // seconds, for animation
    Particle part[MAXPART];
    int npart;
    uint32_t best_ms;             // for the bar
    void spawn(int kind, int board, float x, float y, int strength);
    void step(float dt);
};
// rows [y0, y1) of a screen W pixels wide whose board starts at board_y0
void render_board(const Scene &sc, int board, uint16_t *out, int W, int y0, int y1, int board_y0, bool swap);
// the CYD's bar (rows 0..15) into the same kind of band
void render_bar(const Scene &sc, uint16_t *out, int y0, int y1, bool swap);
// big words over the picture (title, countdown, results): drawn into a band
void render_banner(const Scene &sc, uint16_t *out, int W, int H, int y0, int y1, bool swap);

// for the Cardputer's menus: words and panels on a whole framebuffer (RGB565, not swapped)
int ui_width(const char *s, int font, int scale = 1);
void ui_text(uint16_t *fb, int W, int H, int x, int y, const char *s, uint32_t rgb, int font, int scale = 1, bool outline = false);
void ui_dim(uint16_t *fb, int W, int H, int x, int y, int w, int h, int k);     // k 0..256: darker
void ui_fill(uint16_t *fb, int W, int H, int x, int y, int w, int h, uint32_t rgb);
void ui_star(uint16_t *fb, int W, int H, int cx, int cy, int r, bool lit);
