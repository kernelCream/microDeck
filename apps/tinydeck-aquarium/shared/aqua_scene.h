// The tank's furniture and the things both chips work out for themselves from the clock: plant sway,
// bubble streams, plankton. Built the same on both chips from the scene seed and the screen gap/offset.
#pragma once
#include <stdint.h>
#include "aqua.h"

enum PlantKind : uint8_t { PK_VALLIS, PK_CABOMBA, PK_LUDWIGIA, PK_FERN, PK_SAG, PK_FROGBIT, PK_MOSS, PK_ROTALA };

struct Plant {
    uint8_t kind;
    uint8_t z;            // 0 near .. 255 far
    float x, y;           // root (floor) or float point (frogbit) or base (fern on wood)
    float height;         // how far it reaches (units)
    float lean;           // radians, + leans right
    float width;          // leaf width (units)
    float phase;          // sway phase
    uint32_t seed;
};

struct Rock { float x, y, w, h; uint8_t z; uint32_t seed; float px[10], py[10]; int n; };
struct Branch { float x[6], y[6], w[6]; int n; uint8_t z; };

#define AQ_MAX_PLANTS 120
#define AQ_MAX_ROCKS 6
#define AQ_MAX_BRANCH 5
#define AQ_MAX_PLANKTON 70
#define AQ_BUBBLE_STREAMS 2

struct Scene {
    uint32_t seed;
    int gap, off;
    int bot_x, bot_y;     // the Cardputer window's top-left
    Plant plants[AQ_MAX_PLANTS];
    int nplants;
    Rock rocks[AQ_MAX_ROCKS];
    int nrocks;
    Branch wood[AQ_MAX_BRANCH];
    int nwood;
    float stone_x[AQ_BUBBLE_STREAMS];   // air stones (bubble streams)
};

void aq_scene_build(Scene &s, uint32_t seed, int gap, int off);

// a plant's shape right now: points root -> tip (world units), n points; returns n
int aq_plant_points(const Plant &p, float t, float *xs, float *ys, int max);

// bubble i of stream k at time t: false if not alive. r = radius (units)
bool aq_bubble(const Scene &s, int k, int i, float t, float *x, float *y, float *r);
int aq_bubbles_per_stream();
// plankton speck i at time t (deterministic drift and hops). z 0..1
void aq_plankton(const Scene &s, int i, float t, float *x, float *y, float *z);

// a fast sine/cosine (table, ~0.3% error): libm's cost microseconds on the CYD
extern float AQ_SIN_T[1024];
void aq_trig_init();
static inline float aq_sin(float a) { return AQ_SIN_T[(int)(a * 162.97466f + 1024.0f * 1024.0f) & 1023]; }
static inline float aq_cos(float a) { return aq_sin(a + 1.5707963f); }

static inline uint32_t aq_hash(uint32_t a, uint32_t b)
{
    uint32_t h = a * 374761393u + b * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static inline float aq_rnd(uint32_t a, uint32_t b) { return (aq_hash(a, b) & 0xFFFFFF) / 16777216.0f; }
