// The terrain's code: included by exactly one .cpp in each firmware (and the host tests).
#include "terrain.h"
#include "flight.h"
#include <math.h>

namespace {

uint8_t TN[128 * 128];
bool tn_ok;
float RW_SH[FL_NRUNWAYS], RW_CH[FL_NRUNWAYS];   // runway directions, computed once

inline uint32_t th2(int x, int z)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)z * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
inline int tfl(float v) { int i = (int)v; return (v < i) ? i - 1 : i; }
inline float tclamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float sstep(float a, float b, float x) { float t = tclamp((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
inline float tmodp(float v, float m) { return v - tfl(v / m) * m; }
inline float tsqrt(float x) { return x > 0 ? sqrtf(x) : 0; }
inline float fsin(float x)
{
    float t = x * 0.15915494f;
    t -= (float)tfl(t + 0.5f);
    float y = 8 * t - 16 * t * (t < 0 ? -t : t);
    return y * (0.775f + 0.225f * (y < 0 ? -y : y));
}
inline float ridge(float n) { float r = 1 - fabsf(2 * n - 1); return r * r; }

// the valley: where people live (0) and where the mountains are (1)
inline float mountain_mask(float x, float z)
{
    float dx = x - 2500, dz = z - 3000;
    float m = sstep(5200, 11500, tsqrt(dx * dx + dz * dz));
    float sx = x - 500, sz = z + 3400;   // the ridge south of TinyDeck Intl, stretched east-west
    float rz = 1 - sstep(500, 2300, tsqrt(sx * sx * 0.16f + sz * sz));
    return m > rz * 0.32f ? m : rz * 0.32f;   // the ridge tops out near 450 m
}

const float LAKE_C[3][3] = {{0, 0, 1.0f}, {700, 450, 0.62f}, {-650, -380, 0.55f}};

inline bool in_lake(float x, float z, float pad)
{
    for (int k = 0; k < 3; k++) {
        float lx = x - FL_LAKE.x - LAKE_C[k][0], lz = z - FL_LAKE.z - LAKE_C[k][1], r = FL_LAKE.r * LAKE_C[k][2] + pad;
        if (lx * lx + lz * lz < r * r) return true;
    }
    return false;
}

// the city's street grid and its buildings: height above the ground (0: street, plaza or garden)
const float BLOCK = 90, STREET = 14;
inline float city_r(float x, float z) { float dx = x - FL_TOWN.x, dz = z - FL_TOWN.z; return tsqrt(dx * dx + dz * dz); }

float city_building(float x, float z, float cell, uint8_t *mat)
{
    float r = city_r(x, z);
    if (r > 2600) return -1;   // not the city
    float bx = tmodp(x - FL_TOWN.x + STREET * 0.5f, BLOCK), bz = tmodp(z - FL_TOWN.z + STREET * 0.5f, BLOCK);
    float sw = STREET + (cell > 8 ? cell * 0.3f : 0);
    if (bx < sw || bz < sw) {   // streets (avenues every 4 blocks are wider and darker)
        int ax = tfl((x - FL_TOWN.x + STREET * 0.5f) / BLOCK), az = tfl((z - FL_TOWN.z + STREET * 0.5f) / BLOCK);
        *mat = ((bx < sw && (ax & 3) == 0) || (bz < sw && (az & 3) == 0)) ? TM_HIGHWAY : TM_ROAD;
        return 0;
    }
    int blx = tfl((x - FL_TOWN.x + STREET * 0.5f) / BLOCK), blz = tfl((z - FL_TOWN.z + STREET * 0.5f) / BLOCK);
    float lx = bx - STREET, lz = bz - STREET;   // 0 .. 76 inside the block
    if (r < 750) {   // downtown: four towers to a block
        int i = lx < 38 ? 0 : 1, j = lz < 38 ? 0 : 1;
        float ux = lx - i * 38, uz = lz - j * 38;
        uint32_t h = th2(blx * 2 + i + 1000, blz * 2 + j + 2000);
        if (ux < 4 || ux > 34 || uz < 4 || uz > 34) { *mat = TM_URBAN; return 0; }
        float k = 1 - r / 750;
        float ht = 28 + 190 * k * k * (0.35f + 0.65f * ((h >> 8) & 255) / 255.0f);
        if (((h >> 16) & 7) == 0) ht *= 1.35f;   // the odd landmark tower
        *mat = TM_BUILDING + (h % 6);
        return ht;
    }
    if (r < 1500) {   // midtown: smaller buildings, sixteen to a block
        int i = (int)(lx / 19), j = (int)(lz / 19);
        float ux = lx - i * 19, uz = lz - j * 19;
        uint32_t h = th2(blx * 4 + i + 3000, blz * 4 + j + 4000);
        if (ux < 2.5f || ux > 16.5f || uz < 2.5f || uz > 16.5f || (h & 7) == 0) { *mat = TM_URBAN; return 0; }
        float k = 1 - (r - 750) / 750;
        *mat = TM_BUILDING + (h % 6);
        return 9 + 34 * k * ((h >> 8) & 255) / 255.0f;
    }
    // suburbs: houses with gardens
    int i = (int)(lx / 19), j = (int)(lz / 19);
    float ux = lx - i * 19, uz = lz - j * 19;
    uint32_t h = th2(blx * 4 + i + 5000, blz * 4 + j + 6000);
    if ((h & 3) == 0 || ux < 5 || ux > 14 || uz < 5 || uz > 14) { *mat = (h >> 5) & 1 ? TM_MEADOW : TM_GRASS; return 0; }
    *mat = TM_BUILDING + 6;
    return 6 + ((h >> 8) & 3);
}

}  // namespace

void terrain_init()
{
    if (tn_ok) return;
    for (int z = 0; z < 128; z++)
        for (int x = 0; x < 128; x++) TN[z * 128 + x] = (uint8_t)(th2(x, z) >> 7);
    for (int i = 0; i < FL_NRUNWAYS; i++) { RW_SH[i] = sinf(FL_RUNWAYS[i].hdg * 0.017453293f); RW_CH[i] = cosf(FL_RUNWAYS[i].hdg * 0.017453293f); }
    tn_ok = true;
}

float tn_noise(float x, float z)
{
    int xi = tfl(x), zi = tfl(z);
    float fx = x - xi, fz = z - zi;
    fx = fx * fx * (3 - 2 * fx);
    fz = fz * fz * (3 - 2 * fz);
    int x0 = xi & 127, z0 = (zi & 127) << 7, x1 = (x0 + 1) & 127, z1 = (z0 + 128) & (127 << 7);
    float a = TN[z0 + x0], b = TN[z0 + x1], c = TN[z1 + x0], d = TN[z1 + x1];
    return (a + (b - a) * fx + (c - a) * fz + (a - b - c + d) * fx * fz) * (1 / 255.0f);
}

float terrain_river_z(float x) { return 3400 + 1040 * tn_noise(x * (1 / 2400.0f), 0.5f) - 520 + 180 * fsin(x * (1 / 900.0f)); }
float terrain_highway_x(float z) { return 3300 + 800 * fsin(z * (1 / 2700.0f)); }

float terrain_ground(float x, float z)
{
    float m = mountain_mask(x, z);
    float n1 = tn_noise(x * (1 / 2200.0f), z * (1 / 2200.0f)), n2 = tn_noise(x * (1 / 900.0f) + 7.3f, z * (1 / 900.0f) + 3.1f);
    float n3 = tn_noise(x * (1 / 330.0f) + 1.7f, z * (1 / 330.0f) + 9.2f);
    float hills = 150 * n1 * n1 + 42 * n2 + 9 * n3;
    float h = hills * (0.3f + 0.7f * m);
    if (m > 0.01f) {
        float r1 = ridge(tn_noise(x * (1 / 6000.0f) + 2.2f, z * (1 / 6000.0f) + 4.4f));
        float r2 = ridge(tn_noise(x * (1 / 2400.0f) + 5.5f, z * (1 / 2400.0f) + 2.5f));
        float r3 = ridge(tn_noise(x * (1 / 1000.0f) + 3.3f, z * (1 / 1000.0f) + 8.8f));
        h += 1600 * m * (0.5f * r1 + 0.32f * r2 * (0.4f + r1) + 0.14f * r3 * (0.3f + r1));
    }
    // flat where people are: the airports, the lake, the river, the city
    float f = 1;
    for (int i = 0; i < FL_NRUNWAYS; i++) {
        const fl_runway_t &rw = FL_RUNWAYS[i];
        float sh = RW_SH[i], ch = RW_CH[i];
        float dx = x - rw.x, dz = z - rw.z, a = fabsf(dx * sh + dz * ch), c = fabsf(dx * ch - dz * sh);
        float ex = a - (rw.len * 0.5f + 300), ec = c - 340;
        ex = ex > 0 ? ex : 0; ec = ec > 0 ? ec : 0;
        f = fminf(f, sstep(0, 1000, tsqrt(ex * ex + ec * ec)));
    }
    float lx = x - FL_LAKE.x, lz = z - FL_LAKE.z;
    f = fminf(f, sstep(FL_LAKE.r * 1.3f, FL_LAKE.r * 1.3f + 800, tsqrt(lx * lx + lz * lz)));
    f = fminf(f, sstep(40, 650, fabsf(z - terrain_river_z(x))));
    f = fminf(f, 0.2f + 0.8f * sstep(1800, 3200, city_r(x, z)));
    return h * f;
}

void terrain_sample(float x, float z, float cell, TerrainSample *s)
{
    float g = terrain_ground(x, z);
    s->ground = s->top = g;
    float pad = cell * 0.5f;
    // water
    if (in_lake(x, z, 0)) { s->mat = TM_WATER; s->ground = s->top = 0; return; }
    float rz = terrain_river_z(x), rd = fabsf(z - rz);
    if (rd < 22 + pad * 0.5f) { s->mat = TM_WATER; s->ground = s->top = 0; return; }
    if (in_lake(x, z, 25 + pad) || rd < 30 + pad * 0.5f) { s->mat = TM_SAND; return; }
    // airports: runway, taxiway, apron, mown grass, hangars and the tower
    for (int i = 0; i < FL_NRUNWAYS; i++) {
        const fl_runway_t &rw = FL_RUNWAYS[i];
        float sh = RW_SH[i], ch = RW_CH[i];
        float dx = x - rw.x, dz = z - rw.z, a = dx * sh + dz * ch, c = dx * ch - dz * sh, aa = fabsf(a);
        if (aa > rw.len * 0.5f + 300 || fabsf(c) > 340) continue;
        for (int b = (i == 0 ? 0 : 6); b < (i == 0 ? 6 : 8); b++) {
            const fl_box_t &bx = FL_BOXES[b];
            if (fabsf(x - bx.x) < bx.w * 0.5f && fabsf(z - bx.z) < bx.d * 0.5f) {
                s->top = g + bx.h;
                s->mat = TM_BUILDING + (b == 4 || b == 5 ? 5 : 7);
                return;
            }
        }
        float hw = rw.wid * 0.5f + pad * 0.3f;
        if (aa <= rw.len * 0.5f && fabsf(c) <= hw) { s->mat = TM_RUNWAY; return; }
        float tc = i == 0 ? -c : c;   // the taxiway side
        if (tc > 95 && tc < 110 && aa < rw.len * 0.5f) { s->mat = TM_TAXI; return; }
        if (tc > hw && tc < 110 && (fabsf(aa - (rw.len * 0.5f - 40)) < 9 || fabsf(a) < 9)) { s->mat = TM_TAXI; return; }
        if (tc > 110 && tc < 175 && aa < 330) { s->mat = TM_APRON; return; }
        s->mat = ((int)((a + 4000) * 0.04f) & 1) ? TM_GRASS : TM_MEADOW;
        return;
    }
    // the city
    uint8_t cm;
    float bh = city_building(x, z, cell, &cm);
    if (bh >= 0) {
        s->mat = cm;
        s->top = g + bh;
        return;
    }
    float m = mountain_mask(x, z);
    // roads and the highway (in the valley and the foothills)
    if (m < 0.6f) {
        float hx = fabsf(x - terrain_highway_x(z));
        if (hx < 9 + pad) { s->mat = TM_HIGHWAY; return; }
        float rx = tmodp(x + 1250, 2500), rzz = tmodp(z + 600, 3000);
        if (rx < 9 + pad || rzz < 9 + pad) { s->mat = TM_ROAD; return; }
    }
    // high ground: snow, rock
    float nn = tn_noise(x * (1 / 400.0f) + 4.1f, z * (1 / 400.0f) + 1.3f);
    if (g > 1050 + 260 * nn) { s->mat = TM_SNOW; return; }
    if (g > 820 + 200 * nn) { s->mat = (th2(tfl(x * 0.05f), tfl(z * 0.05f)) & 3) ? TM_ROCK : TM_MEADOW; return; }
    // forest: patches in the valley, most of the lower mountains
    float fo = tn_noise(x * (1 / 1300.0f) + 11, z * (1 / 1300.0f) + 5);
    if (fo > 0.66f - 0.26f * m) {
        s->top = g + 13 + (cell < 12 ? 5 * tn_noise(x * (1 / 30.0f), z * (1 / 30.0f)) : 0);   // a smooth canopy from afar
        s->mat = (th2(tfl(x * 0.12f), tfl(z * 0.12f)) & 3) ? TM_FOREST : TM_FOREST2;
        return;
    }
    if (m > 0.35f) { s->mat = (th2(tfl(x / 90), tfl(z / 90)) & 1) ? TM_MEADOW : TM_GRASS; return; }
    // farmland
    int cx = tfl(x * (1 / 170.0f)), cz = tfl(z * (1 / 210.0f));
    s->mat = TM_FIELD0 + th2(cx, cz) % 10;
}

float terrain_surface(float x, float z, uint8_t *mat)
{
    TerrainSample s;
    terrain_sample(x, z, 1, &s);
    if (mat) *mat = s.mat;
    return s.top;
}

int terrain_bridges(TerrainBridge *out, int max)
{
    int n = 0;
    for (int k = -6; k <= 6 && n < max; k++) {   // the north-south roads
        float x = 2500.0f * k - 1245.5f;   // the road's centre line
        float z = terrain_river_z(x);
        if (city_r(x, z) < 2600 || mountain_mask(x, z) >= 0.6f) continue;
        out[n++] = {x, z, 90, 12};
    }
    if (n < max) {   // the highway
        float z = 3400;
        for (int it = 0; it < 8; it++) z = terrain_river_z(terrain_highway_x(z));
        out[n++] = {terrain_highway_x(z), z, 100, 20};
    }
    for (int k = -7; k <= 7 && n < max; k += 2) {   // city avenues (every 4th street, alternate ones bridged)
        float x = FL_TOWN.x + k * 4 * BLOCK - STREET * 0.0f;
        float z = terrain_river_z(x);
        if (city_r(x, z) > 2400) continue;
        out[n++] = {x, z, 80, 14};
    }
    return n;
}
