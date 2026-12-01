// The island's code: included by exactly one .cpp per firmware (and the host tests).
#include "island.h"
#include "keeper.h"
#include <math.h>

namespace {

uint8_t TN[128 * 128];
bool tn_ok;

inline uint32_t ih2(int x, int z)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)z * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
inline int ifl(float v) { int i = (int)v; return (v < i) ? i - 1 : i; }
inline float iclamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float ss(float a, float b, float x) { float t = iclamp((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
inline float isq(float x) { return x > 0 ? sqrtf(x) : 0; }
inline float ridge(float n) { float r = 1 - fabsf(2 * n - 1); return r * r; }

// sea stacks off the west cliffs: (x, z, radius, height)
const float STACKS[5][4] = {{-232, 30, 9, 24}, {-214, -18, 6, 16}, {-250, 76, 5, 13}, {-196, 112, 7, 19}, {-240, -64, 4, 9}};

float main_island(float x, float z)
{
    // a lumpy outline: higher and cliffy to the west, sloping to a sandy cove in the east
    float wx = x + 26 * (island_noise(x * (1 / 90.0f) + 3.1f, z * (1 / 90.0f) + 7.7f) - 0.5f);
    float wz = z + 26 * (island_noise(x * (1 / 90.0f) + 9.2f, z * (1 / 90.0f) + 1.4f) - 0.5f);
    float d = isq(wx * wx + wz * wz * 1.3f);
    float west = ss(60, -140, x);   // 1 on the west side
    float edge = 150 + 22 * west;   // coast radius
    float cliff = 6 + 30 * (1 - west);   // how wide the drop to the sea is (narrow = a cliff)
    float plateau = 22 + 12 * west + 6 * island_noise(x * (1 / 55.0f), z * (1 / 55.0f));
    float h = plateau * (1 - ss(edge - cliff, edge, d));
    // down into the sea beyond the coast
    float o = d - edge;   // a shallow shelf first (turquoise water), then the drop-off
    float sea = o < 70 ? -o * 0.05f : -3.5f - (o - 70) * 0.3f;
    if (d > edge) h = sea > -38 ? sea : -38;
    // the east cove: a beach slope
    if (x > 60 && d < edge + 30) {
        float b = ss(60, 140, x);
        float beach = 4 - (d - (edge - 40)) * 0.12f;
        h = h * (1 - b) + beach * b;
    }
    return h;
}

}  // namespace

void island_init()
{
    if (tn_ok) return;
    for (int z = 0; z < 128; z++)
        for (int x = 0; x < 128; x++) TN[z * 128 + x] = (uint8_t)(ih2(x, z) >> 7);
    tn_ok = true;
}

float island_noise(float x, float z)
{
    int xi = ifl(x), zi = ifl(z);
    float fx = x - xi, fz = z - zi;
    fx = fx * fx * (3 - 2 * fx);
    fz = fz * fz * (3 - 2 * fz);
    int x0 = xi & 127, z0 = (zi & 127) << 7, x1 = (x0 + 1) & 127, z1 = (z0 + 128) & (127 << 7);
    float a = TN[z0 + x0], b = TN[z0 + x1], c = TN[z1 + x0], d = TN[z1 + x1];
    return (a + (b - a) * fx + (c - a) * fz + (a - b - c + d) * fx * fz) * (1 / 255.0f);
}

float island_ground(float x, float z)
{
    float h = -38 - 6 * island_noise(x * (1 / 700.0f), z * (1 / 700.0f));   // the open sea floor
    // the main island
    if (x > -400 && x < 400 && z > -400 && z < 400) {
        float m = main_island(x, z);
        if (m > h) h = m;
        // tumbled rocks along the shore
        float r = island_noise(x * (1 / 7.0f) + 5.5f, z * (1 / 7.0f) + 2.2f);
        if (h > -2 && h < 3 && r > 0.74f) h += (r - 0.74f) * 7;
        for (auto &s : STACKS) {
            float dx = x - s[0], dz = z - s[1], dd = isq(dx * dx + dz * dz);
            float sh = s[3] * (1 - ss(s[2] * 0.6f, s[2], dd)) + (s[3] * 0.25f) * (1 - ss(s[2], s[2] * 2.2f, dd)) - 2;
            if (sh > h) h = sh;
        }
    }
    // the islet to the south-east
    {
        float dx = x - KP_ISLET_X, dz = z - KP_ISLET_Z, dd = isq(dx * dx * 0.7f + dz * dz);
        float ih = 16 * (1 - ss(20, 62, dd)) + 4 * island_noise(x * (1 / 15.0f), z * (1 / 15.0f)) - 6 - dd * 0.05f;
        if (ih > h) h = ih;
    }
    // the mainland: a coast far to the east, mountains behind it
    {
        float coast = KP_MAINLAND_X + 900 * (island_noise(z * (1 / 3000.0f), 0.3f) - 0.5f);
        float in = x - coast;
        if (in > -800) {
            float hills = 60 * island_noise(x * (1 / 900.0f), z * (1 / 900.0f));
            float mount = 1100 * ridge(island_noise(x * (1 / 3200.0f) + 2.2f, z * (1 / 3200.0f) + 4.4f)) *
                          (0.6f + 0.4f * ridge(island_noise(x * (1 / 1100.0f) + 6.1f, z * (1 / 1100.0f) + 3.3f)));
            float mh = (hills + mount * ss(200, 3500, in)) * ss(-50, 400, in) - 30 + in * 0.03f;
            if (in < 0) mh = -30 + in * 0.02f;
            if (mh > h) h = mh;
        }
    }
    return h;
}

void island_sample(float x, float z, float cell, IslandSample *s)
{
    float g = island_ground(x, z);
    s->ground = g;
    if (g < -0.25f) { s->mat = IM_SEA; return; }
    if (x > KP_MAINLAND_X - 1500) {   // the mainland
        float n = island_noise(x * (1 / 500.0f), z * (1 / 500.0f));
        s->mat = g < 3 ? IM_SAND : g > 720 + 200 * n ? IM_SNOW : g > 480 + 150 * n ? IM_ROCK : (island_noise(x * (1 / 900.0f) + 7, z * (1 / 900.0f) + 2) > 0.45f ? IM_FOREST : IM_GRASS);
        return;
    }
    if (g < 1.8f + cell * 0.1f) { s->mat = x > 40 ? IM_SAND : IM_ROCK; return; }   // beach in the cove, rocks elsewhere
    // the keeper's garden and the path from the cottage down to the jetty
    {
        float gx = x - (KP_COTTAGE_X + 18), gz = z - (KP_COTTAGE_Z + 14);
        if (fabsf(gx) < 9 && fabsf(gz) < 6) { s->mat = IM_EARTH; return; }
        float pz = KP_COTTAGE_Z - (x - KP_COTTAGE_X) * 0.32f + 14 * sinf((x - KP_COTTAGE_X) * 0.018f);
        if (x > KP_COTTAGE_X && x < KP_JETTY_X - 4 && fabsf(z - pz) < 1.6f + cell * 0.3f) { s->mat = IM_EARTH; return; }
        float lx = x - KP_LIGHT_X, lz = z - KP_LIGHT_Z;
        if (lx * lx + lz * lz < 14 * 14) { s->mat = IM_EARTH; return; }   // the worn yard round the tower
    }
    float f = island_noise(x * (1 / 26.0f) + 1.3f, z * (1 / 26.0f) + 8.1f);
    s->mat = f > 0.62f ? IM_MEADOW : IM_GRASS;   // wildflower meadows in patches
}
