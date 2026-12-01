#include "world.h"
#include "material.h"
#include <string.h>
#include <new>
#include <stdio.h>

//                 name               blurb                                          start  goal  time  half(mm)
const LevelDef LEVELS[NLEVELS] = {
    {"Breakfast Mess", "You're tiny. The table is a mountain.", 0.015f, 0.30f, 360, 2300, FL_TILES, 0xF8E6BE, 0xD86A44,
     0xFFF0D8, 0xFFE8C8, 0xFFF0DC, 0xFFE49A, 2600, 0xFF8A5C, 0xFFD45A, -650, -1080, 0x4B1D0001u, 0, 3.0f},
    {"Back Garden", "Gnomes, beach balls and very surprised rabbits.", 0.25f, 2.5f, 300, 20000, FL_LAWN, 0x62B04C, 0x55A044,
     0x6EB4F0, 0xCFE8F6, 0xD8ECF4, 0xC89A60, 1500, 0x60C8FF, 0xF6F070, 0, -16000, 0x4B1D0002u, 1, 6.0f},
    {"Market Town", "Market day! Lamp posts make lovely spikes.", 1.5f, 10.0f, 360, 120000, FL_PAVING, 0xCEC8BC, 0xBCB6AA,
     0x5AA0E8, 0xD8E6F0, 0xDCE6EE, 0, 0, 0xB070FF, 0x70F0C0, 0, -40000, 0x4B1D0003u, 2, 6.0f},
    {"Sunny Island", "Cows, castles, the lighthouse. All of it.", 6.0f, 80.0f, 420, 800000, FL_ISLAND, 0x6CB44C, 0x5EA444,
     0x4A90E0, 0xD6ECF8, 0xD0E6F4, 0, 0, 0xFF6090, 0xFFE060, 0, -520000, 0x4B1D0004u, 3, 6.0f},
};

static int32_t isqrt64(int64_t v)
{
    if (v <= 0) return 0;
    int64_t r = 0, bit = (int64_t)1 << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return (int32_t)r;
}

namespace {
struct Gen {
    World &w;
    uint32_t s;
    explicit Gen(World &world) : w(world) {}
    static const int G = 64;
    int16_t head[G * G];
    int16_t nxt[MAXOBJ];
    int16_t big[512];
    int nbig = 0;
    int32_t cell;
    bool disc;

    void begin(uint32_t seed)
    {
        s = seed ? seed : 1;
        nbig = 0;
        memset(head, -1, sizeof head);
        cell = w.L->half * 2 / G;
        disc = w.L->floor == FL_ISLAND;
    }
    uint32_t r() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    int32_t ri(int32_t a, int32_t b) { return b <= a ? a : a + (int32_t)(r() % (uint32_t)(b - a + 1)); }
    static int32_t frad(int t) { const ObjType &o = TYPES[t]; return isqrt64((int64_t)o.dx * o.dx + (int64_t)o.dz * o.dz) / 2; }
    int cell_of(int32_t v) const { int c = (v + w.L->half) / cell; return c < 0 ? 0 : c >= G ? G - 1 : c; }

    bool inside(int32_t x, int32_t z, int32_t m) const
    {
        int32_t h = w.L->half - m;
        if (h <= 0) return false;
        if (disc) return (int64_t)x * x + (int64_t)z * z < (int64_t)h * h;
        return x > -h && x < h && z > -h && z < h;
    }
    // a thing at height y only bumps into things at about the same height (crumbs go under the table,
    // cups go on it); ramps always count
    bool skip(const Obj &o, int32_t y) const
    {
        uint8_t c = TYPES[o.type].coll;
        bool ramp = o.type == T_PLANK || o.type == T_PLANK17 || o.type == T_TRACK || o.type == T_RULER;
        if (ramp) return false;
        if (y == 0 && (c == C_TABLE || c == C_CHAIR)) return true;
        int32_t d = o.y - y;
        return d > 40 || d < -40;
    }
    bool free_at(int32_t x, int32_t z, int32_t rr, int sp, int32_t y = 0) const
    {
        for (int k = 0; k < nbig; k++) {
            const Obj &o = w.obj[big[k]];
            if (skip(o, y)) continue;
            int64_t dx = o.x - x, dz = o.z - z, lim = (int64_t)(rr + frad(o.type)) * sp / 100;
            if (dx * dx + dz * dz < lim * lim) return false;
        }
        int reach = (rr + cell) / cell + 1;
        int cx = cell_of(x), cz = cell_of(z);
        for (int j = cz - reach; j <= cz + reach; j++) {
            if (j < 0 || j >= G) continue;
            for (int i = cx - reach; i <= cx + reach; i++) {
                if (i < 0 || i >= G) continue;
                for (int k = head[j * G + i]; k >= 0; k = nxt[k]) {
                    const Obj &o = w.obj[k];
                    if (skip(o, y)) continue;
                    int64_t dx = o.x - x, dz = o.z - z, lim = (int64_t)(rr + frad(o.type)) * sp / 100;
                    if (dx * dx + dz * dz < lim * lim) return false;
                }
            }
        }
        return true;
    }
    int add(int t, int32_t x, int32_t z, int yaw)
    {
        if (w.n >= MAXOBJ) return -1;
        int i = w.n++;
        Obj &o = w.obj[i];
        o.type = (uint8_t)t; o.yaw = (uint8_t)(yaw < 0 ? r() & 255 : yaw); o.path = 0; o.x = x; o.z = z; o.y = 0; o.pitch = o.roll = 0; o.on = 0;
        if (frad(t) > cell && nbig < 512) big[nbig++] = (int16_t)i;
        else { int c = cell_of(z) * G + cell_of(x); nxt[i] = head[c]; head[c] = (int16_t)i; }
        return i;
    }
    // a walker: wanders around where it was put, at its own pace
    void walk(int i, int32_t span)
    {
        if (i < 0 || w.npath >= MAXPATH) return;
        const ObjType &ty = TYPES[w.obj[i].type];
        int32_t body = (int32_t)(ty.dz > ty.dx ? ty.dz : ty.dx);
        if (span <= 0) span = body * ri(3, 8);
        Path &p = w.path[w.npath];
        p.cx = w.obj[i].x; p.cz = w.obj[i].z;
        p.rx = span * ri(60, 100) / 100; p.rz = span * ri(60, 100) / 100;
        // keep the wander inside the walls
        int32_t room = w.L->half - body;
        if (disc) room = room * 7 / 10;
        int32_t mx = room - (p.cx < 0 ? -p.cx : p.cx), mz = room - (p.cz < 0 ? -p.cz : p.cz);
        if (p.rx > mx) p.rx = mx > 0 ? mx : 0;
        if (p.rz > mz) p.rz = mz > 0 ? mz : 0;
        int64_t v = (int64_t)body * ((ty.flags & F_FAST) ? 220 : 80) / 100;   // mm a second
        if (ty.flags & F_VEHICLE) v = body * 2;
        p.fa = (uint16_t)(p.rx > 0 ? (v * 1000 / p.rx > 4000 ? 4000 : v * 1000 / p.rx) : 0);
        p.fb = (uint16_t)(p.rz > 0 ? (v * 1000 * ri(60, 140) / 100 / p.rz > 4000 ? 4000 : v * 1000 * ri(60, 140) / 100 / p.rz) : 0);
        p.pa = (uint16_t)r(); p.pb = (uint16_t)r();
        w.obj[i].path = (uint16_t)(++w.npath);
    }
    // a vehicle on a straight road: back and forth along x (axis 0) or z (axis 1)
    void drive(int i, int axis, int32_t amp, int32_t speed)
    {
        if (i < 0 || w.npath >= MAXPATH) return;
        Path &p = w.path[w.npath];
        p.cx = w.obj[i].x; p.cz = w.obj[i].z;
        p.rx = axis == 0 ? amp : 0; p.rz = axis == 1 ? amp : 0;
        uint16_t f = (uint16_t)((int64_t)speed * 1000 / amp);
        p.fa = axis == 0 ? f : 0; p.fb = axis == 1 ? f : 0;
        p.pa = (uint16_t)r(); p.pb = p.pa;
        w.obj[i].path = (uint16_t)(++w.npath);
    }
    int place(int t, int32_t x, int32_t z, int yaw = -1, int sp = 90)
    {
        int32_t rr = frad(t);
        if (!inside(x, z, rr)) return -1;
        if (!free_at(x, z, rr, sp)) return -1;
        int i = add(t, x, z, yaw);
        if (i >= 0 && (TYPES[t].flags & F_MOVER) && !(TYPES[t].flags & F_VEHICLE)) walk(i, 0);
        return i;
    }
    void rnd_disc(int32_t cx, int32_t cz, int32_t radius, int32_t &x, int32_t &z)
    {
        for (int k = 0; k < 8; k++) {
            x = ri(-radius, radius); z = ri(-radius, radius);
            if ((int64_t)x * x + (int64_t)z * z <= (int64_t)radius * radius) break;
        }
        x += cx; z += cz;
    }
    void mix(const uint8_t *types, int nt, int count, int32_t cx, int32_t cz, int32_t radius, int sp = 90)
    {
        for (int tries = 0; count > 0 && tries < count * 10 + 40; tries++) {
            int32_t x, z;
            rnd_disc(cx, cz, radius, x, z);
            if (place(types[r() % nt], x, z, -1, sp) >= 0) count--;
        }
    }
    void scatter(int t, int count, int32_t cx, int32_t cz, int32_t radius, int sp = 90) { uint8_t a = (uint8_t)t; mix(&a, 1, count, cx, cz, radius, sp); }
    void mix_rect(const uint8_t *types, int nt, int count, int32_t x0, int32_t z0, int32_t x1, int32_t z1, int sp = 90)
    {
        for (int tries = 0; count > 0 && tries < count * 10 + 40; tries++)
            if (place(types[r() % nt], ri(x0, x1), ri(z0, z1), -1, sp) >= 0) count--;
    }
    // a row of things every `step` mm from (x0,z0) to (x1,z1), facing `yaw`
    void row(int t, int32_t x0, int32_t z0, int32_t x1, int32_t z1, int32_t step, int yaw, int jitter = 0)
    {
        int32_t dx = x1 - x0, dz = z1 - z0, L = isqrt64((int64_t)dx * dx + (int64_t)dz * dz);
        int n = step > 0 ? L / step : 0;
        for (int k = 0; k <= n; k++) {
            int32_t x = x0 + (int32_t)((int64_t)dx * k / (n ? n : 1)), z = z0 + (int32_t)((int64_t)dz * k / (n ? n : 1));
            if (jitter) { x += ri(-jitter, jitter); z += ri(-jitter, jitter); }
            place(t, x, z, yaw, 80);
        }
    }
    // ---- hand-built places
    int32_t top_of(int s) const
    {
        const Obj &o = w.obj[s];
        const ObjType &t = TYPES[o.type];
        if (t.coll == C_CHAIR) return o.y + (int32_t)t.dy * 53 / 100;
        return o.y + (int32_t)t.dy;
    }
    // exactly here: yaw 0..255, on: the thing it sits on (-1 the floor); roll/pitch 90 lay it on its side
    int put(int t, int32_t x, int32_t z, int32_t y = 0, int yaw = 0, int on = -1, int pitch = 0, int roll = 0)
    {
        int i = add(t, x, z, yaw < 0 ? (int)(r() & 255) : yaw);
        if (i < 0) return -1;
        Obj &o = w.obj[i];
        if (roll == 90 || roll == -90) y += (int32_t)TYPES[t].dx / 2;
        if (pitch == 90 || pitch == -90) y += (int32_t)TYPES[t].dz / 2;
        o.y = (int16_t)y; o.pitch = (int8_t)pitch; o.roll = (int8_t)roll; o.on = (uint16_t)(on >= 0 ? on + 1 : 0);
        return i;
    }
    int on_top(int t, int sup, int32_t x, int32_t z, int yaw = -1, int roll = 0) { return put(t, x, z, top_of(sup), yaw, sup, 0, roll); }
    // a board whose top runs from (x0,y0,z0) up to (x1,y1,z1): its length should match the type's
    int ramp(int t, int32_t x0, int32_t y0, int32_t z0, int32_t x1, int32_t y1, int32_t z1, int on = -1)
    {
        float dx = (float)(x1 - x0), dy = (float)(y1 - y0), dz = (float)(z1 - z0);
        float lh = sqrtf(dx * dx + dz * dz);
        int yaw = (int)lrintf(atan2f(dx, dz) * (256 / 6.2831853f)) & 255;
        int pitch = -(int)lrintf(atan2f(dy, lh) * (180 / 3.14159265f));
        float yw = yaw * (6.2831853f / 256), ph = pitch * (3.14159265f / 180);
        // the top's middle is where it should be: the base sits a thickness below it, along the board's own up
        float th = (float)TYPES[t].dy;
        V3 up = qrot(qmul(qyaw(yw), qaxis(V3(1, 0, 0), ph)), V3(0, th, 0));
        float mx = (x0 + x1) * 0.5f - up.x, my = (y0 + y1) * 0.5f - up.y, mz = (z0 + z1) * 0.5f - up.z;
        int i = add(t, (int32_t)lrintf(mx), (int32_t)lrintf(mz), yaw);
        if (i < 0) return -1;
        Obj &o = w.obj[i];
        o.y = (int16_t)lrintf(my); o.pitch = (int8_t)pitch; o.roll = 0; o.on = (uint16_t)(on >= 0 ? on + 1 : 0);
        return i;
    }
    bool place_at(int t, int32_t x, int32_t z, int32_t y, int on, int sp)
    {
        int32_t rr = frad(t);
        if (!inside(x, z, rr) || !free_at(x, z, rr, sp, y)) return false;
        int i = add(t, x, z, -1);
        if (i < 0) return false;
        w.obj[i].y = (int16_t)y;
        w.obj[i].on = (uint16_t)(on >= 0 ? on + 1 : 0);
        return true;
    }
    // things spilled along a line (a trail of cereal, a broken necklace), on the floor or on something
    void trail(const uint8_t *types, int nt, int count, int32_t x0, int32_t z0, int32_t x1, int32_t z1, int32_t jit, int on = -1, int sp = 70)
    {
        int32_t y = on >= 0 ? top_of(on) : 0;
        for (int k = 0, tries = 0; k < count && tries < count * 8; tries++) {
            int32_t x = x0 + (int32_t)((int64_t)(x1 - x0) * k / (count > 1 ? count - 1 : 1)) + ri(-jit, jit);
            int32_t z = z0 + (int32_t)((int64_t)(z1 - z0) * k / (count > 1 ? count - 1 : 1)) + ri(-jit, jit);
            if (place_at(types[r() % nt], x, z, y, on, sp) || tries % 8 == 7) k++;
        }
    }
    // a heap of things in a little circle
    void pile(const uint8_t *types, int nt, int count, int32_t cx, int32_t cz, int32_t rad_, int on = -1, int sp = 70)
    {
        int32_t y = on >= 0 ? top_of(on) : 0;
        for (int tries = 0; count > 0 && tries < count * 10; tries++) {
            int32_t x, z;
            rnd_disc(cx, cz, rad_, x, z);
            if (place_at(types[r() % nt], x, z, y, on, sp)) count--;
        }
    }
    // things put out on a surface's top, within its footprint (it must be square to the world)
    void spread(const uint8_t *types, int nt, int count, int sup, int32_t margin, int sp = 80)
    {
        const Obj &s = w.obj[sup];
        const ObjType &t = TYPES[s.type];
        bool turned = (s.yaw & 64) != 0;
        int32_t hx = (int32_t)(turned ? t.dz : t.dx) / 2 - margin, hz = (int32_t)(turned ? t.dx : t.dz) / 2 - margin;
        int32_t y = top_of(sup);
        for (int tries = 0; count > 0 && tries < count * 12; tries++)
            if (place_at(types[r() % nt], s.x + ri(-hx, hx), s.z + ri(-hz, hz), y, sup, sp)) count--;
    }
    void mat(uint8_t m) { if (w.ndec) w.dec[w.ndec - 1].mat = m; }   // the last decal's pattern
    void rect(uint32_t c, int32_t x0, int32_t z0, int32_t x1, int32_t z1)
    {
        if (w.ndec >= MAXDEC) return;
        w.dec[w.ndec++] = {D_RECT, c, x0 < x1 ? x0 : x1, z0 < z1 ? z0 : z1, x0 < x1 ? x1 : x0, z0 < z1 ? z1 : z0, 0};
    }
    void discd(uint32_t c, int32_t x, int32_t z, int32_t rad_) { if (w.ndec < MAXDEC) w.dec[w.ndec++] = {D_DISC, c, x, z, rad_, 0, 0}; }
    void ring(uint32_t c, int32_t x, int32_t z, int32_t ro, int32_t ri_) { if (w.ndec < MAXDEC) w.dec[w.ndec++] = {D_RING, c, x, z, ro, ri_, 0}; }
};
}  // namespace

#define L(...) { static const uint8_t a[] = {__VA_ARGS__}; list = a; nl = sizeof a; }

// The kitchen, at full size, and you are tiny: a family kitchen, 4.6 m square, packed. Three ways up:
//   the book stairs (rulers between three stacks of books) -> an orange toy track up to the kid's chair,
//   pulled out from the table -> a second track onto the breakfast table;
//   a plank leaning on the table's south side; a plank leaning on the counter by the fridge.
static void kitchen(Gen &g)
{
    const uint8_t *list;
    int nl;
    // ---- the floor: rugs and mats
    g.rect(0xC06A48, -520, -900, 1420, 640); g.mat(MT_KNIT);  // the dining rug: woven
    g.rect(0xE8B860, -440, -820, 1340, 560); g.mat(MT_FABRIC);
    g.rect(0xC06A48, -380, -760, 1280, 500); g.mat(MT_KNIT);
    g.discd(0x3A9AF0, -700, -1080, 560); g.mat(MT_FABRIC);    // the play rug: rings of colour
    g.ring(0xFFD030, -700, -1080, 560, 460); g.mat(MT_FABRIC);
    g.ring(0xFF5A90, -700, -1080, 340, 260); g.mat(MT_FABRIC);
    g.discd(0x50D880, -700, -1080, 140); g.mat(MT_FABRIC);
    g.rect(0x7A5A3A, 1050, -2290, 1950, -1960); g.mat(MT_CORK); // the doormat: coir
    g.rect(0x3A7AC8, -2250, 1360, 1580, 1640); g.mat(MT_KNIT);  // a runner along the counter
    g.rect(0xF0F0F0, -2250, 1480, 1580, 1520); g.mat(MT_KNIT);
    // ---- the counter along the north wall (tops at 900)
    int cupA = g.put(T_CUPBOARD, -1700, 2000, 0, 128);
    int stove = g.put(T_STOVE, -750, 2000, 0, 128);
    int sink = g.put(T_SINK, 50, 2000, 0, 128);
    int dr1 = g.put(T_DRAWERS, 800, 2000, 0, 128);
    int dr2 = g.put(T_DRAWERS, 1300, 2000, 0, 128);
    int fridge = g.put(T_FRIDGE, 1950, 1950, 0, 128);
    g.put(T_WCAB, -1700, 2125, 1450, 128);
    g.put(T_WCAB, 1050, 2125, 1450, 128);
    g.put(T_WINDOW, 50, 2270, 1050, 128);
    g.put(T_PLANT2, -130, 2200, 1080, 0);
    g.put(T_PLANT2, 230, 2200, 1080, 60);
    g.put(T_WCLOCK, -750, 2280, 1650, 128);
    g.put(T_CALENDAR, -2285, 700, 1150, 64);
    g.on_top(T_KETTLE, cupA, -2000, 1960, 140);
    g.on_top(T_TOWEL, cupA, -2180, 2170, 0);
    g.on_top(T_COOKIEJAR, cupA, -1560, 2160, 0);
    g.on_top(T_TOASTER, cupA, -1300, 1920, 128);
    g.on_top(T_MUG, cupA, -1800, 1810, 30);
    L(T_CRUMB, T_CROUTON) g.pile(list, nl, 8, -1450, 1830, 90, cupA);
    int pan = g.on_top(T_FRYPAN, stove, -750, 1940, 128);
    g.on_top(T_FEGG, pan, -750, 2050, 20);
    g.on_top(T_DISHRACK, sink, 330, 2050, 128);
    g.on_top(T_MUG, sink, -280, 1850, 100);
    g.on_top(T_TEACUP, sink, -120, 2170, 0);
    g.on_top(T_SPOON, sink, -330, 2050, 10);
    int board = g.on_top(T_CHOPBOARD, dr1, 800, 1940, 0);
    g.on_top(T_CARROT, board, 730, 1900, 70);
    g.on_top(T_CARROT, board, 780, 1980, 60);
    g.on_top(T_TOMATO, board, 900, 1880, 0);
    g.on_top(T_TOMATO, board, 900, 2000, 0);
    for (int k = 0; k < 4; k++) g.on_top(T_SPICE, dr1, 620 + k * 60, 2220, 0);
    L(T_PEPPERCORN, T_CORN) g.pile(list, nl, 10, 700, 1790, 60, dr1);
    g.on_top(T_MICROWAVE, dr2, 1300, 2100, 128);
    g.on_top(T_JAM, dr2, 1110, 1800, 0);
    L(T_SUGAR, T_COIN, T_COFFEE, T_COFFEE) g.trail(list, nl, 8, 1300, 1760, 1480, 1840, 25, dr2);
    g.on_top(T_POTPLANT, fridge, 1950, 1950, 0);
    // ---- the west wall: a low bookshelf, a window
    int shelf = g.put(T_SHELF, -2150, 900, 0, 64);
    g.on_top(T_POTPLANT, shelf, -2150, 500, 0);
    g.on_top(T_CLOCK, shelf, -2160, 870, 64);
    g.on_top(T_BOOK, shelf, -2150, 1180, 70);
    g.on_top(T_RADIO, shelf, -2150, 1380, 64);
    g.put(T_WINDOW, -2270, -800, 1000, 64);
    g.put(T_WINDOW, 2270, -300, 1000, 192);
    g.put(T_DOOR, 1500, -2270, 0, 0);
    // ---- the table and the chairs round it
    int table = g.put(T_TABLE, 450, -150, 0, 0);
    g.put(T_CHAIR, 100, -800, 0, 0);
    int chairN = g.put(T_CHAIR, 450, 500, 0, 128);
    g.on_top(T_CUSHION, chairN, 450, 500, 10);
    g.put(T_CHAIR, 1450, -380, 0, 192);
    int kidchair = g.put(T_CHAIR, -1568, -150, 0, 64);           // pulled out from the table: the way up
    // ---- the book stairs: three stacks east to west, rulers between, then the tracks
    const int32_t BZ = -1565, X1 = -714, X2 = -1182, X3 = -1650;
    int b1 = g.put(T_BOOK, X1, BZ, 0, 64);
    int b2 = g.put(T_BOOK, X2, BZ, 0, 66);
    b2 = g.put(T_BOOK, X2, BZ, 35, 61, b2);
    int b3 = g.put(T_BOOK, X3, BZ, 0, 62);
    b3 = g.put(T_BOOK, X3, BZ, 35, 66, b3);
    b3 = g.put(T_BOOK, X3, BZ, 70, 64, b3);
    g.ramp(T_RULER, -301, 0, BZ, X1 + 115, 37, BZ);
    g.ramp(T_RULER, X1 - 55, 35, BZ, X2 + 115, 72, BZ, b1);
    g.ramp(T_RULER, X2 - 55, 70, BZ, X3 + 115, 107, BZ, b2);
    g.ramp(T_TRACK, X3, 105, BZ + 50, X3, 480, -375, b3);
    g.ramp(T_TRACK, -1418, 477, -150, -250, 753, -150, kidchair);
    L(T_SPRINK_P, T_POPCORN, T_SUGARX, T_BEAD2) g.trail(list, nl, 4, X1 - 70, BZ + 50, X1 + 70, BZ + 50, 8, b1);
    g.trail(list, nl, 4, X2 - 70, BZ - 50, X2 + 70, BZ - 50, 8, b2);
    g.on_top(T_COIN, b2, X2 + 30, BZ + 45, 0);
    g.on_top(T_NINEV, b3, X3 - 70, BZ - 45, 74, 90);
    L(T_CRUMB, T_LOOP, T_LOOP2, T_GUMMY_R, T_JELLYBEAN) g.pile(list, nl, 12, -1650, -150, 150, kidchair);
    // ---- the two planks
    g.ramp(T_PLANK17, 800, 0, -2074, 800, 753, -550);
    g.ramp(T_PLANK, 1300, 0, -85, 1300, 903, 1700);
    // ---- breakfast, half eaten
    int p1 = g.on_top(T_PLATE, table, 100, -400, 0);
    int p2 = g.on_top(T_PLATE, table, 800, -400, 0);
    int p3 = g.on_top(T_PLATE, table, 100, 100, 0);
    g.on_top(T_TOAST, p1, 80, -390, 20);
    g.on_top(T_FEGG, p2, 810, -400, 100);
    L(T_BERRY) g.pile(list, nl, 9, 100, 100, 80, p3);
    L(T_CRUMB) g.pile(list, nl, 5, 120, -420, 90, p1);
    g.on_top(T_NAPKIN, table, -100, -420, 0);
    g.on_top(T_FORK, table, -100, -420, 64);
    g.on_top(T_KNIFE, table, 990, -400, 64);
    g.on_top(T_SPOON, table, 290, 100, 64);
    g.on_top(T_BOWL, table, 450, -360, 0);
    g.on_top(T_CEREAL, table, 470, -90, 70, 90);                // knocked over...
    L(T_LOOP, T_LOOP2, T_LOOP3) g.trail(list, nl, 22, 360, -100, -160, -170, 35, table);   // ...spilling toward the track
    g.trail(list, nl, 6, 420, -330, 560, -300, 25, table);
    g.on_top(T_GLASSMILK, table, 1000, -210, 0);
    g.on_top(T_JAM, table, 680, 20, 0);
    g.on_top(T_BUTTER, table, 270, 20, 10);
    g.on_top(T_KNIFE, table, 250, -60, 20);
    g.on_top(T_SALT, table, 520, 160, 0);
    g.on_top(T_PEPPER, table, 590, 180, 0);
    g.on_top(T_MUG, table, 1060, -430, 200);
    int news = g.on_top(T_NEWS, table, 920, 80, 10);
    g.on_top(T_KEYS, news, 880, 40, 90);
    g.on_top(T_TEACUP, news, 980, 160, 0);
    g.on_top(T_APPLE, table, 300, 170, 0);
    g.on_top(T_ORANGE, table, 380, 190, 0);
    g.on_top(T_BANANA, table, 720, 180, 40);
    L(T_SUGAR, T_COIN, T_CHERRY, T_GRAPE, T_CRUMB, T_DROP_R, T_DROP_B, T_ALMOND, T_RAISIN, T_PEANUT, T_POPCORN, T_GUMBALL_R) g.spread(list, nl, 40, table, 60, 70);
    // ---- under the table: what fell
    L(T_CRUMB, T_PEA, T_LOOP, T_LOOP2, T_POPCORN, T_RAISIN, T_DROP_R, T_DROP_Y, T_PEANUT, T_RICE, T_CROUTON, T_SUGARX) g.pile(list, nl, 60, 450, -150, 560);
    g.put(T_SPOON, 250, -300, 0, 50);
    g.put(T_NAPKIN, 900, -620, 0, 20);
    L(T_MARBLE, T_GUMBALL_B) g.pile(list, nl, 5, 650, 150, 180);
    // ---- the play rug: where you start (a feast of tiny things, then toys)
    g.put(T_DBATT, -450, -1170, 0, 0);
    g.put(T_NINEV, -930, -930, 0, 40, -1, 0, 90);
    g.put(T_BATTERY, -380, -900, 0, 50);
    g.put(T_BATTERY, -980, -1250, 0, 200);
    g.put(T_TEACUP, -520, -880, 0, 140, -1, 0, 90);                                 // a cup of sprinkles, tipped
    L(T_SPRINK_P, T_SPRINK_B, T_SPRINK_Y, T_SUGARX, T_GUMBALL_R, T_SUGARX) g.trail(list, nl, 12, -560, -900, -760, -1010, 25);
    g.trail(list, nl, 10, -570, -890, -800, -850, 25);
    g.trail(list, nl, 8, -540, -910, -640, -1150, 25);
    L(T_POPCORN, T_POPCORN, T_MALLOW_P, T_MALLOW_W) g.pile(list, nl, 20, -860, -1230, 140);
    L(T_RICE, T_SUGARX, T_CROUTON) g.trail(list, nl, 14, -400, -1280, -880, -1080, 30);
    L(T_MINIDIE, T_GUMBALL_R, T_GUMBALL_B, T_CROUTON, T_MALLOW_W) g.pile(list, nl, 22, -560, -1330, 190);
    L(T_CHOCCHIP, T_RAISIN, T_PEPPERCORN, T_TBRICK_Y, T_TBRICK_W, T_POPCORN, T_MINIDIE, T_SUGARX) g.pile(list, nl, 40, -700, -1080, 330);
    L(T_CORN, T_COFFEE) g.trail(list, nl, 10, -1100, -1150, -1000, -1400, 25);
    L(T_TBRICK_Y, T_TBRICK_W, T_LEGO, T_LEGO2, T_LEGO3) g.pile(list, nl, 22, -950, -780, 170);
    g.put(T_SUGAR, -280, -1380, 0, 20);                                              // the ants found a sugar cube
    for (int k = 0; k < 8; k++) { int a = g.put(T_ANT, -280 + (k % 4 - 2) * 50, -1380 + (k / 4 * 2 - 1) * 60, 0, -1); g.walk(a, 120 + k * 20); }
    L(T_GUMMY_R, T_GUMMY_G, T_GUMMY_Y, T_JELLYBEAN) g.pile(list, nl, 18, -200, -880, 150);
    L(T_DROP_R, T_DROP_B, T_DROP_Y) g.trail(list, nl, 12, -150, -1150, 220, -1000, 35);
    L(T_PEANUT, T_ALMOND) g.pile(list, nl, 10, -1080, -1260, 110);
    for (int r = 0; r < 3; r++)                                                       // a toy army, on parade
        for (int c = 0; c < 4; c++) g.put(T_SOLDIER, -1150 + c * 55, -700 + r * 60, 0, 0);
    g.put(T_DINO, -1320, -1000, 0, 40);
    g.put(T_DINO, -20, -1450, 0, 200);
    L(T_BOUNCY, T_MARBLE, T_DIE) g.pile(list, nl, 9, 120, -1300, 150);
    g.put(T_CCUBE, -1000, -1450, 0, 20);
    g.put(T_CCUBE, 280, -1700, 0, 70);
    int t1 = g.put(T_BLOCK_R, -1300, -1260, 0, 10);
    t1 = g.put(T_BLOCK_B, -1300, -1260, 50, 30, t1);
    g.put(T_BLOCK_Y, -1300, -1260, 100, 0, t1);
    int t2 = g.put(T_BLOCK_Y, -1180, -1380, 0, 50);
    g.put(T_BLOCK_R, -1180, -1380, 50, 20, t2);
    g.put(T_TOYCAR, -400, -680, 0, 40);
    g.put(T_TOYCAR, 160, -1850, 0, 170);
    g.put(T_DUCK, -1350, -780, 0, 60);
    g.put(T_TEDDY, -2080, -2080, 0, 32);
    g.put(T_ROBOT, -1950, -1150, 0, 160);
    int colb = g.put(T_COLBOOK, -1950, -1500, 0, 20);
    L(T_CRAYON) g.pile(list, nl, 2, -1950, -1500, 90, colb);
    L(T_CHALK) g.trail(list, nl, 1, -1800, -1700, -1750, -1600, 20);
    g.put(T_PIGGY, -300, -1850, 0, 140);
    L(T_COIN) g.trail(list, nl, 10, -360, -1760, -560, -1450, 40);
    L(T_BEAD, T_BEAD2) g.trail(list, nl, 10, -1050, -1850, -800, -2000, 20);       // a broken necklace
    g.trail(list, nl, 10, -780, -2000, -500, -1980, 20);
    g.put(T_YARN, -2000, -1750, 0, 0);
    g.put(T_SOCK, -1450, -1900, 0, 100);
    // ---- by the door: coats off, shopping dropped
    g.put(T_SNEAKER, 1700, -2080, 0, 20);
    g.put(T_SNEAKER, 1850, -2020, 0, 230);
    g.put(T_SLIPPER, 1150, -2120, 0, 10);
    g.put(T_SLIPPER, 1290, -2180, 0, 245);
    g.put(T_UMBRELLA, 1900, -1650, 0, 60);
    g.put(T_BAG, 1750, -1300, 0, 64, -1, 0, 90);
    L(T_APPLE, T_ORANGE, T_CAN, T_LEMON, T_TOMATO, T_EGG) g.trail(list, nl, 9, 1580, -1280, 1100, -800, 70);
    g.put(T_KBIN, 2150, -1000, 0, 192);
    // ---- the cat's corner, by the fridge
    g.put(T_CATBED, 1870, 1050, 0, 0);
    g.put(T_PETBOWL, 1650, 1420, 0, 0);
    L(T_CRUMB) g.pile(list, nl, 6, 1650, 1420, 50);
    g.place(T_CAT, 700, -1300);
    g.place(T_MOUSE, -600, 1350);
    g.place(T_MOUSE, 1650, 600);
    // ---- odds and ends round the room
    g.put(T_BROOM, 2180, 400, 0, 64);
    g.put(T_BUCKET, -2050, 1450, 0, 0);
    L(T_MATCH, T_CROUTON, T_CROUTON) g.trail(list, nl, 5, -950, 1500, -550, 1480, 50);   // in front of the stove
    L(T_CRUMB) g.pile(list, nl, 12, -1300, 1500, 150);                              // under the toaster
    L(T_SCREW, T_NUT, T_NUT, T_WASHR, T_STAPLE) g.pile(list, nl, 22, -1850, 150, 200); // the toolbox drawer
    L(T_BELL, T_PIN, T_CLIP) g.pile(list, nl, 6, -1700, 450, 120);
    L(T_BUTTON) g.pile(list, nl, 10, -1750, -650, 150);
    L(T_PILL) g.pile(list, nl, 9, 150, 1450, 130);                                  // dropped by the sink
    L(T_SEED) g.pile(list, nl, 12, -2080, -800, 140);                               // under the west window
    L(T_COIN, T_BUTTON, T_CLIP, T_GUMBALL_R) g.trail(list, nl, 12, -800, 500, 300, 1150, 50);
    L(T_GUMBALL_R, T_GUMBALL_B, T_MARBLE) g.pile(list, nl, 8, -350, 350, 130);
    g.put(T_SPOOL, -1050, 300, 0, 0);
    g.put(T_THIMBLE, -960, 380, 0, 0);
    g.put(T_ERASER, -1100, 900, 0, 80);
    g.put(T_CORK, 1700, 250, 0, 0);
    L(T_GRAPE, T_CHERRY) g.trail(list, nl, 6, 1500, 800, 1900, 650, 50);
}

static void garden(Gen &g)
{
    const uint8_t *list;
    int nl;
    g.rect(0xC8C0B0, -7000, -20000, 7000, -13000);                                        // the patio
    for (int k = 0; k < 7; k++) g.rect(0xB8B0A0, -7000 + k * 2000, -20000, -6900 + k * 2000, -13000);
    g.rect(0xDCCDA4, -1100, -13000, 1100, 14000);                                         // the path
    g.discd(0xDCCDA4, 0, 2000, 3500);
    g.rect(0x7A5A3A, -20000, -12000, -17000, 17000);                                      // flower beds
    g.rect(0x7A5A3A, 17000, -12000, 20000, 9000);
    g.rect(0x7A5A3A, -15000, 8000, -7000, 17000);                                         // the vegetable patch
    for (int k = 0; k < 6; k++) g.rect(0x5A9A3A, -14500 + k * 1400, 8500, -14000 + k * 1400, 16500);
    g.discd(0x9A9A90, 9000, 7000, 3000);                                                  // the pond
    g.discd(0x5AA8E0, 9000, 7000, 2600);
    g.discd(0xE8D8A0, -12000, -10000, 2600);                                              // sand round the sandpit
    // the big things
    g.add(T_SHED, 15500, 15500, 160);
    g.add(T_TRAMPOLINE, 10000, -5000, 0);
    g.add(T_PICNIC, -8500, -4000, 0);
    g.add(T_KENNEL, 14500, 2500, 200);
    g.add(T_SANDPIT, -12000, -10000, 0);
    g.add(T_BIRDBATH, 4000, 2000, 0);
    g.add(T_PARASOL, -3500, -16500, 0);
    g.add(T_BBQ, 4500, -17500, 0);
    g.add(T_BENCH, -4000, 6000, 64);
    g.add(T_BENCH, 0, 14500, 128);
    for (int k = 0; k < 3; k++) g.place(T_DECKCHAIR, -5500 + k * 1600, -14500, 128);
    for (int k = 0; k < 12; k++) { g.place(T_BUSH, -18800, -10000 + k * 2400); g.place(T_BUSH, 18800, -11000 + k * 1800); }
    for (int k = 0; k < 8; k++) g.place(T_BUSH, -16000 + k * 4000, 18800);
    L(T_YOUNGTREE) g.mix(list, nl, 9, 0, 3000, 15000, 160);
    // animals and children
    g.place(T_DOG, 12000, 0);
    g.place(T_DOG, -6000, 10000);
    for (int k = 0; k < 3; k++) { int32_t x, z; g.rnd_disc(0, 0, 12000, x, z); g.place(T_KID, x, z); }
    for (int k = 0; k < 2; k++) { int32_t x, z; g.rnd_disc(0, -8000, 6000, x, z); g.place(T_CAT, x, z); }
    for (int k = 0; k < 5; k++) { int32_t x, z; g.rnd_disc(0, 0, 16000, x, z); g.place(T_RABBIT, x, z); }
    for (int k = 0; k < 4; k++) { int32_t x, z; g.rnd_disc(0, 0, 16000, x, z); g.place(T_HEDGEHOG, x, z); }
    for (int k = 0; k < 8; k++) { int32_t x, z; g.rnd_disc(0, 0, 17000, x, z); g.place(T_PIGEON, x, z); }
    L(T_BICYCLE, T_BARROW, T_BICYCLE) g.mix(list, nl, 5, 0, 0, 16000, 120);
    // the garden's clutter
    L(T_BUCKET, T_BEACHBALL, T_BLOCK_R, T_BLOCK_B, T_TOYCAR, T_DUCK, T_FRISBEE, T_BUCKET) g.mix(list, nl, 40, -12000, -10000, 4500);   // round the sandpit
    L(T_APPLE, T_COOKIE, T_TEACUP, T_MUG, T_DONUT, T_LOAF, T_CHEESE, T_MELON, T_ORANGE) g.mix(list, nl, 40, -8500, -4000, 3500);          // the picnic
    L(T_POTPLANT, T_WATERCAN, T_GNOME, T_BUCKET, T_HOSE, T_POTPLANT) g.mix(list, nl, 30, 0, -16000, 7000);                                  // the patio
    L(T_DAISY, T_TULIP, T_DAISY, T_GNOME) g.mix_rect(list, nl, 120, -19800, -11500, -17200, 16500, 80);
    g.mix_rect(list, nl, 70, 17200, -11500, 19800, 8500, 80);
    L(T_DAISY, T_TULIP, T_PEBBLE) g.mix(list, nl, 50, 9000, 7000, 4200, 80);
    L(T_GNOME, T_WATERCAN, T_BEACHBALL, T_FRISBEE, T_BUCKET, T_HOSE, T_POTPLANT, T_BLOCK_Y, T_DUCK, T_TEDDY, T_TOYCAR, T_SNEAKER, T_BOOK, T_MUG,
      T_APPLE, T_SLIPPER, T_YARN, T_CAN, T_BROOM, T_RADIO, T_KETTLE, T_CHAIR, T_KBIN)
    g.mix(list, nl, 260, 0, 0, 19000);
    L(T_APPLE, T_ORANGE, T_MUG, T_TEACUP, T_COOKIE, T_BLOCK_R, T_BLOCK_B, T_BLOCK_Y, T_DUCK, T_TOYCAR, T_CAN, T_EGG, T_LEMON, T_DONUT, T_CHEESE, T_YARN,
      T_CLOCK, T_BANANA, T_CRAYON, T_PENCIL, T_SPOOL, T_TEDDY, T_SNEAKER, T_SLIPPER, T_KETTLE, T_LOAF, T_CARTON, T_MATCHBOX, T_ERASER)
    g.mix(list, nl, 150, 0, -15000, 6500, 80);
    g.mix(list, nl, 120, 0, 0, 19000, 80);
    L(T_PEBBLE, T_ACORN, T_PINECONE, T_LADYBUG, T_SNAIL, T_COIN, T_CAP, T_DAISY, T_TULIP, T_COOKIE, T_APPLE, T_BLOCK_R, T_CRAYON, T_PENCIL)
    g.mix(list, nl, 120, 0, -14000, 6000, 80);
    g.mix(list, nl, 160, 0, 0, 19500, 80);
}

static void town(Gen &g)
{
    const uint8_t *list;
    int nl;
    const uint32_t ROAD = 0x5A626C, LINE = 0xF0F0E8, WALK = 0xDCD6CA, GRASS = 0x6AAE52;
    // parks in the four quarters, roads over them
    g.rect(GRASS, -70000, -70000, -24000, -24000);
    g.rect(GRASS, 24000, 24000, 70000, 70000);
    g.rect(GRASS, 30000, -66000, 66000, -30000);
    g.rect(WALK, -120000, -9000, 120000, 9000);
    g.rect(WALK, -9000, -120000, 9000, 120000);
    g.rect(ROAD, -120000, -6000, 120000, 6000);
    g.rect(ROAD, -6000, -120000, 6000, 120000);
    for (int k = -11; k <= 11; k++) { g.rect(LINE, k * 10000 - 2000, -200, k * 10000 + 2000, 200); g.rect(LINE, -200, k * 10000 - 2000, 200, k * 10000 + 2000); }
    g.discd(0xD8CCB0, 0, 0, 22000);                                     // the market square
    g.ring(0xC8BCA0, 0, 0, 22000, 20500);
    g.ring(0xC8BCA0, 0, 0, 9000, 8200);
    // the square
    g.add(T_FOUNTAIN, 0, 0, 0);
    g.add(T_TOWER, 16000, 16000, 160);
    g.add(T_STATUE, -14000, 14000, 32);
    for (int k = 0; k < 10; k++) {
        static const int32_t C[10][2] = {{12000, 0}, {9700, 7000}, {3700, 11400}, {-3700, 11400}, {-9700, 7000}, {-12000, 0}, {-9700, -7000}, {-3700, -11400}, {3700, -11400}, {9700, -7000}};
        g.place(T_STALL, C[k][0], C[k][1], (k * 26 + 192) & 255);
    }
    g.add(T_KIOSK, -16000, -16000, 0);
    g.add(T_KIOSK, 15000, -17000, 0);
    // houses along the streets
    for (int side = 0; side < 4; side++)
        for (int k = 0; k < 8; k++) {
            int32_t a = 30000 + k * 11000, b = 17000;
            int t = (k + side) % 5 == 0 ? T_SHOP : ((k + side) & 1) ? T_HOUSE_A : T_HOUSE_B;
            int32_t x, z;
            int yaw;
            switch (side) {
                case 0: x = a; z = -b; yaw = 0; break;
                case 1: x = -a; z = b; yaw = 128; break;
                case 2: x = b; z = a; yaw = 192; break;
                default: x = -b; z = -a; yaw = 64; break;
            }
            g.place(t, x, z, yaw, 70);
            g.place(t == T_SHOP ? T_HOUSE_A : T_HOUSE_B, side < 2 ? x : -x, side < 2 ? -z : z, (yaw + 128) & 255, 70);
        }
    // lamps and trees along the pavements
    for (int k = -11; k <= 11; k++) {
        if (k > -3 && k < 3) continue;
        g.place(T_LAMPPOST, k * 10000, 8000, 0, 60);
        g.place(T_LAMPPOST, k * 10000 + 5000, -8000, 0, 60);
        g.place(T_LAMPPOST, 8000, k * 10000, 0, 60);
        g.place(T_LAMPPOST, -8000, k * 10000 + 5000, 0, 60);
        g.place(T_STREETTREE, k * 10000 + 5000, 13000, 0, 60);
        g.place(T_STREETTREE, -13000, k * 10000, 0, 60);
    }
    L(T_STREETTREE, T_BUSH, T_STREETTREE) g.mix_rect(list, nl, 40, -68000, -68000, -26000, -26000, 120);
    g.mix_rect(list, nl, 30, 26000, 26000, 68000, 68000, 120);
    g.mix_rect(list, nl, 24, 32000, -64000, 64000, -32000, 120);
    // traffic
    for (int k = 0; k < 5; k++) { int i = g.add(T_CAR_R + (k & 1 ? 2 : 0), -60000 + k * 30000, (k & 1) ? 3000 : -3000, 64); g.drive(i, 0, 40000, 9000); }
    for (int k = 0; k < 4; k++) { int i = g.add(k & 1 ? T_TAXI : T_CAR_R, (k & 1) ? 3000 : -3000, -60000 + k * 35000, 0); g.drive(i, 1, 40000, 9000); }
    { int i = g.add(T_BUS, 0, 3000, 64); g.drive(i, 0, 90000, 6000); }
    { int i = g.add(T_BUS, -3000, 0, 0); g.drive(i, 1, 90000, 6000); }
    L(T_CAR_B, T_VAN, T_CAR_B, T_SCOOTER) g.mix_rect(list, nl, 16, 30000, -8000, 110000, -6500, 110);
    g.mix_rect(list, nl, 16, -110000, 6500, -30000, 8000, 110);
    // people
    L(T_SHOPPER, T_POSTMAN, T_JOGGER, T_GRANDPA, T_SHOPPER, T_KID, T_DOG)
    g.mix(list, nl, 34, 0, 0, 30000, 110);
    g.mix(list, nl, 16, 0, 0, 100000, 110);
    L(T_PIGEON) g.mix(list, nl, 14, 0, 0, 20000);
    // the street furniture
    L(T_MAILBOX, T_HYDRANT, T_TCONE, T_LITTERBIN, T_BENCH, T_PHONEBOX, T_BICYCLE, T_TCONE, T_CRATE)
    g.mix(list, nl, 90, 0, 0, 60000);
    g.mix(list, nl, 80, 0, 0, 115000);
    // the start: a garden's worth of things on the south road
    L(T_GNOME, T_BUCKET, T_BEACHBALL, T_KBIN, T_TCONE, T_HYDRANT, T_CRATE, T_POTPLANT, T_TEDDY, T_WATERCAN, T_CHAIR, T_DOG, T_KID, T_BICYCLE, T_BARROW, T_HOSE, T_MAILBOX)
    g.mix(list, nl, 110, 0, -40000, 18000);
    g.mix(list, nl, 140, 0, 0, 110000);
    L(T_TEDDY, T_DUCK, T_BLOCK_R, T_BOOK, T_MUG, T_SNEAKER, T_BEACHBALL, T_KETTLE, T_TOASTER, T_RADIO, T_MELON, T_PINEAPPLE, T_APPLE)
    g.mix(list, nl, 130, 0, -40000, 14000, 80);
    g.mix(list, nl, 150, 0, 0, 115000, 80);
}

static void island(Gen &g)
{
    const uint8_t *list;
    int nl;
    const uint32_t ROAD = 0x6A6E70, FIELD_A = 0xC8B048, FIELD_B = 0x8AB040;
    // roads
    g.rect(ROAD, -9000, -650000, 9000, 600000);
    g.rect(ROAD, -600000, -9000, 600000, 9000);
    g.discd(0xD8CCB0, 0, -400000, 70000);                       // the village green
    g.discd(0x7AC05A, 0, -400000, 40000);
    // fields on the farm
    for (int k = 0; k < 8; k++) g.rect(k & 1 ? FIELD_A : FIELD_B, -560000 + k * 40000, 40000, -526000 + k * 40000, 260000);
    g.discd(0x9AC85A, 320000, -300000, 110000);                 // the fairground
    g.discd(0xB8D890, -150000, 480000, 130000);                 // the castle's hill
    // the village
    L(T_HOUSE_A, T_HOUSE_B, T_COTTAGE, T_SHOP, T_COTTAGE, T_HOUSE_A) g.mix(list, nl, 70, 0, -400000, 140000, 110);
    g.add(T_CHURCH, 60000, -380000, 192);
    g.add(T_APARTMENT, -80000, -470000, 0);
    g.add(T_APARTMENT, 90000, -480000, 32);
    g.add(T_TOWER, 0, -330000, 0);
    // the farm
    g.add(T_BARN, -380000, 300000, 30);
    g.add(T_WATERTOWER, -300000, 330000, 0);
    for (int k = 0; k < 3; k++) g.place(T_WINDMILL, -560000 + k * 70000, 330000, 0, 100);
    L(T_HAYBALE) g.mix(list, nl, 40, -380000, 150000, 140000);
    L(T_COW, T_SHEEP, T_SHEEP, T_HORSE, T_COW) g.mix(list, nl, 46, -380000, 150000, 160000);
    L(T_TRACTOR) g.mix(list, nl, 5, -380000, 150000, 150000);
    // the forest
    L(T_PINE, T_PINE, T_OAK, T_BOULDER, T_PINE) g.mix(list, nl, 140, 360000, 220000, 230000, 110);
    // the coast
    g.add(T_LIGHTHOUSE, 0, 720000, 0);
    for (int k = 0; k < 14; k++) {
        static const int32_t C[14][2] = {{700000, 120000}, {650000, -280000}, {420000, -580000}, {-120000, -705000}, {-500000, -520000}, {-690000, -160000},
                                         {-660000, 260000}, {-430000, 560000}, {150000, 700000}, {500000, 500000}, {690000, 100000}, {260000, -680000}, {-300000, -650000}, {-700000, 0}};
        g.place(T_BOAT, C[k][0], C[k][1], (k * 37) & 255);
    }
    // the fair
    g.add(T_FERRIS, 330000, -260000, 20);
    L(T_KIOSK, T_STALL, T_STALL, T_KIOSK, T_PARASOL, T_BENCH) g.mix(list, nl, 40, 320000, -300000, 100000);
    // the hill with a castle on it
    g.add(T_CASTLE, -150000, 480000, 10);
    g.add(T_HILL, 450000, -20000, 0);
    g.add(T_HILL, -480000, -300000, 0);
    g.add(T_MAST, 200000, 380000, 0);
    // trees and bushes everywhere
    L(T_OAK, T_PINE, T_STREETTREE, T_BUSH, T_BOULDER) g.mix(list, nl, 120, 0, 0, 720000, 110);
    // traffic and people
    for (int k = 0; k < 6; k++) { int i = g.add(k % 3 == 0 ? T_TRUCK : k % 3 == 1 ? T_BUS : T_CAR_R, (k & 1) ? 4000 : -4000, -560000 + k * 200000, 0); g.drive(i, 1, 280000, 14000); }
    for (int k = 0; k < 5; k++) { int i = g.add(k & 1 ? T_TRUCK : T_TAXI, -450000 + k * 200000, (k & 1) ? 4000 : -4000, 64); g.drive(i, 0, 260000, 14000); }
    L(T_SHOPPER, T_POSTMAN, T_JOGGER, T_GRANDPA, T_KID, T_DOG) g.mix(list, nl, 30, 0, -400000, 130000, 110);
    L(T_HOUSE_A, T_HOUSE_B, T_COTTAGE, T_BUS, T_STREETTREE, T_FOUNTAIN, T_STATUE, T_KIOSK, T_HAYBALE, T_BOULDER, T_BOAT) g.mix(list, nl, 120, 0, -150000, 450000, 110);
    // the start: a town's worth of things round the south of the village
    L(T_CAR_B, T_VAN, T_LAMPPOST, T_MAILBOX, T_PHONEBOX, T_STREETTREE, T_BENCH, T_BICYCLE, T_LITTERBIN, T_BUSH, T_TCONE, T_HYDRANT, T_SHED, T_TRAMPOLINE,
      T_PICNIC, T_KENNEL, T_STALL, T_SCOOTER, T_YOUNGTREE)
    g.mix(list, nl, 300, 0, -500000, 140000);
    g.mix(list, nl, 160, 0, -300000, 300000);
    g.mix(list, nl, 200, 0, 0, 700000);
    L(T_SHOPPER, T_KID, T_DOG, T_BENCH, T_BICYCLE, T_TCONE, T_GNOME, T_BUCKET, T_BEACHBALL, T_KBIN, T_CHAIR, T_HAYBALE)
    g.mix(list, nl, 200, 0, -520000, 90000, 80);
}

static void *g_scratch;
static size_t g_scratch_n;
void world_scratch(void *p, size_t n) { g_scratch = p; g_scratch_n = n; }

void World::build(int level)
{
    idx = level;
    L = &LEVELS[level];
    n = 0; npath = 0; ndec = 0;
    // the builder's scratch (12 KB): lent by the caller if it can (the CYD lends its triangle buffer
    // while a level loads), else borrowed from the heap
    bool own = !g_scratch || g_scratch_n < sizeof(Gen);
    void *mem = own ? ::operator new(sizeof(Gen), std::nothrow) : g_scratch;
    if (!mem) { n = 0; return; }
    Gen *gp = new (mem) Gen(*this);
    gp->begin(L->seed);
    switch (level) {
        case 0: kitchen(*gp); break;
        case 1: garden(*gp); break;
        case 2: town(*gp); break;
        default: island(*gp); break;
    }
    gp->~Gen();
    if (own) ::operator delete(mem);
}

Q4 World::home_q(int i, float yaw) const
{
    const Obj &o = obj[i];
    Q4 q = qyaw(yaw);
    if (o.pitch) q = qmul(q, qaxis(V3(1, 0, 0), o.pitch * (3.14159265f / 180)));
    if (o.roll) q = qmul(q, qaxis(V3(0, 0, 1), o.roll * (3.14159265f / 180)));
    return q;
}

V3 World::home_pos(int i, float t, float *yaw, float *speed) const
{
    const Obj &o = obj[i];
    const ObjType &ty = TYPES[o.type];
    float y = ty.dy * 0.0005f;
    if (!o.path) {
        float yw = o.yaw * (6.2831853f / 256);
        if (yaw) *yaw = yw;
        if (speed) *speed = 0;
        V3 base(o.x * 0.001f, o.y * 0.001f, o.z * 0.001f);
        if (!o.pitch && !o.roll) return base + V3(0, y, 0);
        return base + qrot(home_q(i, yw), V3(0, y, 0));
    }
    const Path &p = path[o.path - 1];
    float a = p.fa * 0.001f * t + p.pa * (6.2831853f / 65536), b = p.fb * 0.001f * t + p.pb * (6.2831853f / 65536);
    float x = p.cx * 0.001f + p.rx * 0.001f * sinf(a), z = p.cz * 0.001f + p.rz * 0.001f * sinf(b);
    float vx = p.rx * 0.001f * p.fa * 0.001f * cosf(a), vz = p.rz * 0.001f * p.fb * 0.001f * cosf(b);
    if (yaw) *yaw = atan2f(vx, vz);
    if (speed) *speed = sqrtf(vx * vx + vz * vz);
    return V3(x, y, z);
}

bool World::inside(float x, float z, float m) const
{
    float h = L->half * 0.001f - m;
    if (L->floor == FL_ISLAND) return x * x + z * z < h * h;
    return x > -h && x < h && z > -h && z < h;
}

void fmt_size(char *o, int n, float d)
{
    if (d < 1) { int mm = (int)(d * 1000 + 0.5f); if (mm % 10) snprintf(o, n, "%d cm %d mm", mm / 10, mm % 10); else snprintf(o, n, "%d cm", mm / 10); }
    else if (d < 100) { int cm = (int)(d * 100 + 0.5f); if (cm % 100) snprintf(o, n, "%d m %d cm", cm / 100, cm % 100); else snprintf(o, n, "%d m", cm / 100); }
    else snprintf(o, n, "%d m", (int)(d + 0.5f));
}

