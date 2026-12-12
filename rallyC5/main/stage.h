// TinyDeck Rally: the stages, shared by both chips.
//
// A stage is made from its seed: a road (a smooth spline, 3 to 6 km), its height profile with crests
// and jumps, the land around it, the surface under every point, the trees, poles and rocks beside the
// road, and the co-driver's pace notes. Both chips build the same stage from the same seed, so no
// terrain ever crosses the wire: the Cardputer drives on it, the CYD draws it.
//
// World axes: x east, y up, z north, metres. Headings: 0 = north (+z), 90 = east (+x).
#pragma once
#include <stdint.h>

enum Theme : uint8_t { TH_FOREST, TH_SNOW, TH_DESERT, TH_TARMAC, TH_COUNT };
enum Surface : uint8_t { SF_GRAVEL, SF_TARMAC, SF_SNOW, SF_DIRT, SF_GRASS, SF_SAND, SF_ROCK, SF_ICE, SF_COUNT };

struct StageDef {
    const char *name;     // "Lakeside Forest"
    const char *country;
    uint8_t theme;
    uint32_t seed;
    float length;         // target length (m)
    uint8_t twist;        // 0 flowing .. 3 tight and technical
    float medal[4];       // bronze, silver, gold, platinum times (s), from a clean bot run
};
extern const StageDef STAGES[];
extern const int NSTAGES;

struct RoadPt { float x, z, h, bank; };   // every ROAD_STEP metres along the road
constexpr float ROAD_STEP = 4.0f;

// The road beside a point: where you are along it and across it.
struct RoadHit {
    bool near;     // within ROAD_REACH of the centre line
    float s;       // distance along the road (m)
    float d;       // signed distance from the centre line (m, + = right of the direction of travel)
    float h;       // the road's height there (m)
    float bank;    // its banking (rad, + leans right)
    float hx, hz;  // unit direction of travel
};
constexpr float ROAD_REACH = 34.0f;

struct GroundSample {
    float h;           // terrain height
    uint8_t surf;      // Surface
    float road_d;      // |distance from the road's centre| (m), 99 when far
    float shade;       // 0.5 .. 1.2: the light on the slope
};

// Something beside the road: drawn by the CYD, hit by the car.
enum ObjKind : uint8_t { OB_NONE, OB_PINE, OB_BIRCH, OB_POLE, OB_ROCK, OB_BALE, OB_CACTUS, OB_SNOWPINE, OB_ARCH };
struct Obj { float x, z, y; uint8_t kind; float size; float r; };   // r: collision radius (0: no collision)

enum NoteFlags : uint8_t { NF_LONG = 1, NF_TIGHTENS = 2, NF_OPENS = 4, NF_CREST = 8, NF_JUMP = 16, NF_DONTCUT = 32, NF_CAUTION = 64, NF_FINISH = 128 };
struct PaceNote {
    float s;          // where it starts (m along the road)
    int8_t dir;       // -1 left, +1 right, 0 straight/crest only
    uint8_t grade;    // 1 (tightest) .. 6 (fastest), 0 = hairpin, 7 = straight / crest note
    uint8_t flags;
    float len;        // how long the corner lasts (m)
};

struct Stage {
    const StageDef *def = nullptr;
    int theme = 0;
    float half_w = 3.6f;          // half the road's width
    int n = 0;                    // road points
    RoadPt *pt = nullptr;
    int16_t *pq = nullptr;        // the road points in quarter metres (x, z): a cheap reach test
    float length = 0;
    float start_s = 30, finish_s = 0;
    int test_surface = -1;        // host tests: >= 0 makes the world a flat pad of that surface
    float split_s[2] = {0, 0};
    int nnotes = 0;
    PaceNote *notes = nullptr;
    float minx, minz, maxx, maxz; // the road's bounding box
    // the grid of road segments for nearest-point queries
    int gw = 0, gh = 0;
    float gx0 = 0, gz0 = 0;
    uint16_t *gstart = nullptr;
    uint16_t *glist = nullptr;

    bool build(int index);        // builds stage STAGES[index]; false: out of memory
    void release();
    bool road(float x, float z, RoadHit *r) const;
    bool road2(float x, float z, RoadHit *r, RoadHit *other) const;   // also the nearest other stretch (switchbacks)
    bool road_old(float x, float z, RoadHit *r) const;
    float ground(float x, float z) const;                 // the land's height
    void sample(float x, float z, GroundSample *g) const; // height, surface, road distance, light
    float natural(float x, float z) const;               // the land before the road was cut in
    RoadPt at(float s) const;                            // a point on the road, interpolated
    float heading_at(float s) const;                     // degrees
    // the objects of one 8 m cell (at most 2); returns how many
    int objects(int cx, int cz, Obj *out) const;
};

constexpr float OBJ_CELL = 8.0f;

extern Stage g_stage;
void stage_noise_init();                 // the noise table; once at boot
float stage_noise(float x, float z);     // smooth value noise 0..1, repeats every 128 units
const char *surface_name(int s);
const char *theme_name(int t);
