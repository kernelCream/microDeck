#include "aqua_sim.h"
#include <math.h>
#include <string.h>

namespace aqsim {
namespace {

struct Cre {
    uint8_t sp, seed;
    float x, y, z, vx, vy;
    float dir;          // +1 right, -1 left (where it wants to face)
    float turn;         // shown: -1..1
    float pitch, phase, beat;
    float tx, ty;       // where it is heading
    float timer, scared, hunger;
    int state;          // per species
    bool sleep;
};

const Scene *S;
Cre C[AQ_MAX_CR];
int N;
struct Food { float x, y, vx, life; bool on_floor; };
Food F[AQ_MAX_FOOD];
int NF;
float T;
float school_x, school_y, school_tx, school_ty, school_t;
uint32_t rng = 0x1234567;
uint32_t events;

inline float rnd() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (rng & 0xFFFFFF) / 16777216.0f; }
inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float approach(float v, float t, float d) { return v < t ? fminf(v + d, t) : fmaxf(v - d, t); }
inline float floor_at(float x) { return (float)aq_floor(S->gap, x); }

float body_len(int sp)
{
    static const float L[SP_NSPECIES] = {58, 42, 56, 78, 62, 48, 82, 32, 18};
    return L[sp];
}

void add(int sp, int n)
{
    for (int i = 0; i < n && N < AQ_MAX_CR; i++) {
        Cre &c = C[N++];
        memset(&c, 0, sizeof c);
        c.sp = (uint8_t)sp;
        c.seed = (uint8_t)(rnd() * 255);
        c.x = 60 + rnd() * 450;
        c.y = 80 + rnd() * 300;
        c.z = 0.15f + rnd() * 0.7f;
        c.dir = rnd() < 0.5f ? -1 : 1;
        c.turn = c.dir;
        c.phase = rnd() * 6.28f;
        c.tx = c.x; c.ty = c.y;
        c.hunger = rnd() * 0.5f;
        c.timer = rnd() * 3;
        if (sp == SP_CORY || sp == SP_SHRIMP || sp == SP_SNAIL) {
            c.x = S->bot_x + 20 + rnd() * (AQ_BOT_W - 40);
            c.y = floor_at(c.x) - 4;
        }
        if (sp == SP_PLECO) { c.x = S->wood[0].x[1] + 6; c.y = S->wood[0].y[1] - 8; c.z = 0.4f; }
    }
}

// keep it in the water and out of the sand
void bounds(Cre &c, float half_h)
{
    float fl = floor_at(c.x) - half_h;
    if (c.y > fl) { c.y = fl; if (c.vy > 0) c.vy = 0; }
    if (c.y < AQ_SURFACE + half_h) { c.y = AQ_SURFACE + half_h; if (c.vy < 0) c.vy = 0; }
    if (c.x < 20) { c.x = 20; c.vx = fabsf(c.vx) * 0.5f; }
    if (c.x > AQ_TANK_W - 20) { c.x = AQ_TANK_W - 20; c.vx = -fabsf(c.vx) * 0.5f; }
}

// a place worth swimming to: mostly where it can be seen
void pick_target(Cre &c, float ymin, float ymax)
{
    float bx0 = S->bot_x, bx1 = S->bot_x + AQ_BOT_W;
    for (int k = 0; k < 6; k++) {
        float x = 40 + rnd() * (AQ_TANK_W - 80), y = ymin + rnd() * (ymax - ymin);
        bool seen = y < AQ_TOP_H - 20 || (x > bx0 + 15 && x < bx1 - 15 && y > S->bot_y + 10);
        if (seen || k == 5) { c.tx = x; c.ty = y; return; }
    }
}

// steer toward (tx, ty) at a cruising speed
void steer(Cre &c, float tx, float ty, float speed, float acc, float dt)
{
    float dx = tx - c.x, dy = ty - c.y, d = sqrtf(dx * dx + dy * dy) + 0.01f;
    float sp = fminf(speed, d * 1.5f);
    c.vx = approach(c.vx, dx / d * sp, acc * dt);
    c.vy = approach(c.vy, dy / d * sp * 0.7f, acc * dt);
}

int nearest_food(const Cre &c, float range, bool floor_ok)
{
    int best = -1;
    float bd = range * range;
    for (int i = 0; i < NF; i++) {
        if (F[i].on_floor && !floor_ok) continue;
        float dx = F[i].x - c.x, dy = F[i].y - c.y, d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

void eat(int i)
{
    F[i] = F[--NF];
    events |= 1;
}

bool chase_food(Cre &c, float range, float speed, float dt, bool floor_ok)
{
    if (c.hunger < 0.15f) return false;
    int f = nearest_food(c, range, floor_ok);
    if (f < 0) return false;
    float L = body_len(c.sp);
    steer(c, F[f].x - c.dir * L * 0.45f, F[f].y, speed, 300, dt);
    float dx = F[f].x - (c.x + c.dir * L * 0.45f), dy = F[f].y - c.y;
    if (dx * dx + dy * dy < L * L * 0.06f) {
        eat(f);
        c.hunger = fmaxf(0, c.hunger - 0.25f);
        c.timer = 0.3f;
    }
    return true;
}

void flee(Cre &c, float dt)
{
    // away from the knock, fast
    c.scared -= dt;
}

void step_neon(int i, float dt, float day)
{
    Cre &c = C[i];
    float sx = 0, sy = 0, ax = 0, ay = 0, cx = 0, cy = 0;
    int n = 0;
    for (int k = 0; k < N; k++) {
        if (k == i || C[k].sp != SP_NEON) continue;
        float dx = C[k].x - c.x, dy = C[k].y - c.y, d2 = dx * dx + dy * dy;
        if (d2 < 32 * 32 && d2 > 0.01f) { float d = sqrtf(d2); sx -= dx / d * (32 - d); sy -= dy / d * (32 - d); }
        if (d2 < 90 * 90) { ax += C[k].vx; ay += C[k].vy; cx += C[k].x; cy += C[k].y; n++; }
    }
    float speed = c.sleep ? 8 : 55 + 25 * sinf(T * 0.7f + i);
    float tx = school_x + sinf(i * 1.7f) * 40, ty = school_y + cosf(i * 2.3f) * 25;
    if (!chase_food(c, 160, 120, dt, false)) {
        float wx = (tx - c.x) * 0.9f + sx * 4.0f, wy = (ty - c.y) * 0.9f + sy * 4.0f;
        if (n) { wx += (ax / n - c.vx) * 0.8f + (cx / n - c.x) * 0.3f; wy += (ay / n - c.vy) * 0.8f + (cy / n - c.y) * 0.3f; }
        float d = sqrtf(wx * wx + wy * wy) + 0.01f;
        c.vx = approach(c.vx, wx / d * speed, 160 * dt);
        c.vy = approach(c.vy, wy / d * speed * 0.6f, 160 * dt);
    }
    (void)day;
}

void step_fish(int i, float dt, float day)
{
    Cre &c = C[i];
    float L = body_len(c.sp);
    c.timer -= dt;
    bool night = day < 0.3f;
    switch (c.sp) {
        case SP_NEON: step_neon(i, dt, day); break;
        case SP_GUPPY_M:
        case SP_GUPPY_F: {
            if (chase_food(c, 180, 110, dt, false)) break;
            if (c.sp == SP_GUPPY_M && !night) {
                // court the nearest female: stay close, flare
                int best = -1;
                float bd = 1e9f;
                for (int k = 0; k < N; k++)
                    if (C[k].sp == SP_GUPPY_F) {
                        float dx = C[k].x - c.x, dy = C[k].y - c.y, d = dx * dx + dy * dy;
                        if (d < bd) { bd = d; best = k; }
                    }
                if (best >= 0 && ((int)(T / 6 + c.seed) % 3) != 0) {
                    const Cre &fm = C[best];
                    steer(c, fm.x - fm.dir * 30 + sinf(T * 3 + c.seed) * 15, fm.y - 8 + cosf(T * 2.3f) * 8, 75, 220, dt);
                    c.beat = 1;
                    break;
                }
            }
            if (c.timer <= 0) { pick_target(c, 50, 330); c.timer = 2 + rnd() * 4; }
            steer(c, c.tx, c.ty, night ? 6 : 45, 120, dt);
            break;
        }
        case SP_ANGEL:
            if (chase_food(c, 200, 60, dt, false)) break;
            if (c.timer <= 0) { pick_target(c, 90, night ? 460 : 400); c.timer = 5 + rnd() * 7; }
            steer(c, c.tx, c.ty, night ? 4 : 22, 40, dt);
            break;
        case SP_GOURAMI:
            if (chase_food(c, 190, 70, dt, false)) break;
            if (c.state == 1) {   // up for a gulp of air
                steer(c, c.tx, AQ_SURFACE, 60, 150, dt);
                if (c.y < AQ_SURFACE + 16) { c.state = 0; c.timer = 0; events |= 2; c.vy = 30; }
                break;
            }
            if (!night && rnd() < dt / 40) { c.state = 1; c.tx = c.x + c.dir * 30; }
            if (c.timer <= 0) { pick_target(c, 60, 380); c.timer = 3 + rnd() * 5; }
            steer(c, c.tx, c.ty, night ? 5 : 30, 70, dt);
            break;
        case SP_CORY: {
            float fl = floor_at(c.x);
            if (c.state == 2) {   // a dash to the surface for air, then gliding back down
                steer(c, c.tx, AQ_SURFACE, 140, 400, dt);
                if (c.y < AQ_SURFACE + 14) { c.state = 3; events |= 2; c.vy = 40; }
                break;
            }
            if (c.state == 3) {
                c.vy = approach(c.vy, 70, 60 * dt);
                c.vx = approach(c.vx, c.dir * 25, 60 * dt);
                if (c.y > fl - 12) c.state = 0;
                break;
            }
            if (chase_food(c, 140, 70, dt, true)) { c.y = fminf(c.y, fl - 6); break; }
            // scoot along the sand in bursts, nose down while sifting
            if (c.timer <= 0) {
                c.timer = 0.8f + rnd() * 2.2f;
                c.state = c.state == 1 ? 0 : 1;
                // stay together in the Cardputer's view
                float mid = S->bot_x + AQ_BOT_W * 0.5f;
                c.tx = clampf(c.x + (rnd() - 0.5f) * 80 + (mid - c.x) * 0.25f, S->bot_x + 10, S->bot_x + AQ_BOT_W - 10);
                if (rnd() < 0.06f && !night) { c.state = 2; c.tx = c.x + (rnd() - 0.5f) * 60; }
            }
            if (c.state == 1) steer(c, c.tx, fl - 7, 45, 200, dt);
            else { c.vx = approach(c.vx, 0, 80 * dt); c.vy = approach(c.vy, 0, 80 * dt); c.pitch = approach(c.pitch, -0.35f, dt); }
            break;
        }
        case SP_PLECO: {
            const Branch &w = S->wood[0];
            if (!night && c.state == 0) {
                // resting on the wood
                float tx = w.x[1] + 8, ty = w.y[1] - 10;
                steer(c, tx, ty, 10, 30, dt);
                if (NF && nearest_food(c, 90, true) >= 0) chase_food(c, 90, 25, dt, true);
                break;
            }
            if (chase_food(c, 160, 30, dt, true)) break;
            if (c.timer <= 0) {
                c.timer = 4 + rnd() * 6;
                int k = (int)(rnd() * w.n);
                c.tx = rnd() < 0.5f ? w.x[k] : S->bot_x + rnd() * AQ_BOT_W;
                c.ty = rnd() < 0.5f ? w.y[k] - 8 : floor_at(c.tx) - 9;
            }
            steer(c, c.tx, c.ty, 18, 40, dt);
            break;
        }
        default: break;
    }
    // fright: a knock on the glass sends everyone close away fast
    if (c.scared > 0) {
        c.scared -= dt;
        c.vx *= 1.0f;
    }
    // swim
    c.x += c.vx * dt;
    c.y += c.vy * dt;
    float half = L * (c.sp == SP_ANGEL ? 0.5f : 0.15f);
    bounds(c, half);
    float sp = sqrtf(c.vx * c.vx + c.vy * c.vy);
    if (fabsf(c.vx) > 6) c.dir = c.vx > 0 ? 1 : -1;
    c.turn = approach(c.turn, c.dir, dt * (c.sp == SP_ANGEL ? 2.0f : 4.5f));
    float want = clampf(-c.vy / (fabsf(c.vx) + 15), -0.45f, 0.45f);
    if (c.sp == SP_CORY && c.state == 0) want = -0.3f;   // nose down, sifting
    c.pitch = approach(c.pitch, want, dt * 1.5f);
    float freq = 1.2f + sp / L * 3.5f;
    if (c.sp == SP_ANGEL) freq *= 0.5f;
    c.phase += dt * freq * 6.2831853f;
    c.beat = approach(c.beat, clampf(0.25f + sp / (L * 1.6f), 0.15f, 1), dt * 2);
    c.hunger = fminf(1, c.hunger + dt / 90);
    c.sleep = night && c.sp != SP_PLECO && c.sp != SP_CORY;
}

void step_crawler(int i, float dt, float day)
{
    Cre &c = C[i];
    c.timer -= dt;
    float speed = c.sp == SP_SNAIL ? 2.5f : 9;
    if (day < 0.3f && c.sp == SP_SHRIMP) speed *= 1.4f;
    if (c.sp == SP_SHRIMP && chase_food(c, 90, 22, dt, true)) {
        c.y = floor_at(c.x) - 4;
    } else {
        if (c.timer <= 0) {
            c.timer = c.sp == SP_SNAIL ? 10 + rnd() * 20 : 1.5f + rnd() * 4;
            c.tx = clampf(c.x + (rnd() - 0.5f) * (c.sp == SP_SNAIL ? 60 : 110), S->bot_x + 6, S->bot_x + AQ_BOT_W - 6);
            c.state = c.sp == SP_SHRIMP && rnd() < 0.4f ? 1 : 0;   // 1: stop and pick at the sand
        }
        if (c.state == 1) c.vx = approach(c.vx, 0, 40 * dt);
        else c.vx = approach(c.vx, (c.tx > c.x ? 1 : -1) * speed, 30 * dt);
        if (fabsf(c.tx - c.x) < 2) c.vx = 0;
        // a shrimp sometimes flicks backward
        if (c.sp == SP_SHRIMP && rnd() < dt / 25) { c.vx = -c.dir * 90; c.vy = -40; }
    }
    if (c.scared > 0 && c.sp == SP_SHRIMP) { c.scared -= dt; }
    c.x += c.vx * dt;
    c.vy += 120 * dt;
    c.y += c.vy * dt;
    float fl = floor_at(c.x) - (c.sp == SP_SNAIL ? 9 : 4);
    if (c.y > fl) { c.y = fl; c.vy = 0; }
    if (fabsf(c.vx) > 1) c.dir = c.vx > 0 ? 1 : -1;
    c.turn = c.dir;
    c.phase += dt * (fabsf(c.vx) * 0.4f + (c.state == 1 ? 3 : 0.5f));
    c.hunger = fminf(1, c.hunger + dt / 60);
}

}  // namespace

void init(const Scene &s)
{
    S = &s;
    N = 0; NF = 0; T = 0;
    rng = s.seed | 1;
    add(SP_NEON, 13);
    add(SP_GUPPY_M, 3);
    add(SP_GUPPY_F, 2);
    add(SP_ANGEL, 2);
    add(SP_GOURAMI, 2);
    add(SP_CORY, 4);
    add(SP_PLECO, 1);
    add(SP_SHRIMP, 8);
    add(SP_SNAIL, 4);
    school_x = school_tx = 300; school_y = school_ty = 200;
    school_t = 0;
}

void feed(float x)
{
    for (int i = 0; i < 9 && NF < AQ_MAX_FOOD; i++) {
        Food &f = F[NF++];
        f.x = x + (rnd() - 0.5f) * 50;
        f.y = AQ_SURFACE + 3 + rnd() * 3;
        f.vx = (rnd() - 0.5f) * 6;
        f.life = 0;
        f.on_floor = false;
    }
    // everyone's a little hungrier when food appears
    for (int i = 0; i < N; i++) C[i].hunger = fmaxf(C[i].hunger, 0.6f);
}

void tap(float x, float y)
{
    for (int i = 0; i < N; i++) {
        Cre &c = C[i];
        float dx = c.x - x, dy = c.y - y, d = sqrtf(dx * dx + dy * dy) + 0.1f;
        if (d > 170) continue;
        float k = (170 - d) / 170;
        c.vx += dx / d * 260 * k;
        c.vy += dy / d * 160 * k;
        c.scared = 1.2f;
        if (c.sp == SP_SNAIL) c.vx = 0, c.vy = 0;
    }
}

void step(float dt, float day)
{
    T += dt;
    // the school's meeting point wanders: mostly the CYD, now and then a dive to the floor
    school_t -= dt;
    if (school_t <= 0) {
        school_t = 6 + rnd() * 8;
        bool dive = rnd() < 0.22f && day > 0.3f;
        school_tx = dive ? S->bot_x + 60 + rnd() * (AQ_BOT_W - 120) : 90 + rnd() * 400;
        school_ty = dive ? S->bot_y + 40 + rnd() * 50 : 70 + rnd() * 300;
        if (day < 0.3f) school_ty = 300 + rnd() * 100;
    }
    school_x += (school_tx - school_x) * fminf(1, dt * 0.35f);
    school_y += (school_ty - school_y) * fminf(1, dt * 0.35f);
    for (int i = 0; i < N; i++) {
        if (C[i].sp == SP_SHRIMP || C[i].sp == SP_SNAIL) step_crawler(i, dt, day);
        else step_fish(i, dt, day);
    }
    // food: floats a moment, then sinks with a wobble; leftovers rot away
    for (int i = 0; i < NF;) {
        Food &f = F[i];
        f.life += dt;
        if (!f.on_floor) {
            float sink = f.life < 3 ? 1 : 9;
            f.y += sink * dt * 10 * 0.12f * 10;
            f.x += (f.vx + 4 * sinf(f.life * 2 + i)) * dt;
            float fl = floor_at(f.x) - 2;
            if (f.y > fl) { f.y = fl; f.on_floor = true; }
        }
        if (f.life > 120) { F[i] = F[--NF]; continue; }
        i++;
    }
}

void snapshot(aq_state_t &st)
{
    st.ncr = (uint8_t)N;
    for (int i = 0; i < N; i++) {
        const Cre &c = C[i];
        aq_cr_t &o = st.cr[i];
        o.sp = c.sp;
        o.flags = (c.dir < 0 ? CF_LEFT : 0) | (c.sleep ? CF_SLEEP : 0) | (c.scared > 0 ? CF_SCARED : 0);
        o.x = (int16_t)lrintf(c.x); o.y = (int16_t)lrintf(c.y);
        o.z = (uint8_t)clampf(c.z * 255, 0, 255);
        o.pitch = (int8_t)clampf(c.pitch * 57.3f / 2, -60, 60);
        o.turn = (int8_t)clampf(c.turn * 127, -127, 127);
        o.phase = (uint8_t)((int)(c.phase / 6.2831853f * 256) & 255);
        o.beat = (uint8_t)clampf(c.beat * 255, 0, 255);
        o.seed = c.seed;
    }
    st.nfood = (uint8_t)NF;
    for (int i = 0; i < NF; i++) { st.food[i].x = (int16_t)F[i].x; st.food[i].y = (int16_t)F[i].y; }
}

int food_count() { return NF; }
uint32_t take_events() { uint32_t e = events; events = 0; return e; }

}  // namespace aqsim
