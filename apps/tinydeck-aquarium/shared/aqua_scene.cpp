#include "aqua_scene.h"
#include <math.h>
#include <string.h>

float AQ_SIN_T[1024];
void aq_trig_init()
{
    static bool done;
    if (done) return;
    done = true;
    for (int i = 0; i < 1024; i++) AQ_SIN_T[i] = sinf(i * 6.2831853f / 1024);
}

int aq_floor(int gap, float x)
{
    // the sand: low on the Cardputer's window, with a gentle slope and ripples
    aq_trig_init();
    float base = aq_bot_y(gap) + AQ_BOT_H - 30;
    return (int)(base + 6 * aq_sin(x * 0.011f + 1.3f) + 3 * aq_sin(x * 0.037f) - (x - 300) * 0.012f);
}

static void add_plant(Scene &s, uint8_t kind, float x, float y, float h, float lean, float w, uint8_t z, uint32_t seed)
{
    if (s.nplants >= AQ_MAX_PLANTS) return;
    Plant &p = s.plants[s.nplants++];
    p.kind = kind; p.x = x; p.y = y; p.height = h; p.lean = lean; p.width = w; p.z = z; p.seed = seed;
    p.phase = aq_rnd(seed, 7) * 6.2831853f;
}

void aq_scene_build(Scene &s, uint32_t seed, int gap, int off)
{
    aq_trig_init();
    memset(&s, 0, sizeof s);
    s.seed = seed; s.gap = gap; s.off = off;
    s.bot_x = aq_bot_x(off); s.bot_y = aq_bot_y(gap);
    const float bx0 = s.bot_x, bx1 = s.bot_x + AQ_BOT_W;   // what the Cardputer sees of the floor
    auto fl = [&](float x) { return (float)aq_floor(gap, x); };
    uint32_t k = seed;

    // driftwood: a root on the floor (seen on the Cardputer) climbing into the CYD
    {
        Branch &b = s.wood[s.nwood++];
        float x0 = bx0 + 40, y0 = fl(bx0 + 40) + 4;
        float pts[6][3] = {{x0, y0, 22}, {x0 + 30, y0 - 90, 18}, {x0 + 70, y0 - 210, 15}, {x0 + 90, y0 - 320, 12}, {x0 + 120, y0 - 400, 9}, {x0 + 150, y0 - 450, 5}};
        b.n = 6; b.z = 120;
        for (int i = 0; i < 6; i++) { b.x[i] = pts[i][0]; b.y[i] = pts[i][1]; b.w[i] = pts[i][2]; }
        Branch &c = s.wood[s.nwood++];   // a side branch
        float cp[5][3] = {{x0 + 50, y0 - 150, 10}, {x0 + 10, y0 - 230, 8}, {x0 - 25, y0 - 300, 6}, {x0 - 40, y0 - 360, 4}, {x0 - 48, y0 - 395, 2}};
        c.n = 5; c.z = 125;
        for (int i = 0; i < 5; i++) { c.x[i] = cp[i][0]; c.y[i] = cp[i][1]; c.w[i] = cp[i][2]; }
        Branch &d = s.wood[s.nwood++];   // a low root along the sand
        float dp[4][3] = {{x0 + 5, y0 - 4, 12}, {x0 + 60, y0 - 10, 9}, {x0 + 110, y0 - 6, 6}, {x0 + 150, y0 - 2, 3}};
        d.n = 4; d.z = 110;
        for (int i = 0; i < 4; i++) { d.x[i] = dp[i][0]; d.y[i] = dp[i][1]; d.w[i] = dp[i][2]; }
    }
    // stones on the sand, in the Cardputer's view
    const float rx[4] = {bx0 + 150, bx0 + 205, bx0 + 110, bx0 + 245}, rw[4] = {46, 30, 22, 26}, rh[4] = {40, 26, 16, 20};
    for (int i = 0; i < 4; i++) {
        Rock &r = s.rocks[s.nrocks++];
        r.x = rx[i]; r.w = rw[i]; r.h = rh[i]; r.y = fl(rx[i]) + 5; r.z = (uint8_t)(100 + i * 20); r.seed = aq_hash(seed, 100 + i);
        r.n = 9;
        for (int j = 0; j < r.n; j++) {
            float a = 3.14159f + j * 3.14159f / (r.n - 1);   // the top half of an ellipse, lumpy
            float rr = 0.82f + 0.25f * aq_rnd(r.seed, j);
            r.px[j] = r.x + cosf(a) * r.w * 0.5f * rr;
            r.py[j] = r.y + sinf(a) * r.h * rr;
        }
    }
    // tall vallisneria at the back right and the left: ribbons from the floor to near the surface
    for (int i = 0; i < 18; i++) {
        float x = i < 12 ? 380 + aq_rnd(k, i) * 180 : 8 + aq_rnd(k, i) * 70;
        float h = 380 + aq_rnd(k, i + 50) * 300;
        add_plant(s, PK_VALLIS, x, fl(x) + 3, h, (aq_rnd(k, i + 90) - 0.5f) * 0.25f, 6 + aq_rnd(k, i + 140) * 3, (uint8_t)(140 + aq_rnd(k, i + 200) * 100), aq_hash(k, i));
    }
    // cabomba (fine whorls) in the middle-back
    for (int i = 0; i < 6; i++) {
        float x = 330 + aq_rnd(k, 300 + i) * 50;
        add_plant(s, PK_CABOMBA, x, fl(x) + 2, 330 + aq_rnd(k, 310 + i) * 160, (aq_rnd(k, 320 + i) - 0.5f) * 0.2f, 18, (uint8_t)(170 + i * 8), aq_hash(k, 330 + i));
    }
    // red ludwigia, mid
    for (int i = 0; i < 5; i++) {
        float x = 300 + aq_rnd(k, 400 + i) * 40;
        add_plant(s, PK_LUDWIGIA, x, fl(x) + 2, 160 + aq_rnd(k, 410 + i) * 120, (aq_rnd(k, 420 + i) - 0.5f) * 0.3f, 9, (uint8_t)(80 + i * 10), aq_hash(k, 430 + i));
    }
    // rotala (fine red tops), front left
    for (int i = 0; i < 5; i++) {
        float x = bx0 + 2 + aq_rnd(k, 450 + i) * 26;
        add_plant(s, PK_ROTALA, x, fl(x) + 2, 120 + aq_rnd(k, 460 + i) * 90, (aq_rnd(k, 470 + i) - 0.5f) * 0.3f, 5, (uint8_t)(40 + i * 10), aq_hash(k, 480 + i));
    }
    // java fern on the driftwood
    for (int i = 0; i < 3; i++) {
        const Branch &b = s.wood[0];
        int j = 1 + i;
        add_plant(s, PK_FERN, b.x[j] + 4, b.y[j], 70 + i * 12, -0.6f + i * 0.5f, 13, 105, aq_hash(k, 500 + i));
    }
    // moss on the wood and the big stone
    for (int i = 0; i < 6; i++) {
        const Branch &b = s.wood[i % 2 ? 1 : 0];
        int j = i % (b.n - 1);
        add_plant(s, PK_MOSS, b.x[j], b.y[j] - b.w[j] * 0.6f, 14 + aq_rnd(k, 600 + i) * 10, 0, 0, 100, aq_hash(k, 610 + i));
    }
    add_plant(s, PK_MOSS, s.rocks[0].x - 6, s.rocks[0].y - s.rocks[0].h + 4, 16, 0, 0, 95, aq_hash(k, 620));
    // a carpet of dwarf sagittaria along the visible sand
    for (int i = 0; i < 46; i++) {
        float x = bx0 - 30 + aq_rnd(k, 700 + i) * (AQ_BOT_W + 60);
        add_plant(s, PK_SAG, x, fl(x) + 3 + aq_rnd(k, 710 + i) * 6, 18 + aq_rnd(k, 720 + i) * 22, (aq_rnd(k, 730 + i) - 0.5f) * 0.9f, 3.5f,
                  (uint8_t)(20 + aq_rnd(k, 740 + i) * 200), aq_hash(k, 750 + i));
    }
    // frogbit floating at the surface, roots hanging down
    for (int i = 0; i < 9; i++) {
        float x = 150 + aq_rnd(k, 800 + i) * 410;
        add_plant(s, PK_FROGBIT, x, AQ_SURFACE, 40 + aq_rnd(k, 810 + i) * 120, 0, 13 + aq_rnd(k, 820 + i) * 8, (uint8_t)(60 + aq_rnd(k, 830 + i) * 150), aq_hash(k, 840 + i));
    }
    s.stone_x[0] = bx1 - 30;     // in view on the Cardputer, rising through the CYD
    s.stone_x[1] = 520;          // behind the vallisneria (CYD only)
    // the far ones first, so the near ones are drawn over them
    for (int a = 0; a < s.nplants; a++)
        for (int b = a + 1; b < s.nplants; b++)
            if (s.plants[b].z > s.plants[a].z) { Plant t = s.plants[a]; s.plants[a] = s.plants[b]; s.plants[b] = t; }
}

int aq_plant_points(const Plant &p, float t, float *xs, float *ys, int max)
{
    int n;
    switch (p.kind) {
        case PK_VALLIS: n = 16; break;
        case PK_CABOMBA: case PK_LUDWIGIA: case PK_ROTALA: n = 12; break;
        case PK_FERN: n = 6; break;
        case PK_SAG: n = 4; break;
        case PK_FROGBIT: n = 8; break;
        default: n = 2; break;
    }
    if (n > max) n = max;
    float seg = p.height / (n - 1);
    float x = p.x, y = p.y;
    // the current: a slow wave across the tank, plus each plant's own sway
    float cur = 0.18f * aq_sin(t * 0.31f + p.x * 0.004f) + 0.08f * aq_sin(t * 0.73f + p.phase);
    float stiff = p.kind == PK_VALLIS ? 1.0f : p.kind == PK_SAG ? 0.4f : p.kind == PK_FROGBIT ? 0.7f : 0.55f;
    float ang = -1.5707963f + p.lean;   // straight up
    if (p.kind == PK_FROGBIT) ang = 1.5707963f;   // roots hang down
    if (p.kind == PK_FERN) ang = -1.5707963f + p.lean;
    xs[0] = x; ys[0] = y;
    for (int i = 1; i < n; i++) {
        float f = i / (float)(n - 1);
        float sway = stiff * (cur * f * 1.6f + 0.06f * aq_sin(t * 1.1f + p.phase - f * 3.0f) * f);
        float a = ang + sway;
        if (p.kind == PK_VALLIS && f > 0.75f) a += (f - 0.75f) * 2.0f * (cur > 0 ? 1 : -1) * 0.9f;   // tips fold over in the flow
        if (p.kind == PK_FERN) a += f * 0.5f * (p.lean > 0 ? 1 : -1);
        x += aq_cos(a) * seg;
        y += aq_sin(a) * seg;
        if (p.kind != PK_FROGBIT && y < AQ_SURFACE + 6) y = AQ_SURFACE + 6;   // leaves lie along the surface
        xs[i] = x; ys[i] = y;
    }
    return n;
}

int aq_bubbles_per_stream() { return 34; }

bool aq_bubble(const Scene &s, int k, int i, float t, float *x, float *y, float *r)
{
    // bubbles leave the stone every ~0.17 s and rise at ~13 mm/s; i indexes the last few launched
    const float every = k == 0 ? 0.17f : 0.29f;
    long launched = (long)floorf(t / every);
    long id = launched - i;
    if (id < 0) return false;
    float age = t - id * every;
    uint32_t h = aq_hash((uint32_t)id, (uint32_t)k + 77);
    float speed = 120 + (h & 63);
    float y0 = aq_floor(s.gap, s.stone_x[k]) - 2;
    float yy = y0 - age * speed;
    if (yy < AQ_SURFACE + 2) return false;
    float wob = (k == 0 ? 6.0f : 4.0f) * aq_sin(age * (5 + (h >> 8 & 7)) + (h & 255) * 0.1f) * (1 - expf(-age * 2));
    *x = s.stone_x[k] + ((h >> 12 & 15) - 7.5f) * 0.9f + wob;
    *y = yy;
    *r = (1.6f + (h >> 16 & 7) * 0.35f) * (1 + age * 0.08f);
    return true;
}

void aq_plankton(const Scene &s, int i, float t, float *x, float *y, float *z)
{
    uint32_t h = aq_hash(s.seed, 9000 + i);
    float hx = (h & 1023) / 1023.0f * AQ_TANK_W;
    float floor_y = (float)aq_floor(s.gap, hx);
    float hy = AQ_SURFACE + 20 + ((h >> 10) & 1023) / 1023.0f * (floor_y - AQ_SURFACE - 40);
    float sp = 0.15f + ((h >> 20) & 15) * 0.02f;
    *x = hx + 40 * aq_sin(t * sp + i) + 15 * aq_sin(t * sp * 2.3f + i * 1.7f);
    // daphnia hop: a quick kick up, then sink slowly
    float per = 1.2f + ((h >> 24) & 7) * 0.25f;
    float ph = fmodf(t + i * 0.37f, per) / per;
    float hop = ph < 0.08f ? ph / 0.08f : 1 - (ph - 0.08f) / 0.92f;
    *y = hy + 20 * aq_sin(t * sp * 0.7f + i) - hop * 6;
    if (*x < 2) *x = 2;
    if (*x > AQ_TANK_W - 2) *x = AQ_TANK_W - 2;
    *z = ((h >> 4) & 255) / 255.0f;
}
