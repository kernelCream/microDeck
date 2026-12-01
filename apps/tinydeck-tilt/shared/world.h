// A level as both chips see it: tiles, gem numbering, where things are, the moving blocks.
#pragma once
#include "tilt.h"
#include "levels.h"
#include <math.h>

struct World {
    const Level *L = nullptr;
    int idx = 0;
    int8_t gem_id[2][TOP_W * TOP_H];   // gem number of a tile (-1: none)
    int ngems = 0;
    void load(int i)
    {
        idx = i;
        L = &LEVELS[i];
        ngems = 0;
        for (int b = 0; b < 2; b++)
            for (int k = 0; k < W(b) * H(b); k++) gem_id[b][k] = (b == 0 ? L->top : L->bot)[k] == T_GEM ? (int8_t)ngems++ : -1;
    }
    static int W(int b) { return b ? BOT_W : TOP_W; }
    static int H(int b) { return b ? BOT_H : TOP_H; }
    uint8_t at(int b, int x, int y) const
    {
        if (x < 0 || y < 0 || x >= W(b) || y >= H(b)) return T_WALL;
        return (b == 0 ? L->top : L->bot)[y * W(b) + x];
    }
    int gem(int b, int x, int y) const { return (x < 0 || y < 0 || x >= W(b) || y >= H(b)) ? -1 : gem_id[b][y * W(b) + x]; }
    bool find(uint8_t t, int b, int *x, int *y) const
    {
        for (int j = 0; j < H(b); j++)
            for (int i = 0; i < W(b); i++)
                if (at(b, i, j) == t) { *x = i; *y = j; return true; }
        return false;
    }
    // a moving block now: its rectangle in pixels
    void block(int i, uint32_t t_ms, float *x, float *y, float *w, float *h) const
    {
        const LvMove &m = L->moves[i];
        float ph = (float)(t_ms % m.period_ms) / m.period_ms;
        float k = 0.5f - 0.5f * cosf(ph * 6.2831853f);
        *x = (m.x + m.dx * k) * TILE;
        *y = (m.y + m.dy * k) * TILE;
        *w = m.w * TILE;
        *h = m.h * TILE;
    }
    // walls for the marble: walls, closed gates
    bool solid(int b, int x, int y, bool gates_open) const
    {
        uint8_t t = at(b, x, y);
        return t == T_WALL || (t == T_GATE && !gates_open);
    }
};
