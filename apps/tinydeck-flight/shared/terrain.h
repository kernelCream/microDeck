// TinyDeck Flight: the land, shared by both chips. The CYD draws it (voxel terrain); the Cardputer's
// flight model stands the wheels on it and crashes you into it. Fully procedural and deterministic,
// so both chips agree on every hill without sending any of it over the wire.
//
// The world: a green valley (both airports, the lake, a winding river, farms, a city with a
// downtown of towers, roads, a highway) ringed by mountains with forests, rock and snow, and a
// ridge of hills just south of TinyDeck Intl. Airports and water are at 0 m.
#pragma once
#include <stdint.h>

enum {
    TM_FIELD0 = 0,   // 0..9: crop fields of different colours
    TM_GRASS = 10, TM_MEADOW, TM_FOREST, TM_FOREST2, TM_ROCK, TM_SNOW, TM_SAND, TM_WATER,
    TM_ROAD, TM_HIGHWAY, TM_URBAN, TM_RUNWAY, TM_TAXI, TM_APRON,
    TM_BUILDING = 24,   // 24..31: building styles (glass, concrete, dark glass, brick, steel, white, house, hangar)
    TM_COUNT = 32
};
static inline bool tm_building(int m) { return m >= TM_BUILDING; }
static inline bool tm_natural(int m) { return m <= TM_FOREST2; }

struct TerrainSample {
    float ground;   // the land (m)
    float top;      // what is on it: the roof, the tree tops (m)
    uint8_t mat;    // TM_*
};

void terrain_init();                                     // builds the noise table (16 KB); call once
float tn_noise(float x, float z);                        // smooth value noise 0..1 (repeats every 128)
float terrain_ground(float x, float z);                  // height of the land (m)
void terrain_sample(float x, float z, float cell, TerrainSample *s);   // what a map cell of this size shows
float terrain_surface(float x, float z, uint8_t *mat);   // land + buildings + trees: what you can hit
float terrain_river_z(float x);                          // the river's centre line (it runs east-west)
float terrain_highway_x(float z);                        // the highway's centre line (it runs north-south)

// bridges: where north-south roads and the highway cross the river
struct TerrainBridge { float x, z, len, width; };
int terrain_bridges(TerrainBridge *out, int max);
