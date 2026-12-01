// The four places, built object by object from a seed with integer maths only, so the Cardputer and
// the CYD (different chips, different compilers' float habits) end up with exactly the same world.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "catalog.h"
#include "vmath.h"

#define MAXOBJ 1500
#define MAXPATH 120
#define MAXDEC 96

// mm; yaw in 1/256 turns; y: the height of its base; pitch/roll in degrees (a ramp leans);
// path: walker index + 1 (0 = still); on: what it sits on, + 1 (0 = the floor): if that goes, this falls
struct Obj { uint8_t type, yaw; uint16_t path; int32_t x, z; int16_t y; int8_t pitch, roll; uint16_t on; };
struct Path {                                                      // a walker's wander: a slow Lissajous around (cx, cz)
    int32_t cx, cz, rx, rz;                                        // mm
    uint16_t fa, fb, pa, pb;                                       // milli-radians a second; phases (65536 = a turn)
};
enum : uint8_t { D_RECT, D_DISC, D_RING };
struct Decal { uint8_t kind; uint32_t rgb; int32_t x0, z0, x1, z1; uint8_t mat; };   // a rect, or a disc/ring: centre x0,z0, radius x1 (ring: inner z1); mat: its pattern

enum : uint8_t { FL_TILES, FL_LAWN, FL_PAVING, FL_ISLAND };
struct LevelDef {
    const char *name, *blurb;
    float start_d, goal_d;     // metres
    int time_s;
    int32_t half;              // mm: the play area is [-half, half] square (FL_ISLAND: a disc of that radius)
    uint8_t floor;
    uint32_t floor_a, floor_b; // the floor's two colours
    uint32_t sky_top, sky_low, fog;
    uint32_t wall_rgb;         // the walls round the edge (0: none)
    int32_t wall_h;            // mm
    uint32_t core_a, core_b;   // the clump's own colours
    int32_t sx, sz;            // where the clump starts (mm)
    uint32_t seed;
    uint16_t music;            // which tune
    float grow;                // how much things swell the clump here
};
#define NLEVELS 4
extern const LevelDef LEVELS[NLEVELS];

struct World {
    int idx = -1;
    const LevelDef *L = nullptr;
    Obj obj[MAXOBJ];
    int n = 0;
    Path path[MAXPATH];
    int npath = 0;
    Decal dec[MAXDEC];
    int ndec = 0;
    void build(int level);
    // the object's box centre and yaw as placed (walkers: where they are at time t)
    V3 home_pos(int i, float t, float *yaw, float *speed = nullptr) const;
    // ... and its full turn (yaw, then the lean)
    Q4 home_q(int i, float yaw) const;
    bool inside(float x, float z, float margin) const;   // within the play area
};

void fmt_size(char *out, int n, float d);           // "12 cm 3 mm", "4 m 20 cm"
void world_scratch(void *p, size_t n);   // memory World::build may use for its scratch (else the heap)
