// UMBRA: the rules of both worlds. One player who lives in one world at a time; everything else
// lives in its own world and reaches into the other one:
//   - crates (Light) are solid shadows in the Shadow world
//   - light beams (Light) burn whatever is in the Shadow world, thorns too
//   - a Warden (Light) can only be killed through its heart (Shadow)
//   - a Hollow (Shadow) can only be killed through its totem (Light), or by light
//   - levers in one world open gates in both
#include "game.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

namespace game {

static void sfx_none(int, float, float) {}
void (*on_sfx)(int id, float vol, float pitch) = sfx_none;

Level lv;
bool cleared;
int souls, deaths;
float level_time;

namespace {

// ---------------------------------------------------------------- tuning
constexpr float RUN = 84, ACC_G = 950, ACC_A = 640, FRIC = 1200, GRAV = 830, JUMPV = 218, JUMP_CUT = 0.42f;
constexpr float MAXFALL = 290, COYOTE = 0.09f, JBUF = 0.12f;
constexpr float SWIM_GRAV = 200, SWIM_MAXFALL = 55, SWIM_RUN = 50, SWIM_STROKE = 115;
constexpr float BUL_SPEED = 300, BUL_LIFE = 0.62f, SHOOT_CD = 0.2f;
constexpr float PH_W = 3, PH_H = 11;   // player half width, height
constexpr int CYD_W = 160, CYD_H = 120;

struct Ent {
    uint8_t type;
    bool alive;
    float x, y, vx, vy;   // bottom centre
    float hw, h;
    int hp, state, dir, link, param, sw, grp;
    float timer, t2, anim, dying, flash;
    float hx, hy;
    bool on, ground, held;
};
constexpr int MAXE = 96;
Ent E[MAXE];
int NE;

struct Bullet { float x, y, vx, vy, life; int world, kind; bool alive; };
Bullet B[16];

struct Player {
    float x, y, vx, vy;
    int world, dir;   // dir: 1 right, -1 left
    bool ground, swim, dead, pushing;
    float coyote, jbuf, inv, dead_t, shoot_cd, phase_cd, animt;
    int hp, hpmax, anim, on_crate;
    float rx, ry;
    int rworld;
    int aim;
} P;

struct Beam { int x0, y0, x1, y1; };
Beam BM[UM_MAX_BEAM];
int NBM;

um_fx_t FXQ[UM_MAX_FX];
int NFX;
uint8_t fx_seq;
um_fx_t FXPREV[UM_MAX_FX];
int NFXPREV;

um_chg_t CHG[200];
int NCHG, chg_rr;

float camx, camy, phase_anim = 1, shake;
struct Fire { int16_t x, y; float t; };
Fire FIRE[64];
int NFIRE;

void ignite(int tx, int ty, float delay)
{
    for (int i = 0; i < NFIRE; i++) if (FIRE[i].x == tx && FIRE[i].y == ty) return;
    if (NFIRE < 64) FIRE[NFIRE++] = {(int16_t)tx, (int16_t)ty, delay};
}
int hint_idx, hint_shown_mask;
float hint_t;
int held_crate = -1;
float beam_hum;
int tick;
int total_soul_count;
float grab_ox, grab_oy;

inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float approach(float v, float t, float d) { return v < t ? (v + d > t ? t : v + d) : (v - d < t ? t : v - d); }

void fx(int kind, float x, float y, int world, int a = 0)
{
    if (NFX >= UM_MAX_FX) memmove(FXQ, FXQ + 1, sizeof FXQ[0] * --NFX);
    FXQ[NFX++] = {++fx_seq, (uint8_t)kind, (int16_t)x, (int16_t)y, (uint8_t)world, (uint8_t)a};
}
void sfx(int id, float vol = 1, float pitch = 1) { on_sfx(id, vol, pitch); }

void change_tile(int x, int y, uint8_t t)
{
    lv.set(x, y, t);
    if (NCHG < 200) CHG[NCHG] = {(uint16_t)x, (uint16_t)y, t, (uint8_t)NCHG}, NCHG++;
}

// ---------------------------------------------------------------- collision
inline bool ovl(float ax0, float ay0, float ax1, float ay1, float bx0, float by0, float bx1, float by1)
{
    return ax0 < bx1 && ax1 > bx0 && ay0 < by1 && ay1 > by0;
}

// is the box (pixels) blocked in this world? crates count in both (a crate's shadow is solid)
bool blocked(int world, float x0, float y0, float x1, float y1, int self = -1, bool crates = true)
{
    int tx0 = (int)floorf(x0 / TS), tx1 = (int)floorf((x1 - 0.001f) / TS);
    int ty0 = (int)floorf(y0 / TS), ty1 = (int)floorf((y1 - 0.001f) / TS);
    for (int ty = ty0; ty <= ty1; ty++)
        for (int tx = tx0; tx <= tx1; tx++)
            if (lv.solid(tx, ty, world)) return true;
    if (crates)
        for (int i = 0; i < NE; i++) {
            const Ent &e = E[i];
            if (i == self || !e.alive || e.type != E_CRATE) continue;
            if (ovl(x0, y0, x1, y1, e.x - e.hw, e.y - e.h, e.x + e.hw, e.y)) return true;
        }
    return false;
}

// one-way ledges under a body moving down from above them
bool oneway_below(int world, float x0, float x1, float yold, float ynew)
{
    int ty0 = (int)floorf(yold / TS), ty1 = (int)floorf((ynew - 0.001f) / TS);
    for (int ty = ty0; ty <= ty1; ty++) {
        float top = ty * TS;
        if (yold > top + 0.01f || ynew <= top) continue;
        for (int tx = (int)floorf(x0 / TS); tx <= (int)floorf((x1 - 0.001f) / TS); tx++)
            if (tile_oneway(lv.at(tx, ty), world)) return true;
    }
    return false;
}

int crate_at(float x0, float y0, float x1, float y1, int self = -1)
{
    for (int i = 0; i < NE; i++) {
        const Ent &e = E[i];
        if (i == self || !e.alive || e.type != E_CRATE) continue;
        if (ovl(x0, y0, x1, y1, e.x - e.hw, e.y - e.h, e.x + e.hw, e.y)) return i;
    }
    return -1;
}

bool in_water(float x, float y) { return tile_water(lv.at((int)floorf(x / TS), (int)floorf(y / TS))); }

// move a box body through a world, a pixel at a time. Returns bits: 1 hit x, 2 landed, 4 hit head
int move_body(float &x, float &y, float &vx, float &vy, float hw, float h, int world, float dt, int self, bool oneway, bool drop)
{
    int res = 0;
    float dx = vx * dt, dy = vy * dt;
    int n = (int)ceilf(fabsf(dx));
    for (int i = 0; i < n; i++) {
        float s = clampf(dx, -1, 1);
        if (fabsf(dx) < 1) s = dx;
        if (blocked(world, x + s - hw, y - h, x + s + hw, y, self)) { vx = 0; res |= 1; break; }
        x += s;
        dx -= s;
    }
    n = (int)ceilf(fabsf(dy));
    for (int i = 0; i < n; i++) {
        float s = clampf(dy, -1, 1);
        if (fabsf(dy) < 1) s = dy;
        bool hit = blocked(world, x - hw, y + s - h, x + hw, y + s, self);
        if (!hit && s > 0 && oneway && !drop && oneway_below(world, x - hw, x + hw, y, y + s)) hit = true;
        if (hit) {
            if (s > 0) res |= 2; else res |= 4;
            vy = 0;
            break;
        }
        y += s;
        dy -= s;
    }
    return res;
}

bool on_ground(float x, float y, float hw, int world, int self, bool oneway)
{
    if (blocked(world, x - hw, y, x + hw, y + 1, self)) return true;
    return oneway && oneway_below(world, x - hw, x + hw, y, y + 1);
}

// ---------------------------------------------------------------- spawning
int spawn(int type, float x, float y)
{
    // reuse a slot whose thing is gone for good (nothing links to it any more)
    int slot = -1;
    for (int i = 0; i < NE; i++)
        if (!E[i].alive && E[i].dying <= 0 && E[i].type != E_CRATE) { slot = i; break; }
    if (slot < 0) {
        if (NE >= MAXE) return -1;
        slot = NE++;
    }
    Ent &e = E[slot];
    memset(&e, 0, sizeof e);
    e.type = type; e.alive = true; e.x = e.hx = x; e.y = e.hy = y; e.dir = -1; e.link = -1; e.sw = -1;
    e.hw = 4; e.h = 8; e.hp = 1;
    switch (type) {
        case E_CRATE: e.hw = 4; e.h = 8; break;
        case E_BEETLE: e.hw = 5; e.h = 7; e.hp = 2; break;
        case E_SPITTER: e.hw = 4; e.h = 12; e.hp = 3; e.timer = 1.5f; break;
        case E_WARDEN: e.hw = 5; e.h = 15; e.hp = 99; break;
        case E_TOTEM: e.hw = 4; e.h = 14; e.hp = 4; break;
        case E_WISP: e.hw = 3; e.h = 8; e.hp = 1; e.y -= 2; e.hy = e.y; break;
        case E_LURKER: e.hw = 5; e.h = 3; e.hp = 2; break;
        case E_HOLLOW: e.hw = 5; e.h = 17; e.hp = 99; break;
        case E_WHEART: e.hw = 3; e.h = 7; e.hp = 3; break;
        case E_SOUL: e.hw = 3; e.h = 5; break;
        case E_HEART: e.hw = 3; e.h = 7; break;
        case E_CHECK: e.hw = 4; e.h = 11; break;
        case E_EXIT: e.hw = 6; e.h = 20; break;
        case E_SEED: e.hw = 2; e.h = 4; break;
        default: break;
    }
    return slot;
}

void drop_soul(float x, float y, int n = 1)
{
    for (int k = 0; k < n; k++) {
        int i = spawn(E_SOUL, x + (k - (n - 1) * 0.5f) * 6, y);
        if (i >= 0) { E[i].vy = -40; E[i].state = 1; E[i].hy = y - 10; }
    }
}

// ---------------------------------------------------------------- the player
void hurt(float fromx)
{
    if (P.inv > 0 || P.dead) return;
    P.hp--;
    P.inv = 1.1f;
    P.vx = (P.x < fromx ? -1 : 1) * 110;
    P.vy = -150;
    shake = 160;
    fx(FX_HURT, P.x, P.y, P.world);
    sfx(SFX_HURT);
    if (P.hp <= 0) {
        P.dead = true;
        P.dead_t = 0;
        fx(FX_DIE, P.x, P.y, P.world);
        sfx(SFX_DIE);
        deaths++;
    }
}

void kill_player(bool burn = false)
{
    if (P.dead) return;
    P.dead = true;
    P.dead_t = 0;
    P.hp = 0;
    shake = 200;
    fx(burn ? FX_BURN : FX_DIE, P.x, P.y - 5, P.world);
    fx(FX_DIE, P.x, P.y, P.world);
    sfx(burn ? SFX_BURN : SFX_DIE);
    deaths++;
}

void respawn()
{
    P.x = P.rx; P.y = P.ry; P.world = P.rworld;
    P.vx = P.vy = 0;
    P.dead = false;
    P.hp = P.hpmax;
    P.inv = 0.8f;
    P.swim = false;
    for (auto &b : B) b.alive = false;
    for (int i = 0; i < NE; i++)
        if (E[i].type == E_SEED) E[i].alive = false;
    // crates lost to the depths come back
    for (int i = 0; i < NE; i++) {
        Ent &e = E[i];
        if (e.type == E_CRATE && (e.y > lv.h * TS + 16)) { e.x = e.hx; e.y = e.hy; e.vx = e.vy = 0; }
    }
    // if the shadow of a crate sits on the shrine, step aside
    if (blocked(P.world, P.x - PH_W, P.y - PH_H, P.x + PH_W, P.y)) P.world ^= 1;
    camx = P.x; camy = P.y - 16;
    phase_anim = 0;
    fx(FX_PHASE, P.x, P.y, 2);
}

void try_phase()
{
    if (P.phase_cd > 0 || P.dead) return;
    int to = P.world ^ 1;
    if (blocked(to, P.x - PH_W, P.y - PH_H, P.x + PH_W, P.y)) {
        fx(FX_PHASE_FAIL, P.x, P.y, P.world);
        sfx(SFX_PHASE_FAIL);
        P.phase_cd = 0.15f;
        return;
    }
    P.world = to;
    P.phase_cd = 0.22f;
    phase_anim = 0;
    fx(FX_PHASE, P.x, P.y, 2);
    sfx(to == W_SHADOW ? SFX_PHASE_IN : SFX_PHASE_OUT);
    if (held_crate >= 0 && false) held_crate = -1;
}

void shoot()
{
    int slot = -1;
    for (int i = 0; i < 6; i++) if (!B[i].alive) { slot = i; break; }
    if (slot < 0) return;
    Bullet &b = B[slot];
    b.alive = true; b.world = P.world; b.kind = 0; b.life = BUL_LIFE;
    float ax = (float)P.dir, ay = 0;
    if (P.aim == 1) { ax = (fabsf(P.vx) > 20) ? P.dir * 0.7071f : 0; ay = (fabsf(P.vx) > 20) ? -0.7071f : -1; }
    else if (P.aim == 2) { ax = 0; ay = 1; }
    b.x = P.x + ax * 6; b.y = P.y - 7 + ay * 6;
    b.vx = ax * BUL_SPEED; b.vy = ay * BUL_SPEED;
    fx(FX_MUZZLE, b.x, b.y, P.world);
    sfx(P.world == W_LIGHT ? SFX_SHOOT_L : SFX_SHOOT_S, 0.8f, 0.95f + (tick % 5) * 0.025f);
}

void shoot_at(float wx, float wy)
{
    int slot = -1;
    for (int i = 0; i < 6; i++) if (!B[i].alive) { slot = i; break; }
    if (slot < 0) return;
    Bullet &b = B[slot];
    float dx = wx - P.x, dy = wy - (P.y - 7), d = sqrtf(dx * dx + dy * dy);
    if (d < 1) return;
    b.alive = true; b.world = P.world; b.kind = 0; b.life = BUL_LIFE * 1.3f;
    b.x = P.x + dx / d * 6; b.y = P.y - 7 + dy / d * 6;
    b.vx = dx / d * BUL_SPEED; b.vy = dy / d * BUL_SPEED;
    P.dir = dx < 0 ? -1 : 1;
    fx(FX_MUZZLE, b.x, b.y, P.world);
    sfx(P.world == W_LIGHT ? SFX_SHOOT_L : SFX_SHOOT_S, 0.8f);
}

// the CYD's view of the Light world (to turn a touch into world pixels)
void cyd_view(float *x0, float *y0)
{
    int cx = (int)camx - CYD_W / 2, cy = (int)camy - CYD_H / 2;
    int lw = lv.w * TS, lh = lv.h * TS;
    if (cx > lw - CYD_W) cx = lw - CYD_W;
    if (cx < 0) cx = 0;
    if (cy > lh - CYD_H) cy = lh - CYD_H;
    if (lh < CYD_H) cy = lh - CYD_H; else if (cy < 0) cy = 0;
    *x0 = (float)cx; *y0 = (float)cy;
}

void toggle_lever(Ent &e)
{
    e.on = !e.on;
    e.flash = 0.15f;
    fx(FX_HIT, e.x, e.y - 4, ent_world(e.type));
    sfx(SFX_LEVER);
}

void step_player(const Input &in, float dt)
{
    if (P.dead) {
        P.dead_t += dt;
        if (P.dead_t > 1.0f) respawn();
        return;
    }
    P.inv -= dt; P.shoot_cd -= dt; P.phase_cd -= dt;
    if (in.phase_pressed) try_phase();
    P.aim = in.up ? 1 : (in.down && !P.ground) ? 2 : 0;
    int mv = (in.right ? 1 : 0) - (in.left ? 1 : 0);
    bool was_swim = P.swim;
    P.swim = P.world == W_LIGHT && in_water(P.x, P.y - 5);
    if (P.swim && !was_swim && P.vy > 60) { fx(FX_SPLASH, P.x, floorf((P.y - 5) / TS) * TS, W_LIGHT); sfx(SFX_SPLASH); P.vy *= 0.3f; }
    if (!P.swim && was_swim && P.vy < 0) { fx(FX_SPLASH, P.x, P.y, W_LIGHT); sfx(SFX_SPLASH, 0.6f, 1.2f); }
    float run = P.swim ? SWIM_RUN : RUN;
    if (P.pushing) run = 46;
    float acc = P.ground ? ACC_G : ACC_A;
    if (mv) {
        P.vx = approach(P.vx, mv * run, acc * dt);
        P.dir = mv;
    } else {
        P.vx = approach(P.vx, 0, (P.ground ? FRIC : ACC_A * 0.6f) * dt);
    }
    // jumping, with a little forgiveness both ways
    P.jbuf = in.jump_pressed ? JBUF : P.jbuf - dt;
    P.coyote = P.ground ? COYOTE : P.coyote - dt;
    if (P.swim) {
        // she floats: the head rises to the surface unless she dives (down)
        bool head_wet = in_water(P.x, P.y - 9);
        bool surface = !in_water(P.x, P.y - 14);   // air just above her head: she can leap out
        if (in.jump_pressed) {
            P.vy = surface ? -JUMPV * 0.95f : -SWIM_STROKE;
            P.jbuf = 0;
            sfx(SFX_SPLASH, 0.35f, 1.5f);
        } else if (in.down) P.vy = approach(P.vy, SWIM_MAXFALL, 400 * dt);
        else if (P.vy < -70) P.vy += GRAV * dt;    // leaping out: let her fly
        else if (head_wet) P.vy = approach(P.vy, -50, 380 * dt);
        else P.vy = approach(P.vy, 8, 500 * dt);   // bobbing at the surface
        if (P.vy > SWIM_MAXFALL) P.vy = SWIM_MAXFALL;
    } else {
        if (P.jbuf > 0 && P.coyote > 0) {
            bool drop = in.down && P.ground && oneway_below(P.world, P.x - PH_W, P.x + PH_W, P.y, P.y + 1) &&
                        !blocked(P.world, P.x - PH_W, P.y, P.x + PH_W, P.y + 1);
            if (drop) P.y += 2;
            else {
                P.vy = -JUMPV;
                sfx(SFX_JUMP, 0.7f, P.world == W_LIGHT ? 1 : 0.8f);
                fx(FX_DUST, P.x, P.y, P.world);
            }
            P.jbuf = 0; P.coyote = 0;
        }
        if (!in.jump && P.vy < 0) P.vy *= powf(JUMP_CUT, dt * 60 / 4);   // let go early: a short hop
        P.vy += GRAV * dt;
        if (P.vy > MAXFALL) P.vy = MAXFALL;
    }
    // pushing crates (Light world, on the ground)
    P.pushing = false;
    if (P.world == W_LIGHT && mv && (P.ground || P.swim)) {
        int c = crate_at(P.x - PH_W + mv * 1.5f, P.y - PH_H, P.x + PH_W + mv * 1.5f, P.y - 1);
        if (c >= 0 && c != held_crate) {
            Ent &e = E[c];
            P.pushing = true;
            float push = mv * 46 * dt;
            float ox = e.x, oy = e.y, vx = push / dt, vy = 0;
            move_body(e.x, e.y, vx, vy, e.hw, e.h, W_LIGHT, dt, c, false, false);
            if (fabsf(e.x - ox) > 0.01f && (tick % 14) == 0) sfx(SFX_CRATE, 0.4f, 0.8f);
            (void)oy;
        }
    }
    float oldy = P.y;
    float vy0 = P.vy;
    int r = move_body(P.x, P.y, P.vx, P.vy, PH_W, PH_H, P.world, dt, -1, true, in.down && in.jump);
    bool was_ground = P.ground;
    P.ground = on_ground(P.x, P.y, PH_W, P.world, -1, true);
    if ((r & 2) && !was_ground && vy0 > 120) {
        fx(FX_LAND, P.x, P.y, P.world);
        sfx(SFX_LAND, clampf(vy0 / 300, 0.3f, 1), P.world == W_LIGHT ? 1 : 0.7f);
    }
    (void)oldy;
    // carried by the crate under her feet
    P.on_crate = P.ground ? crate_at(P.x - PH_W, P.y, P.x + PH_W, P.y + 1.5f) : -1;
    // animation
    int na = P.swim ? PA_SWIM : !P.ground ? (P.vy < 0 ? PA_JUMP : PA_FALL) : P.pushing ? PA_PUSH : fabsf(P.vx) > 8 ? PA_RUN : PA_IDLE;
    if (P.inv > 0.8f) na = PA_HURT;
    if (na != P.anim) { P.anim = na; P.animt = 0; }
    P.animt += dt * (na == PA_RUN ? fabsf(P.vx) / RUN : 1);
    if (na == PA_RUN && P.ground && ((int)(P.animt * 60) % 20) == 0) {
        fx(FX_DUST, P.x - P.dir * 3, P.y, P.world);
        sfx(SFX_STEP, 0.25f, P.world == W_LIGHT ? 1.0f : 0.75f);
    }
    // shooting
    if ((in.shoot_pressed || in.shoot) && P.shoot_cd <= 0) { shoot(); P.shoot_cd = SHOOT_CD; }
    // levers you stand by: press up
    if (in.up && !P.dead)
        for (int i = 0; i < NE; i++) {
            Ent &e = E[i];
            if (!e.alive || (e.type != E_LEVER_L && e.type != E_LEVER_S)) continue;
            if (ent_world(e.type) != P.world || e.timer > 0) continue;
            if (fabsf(e.x - P.x) < 11 && fabsf(e.y - P.y) < 12) { toggle_lever(e); e.timer = 0.5f; }
        }
    // deadly tiles (a slightly smaller box: brushing a spike's edge is fine)
    {
        float x0 = P.x - 2, x1 = P.x + 2, y0 = P.y - 9, y1 = P.y - 1;
        for (int ty = (int)floorf(y0 / TS); ty <= (int)floorf(y1 / TS); ty++)
            for (int tx = (int)floorf(x0 / TS); tx <= (int)floorf(x1 / TS); tx++)
                if (tile_deadly(lv.at(tx, ty), P.world)) { kill_player(); return; }
    }
    if (P.y > lv.h * TS + 24) { kill_player(); return; }
}

// ---------------------------------------------------------------- beams
bool beam_blocker(int x, int y)
{
    if (P.world == W_LIGHT && !P.dead && x >= P.x - PH_W && x < P.x + PH_W && y >= P.y - PH_H && y < P.y) return true;
    for (int i = 0; i < NE; i++) {
        const Ent &e = E[i];
        if (!e.alive || e.dying > 0) continue;
        if (e.type != E_CRATE && e.type != E_BEETLE && e.type != E_WARDEN && e.type != E_SPITTER && e.type != E_TOTEM) continue;
        // a beam is a few pixels thick: anything within 2 px of its centre line stops it
        if (x >= e.x - e.hw - 1 && x < e.x + e.hw + 1 && y >= e.y - e.h - 2 && y < e.y + 2) return true;
    }
    return false;
}

int mirror_at(int tx, int ty)
{
    for (int i = 0; i < NE; i++)
        if (E[i].alive && E[i].type == E_MIRROR && (int)(E[i].x / TS) == tx && (int)((E[i].y - 1) / TS) == ty) return i;
    return -1;
}

void trace_beams()
{
    NBM = 0;
    for (int i = 0; i < NE; i++) if (E[i].type == E_RECEIVER) E[i].on = false;
    for (int i = 0; i < NE; i++) {
        const Ent &em = E[i];
        if (!em.alive || em.type != E_EMITTER) continue;
        int d = em.param;   // 0 R, 1 D, 2 L, 3 U
        int tx = (int)(em.x / TS), ty = (int)((em.y - 1) / TS);
        int x = tx * TS + 4, y = ty * TS + 4;
        static const int DX[4] = {1, 0, -1, 0}, DY[4] = {0, 1, 0, -1};
        int sx = x + DX[d] * 4, sy = y + DY[d] * 4;
        x = sx; y = sy;
        int bounces = 0, len = 0;
        int last_mirror = -1;
        while (NBM < UM_MAX_BEAM && len < 900) {
            x += DX[d]; y += DY[d]; len++;
            int cx = (int)floorf(x / (float)TS), cy = (int)floorf(y / (float)TS);
            bool stop = false;
            if (y < -16 || y > lv.h * TS + 16 || x < 0 || x > lv.w * TS) stop = true;
            else if (lv.blocks_light(cx, cy)) stop = true;
            else if (beam_blocker(x, y)) stop = true;
            // a receiver catches it
            for (int k = 0; k < NE && !stop; k++) {
                Ent &r = E[k];
                if (r.type != E_RECEIVER || !r.alive) continue;
                if (fabsf(x - r.x) < 3 && y > r.y - 8 && y < r.y - 2) { r.on = true; stop = true; }
            }
            if (stop) {
                BM[NBM++] = {sx, sy, x, y};
                break;
            }
            // a mirror turns it at the centre of its tile
            if ((x & 7) == 4 && (y & 7) == 4) {
                int m = mirror_at(cx, cy);
                if (m >= 0 && m != last_mirror) {
                    BM[NBM++] = {sx, sy, x, y};
                    bool back = E[m].on;   // '\'
                    // '/' : R->U, U->R, L->D, D->L ; '\' : R->D, D->R, L->U, U->L
                    static const int SL[4] = {3, 2, 1, 0}, BS[4] = {1, 0, 3, 2};
                    d = back ? BS[d] : SL[d];
                    sx = x; sy = y;
                    last_mirror = m;
                    if (++bounces > 8) break;
                    continue;
                }
            }
        }
    }
}

float seg_dist2(const Beam &b, float px, float py)
{
    float x0 = (float)b.x0, x1 = (float)b.x1, y0 = (float)b.y0, y1 = (float)b.y1;
    float cx = clampf(px, fminf(x0, x1), fmaxf(x0, x1)), cy = clampf(py, fminf(y0, y1), fmaxf(y0, y1));
    return (px - cx) * (px - cx) + (py - cy) * (py - cy);
}

bool box_in_beam(float x0, float y0, float x1, float y1, float pad = 2)
{
    for (int i = 0; i < NBM; i++) {
        const Beam &b = BM[i];
        float bx0 = fminf(b.x0, b.x1) - pad, bx1 = fmaxf(b.x0, b.x1) + pad, by0 = fminf(b.y0, b.y1) - pad, by1 = fmaxf(b.y0, b.y1) + pad;
        if (ovl(x0, y0, x1, y1, bx0, by0, bx1, by1)) return true;
    }
    return false;
}

void beams_burn()
{
    // the player, in the Shadow world
    if (P.world == W_SHADOW && !P.dead && box_in_beam(P.x - 2, P.y - PH_H + 1, P.x + 2, P.y - 1, 1.5f)) kill_player(true);
    // shadow creatures
    for (int i = 0; i < NE; i++) {
        Ent &e = E[i];
        if (!e.alive || e.dying > 0) continue;
        if (e.type != E_WISP && e.type != E_HOLLOW && e.type != E_LURKER) continue;
        if (box_in_beam(e.x - e.hw, e.y - e.h, e.x + e.hw, e.y)) {
            e.dying = 1;
            fx(FX_BURN, e.x, e.y - e.h / 2, W_SHADOW);
            fx(FX_DEATH_S, e.x, e.y, W_SHADOW);
            sfx(SFX_BURN, 0.8f);
            drop_soul(e.x, e.y - 4);
        }
    }
    // thorns the light touches catch fire (and it spreads through them)
    for (int i = 0; i < NBM; i++) {
        const Beam &b = BM[i];
        int dx = (b.x1 > b.x0) - (b.x1 < b.x0), dy = (b.y1 > b.y0) - (b.y1 < b.y0);
        int x = b.x0, y = b.y0;
        for (int k = 0; k < 1200; k++) {
            for (int o = -1; o <= 1; o++) {
                int tx = (int)floorf((x + (dy ? o * 3 : 0)) / (float)TS), ty = (int)floorf((y + (dx ? o * 3 : 0)) / (float)TS);
                uint8_t t = lv.at(tx, ty);
                if (t == T_THORN || t == T_WTHORN) ignite(tx, ty, 0.05f);
            }
            if (x == b.x1 && y == b.y1) break;
            x += dx; y += dy;
        }
    }
}

void step_fire(float dt)
{
    for (int i = 0; i < NFIRE;) {
        Fire &f = FIRE[i];
        f.t -= dt;
        if (f.t > 0) { i++; continue; }
        uint8_t t = lv.at(f.x, f.y);
        if (t == T_THORN || t == T_WTHORN) {
            change_tile(f.x, f.y, t == T_THORN ? T_AIR : T_WATER);
            fx(FX_BURN, f.x * TS + 4, f.y * TS + 4, W_SHADOW);
            if ((tick & 3) == 0) sfx(SFX_BURN, 0.5f, 1.2f);
            const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            int fx0 = f.x, fy0 = f.y;
            FIRE[i] = FIRE[--NFIRE];
            for (auto &v : d) {
                uint8_t n = lv.at(fx0 + v[0], fy0 + v[1]);
                if (n == T_THORN || n == T_WTHORN) ignite(fx0 + v[0], fy0 + v[1], 0.09f);
            }
            continue;
        }
        FIRE[i] = FIRE[--NFIRE];
    }
}

// ---------------------------------------------------------------- bullets
void kill_ent(Ent &e)
{
    if (e.dying > 0) return;
    e.dying = 1;
    int w = ent_world(e.type);
    if (w == W_LIGHT) {
        int col = e.type == E_BEETLE ? 0 : e.type == E_WARDEN ? 2 : e.type == E_SPITTER ? 3 : 2;
        fx(e.type == E_TOTEM ? FX_CRUMBLE : FX_DEATH_L, e.x, e.y, W_LIGHT, col);
        fx(FX_DEATH_L, e.x, e.y, W_SHADOW);
        sfx(e.type == E_TOTEM ? SFX_CRUMBLE : SFX_KILL_L);
        if (e.type != E_TOTEM) drop_soul(e.x, e.y - 6, e.type == E_WARDEN ? 2 : 1);
    } else {
        fx(FX_DEATH_S, e.x, e.y, W_SHADOW);
        sfx(SFX_KILL_S);
        drop_soul(e.x, e.y - 4);
    }
    shake = fmaxf(shake, 60);
    // a totem takes its hollows with it; a heart takes its warden
    if (e.type == E_TOTEM)
        for (int i = 0; i < NE; i++)
            if (E[i].type == E_HOLLOW && E[i].link == (int)(&e - E) && E[i].alive && E[i].dying <= 0) {
                E[i].dying = 1;
                fx(FX_DEATH_S, E[i].x, E[i].y, W_SHADOW);
                drop_soul(E[i].x, E[i].y - 8, 2);
                sfx(SFX_HOLLOW, 1, 0.6f);
            }
    if (e.type == E_WHEART && e.link >= 0) {
        Ent &w2 = E[e.link];
        w2.dying = 1;
        fx(FX_DEATH_L, w2.x, w2.y, W_LIGHT, 2);
        fx(FX_CRUMBLE, w2.x, w2.y - 6, W_LIGHT);
        drop_soul(w2.x, w2.y - 8, 2);
        sfx(SFX_CRUMBLE);
        shake = 200;
    }
}

bool bullet_hits(Bullet &b)
{
    for (int i = 0; i < NE; i++) {
        Ent &e = E[i];
        if (!e.alive || e.dying > 0) continue;
        int w = ent_world(e.type);
        if (w != b.world) continue;
        if (!(b.x >= e.x - e.hw - 1 && b.x <= e.x + e.hw + 1 && b.y >= e.y - e.h - 1 && b.y <= e.y + 1)) continue;
        switch (e.type) {
            case E_CRATE:
                if (b.kind == 2) continue;
                e.vx += (b.vx > 0 ? 1 : b.vx < 0 ? -1 : 0) * 70;
                if (b.vy < -100) e.vy = -90;
                fx(FX_HIT, b.x, b.y, b.world);
                sfx(SFX_CRATE, 0.6f);
                return true;
            case E_BEETLE:
            case E_SPITTER:
            case E_TOTEM:
                e.hp--;
                e.flash = 0.1f;
                if (e.type == E_BEETLE) { e.vx = (b.vx > 0 ? 1 : -1) * 70; e.vy = -70; }
                fx(FX_HIT, b.x, b.y, b.world);
                sfx(SFX_HIT, 0.8f);
                if (e.hp <= 0) kill_ent(e);
                return true;
            case E_WARDEN:
                // iron: the shot glances off
                b.vx = -b.vx * 0.9f; b.vy = -fabsf(b.vx) * 0.3f; b.kind = 1; b.life = 0.4f;
                b.x += b.vx * 0.02f;
                fx(FX_SPARK, b.x, b.y, W_LIGHT);
                sfx(SFX_RICOCHET);
                e.flash = 0.05f;
                return false;
            case E_MIRROR:
                e.on = !e.on;
                e.flash = 0.1f;
                fx(FX_HIT, b.x, b.y, b.world);
                sfx(SFX_LEVER, 0.8f, 1.4f);
                return true;
            case E_LEVER_L:
            case E_LEVER_S:
                toggle_lever(e);
                return true;
            case E_WISP:
            case E_WHEART:
                e.hp--;
                e.flash = 0.1f;
                fx(FX_HIT, b.x, b.y, b.world);
                sfx(SFX_HIT, 0.8f, 1.3f);
                if (e.hp <= 0) kill_ent(e);
                return true;
            case E_LURKER:
                if (!e.on) continue;   // in its puddle: shots pass over
                e.hp--;
                e.flash = 0.1f;
                fx(FX_HIT, b.x, b.y, b.world);
                sfx(SFX_HIT, 0.8f, 1.2f);
                if (e.hp <= 0) kill_ent(e);
                return true;
            case E_HOLLOW:
                // nothing physical can touch it
                if ((tick & 7) == 0) fx(FX_HIT, b.x, b.y, b.world);
                continue;
            default: continue;
        }
    }
    return false;
}

void step_bullets(float dt)
{
    for (auto &b : B) {
        if (!b.alive) continue;
        b.life -= dt;
        if (b.life <= 0) { b.alive = false; continue; }
        float d = sqrtf(b.vx * b.vx + b.vy * b.vy) * dt;
        int n = (int)ceilf(d / 2);
        for (int k = 0; k < n && b.alive; k++) {
            b.x += b.vx * dt / n; b.y += b.vy * dt / n;
            int tx = (int)floorf(b.x / TS), ty = (int)floorf(b.y / TS);
            if (lv.solid(tx, ty, b.world)) {
                uint8_t t = lv.at(tx, ty);
                if (t == T_CRACK && b.world == W_LIGHT) {
                    uint8_t &dmg = lv.aux[ty * lv.w + tx];
                    if (++dmg >= 3) {
                        // the whole cracked wall comes down
                        int y = ty;
                        while (lv.at(tx, y - 1) == T_CRACK) y--;
                        for (; lv.at(tx, y) == T_CRACK; y++) { change_tile(tx, y, T_AIR); fx(FX_CRUMBLE, tx * TS + 4, y * TS + 4, W_LIGHT); }
                        sfx(SFX_CRUMBLE);
                        shake = 120;
                    } else {
                        // tell the CYD how cracked it is (0x80 | damage: only the damage changes)
                        if (NCHG < 200) { CHG[NCHG] = {(uint16_t)tx, (uint16_t)ty, (uint8_t)(0x80 | dmg), (uint8_t)NCHG}; NCHG++; }
                        sfx(SFX_HIT, 0.7f, 0.6f);
                    }
                }
                fx(FX_HIT, b.x - b.vx * dt / n, b.y - b.vy * dt / n, b.world);
                b.alive = false;
                break;
            }
            if (bullet_hits(b)) { b.alive = false; break; }
        }
    }
}

// ---------------------------------------------------------------- creatures and things
bool player_touch(const Ent &e, int world, float pad = 0)
{
    if (P.dead || P.world != world) return false;
    return ovl(P.x - PH_W + pad, P.y - PH_H + pad, P.x + PH_W - pad, P.y - pad, e.x - e.hw, e.y - e.h, e.x + e.hw, e.y);
}

void step_crate(int i, Ent &e, float dt)
{
    float ox = e.x;
    if (e.held) return;
    bool wet = in_water(e.x, e.y - 3);
    if (wet) {
        // floats: pushed up until about half of it is out
        float sub = in_water(e.x, e.y - 4) ? 1 : 0.5f;   // rests about 4 px deep
        e.vy += (GRAV - 1300 * sub) * dt;
        e.vy *= powf(0.06f, dt);
        e.vx *= powf(0.3f, dt);
    } else {
        e.vy += GRAV * dt;
        if (e.vy > MAXFALL) e.vy = MAXFALL;
    }
    bool was = e.ground;
    float vy0 = e.vy;
    move_body(e.x, e.y, e.vx, e.vy, e.hw, e.h, W_LIGHT, dt, i, true, false);
    e.ground = on_ground(e.x, e.y, e.hw, W_LIGHT, i, true);
    if (e.ground) e.vx = approach(e.vx, 0, 500 * dt);
    if (e.ground && !was && vy0 > 100) { fx(FX_LAND, e.x, e.y, W_LIGHT); sfx(SFX_CRATE, 0.7f, 0.7f); }
    // carry the player standing on it
    if (P.on_crate == i && !P.dead) {
        float dx = e.x - ox;
        if (dx != 0 && !blocked(P.world, P.x + dx - PH_W, P.y - PH_H, P.x + dx + PH_W, P.y)) P.x += dx;
    }
    // a crate (or its shadow) moving into her pushes her out
    if (!P.dead && ovl(P.x - PH_W, P.y - PH_H, P.x + PH_W, P.y, e.x - e.hw, e.y - e.h, e.x + e.hw, e.y)) {
        float up = P.y - (e.y - e.h), left = (P.x + PH_W) - (e.x - e.hw), right = (e.x + e.hw) - (P.x - PH_W);
        if (up < 5 && !blocked(P.world, P.x - PH_W, P.y - up - PH_H, P.x + PH_W, P.y - up, i)) { P.y -= up; P.vy = fminf(P.vy, 0); }
        else if (left < right) P.x -= left;
        else P.x += right;
        if (blocked(P.world, P.x - PH_W, P.y - PH_H, P.x + PH_W, P.y, -1, false)) hurt(e.x);
    }
}

void step_ent(int i, float dt)
{
    Ent &e = E[i];
    if (!e.alive) return;
    e.anim += dt;
    e.flash -= dt;
    if (e.timer > 0) e.timer -= dt;
    if (e.dying > 0) {
        e.dying -= dt * 2.2f;
        if (e.dying <= 0) e.alive = false;
        return;
    }
    float dxp = P.x - e.x, dyp = (P.y - 6) - (e.y - e.h / 2);
    float dist = sqrtf(dxp * dxp + dyp * dyp);
    switch (e.type) {
        case E_CRATE: step_crate(i, e, dt); break;
        case E_BEETLE: {
            e.vx = approach(e.vx, e.dir * 22, 300 * dt);
            e.vy += GRAV * dt;
            int r = move_body(e.x, e.y, e.vx, e.vy, e.hw, e.h, W_LIGHT, dt, i, true, false);
            e.ground = on_ground(e.x, e.y, e.hw, W_LIGHT, i, true);
            float ahead = e.x + e.dir * (e.hw + 2);
            if ((r & 1) || (e.ground && !blocked(W_LIGHT, ahead - 1, e.y, ahead + 1, e.y + 2, i) &&
                            !oneway_below(W_LIGHT, ahead - 1, ahead + 1, e.y, e.y + 1)))
                e.dir = -e.dir;
            if (player_touch(e, W_LIGHT, 1)) hurt(e.x);
            if (e.y > lv.h * TS + 20) e.alive = false;
            break;
        }
        case E_SPITTER: {
            e.dir = dxp < 0 ? -1 : 1;
            e.t2 -= dt;
            if (P.world == W_LIGHT && !P.dead && fabsf(dxp) < 110 && fabsf(dyp) < 70) {
                e.timer -= 0;   // the timer counts in any case
                if (e.timer <= 0) {
                    e.timer = 2.0f;
                    e.t2 = 0.3f;
                    int s = spawn(E_SEED, e.x + e.dir * 5, e.y - 8);
                    if (s >= 0) {
                        float T = clampf(fabsf(dxp) / 85, 0.55f, 1.15f);
                        E[s].vx = (P.x - E[s].x) / T;
                        E[s].vy = ((P.y - 4) - E[s].y - 0.5f * GRAV * 0.6f * T * T) / T;
                        E[s].vy = clampf(E[s].vy, -260, 100);
                    }
                    fx(FX_MUZZLE, e.x + e.dir * 5, e.y - 8, W_LIGHT);
                    sfx(SFX_SPIT);
                }
            }
            if (player_touch(e, W_LIGHT, 1)) hurt(e.x);
            break;
        }
        case E_SEED: {
            e.vy += GRAV * 0.6f * dt;
            e.x += e.vx * dt; e.y += e.vy * dt;
            bool hit = lv.solid((int)floorf(e.x / TS), (int)floorf((e.y - 2) / TS), W_LIGHT) || crate_at(e.x - 2, e.y - 4, e.x + 2, e.y) >= 0 ||
                       player_touch(e, W_LIGHT) || in_water(e.x, e.y - 2) || e.anim > 3;
            if (hit) {
                e.alive = false;
                fx(FX_BOOM, e.x, e.y - 2, W_LIGHT);
                sfx(SFX_BOOM, 0.6f);
                if (P.world == W_LIGHT && fabsf(P.x - e.x) < 9 && fabsf(P.y - 5 - e.y) < 11) hurt(e.x);
                int c = crate_at(e.x - 6, e.y - 8, e.x + 6, e.y + 4);
                if (c >= 0) E[c].vx += (E[c].x > e.x ? 1 : -1) * 60;
            }
            break;
        }
        case E_WARDEN: {
            bool sees = P.world == W_LIGHT && !P.dead && fabsf(dxp) < 100 && fabsf(dyp) < 40;
            if (e.state == 0) {   // walking
                if (sees) e.dir = dxp < 0 ? -1 : 1;
                e.vx = approach(e.vx, e.dir * (sees ? 20 : 12), 200 * dt);
                if (sees && fabsf(dxp) < 15) { e.state = 1; e.timer = 0.45f; sfx(SFX_SWING, 0.6f, 0.8f); }
            } else if (e.state == 1) {   // winding up
                e.vx = approach(e.vx, 0, 400 * dt);
                if (e.timer <= 0) {
                    e.state = 2; e.timer = 0.5f;
                    shake = 140;
                    fx(FX_LAND, e.x + e.dir * 10, e.y, W_LIGHT);
                    sfx(SFX_STOMP);
                    if (P.world == W_LIGHT && fabsf(P.x - (e.x + e.dir * 9)) < 13 && fabsf(P.y - e.y) < 18) hurt(e.x);
                }
            } else if (e.timer <= 0) e.state = 0;
            e.vy += GRAV * dt;
            int r = move_body(e.x, e.y, e.vx, e.vy, e.hw, e.h, W_LIGHT, dt, i, true, false);
            e.ground = on_ground(e.x, e.y, e.hw, W_LIGHT, i, true);
            float ahead = e.x + e.dir * (e.hw + 2);
            if (e.state == 0 && ((r & 1) || (e.ground && !blocked(W_LIGHT, ahead - 1, e.y, ahead + 1, e.y + 2, i) &&
                                              !oneway_below(W_LIGHT, ahead - 1, ahead + 1, e.y, e.y + 1)))) {
                if (!sees) e.dir = -e.dir; else e.vx = 0;
            }
            if (e.state == 0 && fabsf(e.vx) > 5 && ((int)(e.anim * 60) % 24) == 0) sfx(SFX_STOMP, 0.25f, 1.4f);
            if (player_touch(e, W_LIGHT, 1)) hurt(e.x);
            if (e.link >= 0) { Ent &h = E[e.link]; if (h.alive && h.dying <= 0) { h.x = e.x; h.y = e.y - 6; h.dir = e.dir; } }
            break;
        }
        case E_WHEART:
            if (player_touch(e, W_SHADOW, 1)) hurt(e.x);
            break;
        case E_TOTEM: break;
        case E_WISP: {
            bool hunt = P.world == W_SHADOW && !P.dead && dist < 74;
            float tx = hunt ? P.x : e.hx + sinf(e.anim * 0.7f + i) * 10, ty = hunt ? P.y - 5 : e.hy + sinf(e.anim * 1.1f + i) * 4;
            float sp = hunt ? 30 : 14;
            float ddx = tx - e.x, ddy = ty - e.y, dd = sqrtf(ddx * ddx + ddy * ddy) + 0.01f;
            e.vx = approach(e.vx, ddx / dd * sp, 90 * dt);
            e.vy = approach(e.vy, ddy / dd * sp, 90 * dt);
            e.x += e.vx * dt; e.y += e.vy * dt;
            e.dir = e.vx < 0 ? -1 : 1;
            if (hunt && (tick + i * 13) % 140 == 0) sfx(SFX_WISP, 0.4f, 0.9f + (i % 4) * 0.1f);
            if (player_touch(e, W_SHADOW, 1)) hurt(e.x);
            break;
        }
        case E_LURKER: {
            bool near = P.world == W_SHADOW && !P.dead && fabsf(dxp) < 34 && fabsf(P.y - e.y) < 26;
            if (e.state == 0) {
                e.on = false; e.h = 3;
                if (near) { e.state = 1; e.timer = 0.3f; e.on = true; e.h = 9; sfx(SFX_LURK); }
            } else if (e.state == 1) {
                if (e.timer <= 0) {
                    e.state = 2;
                    e.dir = dxp < 0 ? -1 : 1;
                    e.vx = e.dir * 85; e.vy = -200;
                    fx(FX_DUST, e.x, e.y, W_SHADOW);
                }
            } else if (e.state == 2) {
                e.vy += GRAV * dt;
                int r = move_body(e.x, e.y, e.vx, e.vy, e.hw, e.h, W_SHADOW, dt, i, true, false);
                if (r & 2) { e.state = 3; e.timer = 1.1f; e.vx = 0; fx(FX_LAND, e.x, e.y, W_SHADOW); }
            } else if (e.state == 3) {
                if (e.timer <= 0) { e.state = 0; }
            }
            if (e.on && player_touch(e, W_SHADOW, 1)) hurt(e.x);
            if (e.y > lv.h * TS + 20) e.alive = false;
            break;
        }
        case E_HOLLOW: {
            bool hunt = P.world == W_SHADOW && !P.dead && dist < 120;
            float tx = hunt ? P.x : e.hx, ty = hunt ? P.y : e.hy;
            float ddx = tx - e.x, ddy = ty - e.y, dd = sqrtf(ddx * ddx + ddy * ddy) + 0.01f;
            float sp = hunt ? 19 : 10;
            if (dd > 2) { e.x += ddx / dd * sp * dt; e.y += ddy / dd * sp * dt; }
            e.dir = ddx < 0 ? -1 : 1;
            if (hunt && (tick + i * 7) % 180 == 0) sfx(SFX_HOLLOW, 0.5f);
            if (player_touch(e, W_SHADOW, 2)) hurt(e.x);
            break;
        }
        case E_SOUL: {
            if (e.state == 1) {   // just released: drift up and settle
                e.vy = approach(e.vy, 0, 50 * dt);
                e.y += e.vy * dt;
                if (fabsf(e.vy) < 1) e.state = 0;
            }
            // pulled in when she is near, in the Shadow
            if (P.world == W_SHADOW && !P.dead && dist < 22) {
                e.x += dxp * 4 * dt; e.y += (P.y - 5 - e.y) * 4 * dt;
            }
            if (player_touch(e, W_SHADOW)) {
                e.alive = false;
                souls++;
                fx(FX_PICKUP, e.x, e.y - 3, W_SHADOW);
                sfx(SFX_SOUL, 0.8f, 1 + (souls % 8) * 0.06f);
            }
            break;
        }
        case E_HEART:
            if (player_touch(e, W_LIGHT) && P.hp < P.hpmax) {
                e.alive = false;
                P.hp++;
                fx(FX_PICKUP, e.x, e.y - 3, W_LIGHT, 1);
                sfx(SFX_HEART);
            }
            break;
        case E_CHECK:
            if (!e.on && !P.dead && ovl(P.x - PH_W, P.y - PH_H, P.x + PH_W, P.y, e.x - 6, e.y - 14, e.x + 6, e.y)) {
                for (int k = 0; k < NE; k++) if (E[k].type == E_CHECK) E[k].on = false;
                e.on = true;
                P.rx = e.x; P.ry = e.y; P.rworld = P.world;
                P.hp = P.hpmax;
                fx(FX_CHECK, e.x, e.y, 2);
                sfx(SFX_CHECK);
            }
            break;
        case E_EXIT:
            if (!P.dead && !cleared && ovl(P.x - PH_W, P.y - PH_H, P.x + PH_W, P.y, e.x - 5, e.y - 18, e.x + 5, e.y)) {
                cleared = true;
                fx(FX_EXIT, e.x, e.y, 2);
                sfx(SFX_EXIT);
            }
            break;
        case E_PLATE: {
            bool down = false;
            float x0 = e.x - 4, x1 = e.x + 4, y0 = e.y - 6, y1 = e.y + 1;
            if (P.world == W_LIGHT && !P.dead && ovl(P.x - PH_W, P.y - 3, P.x + PH_W, P.y + 1, x0, y0, x1, y1)) down = true;
            for (int k = 0; k < NE && !down; k++) {
                const Ent &o = E[k];
                if (!o.alive || (o.type != E_CRATE && o.type != E_BEETLE && o.type != E_WARDEN)) continue;
                if (ovl(o.x - o.hw, o.y - 3, o.x + o.hw, o.y + 1, x0, y0, x1, y1)) down = true;
            }
            if (down != e.on) { e.on = down; sfx(SFX_LEVER, 0.5f, down ? 0.8f : 1.1f); }
            break;
        }
        default: break;
    }
}

void update_gates()
{
    const LevelDef &d = lv.def();
    uint16_t want = 0;
    for (int i = 0; i < NE; i++) {
        const Ent &e = E[i];
        if (e.sw < 0) continue;
        if (e.on) {
            int g = e.sw < d.nlinks ? d.links[e.sw] : e.sw;
            want |= 1 << g;
        }
    }
    for (int g = 0; g < lv.ngroups; g++) {
        bool now = (lv.gates >> g) & 1, w = (want >> g) & 1;
        if (now == w) continue;
        if (!w) {
            // don't shut on anyone
            bool busy = false;
            for (int ty = 0; ty < lv.h && !busy; ty++)
                for (int tx = 0; tx < lv.w && !busy; tx++) {
                    if (lv.group(tx, ty) != g + 1) continue;
                    float x0 = tx * TS, y0 = ty * TS;
                    if (!P.dead && ovl(P.x - PH_W, P.y - PH_H, P.x + PH_W, P.y, x0, y0, x0 + TS, y0 + TS)) busy = true;
                    if (crate_at(x0, y0, x0 + TS, y0 + TS) >= 0) busy = true;
                }
            if (busy) continue;
        }
        lv.gates ^= 1 << g;
        // effects at the gate
        for (int ty = 0; ty < lv.h; ty++)
            for (int tx = 0; tx < lv.w; tx++)
                if (lv.group(tx, ty) == g + 1 && lv.at(tx, ty - 1) != T_GATE) { fx(FX_GATE, tx * TS + 4, ty * TS, 2); }
        sfx(SFX_GATE, 1, w ? 1 : 0.8f);
        shake = fmaxf(shake, 50);
    }
}

// a tap on the Light world that doesn't take hold of anything: a lever or a mirror flips, else a shot there
void touch_tap(float wx, float wy)
{
    for (int i = 0; i < NE; i++) {
        Ent &e = E[i];
        if (!e.alive || (e.type != E_LEVER_L && e.type != E_MIRROR)) continue;
        if (fabsf(e.x - wx) < 8 && fabsf(e.y - 4 - wy) < 8) {
            if (e.type == E_MIRROR) { e.on = !e.on; sfx(SFX_LEVER, 0.8f, 1.4f); fx(FX_HIT, e.x, e.y - 4, W_LIGHT); }
            else toggle_lever(e);
            return;
        }
    }
    if (P.world == W_LIGHT && !P.dead) shoot_at(wx, wy);
}

void touch_hand(const Input &in, float dt)
{
    float vx0, vy0;
    cyd_view(&vx0, &vy0);
    float wx = vx0 + in.tx, wy = vy0 + in.ty;
    if (in.tap2) touch_tap(vx0 + in.t2x, vy0 + in.t2y);
    if (in.touch_pressed) {
        // a crate within reach of the finger: pick it up
        int best = -1;
        float bd = 14 * 14;
        for (int i = 0; i < NE; i++) {
            Ent &e = E[i];
            if (!e.alive || e.type != E_CRATE) continue;
            float dx = e.x - wx, dy = (e.y - 4) - wy, d = dx * dx + dy * dy;
            if (d < bd) { bd = d; best = i; }
        }
        if (best >= 0) {
            held_crate = best;
            E[best].held = true;
            grab_ox = E[best].x - wx; grab_oy = E[best].y - wy;
            sfx(SFX_GRAB);
        } else touch_tap(wx, wy);   // a light lever: flip it; anything else: shoot there (in the Light)
    }
    if (held_crate >= 0) {
        Ent &e = E[held_crate];
        if (!in.touch || !e.alive) {
            e.held = false;
            held_crate = -1;
            return;
        }
        // a spring to the finger; it still can't go through walls
        float tx = wx + grab_ox, ty = wy + grab_oy;
        float vx = clampf((tx - e.x) * 14, -240, 240), vy = clampf((ty - e.y) * 14, -240, 240);
        float ox = e.x;
        e.vx = vx; e.vy = vy;
        move_body(e.x, e.y, vx, vy, e.hw, e.h, W_LIGHT, dt, held_crate, false, false);
        // never into the player's body
        if (!P.dead && ovl(P.x - PH_W, P.y - PH_H, P.x + PH_W, P.y, e.x - e.hw, e.y - e.h, e.x + e.hw, e.y)) {
            if (P.on_crate != held_crate) { e.x = ox; }
        }
        if (P.on_crate == held_crate) {
            float dx = e.x - ox;
            if (!blocked(P.world, P.x + dx - PH_W, P.y - PH_H, P.x + dx + PH_W, P.y, held_crate)) P.x += dx;
        }
    }
}

void hints()
{
    const LevelDef &d = lv.def();
    for (int i = 0; i < d.nhints; i++) {
        const HintDef &h = d.hints[i];
        if (hint_shown_mask & (1 << h.idx)) continue;
        if (fabsf(P.x - (h.x * TS + 4)) < 12) {
            hint_shown_mask |= 1 << h.idx;
            hint_idx = h.idx;
            hint_t = 7.5f;
        }
    }
}

}  // namespace

// ---------------------------------------------------------------- public
bool load(int level)
{
    if (!lv.load(level)) return false;
    NE = 0;
    memset(B, 0, sizeof B);
    NBM = 0; NFX = 0; NCHG = 0; chg_rr = 0; NFIRE = 0;
    cleared = false;
    souls = 0; deaths = 0; level_time = 0;
    hint_idx = 0; hint_t = 0; hint_shown_mask = 0;
    held_crate = -1;
    total_soul_count = 0;
    const LevelDef &d = lv.def();
    memset(&P, 0, sizeof P);
    P.hpmax = 3; P.hp = 3; P.dir = 1;
    for (int i = 0; i < d.nents; i++) {
        const EntDef &ed = d.ents[i];
        float x = ed.x * TS + 4, y = (ed.y + 1) * TS;
        if (ed.type == E_NONE) { P.x = P.rx = x; P.y = P.ry = y; P.world = P.rworld = W_LIGHT; continue; }
        int k = spawn(ed.type, x, y);
        if (k < 0) continue;
        E[k].param = ed.param;
        if (ed.type == E_MIRROR) E[k].on = ed.param == 1;
        if (ed.type == E_EMITTER) E[k].param = ed.param;
        if (ed.type == E_SOUL) total_soul_count++;
        if (ed.type == E_BEETLE || ed.type == E_SPITTER || ed.type == E_WISP || ed.type == E_LURKER) total_soul_count++;
        if (ed.type == E_WARDEN || ed.type == E_HOLLOW) total_soul_count += 2;
        if (ed.type == E_CRATE && tile_water(lv.at(ed.x, ed.y))) E[k].y -= 3;
    }
    // each warden's heart beats in the Shadow world
    int n0 = NE;
    for (int i = 0; i < n0; i++)
        if (E[i].type == E_WARDEN) {
            int h = spawn(E_WHEART, E[i].x, E[i].y - 6);
            if (h >= 0) { E[h].link = i; E[i].link = h; }
        }
    // each hollow is bound to the nearest totem
    for (int i = 0; i < NE; i++) {
        if (E[i].type != E_HOLLOW) continue;
        int best = -1;
        float bd = 1e9f;
        for (int k = 0; k < NE; k++) {
            if (E[k].type != E_TOTEM) continue;
            float dx = E[k].x - E[i].x, dy = E[k].y - E[i].y, dd = dx * dx + dy * dy;
            if (dd < bd) { bd = dd; best = k; }
        }
        E[i].link = best;
    }
    // switches, numbered from the left
    int order[MAXE], ns = 0;
    for (int i = 0; i < NE; i++)
        if (E[i].type == E_LEVER_L || E[i].type == E_LEVER_S || E[i].type == E_PLATE || E[i].type == E_RECEIVER) order[ns++] = i;
    for (int a = 0; a < ns; a++)
        for (int b = a + 1; b < ns; b++)
            if (E[order[b]].x < E[order[a]].x) { int t = order[a]; order[a] = order[b]; order[b] = t; }
    for (int k = 0; k < ns; k++) E[order[k]].sw = k;
    camx = P.x; camy = P.y - 16;
    phase_anim = 1;
    shake = 0;
    tick = 0;
    trace_beams();
    return true;
}

void restart_from_checkpoint()
{
    if (!P.dead) { P.dead = true; P.dead_t = 0.6f; fx(FX_DIE, P.x, P.y, P.world); }
}

int player_world() { return P.world; }
float beam_near() { return beam_hum; }
int total_souls() { return total_soul_count; }
void debug_tp(float x, float y, int world) { P.x = P.rx = x; P.y = P.ry = y; P.world = P.rworld = world; P.vx = P.vy = 0; camx = x; camy = y - 16; }

void step(const Input &in, float dt)
{
    tick++;
    NFXPREV = NFX;
    memcpy(FXPREV, FXQ, sizeof FXQ);
    NFX = 0;
    if (!cleared) level_time += dt;
    step_player(in, dt);
    if (in.touch || in.touch_pressed || in.tap2 || held_crate >= 0) touch_hand(in, dt);
    for (int i = 0; i < NE; i++) step_ent(i, dt);
    // compact the dead
    int k = 0;
    for (int i = 0; i < NE; i++) {
        if (E[i].alive) continue;
        (void)k;
    }
    step_bullets(dt);
    trace_beams();
    beams_burn();
    step_fire(dt);
    update_gates();
    hints();
    if (hint_t > 0) hint_t -= dt;
    // the hum of a burning beam near the player (Shadow world only)
    float best = 1e9f;
    for (int i = 0; i < NBM; i++) best = fminf(best, seg_dist2(BM[i], P.x, P.y - 6));
    beam_hum = P.world == W_SHADOW ? clampf(1 - sqrtf(best) / 60, 0, 1) : clampf(1 - sqrtf(best) / 60, 0, 1) * 0.25f;
    // the camera: ahead of her, smooth
    float tx = P.x + P.dir * 14, ty = P.y - 18;
    camx += (tx - camx) * fminf(1, dt * 5);
    float dy = ty - camy;
    camy += dy * fminf(1, dt * (fabsf(dy) > 30 ? 7 : 3));
    phase_anim = fminf(1, phase_anim + dt * 1.6f);
    shake = fmaxf(0, shake - dt * 600);
}

void snapshot(um_state_t &s, int mode)
{
    memset(&s, 0, UM_HDR_BYTES);
    s.tick = (uint32_t)tick;
    s.mode = (uint8_t)mode;
    s.level = (uint8_t)lv.idx;
    s.world = (uint8_t)P.world;
    s.flags = (P.dead ? SF_DEAD : 0) | (P.inv > 0 ? SF_HURT : 0) | (P.swim ? SF_SWIM : 0) | (held_crate >= 0 ? SF_TOUCH : 0);
    if (!P.dead && !blocked(P.world ^ 1, P.x - PH_W, P.y - PH_H, P.x + PH_W, P.y)) s.flags |= SF_CANPHASE;
    s.camx = (int32_t)(camx * 16); s.camy = (int32_t)(camy * 16);
    s.px = (int32_t)(P.x * 16); s.py = (int32_t)(P.y * 16);
    s.pvx = (int16_t)P.vx; s.pvy = (int16_t)P.vy;
    s.panim = (uint8_t)P.anim;
    s.pframe = (uint8_t)((int)(P.animt * 60) & 255);
    s.pdir = P.dir < 0;
    s.hp = (uint8_t)(P.hp < 0 ? 0 : P.hp); s.hpmax = (uint8_t)P.hpmax;
    s.souls = (uint8_t)souls;
    s.phase_t = phase_anim >= 1 ? 255 : (uint8_t)(phase_anim * 254);
    s.shake = (uint8_t)clampf(shake, 0, 255);
    s.gates = lv.gates;
    s.hint = hint_t > 0 ? (uint8_t)hint_idx : 0;
    s.hint_t = (uint8_t)clampf(hint_t * 30, 0, 255);   // 225 when it appears, counting down at 30 a second
    s.aim = (uint8_t)P.aim;
    s.deaths = (uint8_t)(deaths > 255 ? 255 : deaths);
    s.time_s = (uint16_t)level_time;
    s.total_souls = (uint8_t)total_soul_count;
    // the things near the camera, nearest first if there are too many
    struct Cand { int i; float d; } cand[MAXE];
    int nc = 0;
    for (int i = 0; i < NE; i++) {
        const Ent &e = E[i];
        if (!e.alive) continue;
        float dx = fabsf(e.x - camx), dy = fabsf(e.y - camy);
        if (dx > 80 + 64 || dy > 60 + 64) continue;
        cand[nc++] = {i, dx + dy};
    }
    if (nc > UM_MAX_ENT) {
        for (int a = 0; a < nc; a++)
            for (int b = a + 1; b < nc; b++)
                if (cand[b].d < cand[a].d) { Cand t = cand[a]; cand[a] = cand[b]; cand[b] = t; }
        nc = UM_MAX_ENT;
    }
    s.nent = (uint8_t)nc;
    for (int k = 0; k < nc; k++) {
        const Ent &e = E[cand[k].i];
        um_ent_t &o = s.ent[k];
        o.type = e.type;
        o.frame = (uint8_t)((int)(e.anim * 60) & 255);
        o.x = (int16_t)lrintf(e.x); o.y = (int16_t)lrintf(e.y);
        o.flags = (e.dir < 0 ? EF_LEFT : 0) | (e.flash > 0 ? EF_FLASH : 0) | (e.on ? EF_ON : 0) | (e.dying > 0 ? EF_DYING : 0) | (e.held ? EF_HELD : 0);
        o.extra = e.dying > 0 ? (uint8_t)clampf(e.dying * 255, 0, 255) : (uint8_t)e.param;
        if (e.type == E_SPITTER) o.extra = e.t2 > 0 ? 255 : 0;
        if (e.type == E_EMITTER) o.extra = (uint8_t)e.param;
        if (e.type == E_LURKER) { if (e.state == 2 || e.state == 1) o.flags |= EF_ON; }
    }
    s.nbul = 0;
    for (auto &b : B) {
        if (!b.alive || s.nbul >= UM_MAX_BUL) continue;
        um_bullet_t &o = s.bul[s.nbul++];
        o.x = (int16_t)b.x; o.y = (int16_t)b.y;
        o.vx = (int8_t)clampf(b.vx / 15, -127, 127); o.vy = (int8_t)clampf(b.vy / 15, -127, 127);
        o.world = (uint8_t)b.world; o.kind = (uint8_t)b.kind;
    }
    s.nbeam = (uint8_t)NBM;
    for (int i = 0; i < NBM; i++) s.beam[i] = {(int16_t)BM[i].x0, (int16_t)BM[i].y0, (int16_t)BM[i].x1, (int16_t)BM[i].y1};
    // effects: this frame's, and last frame's again (a lost packet must not lose them)
    int n = 0;
    for (int i = 0; i < NFX && n < UM_MAX_FX; i++) s.fx[n++] = FXQ[i];
    for (int i = 0; i < NFXPREV && n < UM_MAX_FX; i++) s.fx[n++] = FXPREV[i];
    s.nfx = (uint8_t)n;
    // tile changes: the newest, then the rest in turn
    s.chg_total = (uint8_t)(NCHG > 255 ? 255 : NCHG);
    s.nchg = 0;
    if (NCHG) {
        s.chg[s.nchg++] = CHG[NCHG - 1];
        for (int k = 0; k < 2 && NCHG > 1; k++) { s.chg[s.nchg++] = CHG[chg_rr % NCHG]; chg_rr++; }
    }
}

}  // namespace game
