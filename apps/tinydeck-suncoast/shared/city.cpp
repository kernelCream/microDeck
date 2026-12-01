// SUNCOAST: the city. See city.h.
#include "city.h"
#include <math.h>
#include <string.h>

namespace city {

const uint32_t WALL_COL[24] = {
    0xF2A7B8, 0x9FE0C8, 0xF6C79A, 0xC9B4E8, 0x9ED3F0, 0xF4E39A,   // 0-5   deco pastels
    0xEDE0C4, 0xE7B48A, 0xF2EFE8, 0xB8CDA8,                       // 6-9   house stucco
    0xBDB8AE, 0xD8C6A2, 0x9DA3A8, 0xB0705A,                       // 10-13 offices
    0x4A8FA8, 0x3E6E9E, 0x5AA096, 0x8A7A62,                       // 14-17 tower glass
    0x8C8F92, 0xA88A6A,                                           // 18-19 warehouses
    0xB8412F, 0x2F5FA0, 0x3F8A52, 0xD9822B,                       // 20-23 containers
};
const uint32_t TRIM_COL[6] = {0xFFFFFF, 0xF4ECD8, 0x3FB8B0, 0xF07AA0, 0x8E8E8E, 0x404850};
const uint32_t ROOF_COL[6] = {0xC2643E, 0xC8C8C8, 0x6A6A6A, 0x9A948A, 0x5A8A8A, 0xEDEDED};
const uint32_t CAR_COL[12] = {0xF2F2F0, 0x22252A, 0xC8283A, 0x2BB3B0, 0xF26FA3, 0xF2C230,
                              0xAAB0B6, 0x22406E, 0xE8742A, 0x9BD13C, 0x7A1F2E, 0x6FB4E8};

namespace {
uint8_t s_blk[NB][NB];               // [bz][bx]
uint8_t s_rh[NB + 1][NB], s_rv[NB + 1][NB];   // road_h[j][i], road_v[i][j]
bool s_init;
const int CAUSE_J[2] = {8, 20};      // the causeways run along these grid lines

inline bool cause(int j, int i) { return (j == CAUSE_J[0] || j == CAUSE_J[1]) && i >= 18 && i <= 20; }
}  // namespace

uint32_t hash(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return h;
}

void init()
{
    if (s_init) return;
    s_init = true;
    memset(s_blk, B_WATER, sizeof s_blk);
    // the mainland, with a ragged west and south coast
    for (int bz = 2; bz <= 28; bz++)
        for (int bx = 1; bx <= 17; bx++) {
            bool in = true;
            if (bz == 2 && bx < 9) in = false;                       // the south tip
            if (bz == 3 && bx < 5) in = false;
            if (bz == 28 && (bx < 3 || bx > 14)) in = false;          // the north edge
            if (bx == 1 && (hash(bz, 7) & 3) == 0) in = false;        // inlets on the west coast
            if (!in) continue;
            uint8_t t = B_MID;
            if (bx <= 7) t = B_RES;
            if (bx >= 13 && bz >= 11 && bz <= 17) t = B_DOWN;
            if (bx >= 12 && bz <= 6) t = B_PORT;
            s_blk[bz][bx] = t;
        }
    // parks
    const int PARKS[][2] = {{10, 14}, {11, 22}, {17, 18}, {17, 19}, {5, 9}, {4, 22}, {8, 5}};
    for (auto &p : PARKS) s_blk[p[1]][p[0]] = B_PARK;
    // the island and its beach
    for (int bz = 4; bz <= 26; bz++) {
        for (int bx = 21; bx <= 23; bx++) s_blk[bz][bx] = B_DECO;
        s_blk[bz][24] = B_BEACH;
    }
    s_blk[15][22] = B_PARK;
    // the roads: a grid line is a road wherever a block with streets lies beside it (and the causeways)
    for (int j = 0; j <= NB; j++)
        for (int i = 0; i < NB; i++) {
            s_rh[j][i] = (street(i, j - 1) || street(i, j) || cause(j, i)) ? 1 : 0;
        }
    for (int i = 0; i <= NB; i++)
        for (int j = 0; j < NB; j++) s_rv[i][j] = (street(i - 1, j) || street(i, j)) ? 1 : 0;
}

uint8_t block(int bx, int bz)
{
    if ((unsigned)bx >= (unsigned)NB || (unsigned)bz >= (unsigned)NB) return B_WATER;
    return s_blk[bz][bx];
}
bool street(int bx, int bz)
{
    uint8_t b = block(bx, bz);
    return b != B_WATER && b != B_BEACH;
}
bool road_h(int j, int i) { return (unsigned)j <= (unsigned)NB && (unsigned)i < (unsigned)NB && s_rh[j][i]; }
bool road_v(int i, int j) { return (unsigned)i <= (unsigned)NB && (unsigned)j < (unsigned)NB && s_rv[i][j]; }
bool causeway_h(int j, int i) { return cause(j, i); }

uint8_t mat_at(float x, float z, float *road_d)
{
    if (road_d) *road_d = 99;
    if (x < 0 || z < 0 || x >= SIZE || z >= SIZE) return M_WATER;
    int bx = (int)(x / P), bz = (int)(z / P);
    float lx = x - bx * P, lz = z - bz * P;
    // the nearest grid lines and whether roads run along them here
    int iv = lx < P * 0.5f ? bx : bx + 1;
    int jh = lz < P * 0.5f ? bz : bz + 1;
    float dv = lx < P * 0.5f ? lx : P - lx, dh = lz < P * 0.5f ? lz : P - lz;
    bool rv = road_v(iv, bz), rh = road_h(jh, bx);
    float d = 99;
    if (rv) d = dv;
    if (rh && dh < d) d = dh;
    if (d < WALK) {
        if (road_d) *road_d = d;
        bool over_water = rh && dh <= d && cause(jh, bx) && block(bx, bz) == B_WATER;
        if (d < ROAD_HW) return over_water ? M_BRIDGE : M_ROAD;
        if (over_water) return d < ROAD_HW + 1.2f ? M_CURB : M_WATER;   // the causeway's parapet, then the bay
        return d < CURB ? M_CURB : M_WALK;
    }
    switch (block(bx, bz)) {
        case B_WATER: return M_WATER;
        case B_BEACH: return (x - bx * P) < 10 ? M_WALK : (x - bx * P) < 52 ? M_SAND : M_WATER;   // the promenade, the sand, the surf
        case B_RES: case B_PARK: return M_GRASS;
        case B_PORT: return M_LOT;
        case B_DOWN: return M_PLAZA;
        case B_DECO: return M_WALK;
        default: return (hash(bx, bz, 3) & 3) == 0 ? M_LOT : M_PLAZA;
    }
}

float height_at(float x, float z)
{
    uint8_t m = mat_at(x, z);
    return m == M_WATER ? WATER_Y : 0;
}

// ---------------------------------------------------------------- what stands on a block
namespace {
struct Rng {
    uint32_t s;
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float f() { return (next() & 0xFFFFFF) / 16777216.0f; }
    float range(float a, float b) { return a + (b - a) * f(); }
    int pick(int n) { return (int)(next() % (uint32_t)n); }
};
// the lot: what the sidewalks leave of the block
constexpr float L0 = WALK + 0.5f, L1 = P - WALK - 0.5f;
}  // namespace

int buildings(int bx, int bz, Bld *out)
{
    int n = 0;
    uint8_t b = block(bx, bz);
    Rng r{hash(bx, bz, 11) | 1};
    float ox = bx * (float)P, oz = bz * (float)P;
    auto add = [&](float x0, float z0, float x1, float z1, float h, uint8_t st, uint8_t col, uint8_t trim, uint8_t roof, float y0 = 0) {
        if (n >= MAX_BLD) return;
        out[n++] = {ox + x0, oz + z0, ox + x1, oz + z1, h, y0, st, col, trim, roof};
    };
    switch (b) {
        case B_DOWN: {
            int kind = r.pick(3);
            uint8_t glass = (uint8_t)(14 + r.pick(4));
            if (kind == 0) {          // one tall tower on a plaza
                float s = r.range(30, 38), c = P * 0.5f;
                add(c - s / 2, c - s / 2, c + s / 2, c + s / 2, r.range(90, 160), ST_TOWER, glass, 5, 2);
            } else if (kind == 1) {   // two towers
                add(L0 + 1, L0 + 2, P * 0.5f - 2, L1 - 2, r.range(50, 110), ST_TOWER, glass, 5, 2);
                add(P * 0.5f + 2, L0 + 6, L1 - 1, L1 - 6, r.range(40, 95), ST_TOWER, (uint8_t)(14 + r.pick(4)), 5, 3);
            } else {                  // a tower on a podium
                add(L0, L0, L1, L1, r.range(8, 13), ST_OFFICE, (uint8_t)(10 + r.pick(3)), 1, 3);
                float ph = out[n - 1].h, s = r.range(22, 30), c = P * 0.5f + r.range(-4, 4);
                add(c - s / 2, c - s / 2, c + s / 2, c + s / 2, ph + r.range(60, 130), ST_TOWER, glass, 5, 2, ph);
                out[n - 1].h -= ph;
            }
            break;
        }
        case B_MID: {
            // four lots, each a building or a car park
            for (int q = 0; q < 4; q++) {
                float x0 = q & 1 ? P * 0.5f + 0.5f : L0, z0 = q & 2 ? P * 0.5f + 0.5f : L0;
                float x1 = q & 1 ? L1 : P * 0.5f - 0.5f, z1 = q & 2 ? L1 : P * 0.5f - 0.5f;
                if (r.pick(6) == 0) continue;
                int floors = 2 + r.pick(7);
                uint8_t st = floors <= 3 ? ST_SHOP : ST_OFFICE;
                uint8_t col = st == ST_SHOP ? (uint8_t)r.pick(10) : (uint8_t)(10 + r.pick(4));
                add(x0 + r.range(0, 1.5f), z0 + r.range(0, 1.5f), x1 - r.range(0, 1.5f), z1 - r.range(0, 1.5f), floors * 3.4f + 0.6f, st, col,
                    (uint8_t)r.pick(3), (uint8_t)(1 + r.pick(3)));
            }
            break;
        }
        case B_RES: {
            // a 3 x 3 grid of houses in their yards
            float cell = (L1 - L0) / 3;
            for (int q = 0; q < 9; q++) {
                if (q == 4 || r.pick(7) == 0) continue;   // the middle is the back yards
                float cx = L0 + cell * (q % 3 + 0.5f) + r.range(-1.5f, 1.5f), cz = L0 + cell * (q / 3 + 0.5f) + r.range(-1.5f, 1.5f);
                float w = r.range(8, 11.5f), d = r.range(8, 11.5f);
                float h = r.pick(3) == 0 ? 6.6f : 3.6f;
                add(cx - w / 2, cz - d / 2, cx + w / 2, cz + d / 2, h, ST_HOUSE, (uint8_t)(6 + r.pick(4)), (uint8_t)r.pick(2), 0);
            }
            break;
        }
        case B_DECO: {
            // art-deco hotels: a row facing each of the long streets, sometimes one big one
            if (r.pick(4) == 0) {
                add(L0, L0 + 4, L1, P * 0.5f + 6, r.range(22, 38), ST_HOTEL, (uint8_t)r.pick(6), (uint8_t)r.pick(4), 5);
                add(L0 + 2, P * 0.5f + 10, L1 - 2, L1 - 1, r.range(10, 16), ST_DECO, (uint8_t)r.pick(6), 0, 5);
            } else {
                for (int q = 0; q < 6; q++) {
                    float x0 = q & 1 ? P * 0.5f + 1 : L0, x1 = q & 1 ? L1 : P * 0.5f - 1;
                    float zc = L0 + (L1 - L0) * ((q >> 1) + 0.5f) / 3, hz = (L1 - L0) / 6 - 0.8f;
                    if (r.pick(8) == 0) continue;
                    int floors = 3 + r.pick(4);
                    add(x0, zc - hz, x1, zc + hz, floors * 3.3f + 1.2f, ST_DECO, (uint8_t)r.pick(6), (uint8_t)r.pick(4), 5);
                }
            }
            break;
        }
        case B_PORT: {
            // a warehouse and stacks of containers
            bool north = r.pick(2);
            add(L0, north ? P * 0.5f + 2 : L0, L1, north ? L1 : P * 0.5f - 2, r.range(9, 12), ST_WAREHOUSE, (uint8_t)(18 + r.pick(2)), 4, 2);
            float zr0 = north ? L0 + 1 : P * 0.5f + 4;
            for (int row = 0; row < 2; row++)
                for (int k = 0; k < 7 && n < MAX_BLD; k++) {
                    float x0 = L0 + 1 + k * 6.6f, z0 = zr0 + row * 13.5f;
                    int high = 1 + r.pick(3);
                    for (int lv = 0; lv < high && n < MAX_BLD; lv++)
                        add(x0, z0, x0 + 2.5f, z0 + 12.2f, 2.6f, ST_CONTAINER, (uint8_t)(20 + r.pick(4)), 5, 5, lv * 2.6f);
                }
            break;
        }
        default: break;
    }
    // the causeways' parapets: low walls on both sides of the road over the bay
    if (b == B_WATER) {
        for (int k = 0; k < 2; k++) {
            int j = CAUSE_J[k];
            if (!cause(j, bx)) continue;
            if (bz == j) add(0, ROAD_HW, (float)P, ROAD_HW + 0.5f, 1.0f, ST_WALL, 12, 0, 1);
            if (bz == j - 1) add(0, P - ROAD_HW - 0.5f, (float)P, P - ROAD_HW, 1.0f, ST_WALL, 12, 0, 1);
        }
    }
    return n;
}

int props(int bx, int bz, PropI *out)
{
    int n = 0;
    uint8_t b = block(bx, bz);
    Rng r{hash(bx, bz, 29) | 1};
    float ox = bx * (float)P, oz = bz * (float)P;
    auto add = [&](float x, float z, uint8_t kind, float size) {
        if (n >= MAX_PROP) return;
        out[n++] = {ox + x, oz + z, kind, (uint8_t)r.next(), size};
    };
    // palms along the sidewalks of the busy streets (every other block side, so they don't crowd)
    const float SW = WALK - 0.9f;
    if (b == B_DECO || b == B_DOWN || b == B_MID) {
        bool west = (bx + bz) & 1;
        for (float t = 12; t < P - 10; t += 13) {
            add(west ? SW : P - SW, t, PR_PALM, r.range(0.85f, 1.15f));
            if (b == B_DECO) add(t, (bz & 1) ? SW : P - SW, PR_PALM, r.range(0.85f, 1.15f));
        }
        add(SW, SW, PR_LAMP, 1);
        add(P - SW, P - SW, PR_LAMP, 1);
    }
    switch (b) {
        case B_PARK:
            for (int k = 0; k < 14; k++) add(r.range(L0 + 2, L1 - 2), r.range(L0 + 2, L1 - 2), r.pick(3) ? PR_PALM : PR_TREE, r.range(0.8f, 1.3f));
            for (int k = 0; k < 3; k++) add(r.range(L0 + 4, L1 - 4), r.range(L0 + 4, L1 - 4), PR_BENCH, 1);
            break;
        case B_RES:
            for (int k = 0; k < 6; k++) {
                // trees in the back yards, palms in front
                float x = r.range(L0 + 1, L1 - 1), z = r.range(L0 + 1, L1 - 1);
                if (fabsf(x - P * 0.5f) < 9 && fabsf(z - P * 0.5f) < 9) add(x, z, PR_TREE, r.range(0.9f, 1.3f));
                else add(r.pick(2) ? L0 + 0.8f : L1 - 0.8f, z, PR_PALM, r.range(0.7f, 1.0f));
            }
            break;
        case B_BEACH:
            // Ocean Drive's palms on the promenade, more scattered on the sand
            for (float t = 4; t < P; t += 9) add(6.5f, t, PR_PALM, r.range(0.95f, 1.25f));
            for (int k = 0; k < 5; k++) add(r.range(14, 40), r.range(2, P - 2), PR_PALM, r.range(0.8f, 1.2f));
            break;
        default: break;
    }
    return n;
}

const char *district(float x, float z)
{
    int bx = (int)floorf(x / P), bz = (int)floorf(z / P);
    float lz = z - bz * P;
    if (lz > P - WALK) bz++;   // on the road at a block's north edge: the block across counts
    for (int k = 0; k < 2; k++)
        if (fabsf(z - CAUSE_J[k] * P) < 12 && bx >= 18 && bx <= 20) return k ? "Sunrise Causeway" : "Harbor Causeway";
    switch (block(bx, bz)) {
        case B_RES: return bz < 15 ? "Coral Grove" : "Palmetto Heights";
        case B_MID: return bz < 14 ? "Little Antilles" : "Midtown";
        case B_DOWN: return "Downtown";
        case B_PORT: return "Port Suncoast";
        case B_PARK: return bx >= 17 ? "Bayfront Park" : bx >= 21 ? "Lummus Green" : "City Park";
        case B_DECO: return "Coral Beach";
        case B_BEACH: return "Ocean Drive";
        default: return bx >= 18 && bx <= 20 ? "Suncoast Bay" : "Open water";
    }
}

bool lane_near(float x, float z, uint32_t seed, LanePos *o)
{
    Rng r{seed | 1};
    // try a few grid lines near the point
    for (int tries = 0; tries < 12; tries++) {
        int bx = (int)(x / P) + r.pick(5) - 2, bz = (int)(z / P) + r.pick(5) - 2;
        if (r.pick(2)) {
            // a vertical road x = bx*P, between z nodes bz and bz+1
            if (!road_v(bx, bz)) continue;
            int dir = r.pick(2) ? 0 : 2;
            float t = r.range(14, P - 14);
            o->x = bx * (float)P + (dir == 0 ? LANE : -LANE);
            o->z = bz * (float)P + t;
            o->dir = dir;
            o->ni = bx; o->nj = dir == 0 ? bz + 1 : bz;
        } else {
            if (!road_h(bz, bx)) continue;
            int dir = r.pick(2) ? 1 : 3;
            float t = r.range(14, P - 14);
            o->x = bx * (float)P + t;
            o->z = bz * (float)P + (dir == 1 ? -LANE : LANE);
            o->dir = dir;
            o->ni = dir == 1 ? bx + 1 : bx; o->nj = bz;
        }
        return true;
    }
    return false;
}

}  // namespace city
