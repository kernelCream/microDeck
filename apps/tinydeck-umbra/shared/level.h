// UMBRA levels: one grid of tiles holds both worlds (a wall can exist in one world and be air in the
// other). Built from tools/levels.txt by tools/levels.py into levels_data.h; both chips load the same.
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "umbra.h"

#define TS 8   // tile size, pixels

enum Tile : uint8_t {
    T_AIR,
    T_ROCK,     // '#'  solid in both worlds
    T_LWALL,    // 'L'  solid in the Light world only (brick, timber)
    T_SWALL,    // 'S'  solid in the Shadow world only (veil crystal)
    T_LPLAT,    // '='  one-way plank, Light only
    T_SPLAT,    // '-'  one-way ledge, Shadow only
    T_BPLAT,    // '_'  one-way ledge in both
    T_WATER,    // '~'  water in the Light world, open air in the Shadow
    T_SPIKE,    // '^'  deadly in both
    T_LSPIKE,   // 'v'  iron spikes, Light only
    T_THORN,    // 'x'  shadow thorns: deadly in the Shadow world, burnt away by light beams
    T_CRACK,    // 'c'  cracked wall, Light only, breaks after a few shots
    T_GATE,     // 'G'  solid in both until its switch opens it
    T_BACK,     // '%'  a wall behind (interiors): not solid
    T_WTHORN,   // 'y'  water in the Light world, thorns in the Shadow
    T_COUNT
};

struct EntDef { uint8_t type; uint16_t x, y; uint8_t param; };   // tile coordinates; param per type
struct HintDef { uint16_t x; uint8_t idx; };

struct LevelDef {
    const char *name;
    const char *subtitle;
    uint8_t theme;
    uint16_t w, h;
    const uint8_t *rle;          // tiles, run-length: (count, tile) pairs, count 1..255
    uint16_t rle_len;
    const EntDef *ents;
    uint8_t nents;
    const HintDef *hints;
    uint8_t nhints;
    const char *const *hint_text;
    const uint8_t *links;        // switch i opens gate group links[i]
    uint8_t nlinks;
    uint16_t par_s;              // a good time, seconds
};

#include "levels_data.h"   // LEVELS[], NLEVELS

// tiles that block a body in a world
static inline bool tile_solid(uint8_t t, int world)
{
    switch (t) {
        case T_ROCK: case T_GATE: return true;
        case T_LWALL: case T_CRACK: return world == W_LIGHT;
        case T_SWALL: return world == W_SHADOW;
        default: return false;
    }
}
static inline bool tile_oneway(uint8_t t, int world)
{
    return t == T_BPLAT || (t == T_LPLAT && world == W_LIGHT) || (t == T_SPLAT && world == W_SHADOW);
}
static inline bool tile_deadly(uint8_t t, int world)
{
    return t == T_SPIKE || (t == T_LSPIKE && world == W_LIGHT) || ((t == T_THORN || t == T_WTHORN) && world == W_SHADOW);
}
static inline bool tile_water(uint8_t t) { return t == T_WATER || t == T_WTHORN; }
// tiles that stop a light beam (the beam belongs to the Light world)
static inline bool tile_blocks_light(uint8_t t) { return t == T_ROCK || t == T_LWALL || t == T_CRACK || t == T_GATE; }

struct Level {
    int idx = -1, w = 0, h = 0, theme = 0;
    uint8_t *t = nullptr;     // tiles (changes applied)
    uint8_t *aux = nullptr;   // gates: group + 1; cracks: damage taken
    int ngroups = 0;
    uint16_t gates = 0;       // bit per group: open

    const LevelDef &def() const { return LEVELS[idx]; }

    void release()
    {
        free(t); free(aux);
        t = aux = nullptr;
        idx = -1;
    }

    bool load(int i)
    {
        release();
        if (i < 0 || i >= NLEVELS) return false;
        const LevelDef &d = LEVELS[i];
        w = d.w; h = d.h; theme = d.theme;
        t = (uint8_t *)malloc(w * h);
        aux = (uint8_t *)calloc(w * h, 1);
        if (!t || !aux) { release(); return false; }
        int p = 0;
        for (int k = 0; k + 1 < d.rle_len && p < w * h; k += 2)
            for (int n = d.rle[k]; n-- && p < w * h;) t[p++] = d.rle[k + 1];
        while (p < w * h) t[p++] = T_AIR;
        idx = i;
        // gate groups: connected gate tiles, numbered from the left
        ngroups = 0;
        gates = 0;
        for (int x = 0; x < w; x++)
            for (int y = 0; y < h; y++)
                if (t[y * w + x] == T_GATE && !aux[y * w + x] && ngroups < 16) flood(x, y, ++ngroups);
        return true;
    }

    // out of the map: walls at the sides, sky above, a bottomless fall below
    inline uint8_t at(int x, int y) const
    {
        if (x < 0 || x >= w) return T_ROCK;
        if (y < 0 || y >= h) return T_AIR;
        return t[y * w + x];
    }
    inline int group(int x, int y) const { return (x < 0 || x >= w || y < 0 || y >= h) ? 0 : aux[y * w + x]; }
    inline bool gate_open(int x, int y) const { int g = group(x, y); return g && (gates >> (g - 1) & 1); }

    inline bool solid(int x, int y, int world) const
    {
        uint8_t k = at(x, y);
        if (k == T_GATE) return !gate_open(x, y);
        return tile_solid(k, world);
    }
    inline bool blocks_light(int x, int y) const
    {
        uint8_t k = at(x, y);
        if (k == T_GATE) return !gate_open(x, y);
        return tile_blocks_light(k);
    }
    void set(int x, int y, uint8_t k)
    {
        if (x < 0 || x >= w || y < 0 || y >= h) return;
        t[y * w + x] = k;
        aux[y * w + x] = 0;
    }

private:
    void flood(int x0, int y0, int g)
    {
        // small explicit stack: gates are a few tiles each
        int16_t st[128][2];
        int sp = 0;
        st[sp][0] = x0; st[sp][1] = y0; sp++;
        aux[y0 * w + x0] = g;
        while (sp) {
            sp--;
            int x = st[sp][0], y = st[sp][1];
            const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (auto &v : d) {
                int nx = x + v[0], ny = y + v[1];
                if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                if (t[ny * w + nx] != T_GATE || aux[ny * w + nx]) continue;
                aux[ny * w + nx] = g;
                if (sp < 128) { st[sp][0] = nx; st[sp][1] = ny; sp++; }
            }
        }
    }
};
