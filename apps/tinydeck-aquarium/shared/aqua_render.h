// The aquarium renderer, shared by both chips. A screen is a window into the tank (origin and pixels
// per unit); a frame is prepared once (positions, plant shapes, what is visible) and then drawn a band
// of rows at a time, so two cores can share the bands and DMA can send one while the next is drawn.
#pragma once
#include <stdint.h>
#include "aqua.h"
#include "aqua_scene.h"

struct AqView {
    int W, H;         // pixels
    float ox, oy;     // world position of the top-left pixel
    float sc;         // pixels per world unit
    bool top;         // the CYD (the surface is in view)
};

// what one plant looks like in this frame (screen pixels)
struct PPts { int16_t first, n; int16_t x0, y0, x1, y1; };

#define AQ_MAX_PTS 1700
#define AQ_MAX_DRAW 260

struct AqFrame {
    const Scene *sc;
    AqView v;
    const aq_state_t *st;
    float t;
    // plants
    float px[AQ_MAX_PTS], py[AQ_MAX_PTS];
    PPts pp[AQ_MAX_PLANTS];
    // the order things are drawn in (far first)
    struct D { uint8_t kind, z; int16_t i; int16_t y0, y1; } d[AQ_MAX_DRAW];
    int nd;
    // per-frame light
    float light;              // 0..1
    uint8_t lut_r[32], lut_g[64], lut_b[32];
    float cx_t, cy_t;         // caustic scroll
    uint8_t ray[1024];        // light shafts along the slanted coordinate (world units)
    int16_t floor_px[320];    // the sand's top in this window, per column (screen y)
    int16_t surf_px[320];     // the water surface, per column (screen y, top screen)
    int surf_min, surf_max;
    // particles, worked out once a frame (screen px)
    float pl_x[AQ_MAX_PLANKTON], pl_y[AQ_MAX_PLANKTON], pl_z[AQ_MAX_PLANKTON];
    float bu_x[AQ_BUBBLE_STREAMS * 40], bu_y[AQ_BUBBLE_STREAMS * 40], bu_r[AQ_BUBBLE_STREAMS * 40];
    int nbu;
};

struct AqCache {      // per screen, built when the scene changes
    AqView v;
    int bw, bh;               // the soft background, 1/4 size
    uint8_t *bg;              // bw*bh*3
};

// optional stage timing (set aq_clock_us to a microsecond clock to fill aq_stage_us: water, sand,
// plants, wood+stones, creatures, particles, surface, grading)
extern uint32_t (*aq_clock_us)();
extern volatile uint32_t aq_stage_us[8];

void aq_render_init();                                       // tables (once)
void aq_cache_build(AqCache &c, const Scene &s, const AqView &v);
void aq_prepare(AqFrame &f, const AqCache &c, const Scene &s, const aq_state_t &st, float t);
// draw rows y0..y1-1 into out (W pixels a row); swap = byte-swapped for SPI
void aq_band(const AqFrame &f, const AqCache &c, uint16_t *out, int y0, int y1, bool swap);
