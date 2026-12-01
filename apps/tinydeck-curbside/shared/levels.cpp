// CURBSIDE: the cars and the twenty levels. Each level is a few lines on top of builders that lay out
// lots, streets and garages the way they are in life (bays 2.4 to 2.6 m by 5, aisles of 6 to 7 m,
// lanes of 3.5 m), then dress them (trees, stains, drains) from a seed, so both chips make the same.
#include "level.h"
#include "pars.h"
#include <string.h>

namespace cb {

const CarSpec PLAYER[NPLAYER] = {
    // name     kind         model    drive  hl     hw    wb    ax    track lock   mass  power   fmax   paint     stars
    {"Pip",     "Hatchback", M_HATCH, D_FWD, 2.025f, 0.88f, 2.55f, 0.03f, 1.52f, 0.663f, 1150, 70e3f, 6500, 0xFF9F0A, 0},
    {"Arden",   "Saloon",    M_SEDAN, D_FWD, 2.33f, 0.91f, 2.80f, 0.05f, 1.56f, 0.620f, 1450, 110e3f, 8000, 0x0A84FF, 10},
    {"Bramble", "SUV",       M_SUV,   D_AWD, 2.38f, 0.96f, 2.85f, 0.04f, 1.62f, 0.600f, 1900, 150e3f, 10500, 0xFF453A, 22},
    {"Vela",    "Coupe",     M_COUPE, D_RWD, 2.23f, 0.93f, 2.70f, 0.00f, 1.60f, 0.580f, 1500, 260e3f, 11500, 0xFFD60A, 36},
};
const float MODEL_HL[M_COUNT] = {2.025f, 2.33f, 2.38f, 2.23f, 2.55f, 2.65f};
const float MODEL_HW[M_COUNT] = {0.88f, 0.91f, 0.96f, 0.93f, 0.99f, 0.98f};

namespace {

// the parked cars' colours: quiet ones, so the car you drive and the bay are what stands out
const uint32_t PARKED[] = {0xE9E9E6, 0xF2F1EC, 0xB8BCC2, 0x9DA3AA, 0x5A5F66, 0x2B2E33, 0x1C1D20,
                           0x34425A, 0x6E2E2E, 0xC9BCA2, 0x7A8574, 0x8A7F73, 0x4E5B6B, 0xD9D4C7};
const uint32_t PAINT_W = 0xE8E6DE, PAINT_Y = 0xE6B530;

struct B {
    Level &L;
    Rng rng;
    float clen;   // the player's car, bumper to bumper

    Prim &prim(uint8_t kind)
    {
        static Prim spare;
        if (L.np >= MAXPRIM) return spare;
        Prim &p = L.p[L.np++];
        memset(&p, 0, sizeof p);
        p.kind = kind;
        return p;
    }
    void shape_box(uint8_t what, float x, float y, float a, float hx, float hy, float cut)
    {
        if (L.ns >= MAXSHAPE) return;
        Shape &s = L.s[L.ns++];
        s.type = SH_BOX, s.what = what;
        s.f = Frame(x, y, a);
        s.hx = hx, s.hy = hy, s.r = cut;
        s.br = sqrtf(hx * hx + hy * hy);
    }
    void shape_circle(uint8_t what, float x, float y, float r)
    {
        if (L.ns >= MAXSHAPE) return;
        Shape &s = L.s[L.ns++];
        s.type = SH_CIRCLE, s.what = what;
        s.f = Frame(x, y, 0);
        s.hx = s.hy = 0, s.r = r, s.br = r;
    }
    // ---- ground
    void area(uint8_t mat, float x0, float y0, float x1, float y1, float r = 0, uint32_t rgb = 0)
    {
        Prim &p = prim(P_AREA);
        p.mat = mat, p.x = (x0 + x1) / 2, p.y = (y0 + y1) / 2, p.hx = fabsf(x1 - x0) / 2, p.hy = fabsf(y1 - y0) / 2, p.r = r, p.rgb = rgb;
    }
    void area_rot(uint8_t mat, float x, float y, float a, float hx, float hy, float r = 0, uint32_t rgb = 0)
    {
        Prim &p = prim(P_AREA);
        p.mat = mat, p.x = x, p.y = y, p.a = a, p.hx = hx, p.hy = hy, p.r = r, p.rgb = rgb;
    }
    void line(float x0, float y0, float x1, float y1, float w = 0.12f, uint32_t rgb = PAINT_W, float dash = 0, float gap = 0)
    {
        Prim &p = prim(P_LINE);
        p.x = x0, p.y = y0, p.x2 = x1, p.y2 = y1, p.w = w, p.rgb = rgb, p.hx = dash, p.hy = gap;
    }
    void arrow(float x, float y, float a, float l = 2.2f)
    {
        Prim &p = prim(P_ARROW);
        p.x = x, p.y = y, p.a = a, p.hx = l, p.rgb = PAINT_W;
    }
    void stain(float x, float y, float r = 0.5f)
    {
        Prim &p = prim(P_STAIN);
        p.x = x, p.y = y, p.r = r, p.a = rng.r(0, PI);
        p.hx = r * rng.r(0.8f, 1.3f), p.hy = r * rng.r(0.5f, 0.9f);
    }
    void drain(float x, float y, bool round = false)
    {
        Prim &p = prim(P_DRAIN);
        p.x = x, p.y = y, p.flags = round, p.hx = 0.32f, p.hy = round ? 0.32f : 0.2f;
    }
    // ---- things
    void car(float x, float y, float a, int model = -1, uint32_t rgb = 0)
    {
        if (model < 0) {
            static const uint8_t mix[] = {M_HATCH, M_SEDAN, M_SEDAN, M_SUV, M_SUV, M_HATCH, M_COUPE, M_VAN, M_PICKUP, M_SEDAN};
            model = mix[rng.i(sizeof mix)];
        }
        if (!rgb) rgb = PARKED[rng.i(sizeof PARKED / sizeof PARKED[0])];
        Prim &p = prim(P_CAR);
        p.x = x, p.y = y, p.a = a, p.model = (uint8_t)model, p.rgb = rgb;
        p.hx = MODEL_HL[model], p.hy = MODEL_HW[model];
        shape_box(W_CAR, x, y, a, p.hx, p.hy, 0.3f);
    }
    void wall(float x0, float y0, float x1, float y1, uint32_t rgb = 0)   // an axis-aligned block
    {
        Prim &p = prim(P_WALL);
        p.x = (x0 + x1) / 2, p.y = (y0 + y1) / 2, p.hx = (x1 - x0) / 2, p.hy = (y1 - y0) / 2, p.rgb = rgb;
        shape_box(W_WALL, p.x, p.y, 0, p.hx, p.hy, 0);
    }
    void roof(float x0, float y0, float x1, float y1, bool solid = true, uint32_t rgb = 0)   // a building
    {
        area(MAT_ROOF, x0, y0, x1, y1, 0, rgb);
        if (solid) shape_box(W_WALL, (x0 + x1) / 2, (y0 + y1) / 2, 0, (x1 - x0) / 2, (y1 - y0) / 2, 0);
    }
    void pillar(float x, float y, float h = 0.35f)
    {
        Prim &p = prim(P_PILLAR);
        p.x = x, p.y = y, p.hx = p.hy = h;
        shape_box(W_PILLAR, x, y, 0, h, h, 0.04f);
    }
    void curb(float x0, float y0, float x1, float y1, float w = 0.22f)   // along a segment, w wide
    {
        float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
        float a = atan2f(dy, dx);
        Prim &p = prim(P_CURB);
        p.x = (x0 + x1) / 2, p.y = (y0 + y1) / 2, p.a = a, p.hx = l / 2, p.hy = w / 2;
        shape_box(W_CURB, p.x, p.y, a, p.hx, p.hy, 0);
    }
    void curb_box(float x0, float y0, float x1, float y1, uint8_t inside = MAT_GRASS, float r = 0.3f)   // a kerbed island
    {
        area(inside, x0, y0, x1, y1, r);
        Prim &p = prim(P_CURB);
        p.x = (x0 + x1) / 2, p.y = (y0 + y1) / 2, p.hx = (x1 - x0) / 2, p.hy = (y1 - y0) / 2, p.r = r, p.flags = 1;   // flags 1: a ring round an island
        // the physics: the four sides
        float w = 0.2f;
        shape_box(W_CURB, p.x, y0 + w / 2, 0, p.hx, w / 2, 0);
        shape_box(W_CURB, p.x, y1 - w / 2, 0, p.hx, w / 2, 0);
        shape_box(W_CURB, x0 + w / 2, p.y, 0, w / 2, p.hy, 0);
        shape_box(W_CURB, x1 - w / 2, p.y, 0, w / 2, p.hy, 0);
    }
    void hedge(float x0, float y0, float x1, float y1)
    {
        Prim &p = prim(P_HEDGE);
        p.x = (x0 + x1) / 2, p.y = (y0 + y1) / 2, p.hx = (x1 - x0) / 2, p.hy = (y1 - y0) / 2;
        shape_box(W_HEDGE, p.x, p.y, 0, p.hx, p.hy, 0.15f);
    }
    void tree(float x, float y, float crown = 1.7f, bool solid = false)
    {
        Prim &p = prim(P_TREE);
        p.x = x, p.y = y, p.r = 0.22f, p.hx = crown * rng.r(0.9f, 1.1f), p.a = rng.r(0, 2 * PI);
        p.model = (uint8_t)rng.i(3);
        if (solid) shape_circle(W_TREE, x, y, 0.25f);
    }
    void bush(float x, float y, float r = 0.7f)
    {
        Prim &p = prim(P_BUSH);
        p.x = x, p.y = y, p.r = r * rng.r(0.85f, 1.15f), p.a = rng.r(0, 2 * PI);
    }
    void post(float x, float y, float r = 0.14f)
    {
        Prim &p = prim(P_POST);
        p.x = x, p.y = y, p.r = r;
        shape_circle(W_POST, x, y, r);
    }
    void bin(float x, float y, float a = 0)
    {
        Prim &p = prim(P_BIN);
        p.x = x, p.y = y, p.a = a, p.hx = 0.36f, p.hy = 0.3f, p.rgb = rng.i(2) ? 0x3E6B48 : 0x3A4A5E;
        shape_box(W_BIN, x, y, a, 0.36f, 0.3f, 0.05f);
    }
    void cone(float x, float y)
    {
        if (L.ncone < MAXCONE) L.cone[L.ncone++] = {x, y};
    }
    void target(float x, float y, float a, float hl, float hw, uint8_t need)
    {
        L.bay = {x, y, a, hl, hw, need};
    }
    void start(float x, float y, float a) { L.sx = x, L.sy = y, L.sa = a; }

    // A row of bays. From p (where the row's first divider meets the aisle) the dividers go along `along`
    // every `pitch` metres; each runs `depth` into the bays along `into`. pattern, one letter a bay:
    //   c a parked car (random way round)   n nose in   r tail in   v a van   . empty   s empty, stained
    //   x hatched (no parking)               T the bay to park in (need: how)
    void bays(float px, float py, float along, float into, float pitch, float depth, const char *pattern,
              uint8_t need = NEED_FWD, bool back_line = false)
    {
        V2 u = dir(along), d = dir(into);
        int n = (int)strlen(pattern);
        float sn = fabsf(sinf(into - along));
        float bw = pitch * sn;   // the bay's width, across it
        for (int i = 0; i <= n; i++) {
            V2 a = V2(px, py) + u * (pitch * i);
            V2 b = a + d * depth;
            line(a.x, a.y, b.x, b.y);
        }
        if (back_line) {
            V2 a = V2(px, py) + d * depth;
            V2 b = a + u * (pitch * n);
            line(a.x, a.y, b.x, b.y);
        }
        for (int i = 0; i < n; i++) {
            V2 c = V2(px, py) + u * (pitch * (i + 0.5f)) + d * (depth / 2);
            char k = pattern[i];
            if (k == 'T') {
                target(c.x, c.y, into, depth / 2, bw / 2 - 0.06f, need);
                if (rng.i(2)) stain(c.x + d.x * 0.6f, c.y + d.y * 0.6f, 0.45f);
                continue;
            }
            if (k == 'x') {
                area_rot(MAT_HATCH, c.x, c.y, into, depth / 2 - 0.15f, bw / 2 - 0.2f, 0, PAINT_W);
                continue;
            }
            if (k == '.' || k == 's') {
                if (k == 's' || rng.i(3) == 0) stain(c.x + d.x * rng.r(-0.5f, 1.2f), c.y + d.y * rng.r(-0.5f, 1.2f), rng.r(0.3f, 0.6f));
                continue;
            }
            int model = k == 'v' ? M_VAN : -1;
            if (model < 0) {
                static const uint8_t mix[] = {M_HATCH, M_SEDAN, M_SEDAN, M_SUV, M_SUV, M_HATCH, M_COUPE, M_VAN, M_PICKUP, M_SEDAN};
                model = mix[rng.i(sizeof mix)];
            }
            bool tail = k == 'r' || (k == 'c' && rng.i(4) == 0);
            float hl = MODEL_HL[model];
            float room = depth / 2 - hl;   // how far it could sit from the middle (less than 0: it sticks out)
            float in = room > 0 ? clampf(room - 0.3f + rng.r(-0.25f, 0.1f), -room, room) : room - 0.05f;   // pulled in, near the back
            float side = rng.r(-0.12f, 0.12f);
            V2 q = c + d * in + perp(d) * side;
            car(q.x, q.y, into + (tail ? PI : 0) + rng.r(-0.04f, 0.04f), model);
        }
    }

    // Cars along a kerb, facing `a` (0 or pi for a street across, +-pi/2 for one down the screen), in the
    // lane whose middle line runs through (x, y) along a, from s0 to s1 (distances along it), leaving the
    // gap [g0, g1] empty (g1 <= g0: no gap).
    void kerb_cars(float x, float y, float a, float s0, float s1, float g0, float g1)
    {
        V2 u = dir(a), o(x, y);
        auto put = [&](float s, int model) {
            V2 c = o + u * s + perp(u) * rng.r(-0.1f, 0.1f);
            car(c.x, c.y, a + rng.r(-0.025f, 0.025f), model);
        };
        auto pick = [&]() {
            static const uint8_t mix[] = {M_HATCH, M_SEDAN, M_SEDAN, M_SUV, M_HATCH, M_COUPE, M_VAN, M_SEDAN};
            return (int)mix[rng.i(sizeof mix)];
        };
        if (g1 <= g0) g0 = g1 = s1 + 100;
        // behind the gap (lower s), packed back from it; then ahead of it
        float s = g0;
        while (true) {
            int m = pick();
            float hl = MODEL_HL[m];
            float c = s - hl;
            if (c - hl < s0) break;
            put(c, m);
            s = c - hl - rng.r(0.7f, 1.5f);
        }
        s = g1;
        while (true) {
            int m = pick();
            float hl = MODEL_HL[m];
            float c = s + hl;
            if (c + hl > s1) break;
            put(c, m);
            s = c + hl + rng.r(0.7f, 1.5f);
        }
    }
};

// ---------------------------------------------------------------- shared layouts

// The open lot: kerbed lawns at the top and the bottom with trees, a row of bays under the top lawn
// facing up, the aisle, a row over the bottom lawn facing down. Returns the aisle's middle (y).
float lot(B &b, const char *top, const char *bottom, float pitch = 2.6f, float depth = 5.0f, float aisle = 7.0f,
          uint8_t need_top = NEED_FWD, uint8_t need_bottom = NEED_FWD, float x0 = -1)
{
    int n = (int)strlen(top);
    if (x0 < 0) x0 = (WORLD_W - pitch * n) / 2;
    float x1 = x0 + pitch * n;
    float yt = (WORLD_H - 2 * depth - aisle) / 2;   // the top row's back
    float ya = yt + depth, yb = ya + aisle, ye = yb + depth;
    // the lawns, with a kerb, and their trees
    if (yt > 0.3f) {
        b.curb_box(-1, -1, WORLD_W + 1, yt, MAT_GRASS, 0);
        for (float x = 1.6f + b.rng.r(0, 1.5f); x < WORLD_W; x += b.rng.r(4.5f, 6.5f)) b.tree(x, yt - 1.1f + b.rng.r(-0.3f, 0.3f), 1.9f);
    }
    if (ye < WORLD_H - 0.3f) {
        b.curb_box(-1, ye, WORLD_W + 1, WORLD_H + 1, MAT_GRASS, 0);
        for (float x = 3.0f + b.rng.r(0, 1.5f); x < WORLD_W; x += b.rng.r(4.5f, 6.5f)) b.tree(x, ye + 1.2f + b.rng.r(-0.3f, 0.3f), 1.9f);
    }
    // islands at the ends of the rows
    if (x0 > 0.6f) {
        b.curb_box(-1, yt - 0.01f, x0 - 0.15f, ya, MAT_GRASS);
        b.curb_box(-1, yb, x0 - 0.15f, ye + 0.01f, MAT_GRASS);
        b.bush(x0 - 0.9f, yt + 1.6f, 0.6f);
        b.bush(x0 - 0.9f, ye - 1.6f, 0.6f);
    }
    if (x1 < WORLD_W - 0.6f) {
        b.curb_box(x1 + 0.15f, yt - 0.01f, WORLD_W + 1, ya, MAT_GRASS);
        b.curb_box(x1 + 0.15f, yb, WORLD_W + 1, ye + 0.01f, MAT_GRASS);
        b.bush(x1 + 0.9f, yt + 1.5f, 0.6f);
        b.bush(x1 + 0.9f, ye - 1.5f, 0.6f);
    }
    b.bays(x0, ya, 0, -PI / 2, pitch, depth, top, need_top);
    b.bays(x0, yb, 0, PI / 2, pitch, depth, bottom, need_bottom);
    // the aisle: a stain or two, a drain
    b.drain(WORLD_W * b.rng.r(0.3f, 0.7f), ya + aisle / 2 + b.rng.r(-0.5f, 0.5f));
    return ya + aisle / 2;
}

// A street across the screen: buildings, a sidewalk with trees, a parking lane along the kerb, two
// travel lanes (traffic keeps right: the top lane runs to the right), the far parking lane, sidewalk.
// Returns the top parking lane's middle.
float street(B &b, float g0, float g1, bool far_cars = true)
{
    const float roof = 1.0f, kerb = 3.1f, lane = 2.2f;
    b.roof(-1, -1, WORLD_W + 1, roof, true, 0x8A8378);
    b.area(MAT_PAVE, -1, roof, WORLD_W + 1, kerb);
    for (float x = 2.0f + b.rng.r(0, 1); x < WORLD_W; x += b.rng.r(5.5f, 7.5f)) {
        b.area(MAT_DARK, x - 0.55f, kerb - 1.3f, x + 0.55f, kerb - 0.2f, 0.1f);
        b.tree(x, kerb - 0.75f, 1.8f, true);
    }
    b.curb(-1, kerb + 0.11f, WORLD_W + 1, kerb + 0.11f);
    float yp = kerb + 0.22f + lane / 2;
    float y_edge = kerb + 0.22f + lane, y_mid = y_edge + 3.5f, y_far = y_mid + 3.5f;
    b.line(-1, y_edge, WORLD_W + 1, y_edge, 0.12f, PAINT_W, 0.9f, 1.1f);   // the parking lane's edge
    b.line(-1, y_mid - 0.11f, WORLD_W + 1, y_mid - 0.11f, 0.11f, PAINT_Y);
    b.line(-1, y_mid + 0.11f, WORLD_W + 1, y_mid + 0.11f, 0.11f, PAINT_Y);
    b.line(-1, y_far, WORLD_W + 1, y_far, 0.12f, PAINT_W, 0.9f, 1.1f);
    float kerb2 = y_far + lane;
    b.curb(-1, kerb2 + 0.11f, WORLD_W + 1, kerb2 + 0.11f);
    b.area(MAT_PAVE, -1, kerb2 + 0.22f, WORLD_W + 1, WORLD_H + 1);
    b.roof(-1, kerb2 + 2.6f, WORLD_W + 1, WORLD_H + 1, true, 0x7B7E80);
    for (float x = 4.0f + b.rng.r(0, 1); x < WORLD_W; x += b.rng.r(6, 8)) b.bin(x, kerb2 + 0.7f);
    b.kerb_cars(0, yp, 0, -3, WORLD_W + 3, g0, g1);
    if (far_cars) b.kerb_cars(0, y_far + lane / 2, PI, -WORLD_W - 3, 3, 1, 0);   // facing left: s runs leftwards
    b.drain(b.rng.r(3, WORLD_W - 3), y_edge - 0.25f);
    b.arrow(6, y_edge + 1.75f, 0, 2.4f);
    b.arrow(20, y_mid + 1.75f, PI, 2.4f);
    return yp;
}

// the underground garage: grey floor, walls at the top and bottom, light under the lamps
float garage(B &b, const char *top, const char *bottom, float pitch, float depth, float aisle, int pillar_every,
             int pillar_phase, uint8_t need_top, uint8_t need_bottom)
{
    int n = (int)strlen(top);
    float x0 = (WORLD_W - pitch * n) / 2;
    float yt = (WORLD_H - 2 * depth - aisle) / 2, ya = yt + depth, yb = ya + aisle, ye = yb + depth;
    b.wall(-1, -1, WORLD_W + 1, yt - 0.25f);
    b.wall(-1, ye + 0.25f, WORLD_W + 1, WORLD_H + 1);
    b.area(MAT_HATCH, -1, yt - 0.25f, WORLD_W + 1, yt, 0, PAINT_Y);
    b.area(MAT_HATCH, -1, ye, WORLD_W + 1, ye + 0.25f, 0, PAINT_Y);
    for (float x = 3; x < WORLD_W; x += 7.0f) b.area(MAT_LIGHT, x, ya + aisle / 2 - 2.0f, x + 3.0f, ya + aisle / 2 + 2.0f, 2.0f);
    b.bays(x0, ya, 0, -PI / 2, pitch, depth, top, need_top);
    b.bays(x0, yb, 0, PI / 2, pitch, depth, bottom, need_bottom);
    for (int i = pillar_phase; i <= n; i += pillar_every) {
        float x = x0 + pitch * i;
        b.pillar(x, ya - 0.45f);
        b.pillar(x, yb + 0.45f);
    }
    b.line(-1, ya + aisle / 2, WORLD_W + 1, ya + aisle / 2, 0.1f, PAINT_Y, 1.0f, 1.0f);
    return ya + aisle / 2;
}

void level(int i, B &b)
{
    Level &L = b.L;
    float L1 = b.clen;
    switch (i) {
        case 0: {   // straight in
            L.name = "First park"; L.hint = "X go, Z brake, , and . steer. Stop in the bay.";
            float y = lot(b, "cc..T..cc", "c.cc.c.cc");
            b.start(L.bay.x, y + 2.2f, -PI / 2);
            break;
        }
        case 1: {
            L.name = "Between two"; L.hint = "Line up first, then roll in slowly.";
            float y = lot(b, "c.ccTcc.c", "cc.ccc.cc");
            b.start(L.bay.x - 1.3f, y + 0.6f, -PI / 2);
            break;
        }
        case 2: {
            L.name = "Turn in"; L.hint = "Swing out a little, turn in late.";
            float y = lot(b, "cc.ccTc.c", "ccc.cc.cc");
            b.start(2.6f, y + 0.6f, 0);
            break;
        }
        case 3: {
            L.name = "Back it up"; L.hint = "Space for reverse. Watch the rear sensors.";
            float y = lot(b, "cc.c.ccc.", "cc.cTcc.c", 2.6f, 5.0f, 7.0f, NEED_FWD, NEED_REV);
            b.start(L.bay.x, y - 1.6f, -PI / 2);
            break;
        }
        case 4: {
            L.name = "Reverse bay"; L.hint = "Pass the bay, stop, then back in.";
            float y = lot(b, "c.cTcc.cc", "cc.cc.ccc", 2.6f, 5.0f, 7.0f, NEED_REV);
            b.start(2.4f, y + 0.9f, 0);
            break;
        }
        case 5: {   // angled bays off a one-way aisle
            L.name = "Angled"; L.hint = "One way, to the right. The bays lean your way.";
            const float ang = PI / 3;
            float pitch = 2.6f / sinf(ang);
            b.curb_box(-1, -1, WORLD_W + 1, 1.3f, MAT_GRASS, 0);
            for (float x = 2; x < WORLD_W; x += 5.5f) b.tree(x, 0.3f, 1.8f);
            b.curb_box(-1, 18.0f, WORLD_W + 1, WORLD_H + 1, MAT_GRASS, 0);
            for (float x = 4; x < WORLD_W; x += 6.0f) b.tree(x, 19.2f, 1.8f);
            b.bays(1.2f, 6.0f, 0, -ang, pitch, 5.0f, "cc.Tcc.", NEED_FWD);
            b.bays(1.2f, 13.4f, 0, ang, pitch, 5.0f, "c.ccc.c", NEED_FWD);
            b.arrow(8, 9.7f, 0, 2.4f);
            b.arrow(18, 9.7f, 0, 2.4f);
            b.start(2.4f, 9.7f, 0);
            break;
        }
        case 6: {   // parallel, a roomy gap
            L.name = "Curbside"; L.hint = "Stop beside the car ahead, then reverse in.";
            float g0 = 10.5f, g1 = g0 + 1.65f * L1;
            float y = street(b, g0, g1);
            b.target((g0 + g1) / 2, y, 0, (g1 - g0) / 2, 1.1f, NEED_FWD);
            b.start(3.2f, y + 2.85f, 0);
            break;
        }
        case 7: {   // the garage at home
            L.name = "Home garage"; L.hint = "Back in, so you can drive straight out.";
            const float gx0 = 11.75f, gx1 = 14.85f, gy0 = 0.9f, gy1 = 7.0f;
            b.roof(-1, -1, gx0 - 0.25f, 8.0f, true, 0x6F5B4E);              // the house
            b.area(MAT_CONCRETE, gx0, gy0, gx1, gy1);                         // the garage floor
            b.wall(gx0 - 0.25f, gy0 - 0.25f, gx1 + 0.25f, gy0);
            b.wall(gx0 - 0.25f, gy0, gx0, gy1);
            b.wall(gx1, gy0, gx1 + 0.25f, gy1);
            b.area(MAT_CONCRETE, gx0 - 0.1f, gy1, gx1 + 0.1f, 13.6f);         // the drive
            b.line(gx0, gy1, gx1, gy1, 0.08f, 0x9A9890);
            b.area(MAT_GRASS, -1, 8.0f, gx0 - 0.1f, 13.4f);
            b.area(MAT_GRASS, gx1 + 0.25f, -1, WORLD_W + 1, 13.4f);
            b.curb(gx0 - 0.21f, gy1, gx0 - 0.21f, 13.4f);
            b.curb(gx1 + 0.21f, gy1, gx1 + 0.21f, 13.4f);
            b.curb(-1, 13.5f, gx0 - 0.1f, 13.5f);
            b.curb(gx1 + 0.1f, 13.5f, WORLD_W + 1, 13.5f);
            b.hedge(gx1 + 2.0f, -1, gx1 + 2.8f, 9.5f);
            b.tree(20.5f, 4.5f, 2.4f);
            b.tree(24.5f, 10.5f, 2.0f);
            b.bush(3.0f, 10.5f, 0.8f); b.bush(5.0f, 11.2f, 0.6f); b.bush(8.5f, 10.4f, 0.7f);
            b.bush(17.5f, 12.0f, 0.6f);
            b.line(-1, 16.75f, WORLD_W + 1, 16.75f, 0.11f, PAINT_Y, 1.5f, 1.5f);
            b.curb(-1, 19.9f, WORLD_W + 1, 19.9f);
            b.car(22.5f, 18.6f, PI, M_SEDAN);
            b.bin(gx0 - 0.7f, 13.0f);
            b.target((gx0 + gx1) / 2, (gy0 + gy1) / 2, -PI / 2, (gy1 - gy0) / 2 - 0.05f, (gx1 - gx0) / 2 - 0.08f, NEED_REV);
            b.start(4.0f, 15.2f, 0);
            break;
        }
        case 8: {
            L.name = "Pillars"; L.hint = "Mind the columns when you swing in.";
            float y = garage(b, "cc.cTc.cc.", "c.ccc.ccc.", 2.6f, 5.0f, 6.5f, 3, 1, NEED_REV, NEED_FWD);
            b.start(1.8f, y + 0.9f, 0);
            break;
        }
        case 9: {   // cones, then a box of cones in the aisle
            L.name = "Cone alley"; L.hint = "Weave past the cones. Park inside the box.";
            float y = lot(b, "ccc.ccccc", "cccc.cccc");
            b.cone(7.0f, y - 1.9f); b.cone(10.5f, y + 1.9f); b.cone(14.0f, y - 1.9f); b.cone(17.5f, y + 1.9f);
            float bx0 = 20.3f, bx1 = 20.3f + L1 + 1.4f, by0 = y - 1.45f, by1 = y + 1.45f;
            b.cone(bx0, by0); b.cone(bx0, by1); b.cone(bx1, by0); b.cone(bx1, by1);
            b.cone((bx0 + bx1) / 2, by0 - 0.1f); b.cone((bx0 + bx1) / 2, by1 + 0.1f);
            b.target((bx0 + bx1) / 2, y, 0, (bx1 - bx0) / 2 - 0.25f, (by1 - by0) / 2 - 0.25f, NEED_FWD);
            b.start(1.8f, y, 0);
            break;
        }
        case 10: {
            L.name = "Tight curb"; L.hint = "Turn in steeply, then full lock the other way.";
            float g0 = 11.5f, g1 = g0 + 1.4f * L1;
            float y = street(b, g0, g1);
            b.target((g0 + g1) / 2, y, 0, (g1 - g0) / 2, 1.1f, NEED_FWD);
            b.start(3.2f, y + 2.85f, 0);
            break;
        }
        case 11: {   // a dead end: no room to pass the bay
            L.name = "Dead end"; L.hint = "No room to pass it. Turn round first.";
            const float sx0 = 8.0f, sx1 = 15.0f;
            b.roof(-1, -1, WORLD_W + 1, 1.2f, true, 0x857A6E);
            b.area(MAT_PAVE, -1, 1.2f, sx0, WORLD_H + 1);
            b.roof(-1, 1.2f, sx0 - 2.4f, WORLD_H + 1, true, 0x6E7377);
            b.curb(sx0 + 0.11f, 1.2f, sx0 + 0.11f, WORLD_H + 1);
            for (float y = 3.5f; y < WORLD_H; y += 5.5f) b.tree(sx0 - 1.1f, y, 1.6f, true);
            b.bays(sx1, 1.3f, PI / 2, 0, 2.6f, 5.0f, "Tcccc.c", NEED_REV, true);
            b.roof(sx1 + 5.4f, -1, WORLD_W + 1, WORLD_H + 1, true, 0x7D756C);
            b.area(MAT_HATCH, sx0 + 0.3f, 1.3f, sx1 - 0.2f, 2.1f, 0, PAINT_Y);
            b.start(11.3f, 16.6f, -PI / 2);
            break;
        }
        case 12: {
            L.name = "Angled back"; L.hint = "Backing into a slant: pass it, then turn hard.";
            const float ang = PI / 3;
            float pitch = 2.6f / sinf(ang);
            b.curb_box(-1, -1, WORLD_W + 1, 1.3f, MAT_GRASS, 0);
            for (float x = 3; x < WORLD_W; x += 6.0f) b.tree(x, 0.3f, 1.8f);
            b.curb_box(-1, 18.0f, WORLD_W + 1, WORLD_H + 1, MAT_GRASS, 0);
            b.bays(25.5f, 6.0f, PI, -PI + ang, pitch, 5.0f, "c.cTc.c", NEED_REV);
            b.bays(25.5f, 13.4f, PI, PI - ang, pitch, 5.0f, "cc.cc.c", NEED_FWD);
            b.arrow(18, 9.7f, PI, 2.4f);
            b.arrow(8, 9.7f, PI, 2.4f);
            for (float x = 3.0f; x < WORLD_W; x += 8.0f) b.area(MAT_LIGHT, x, 7.4f, x + 4.5f, 12.0f, 2.2f);
            b.start(24.2f, 9.7f, PI);
            break;
        }
        case 13: {
            L.name = "Narrow aisle"; L.hint = "Less room to swing. Go slow, fix it in two goes.";
            float y = lot(b, "ccccTccccc", "cccc.ccccc", 2.45f, 5.0f, 5.8f, NEED_REV);
            b.start(2.2f, y + 0.7f, 0);
            break;
        }
        case 14: {   // the end bay, against a wall
            L.name = "Wall spot"; L.hint = "The wall stops you passing it. Use the space.";
            float y = lot(b, "Tccccccc", ".cccccc.", 2.6f, 5.0f, 7.0f, NEED_REV, NEED_FWD, 1.3f);
            b.wall(-1, -1, 1.15f, WORLD_H + 1, 0x8C8A85);
            b.start(12.5f, y + 0.4f, PI);
            break;
        }
        case 15: {
            L.name = "Pro parallel"; L.hint = "A car and a quarter. Every centimetre counts.";
            float g0 = 11.0f, g1 = g0 + 1.27f * L1;
            float y = street(b, g0, g1);
            b.target((g0 + g1) / 2, y, 0, (g1 - g0) / 2, 1.1f, NEED_FWD);
            b.start(3.2f, y + 2.85f, 0);
            break;
        }
        case 16: {   // the alley: back all the way round the corner into the loading bay
            L.name = "Back alley"; L.hint = "A long way in reverse. Small corrections.";
            const float ax0 = 5.0f, ay0 = 5.0f, w = 4.6f;
            b.roof(-1, -1, ax0, WORLD_H + 1, true, 0x6A6560);
            b.roof(ax0, -1, WORLD_W + 1, ay0, true, 0x7E766B);
            b.roof(ax0 + w, ay0 + w, WORLD_W + 1, WORLD_H + 1, true, 0x77736E);
            b.wall(ax0, 19.2f, ax0 + w, WORLD_H + 1, 0x6A6560);
            b.area(MAT_CONCRETE, ax0, 13.3f, ax0 + w, 19.2f, 0, 0x8B8A86);
            b.area(MAT_HATCH, ax0, 12.8f, ax0 + w, 13.2f, 0, PAINT_Y);
            b.bin(ax0 + w + 1.2f, ay0 + 0.45f);
            b.drain(15.0f, ay0 + w / 2);
            b.stain(12.0f, ay0 + 1.3f, 0.7f);
            b.stain(ax0 + 2.0f, 10.5f, 0.6f);
            b.area(MAT_LIGHT, 11.5f, ay0 + 0.2f, 16.5f, ay0 + w - 0.2f, 2.2f);   // the lamps over the alley
            b.area(MAT_LIGHT, 20.5f, ay0 + 0.2f, 25.0f, ay0 + w - 0.2f, 2.0f);
            b.area(MAT_LIGHT, ax0 + 0.2f, 13.6f, ax0 + w - 0.2f, 18.6f, 2.0f);
            b.target(ax0 + w / 2, 16.25f, PI / 2, 2.9f, w / 2 - 0.25f, NEED_REV);
            b.start(19.5f, ay0 + w / 2, 0);
            break;
        }
        case 17: {   // the only free bay is behind you
            L.name = "Full house"; L.hint = "It's behind you. Back up, or turn round.";
            float y = lot(b, "ccccccccc", "ccTcccccc", 2.6f, 5.0f, 7.0f, NEED_FWD, NEED_FWD);
            b.start(15.0f, y - 0.6f, 0);
            break;
        }
        case 18: {   // a one-way street down the screen: park on the left
            L.name = "One way"; L.hint = "Parking on the left this time.";
            const float k0 = 4.6f, lane = 2.2f;
            b.roof(-1, -1, 1.6f, WORLD_H + 1, true, 0x80786E);
            b.area(MAT_PAVE, 1.6f, -1, k0, WORLD_H + 1);
            for (float y = 2.0f; y < WORLD_H; y += 6.0f) { b.area(MAT_DARK, k0 - 1.3f, y - 0.55f, k0 - 0.2f, y + 0.55f, 0.1f); b.tree(k0 - 0.75f, y, 1.7f, true); }
            b.curb(k0 - 0.11f, -1, k0 - 0.11f, WORLD_H + 1);
            float xl = k0 + lane / 2, xe = k0 + lane, xr = xe + 7.0f;
            b.line(xe, -1, xe, WORLD_H + 1, 0.12f, PAINT_W, 0.9f, 1.1f);
            b.line(xe + 3.5f, -1, xe + 3.5f, WORLD_H + 1, 0.12f, PAINT_W, 1.5f, 2.5f);
            b.line(xr, -1, xr, WORLD_H + 1, 0.12f, PAINT_W, 0.9f, 1.1f);
            b.curb(xr + lane + 0.11f, -1, xr + lane + 0.11f, WORLD_H + 1);
            b.area(MAT_PAVE, xr + lane + 0.22f, -1, WORLD_W + 1, WORLD_H + 1);
            b.roof(xr + lane + 3.0f, -1, WORLD_W + 1, WORLD_H + 1, true, 0x6F7478);
            // up the screen (a = -pi/2): s runs upwards from y = 20
            float g0 = 7.0f, g1 = g0 + 1.45f * L1;   // the gap, measured up from the bottom
            b.kerb_cars(xl, WORLD_H, -PI / 2, -3, WORLD_H + 3, g0, g1);
            b.kerb_cars(xr + lane / 2, WORLD_H, -PI / 2, -3, WORLD_H + 3, 1, 0);
            b.arrow(xe + 1.75f, 12, -PI / 2, 2.4f);
            b.arrow(xe + 5.25f, 6, -PI / 2, 2.4f);
            b.target(xl, WORLD_H - (g0 + g1) / 2, -PI / 2, (g1 - g0) / 2, 1.1f, NEED_FWD);
            b.start(xe + 1.75f, 17.0f, -PI / 2);
            break;
        }
        default: {   // the valet's last test: tight bays, columns every two
            L.name = "Valet"; L.hint = "Columns, an SUV and no room. Show them.";
            float y = garage(b, "c.ccTvcc.c", "cc.cccc.cc", 2.5f, 5.0f, 6.0f, 2, 0, NEED_REV, NEED_FWD);
            b.start(1.8f, y + 0.6f, 0);
            break;
        }
    }
}

}  // namespace

const char *level_name(int i)
{
    static const char *N[NLEVELS] = {"First park", "Between two", "Turn in", "Back it up", "Reverse bay", "Angled",
                                     "Curbside", "Home garage", "Pillars", "Cone alley", "Tight curb", "Dead end",
                                     "Angled back", "Narrow aisle", "Wall spot", "Pro parallel", "Back alley",
                                     "Full house", "One way", "Valet"};
    return i >= 0 && i < NLEVELS ? N[i] : "";
}

void build_level(int i, int car, Level &L)
{
    memset(&L, 0, sizeof L);
    L.theme = (i == 8 || i == 19) ? T_GARAGE : (i == 16 || i == 12) ? T_EVENING : T_DAY;
    L.ground = L.theme == T_GARAGE ? 0x5C5E60 : 0x45484D;
    B b{L, Rng(1000 + i * 7919), PLAYER[car].hl * 2};
    level(i, b);
    L.par = PARS[i][car];
}

}  // namespace cb
