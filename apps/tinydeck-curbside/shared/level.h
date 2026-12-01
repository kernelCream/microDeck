// CURBSIDE: the cars, and the levels. A level is built by code (levels.cpp) on both chips the same way:
// what the CYD draws (prims, in order), what the physics hits (shapes), the cones, the bay to park in
// and where the car starts. Nothing about a level crosses the link but its number.
#pragma once
#include "geom.h"

namespace cb {

// ---------------------------------------------------------------- the cars
enum Model : uint8_t { M_HATCH, M_SEDAN, M_SUV, M_COUPE, M_VAN, M_PICKUP, M_COUNT };
enum Drive : uint8_t { D_FWD, D_RWD, D_AWD };
struct CarSpec {
    const char *name, *kind;
    uint8_t model, drive;
    float hl, hw;               // half its length and width (m)
    float wb, ax;               // wheelbase; where the middle of the axles is, ahead of the body's middle
    float track, lock;          // track width; front wheel lock (rad)
    float mass, power, fmax;    // kg, W, the most force the tyres are asked for at low speed (N)
    uint32_t paint;             // its colour
    uint8_t stars;              // stars needed to drive it
};
constexpr int NPLAYER = 4;
extern const CarSpec PLAYER[NPLAYER];
extern const float MODEL_HL[M_COUNT], MODEL_HW[M_COUNT];

// ---------------------------------------------------------------- what a level is made of
enum PrimKind : uint8_t {
    P_AREA,      // a rotated (rounded) rectangle of ground: mat
    P_LINE,      // paint: (x, y)-(x2, y2), width w, dashes hx on / hy off (0: solid)
    P_ARROW,     // a painted arrow at (x, y) pointing a, length hx
    P_CAR,       // a parked car: model, colour
    P_WALL,      // concrete (solid)
    P_PILLAR,    // a column with hazard corners (solid)
    P_CURB,      // a kerb: stops wheels, not bodies (touching it costs a star)
    P_HEDGE,     // a clipped hedge (solid)
    P_TREE,      // trunk r (solid), crown hx
    P_BUSH,      // a round shrub on a lawn (behind a kerb: not hit)
    P_POST,      // a bollard / lamp post, radius r (solid)
    P_STAIN,     // an oil stain
    P_DRAIN,     // a drain / manhole cover
    P_BIN,       // a wheelie bin (solid)
};
enum Mat : uint8_t { MAT_ASPHALT, MAT_GRASS, MAT_PAVE, MAT_CONCRETE, MAT_ROOF, MAT_HATCH, MAT_LIGHT, MAT_DARK, MAT_GRAVEL, MAT_COUNT };
struct Prim {
    uint8_t kind, mat, model, flags;
    float x, y, a, hx, hy, r;   // centre, angle, half sizes, rounding
    float x2, y2, w;            // a line's other end and width
    uint32_t rgb;
};

enum What : uint8_t { W_CAR, W_WALL, W_PILLAR, W_HEDGE, W_TREE, W_POST, W_CURB, W_BIN, W_EDGE };
enum ShapeType : uint8_t { SH_BOX, SH_CIRCLE };
struct Shape {
    uint8_t type, what;
    Frame f;
    float hx, hy, r;            // box half sizes and corner cut; a circle's radius in r
    float br;                   // bounding radius
};

// where to park: a rectangle whose angle a points into it (from its open end to its back)
enum Need : uint8_t { NEED_FWD, NEED_REV, NEED_ALONG, NEED_ANY };   // nose first, tail first, either way along it, anyhow
struct Bay {
    float x, y, a, hl, hw;
    uint8_t need;
};

struct ConeInit { float x, y; };

constexpr int MAXPRIM = 200, MAXSHAPE = 96, MAXCONE = 16;
enum Theme : uint8_t { T_DAY, T_GARAGE, T_EVENING };
struct Level {
    const char *name, *hint;
    uint8_t theme;
    uint32_t ground;            // the asphalt (or floor) colour
    Prim p[MAXPRIM];
    int np;
    Shape s[MAXSHAPE];
    int ns;
    ConeInit cone[MAXCONE];
    int ncone;
    Bay bay;
    float sx, sy, sa;           // the car's start
    float par;                  // seconds, for the third star (from tools/host/solve)
};

constexpr int NLEVELS = 20;
// builds level i (0-based) for the car `car` (a few gaps are measured from its length)
void build_level(int i, int car, Level &L);
const char *level_name(int i);

}  // namespace cb
