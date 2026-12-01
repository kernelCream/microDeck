// TinyDeck Sky: the sky, drawn (on the CYD; the PC tests use the same code).
// A frame is prepared once (every star projected, lines, labels, the sky's colour on a coarse grid),
// then drawn a band of rows at a time so two cores can share the work and DMA can send as they go.
#pragma once
#include <stdint.h>
#include "sky.h"

#define SKW 320
#define SKH 240
#define SK_GW (SKW / 8 + 1)
#define SK_GH (SKH / 8 + 1)
#define SK_BAND 16
#define SK_NBANDS (SKH / SK_BAND)
#define SK_MAXVIS 2200
#define SK_MAXSEG 1500
#define SK_MAXLAB 110

struct VStar { int16_t x, y; uint8_t r16, a; uint16_t col; uint16_t idx; };   // r16: radius x16
struct Seg { int16_t x0, y0, x1, y1; uint16_t col; uint8_t a, dash; };
struct Lab { int16_t x, y; const char *txt; uint16_t col; uint8_t font, shadow; char buf[12]; };
struct VBody { int16_t x, y; float r; uint8_t id, illum; float lx, ly; bool vis; };
struct VDso { int16_t x, y; uint8_t r, kind; uint16_t idx; };

struct SkyFrame {
    sk_view_t v;
    V3 rt, up, fw;          // the view's basis in the horizon frame
    float scale;            // stereographic: pixels per unit
    float limmag, dayk, twil;
    V3 sun;
    // the sky's colour on a coarse grid (r, g, b; altitude x100 for the ground)
    uint8_t grid[SK_GH][SK_GW][3];
    int16_t galt[SK_GH][SK_GW];
    VStar st[SK_MAXVIS];
    int nst;
    uint16_t band_first[SK_NBANDS + 1];   // stars sorted by band
    Seg seg[SK_MAXSEG];
    int nseg;
    Lab lab[SK_MAXLAB];
    int nlab;
    VBody body[SB_COUNT];
    VDso dso[120];
    int ndso;
    int16_t sel_x, sel_y, sel_r;
    float t;
};

void sky_init();     // star directions etc. (once)
void sky_prepare(SkyFrame &f, const sk_view_t &v, float t);
void sky_band(const SkyFrame &f, uint16_t *out, int y0, int y1, bool swap);
// what is under (x, y): returns kind (SK_NONE if nothing near), sets id
int sky_pick(const SkyFrame &f, int x, int y, uint16_t *id);
// projection helpers (for the touch code)
bool sky_project(const SkyFrame &f, V3 h, float *x, float *y);
