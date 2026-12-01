// UMBRA's pixel renderer, shared by both chips: the CYD draws the Light world (160x120, shown 2x),
// the Cardputer the Shadow world (120x68, shown 2x), from the very same snapshot of the game.
#pragma once
#include <stdint.h>
#include "umbra.h"
#include "level.h"

#define RMAX_PART 200

struct Particle {
    float x, y, vx, vy;
    uint16_t col;
    uint8_t kind, life, max;
};

struct Render {
    int W = 0, H = 0;           // logical size
    int world = W_LIGHT;        // the world this screen shows
    uint16_t *fb = nullptr;     // W*H, RGB565
    const Level *lv = nullptr;
    uint8_t *tinfo = nullptr;   // per tile: open edges (1 up, 2 down, 4 left, 8 right) | depth << 4
    int tinfo_w = 0, tinfo_h = 0;
    int8_t rowshift[136];       // per logical row: x shift (ripples), applied when scaling
    uint8_t veil;               // this screen shows the world the player is not in: dim it
    uint8_t flash;              // 0..255 white flash
    float t = 0;                // seconds
    // camera (top-left, pixels) of the last frame
    int cx = 0, cy = 0;
    // local effects
    Particle part[RMAX_PART];
    int npart = 0;
    uint8_t last_fx_seq[UM_MAX_FX * 2];
    int nlast = 0;
    uint8_t chg_seen[32];       // bit per tile change already applied
    uint32_t rng = 0x9E3779B9;
    float amb_t = 0;
    int last_level = -1;
};

void render_init(Render &r, int W, int H, int world, uint16_t *fb);
// call after Level::load(): builds the per-tile caches
void render_level(Render &r, const Level *lv);
// draw one frame of the snapshot (also applies its tile changes to the level, and spawns its effects)
void render_frame(Render &r, const um_state_t &s, float dt, Level *lv_mut);
// scale logical rows to the panel: 2x, byte-swapped for SPI. out has room for (y1 - y0) rows of pw pixels.
void render_scale(const Render &r, uint16_t *out, int y0, int y1, int pw, bool swap);

// text, in the logical framebuffer
int text_width(const char *s, int scale = 1);
void draw_text(Render &r, int x, int y, const char *s, uint16_t col, int scale = 1, int shadow = 1);
