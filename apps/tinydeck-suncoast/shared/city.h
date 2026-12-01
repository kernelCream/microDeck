// SUNCOAST: the city, shared by both chips.
//
// A coastal city on a 64 m street grid, 2 km a side, made from tables and hashes: the same on the
// Cardputer (which drives and walks in it and draws the map) and the CYD (which draws it in 3D), so
// none of it ever crosses the link.
//
//   west        Palmetto Heights: houses, yards, palms
//   middle      Midtown: shops and offices, a few parks
//   east        Downtown towers on the bay; the port to the south of them
//   the bay     two causeways across it
//   the island  Coral Beach: art-deco hotels, Ocean Drive, the sand and the sea
//
// Axes: x east, y up, z north, metres. Headings: 0 = north (+z), 90 = east (+x).
#pragma once
#include <stdint.h>

namespace city {

constexpr int P = 64;            // block pitch (m): a road runs along every multiple of P
constexpr int NB = 32;           // blocks a side
constexpr float SIZE = P * NB;   // 2048 m
constexpr float ROAD_HW = 4.0f;  // half the road's width (two lanes of 3.5 m and gutters)
constexpr float CURB = 4.25f;    // the curb's outer edge
constexpr float WALK = 7.0f;     // the sidewalk's outer edge (the lot starts here)
constexpr float LANE = 1.75f;    // a lane's centre from the road's centre (traffic keeps right)
constexpr float WATER_Y = -2.6f; // the water's floor, below the seawall

enum Block : uint8_t { B_WATER, B_RES, B_MID, B_DOWN, B_PORT, B_PARK, B_DECO, B_BEACH, B_COUNT };
enum Mat : uint8_t { M_WATER, M_ROAD, M_CURB, M_WALK, M_GRASS, M_SAND, M_PLAZA, M_LOT, M_BRIDGE };
enum Style : uint8_t { ST_HOUSE, ST_SHOP, ST_OFFICE, ST_TOWER, ST_DECO, ST_HOTEL, ST_WAREHOUSE, ST_CONTAINER, ST_WALL };
enum Prop : uint8_t { PR_PALM, PR_TREE, PR_LAMP, PR_BENCH };

// a building (or anything box-shaped that stands on a lot): an axis-aligned box from the ground up
struct Bld {
    float x0, z0, x1, z1, h;
    float y0;                  // where it starts (0, or on top of what it stands on)
    uint8_t style, col, trim, roof;   // palette indices (render.cpp / minimap)
};
struct PropI { float x, z; uint8_t kind; uint8_t seed; float size; };

constexpr int MAX_BLD = 28, MAX_PROP = 24;

void init();                                   // the tables (both chips, at start)
uint8_t block(int bx, int bz);                 // B_*, water outside the map
bool street(int bx, int bz);                   // a block with streets round it
// the road segments: along z = j*P from x = i*P to (i+1)*P, and along x = i*P from z = j*P to (j+1)*P
bool road_h(int j, int i);
bool road_v(int i, int j);
bool causeway_h(int j, int i);                 // that stretch crosses water

// the ground: its material and height (the water's floor, the seawall), and for roads how far from
// the centre line (d) - everything else on the ground is drawn from that
uint8_t mat_at(float x, float z, float *road_d = nullptr);
float height_at(float x, float z);

int buildings(int bx, int bz, Bld *out);       // up to MAX_BLD (the causeway walls too)
int props(int bx, int bz, PropI *out);         // palms, trees, lamps: up to MAX_PROP

// for the map and the title cards
const char *district(float x, float z);
uint32_t hash(uint32_t a, uint32_t b, uint32_t c = 0);

// the palettes (0xRRGGBB): walls by style, trims, roofs, cars
extern const uint32_t WALL_COL[24], TRIM_COL[6], ROOF_COL[6], CAR_COL[12];

// a free spot on a road, for traffic: the lane centre near (x, z) heading dir (0 N, 1 E, 2 S, 3 W)
struct LanePos { float x, z; int dir; int ni, nj; };   // ni/nj: the node it is heading to
bool lane_near(float x, float z, uint32_t seed, LanePos *out);

}  // namespace city
