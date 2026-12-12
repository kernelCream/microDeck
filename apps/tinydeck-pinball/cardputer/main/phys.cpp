#include "phys.h"
#include <math.h>
#include <string.h>

namespace phys {

const float Table::GX0 = -64, Table::GY0 = -64;

// the feel of the table: a heavy steel ball (2026-12-12: a little slower, less lively than it was: less
// bounce off everything, softer kicks, a slower flipper tip; gravity in game.cpp's gravity())
static const float R = PB_BALL_R;
static const float FL_ACC = 9000;      // flipper: how hard the coil kicks (rad/s^2)
static const float FL_MAXW = 26;       // top angular speed (rad/s): the tip moves ~1700 units/s
static const float FL_RACC = 2500, FL_RETW = 16;   // falling back
static const float E_FLIP = 0.36f;
static const float BUMP_KICK = 540, SLING_KICK = 470;
static const float VMAX = 3200;

static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

void Table::push(uint8_t type, uint8_t a, uint8_t b, float v)
{
    if (ev_w - ev_r >= 64) return;
    Event &e = ev[ev_w & 63];
    e.type = type; e.a = a; e.b = b; e.v = v;
    ev_w = ev_w + 1;
}
bool Table::next_event(Event *e)
{
    if (ev_r == ev_w) return false;
    *e = ev[ev_r & 63];
    ev_r = ev_r + 1;
    return true;
}

void Table::add_seg(float ax, float ay, float bx, float by, float t, uint8_t mat, uint8_t id)
{
    if (nprims >= (int)(sizeof prims / sizeof prims[0])) return;
    Prim &p = prims[nprims++];
    p.ax = ax; p.ay = ay; p.bx = bx; p.by = by; p.t = t; p.r = 0;
    p.mat = mat; p.id = id; p.circle = 0;
}
void Table::add_circ(float x, float y, float r, uint8_t mat, uint8_t id)
{
    if (nprims >= (int)(sizeof prims / sizeof prims[0])) return;
    Prim &p = prims[nprims++];
    p.ax = p.bx = x; p.ay = p.by = y; p.t = 0; p.r = r;
    p.mat = mat; p.id = id; p.circle = 1;
}

void Table::grid()
{
    memset(cell_n, 0, sizeof cell_n);
    // two passes: count, then fill
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1) {
            int s = 0;
            for (int i = 0; i < GW * GH; i++) { cell_start[i] = (uint16_t)s; s += cell_n[i]; cell_n[i] = 0; }
        }
        for (int i = 0; i < nprims; i++) {
            const Prim &p = prims[i];
            float m = R + p.t + p.r + 18;   // the plunger's piece moves: a margin
            int x0 = (int)floorf((fminf(p.ax, p.bx) - m - GX0) / CELL), x1 = (int)floorf((fmaxf(p.ax, p.bx) + m - GX0) / CELL);
            int y0 = (int)floorf((fminf(p.ay, p.by) - m - GY0) / CELL), y1 = (int)floorf((fmaxf(p.ay, p.by) + m - GY0) / CELL);
            for (int cy = y0; cy <= y1; cy++)
                for (int cx = x0; cx <= x1; cx++) {
                    if (cx < 0 || cy < 0 || cx >= GW || cy >= GH) continue;
                    int c = cy * GW + cx;
                    // only keep the cells the piece really passes near (segments are often diagonal)
                    float qx = GX0 + (cx + 0.5f) * CELL, qy = GY0 + (cy + 0.5f) * CELL;
                    float dx = p.bx - p.ax, dy = p.by - p.ay, l2 = dx * dx + dy * dy;
                    float t = l2 > 0 ? clampf(((qx - p.ax) * dx + (qy - p.ay) * dy) / l2, 0, 1) : 0;
                    float ex = qx - (p.ax + dx * t), ey = qy - (p.ay + dy * t);
                    if (ex * ex + ey * ey > (m + CELL * 0.71f) * (m + CELL * 0.71f)) continue;
                    if (pass == 1) {
                        int k = cell_start[c] + cell_n[c];
                        if (k < (int)sizeof cell_idx) cell_idx[k] = (uint8_t)i;
                    }
                    if (cell_n[c] < 255) cell_n[c]++;
                }
        }
    }
}

void Table::build(float gap_mm, float off_mm)
{
    ox = PB_TOP_W / 2 - off_mm * PB_UNITS_PER_MM - PB_BOT_W / 2;
    oy = PB_TOP_H + gap_mm * PB_UNITS_PER_MM;
    nprims = 0;
    nsens = 0;
    for (int i = 0; i < PB_NTOP_SEGS; i++) {
        const pb_seg_t &s = PB_TOP_SEGS[i];
        add_seg(s.ax, s.ay, s.bx, s.by, s.t, s.mat, s.id);
    }
    for (int i = 0; i < PB_NTOP_CIRCS; i++) {
        const pb_circ_t &c = PB_TOP_CIRCS[i];
        add_circ(c.x, c.y, c.r, c.mat, c.id);
    }
    for (int i = 0; i < PB_NBOT_SEGS; i++) {
        const pb_seg_t &s = PB_BOT_SEGS[i];
        add_seg(s.ax + ox, s.ay + oy, s.bx + ox, s.by + oy, s.t, s.mat, s.id);
    }
    for (int i = 0; i < PB_NBOT_CIRCS; i++) {
        const pb_circ_t &c = PB_BOT_CIRCS[i];
        add_circ(c.x + ox, c.y + oy, c.r, c.mat, c.id);
    }
    // through the gap
    add_seg(PB_GAP_LEFT[0], PB_GAP_LEFT[1], PB_GAP_LEFT[2] + ox, PB_GAP_LEFT[3] + oy, 3, MAT_RAIL, 0);
    add_seg(PB_GAP_RIGHT[0], PB_GAP_RIGHT[1], PB_GAP_RIGHT[2] + ox, PB_GAP_RIGHT[3] + oy, 3, MAT_RAIL, 0);
    // the plunger's tip
    plunger_prim = nprims;
    add_seg(561, plunger_y, 595, plunger_y, 2, MAT_RAIL, 0);
    for (int i = 0; i < PB_NTOP_SENSORS && nsens < 24; i++) {
        const pb_sensor_t &s = PB_TOP_SENSORS[i];
        sens[nsens].x0 = s.x0; sens[nsens].y0 = s.y0; sens[nsens].x1 = s.x1; sens[nsens].y1 = s.y1; sens[nsens].sw = s.sw;
        nsens++;
    }
    for (int i = 0; i < PB_NBOT_SENSORS && nsens < 24; i++) {
        const pb_sensor_t &s = PB_BOT_SENSORS[i];
        sens[nsens].x0 = s.x0 + ox; sens[nsens].y0 = s.y0 + oy; sens[nsens].x1 = s.x1 + ox; sens[nsens].y1 = s.y1 + oy; sens[nsens].sw = s.sw;
        nsens++;
    }
    for (int i = 0; i < 2; i++) {
        const pb_flipper_def_t &d = PB_FLIPPERS[i];
        Flipper &f = fl[i];
        f.px = d.px + ox; f.py = d.py + oy;
        f.len = d.len; f.r0 = d.r0; f.r1 = d.r1;
        f.rest = d.rest * 0.0174533f; f.up = d.up * 0.0174533f;
        f.a = f.rest; f.w = 0; f.held = false;
    }
    grid();
}

int Table::add_ball(float x, float y, float vx, float vy, uint8_t mode)
{
    for (int i = 0; i < PB_MAXBALLS; i++) {
        Ball &b = ball[i];
        if (b.mode != BM_OFF) continue;
        memset(&b, 0, sizeof b);
        b.x = x; b.y = y; b.vx = vx; b.vy = vy; b.mode = mode;
        return i;
    }
    return -1;
}
int Table::add_ball_plunger() { return add_ball(PB_PLUNGER_X, plunger_y - 2 - R - 0.5f, 0, 0); }
bool Table::ball_on_plunger() const
{
    for (const Ball &b : ball)
        if (b.mode == BM_FREE && b.x > 561 && b.y > PB_PLUNGER_Y - 60 && fabsf(b.vy) < 300) return true;
    return false;
}
int Table::balls_in_play() const
{
    int n = 0;
    for (const Ball &b : ball) n += b.mode != BM_OFF;
    return n;
}
void Table::release_plunger()
{
    if (!pulling) return;
    pulling = false;
    float p = pull;
    pull = 0;
    plunger_y = PB_PLUNGER_Y;
    for (Ball &b : ball)
        if (b.mode == BM_FREE && b.x > 561 && b.y > PB_PLUNGER_Y - 60 && fabsf(b.vy) < 300) {
            float s = 720 + 1800 * powf(p, 1.1f);
            b.vy = -s;
            b.vx = 0;
            b.y = fminf(b.y, PB_PLUNGER_Y - 2 - R);
            push(EV_LAUNCH, 0, 0, s);
        }
    if (p > 0.05f) push(EV_HIT, MAT_RAIL, 99, 400 + p * 1500);   // the plunger's thunk
}
void Table::autolaunch(float strength)
{
    pull = strength;
    pulling = true;
    release_plunger();
}
void Table::eject(int i, float vx, float vy)
{
    Ball &b = ball[i];
    b.mode = BM_FREE;
    b.vx = vx; b.vy = vy;
    b.cool = 0.9f;
    b.held_t = 0;
}
void Table::nudge(float dvx, float dvy)
{
    for (Ball &b : ball)
        if (b.mode == BM_FREE) { b.vx += dvx; b.vy += dvy; }
}
void Table::flip(int side, bool held)
{
    Flipper &f = fl[side];
    if (held == f.held) return;
    f.held = held;
    if (!tilted) push(EV_FLIP, held ? 1 : 0, (uint8_t)side, 0);
}
void Table::reset_drops() { memset(drop_down, 0, sizeof drop_down); }

// ---------------------------------------------------------------- collisions
void Table::collide(Ball &b, float dt)
{
    int cx = (int)floorf((b.x - GX0) / CELL), cy = (int)floorf((b.y - GY0) / CELL);
    if (cx < 0 || cy < 0 || cx >= GW || cy >= GH) return;
    int c = cy * GW + cx;
    int n = cell_n[c], s0 = cell_start[c];
    for (int k = 0; k < n; k++) {
        const Prim &p = prims[cell_idx[s0 + k]];
        float qx, qy, minD;
        if (p.circle) { qx = p.ax; qy = p.ay; minD = R + p.r; }
        else {
            float dx = p.bx - p.ax, dy = p.by - p.ay, l2 = dx * dx + dy * dy;
            float t = l2 > 0 ? clampf(((b.x - p.ax) * dx + (b.y - p.ay) * dy) / l2, 0, 1) : 0;
            qx = p.ax + dx * t; qy = p.ay + dy * t;
            minD = R + p.t;
        }
        float ex = b.x - qx, ey = b.y - qy, d2 = ex * ex + ey * ey;
        if (d2 >= minD * minD || d2 < 1e-8f) continue;
        if (p.mat == MAT_DROP && drop_down[p.id]) continue;
        float d = sqrtf(d2), nx = ex / d, ny = ey / d;
        if (p.mat == MAT_ONEWAY) {   // solid only from the side its left normal faces
            float sx = -(p.by - p.ay), sy = p.bx - p.ax, sl = sqrtf(sx * sx + sy * sy);
            sx /= sl; sy /= sl;
            if ((b.x - p.ax) * sx + (b.y - p.ay) * sy < 0) continue;
            if (b.vx * sx + b.vy * sy > 0) continue;
        }
        b.x += nx * (minD - d);
        b.y += ny * (minD - d);
        float vn = b.vx * nx + b.vy * ny;
        float e = 0.33f, fr = 0.02f;
        switch (p.mat) {
            case MAT_RUBBER: case MAT_POST: e = 0.6f; fr = 0.06f; break;
            case MAT_SLING: e = 0.62f; fr = 0.05f; break;
            case MAT_BUMPER: e = 0.5f; break;
            case MAT_DROP: e = 0.3f; break;
            case MAT_STANDUP: e = 0.45f; break;
            default: break;
        }
        if (p.mat == MAT_BUMPER && bump_cool[p.id] <= 0) {   // a pop bumper fires on any touch
            float out = vn < 0 ? -vn * e : 0;
            if (vn < 0) { b.vx -= vn * nx; b.vy -= vn * ny; }
            float k = BUMP_KICK + out * 0.3f;
            b.vx += nx * k; b.vy += ny * k;
            bump_cool[p.id] = 0.09f;
            push(EV_BUMPER, 0, p.id, k);
            continue;
        }
        if (vn >= 0) continue;
        float impact = -vn;
        b.vx -= (1 + e) * vn * nx;
        b.vy -= (1 + e) * vn * ny;
        // a little grip along the surface
        float tx = -ny, ty = nx, vt = b.vx * tx + b.vy * ty;
        b.vx -= tx * vt * fr;
        b.vy -= ty * vt * fr;
        if (p.mat == MAT_SLING && impact > 45 && sling_cool[p.id] <= 0) {
            b.vx += nx * SLING_KICK; b.vy += ny * SLING_KICK;
            sling_cool[p.id] = 0.15f;
            push(EV_SLING, 0, p.id, impact);
        } else if (p.mat == MAT_DROP && impact > 30) {
            drop_down[p.id] = 1;
            push(EV_DROP, 0, p.id, impact);
        } else if (p.mat == MAT_STANDUP && impact > 25) {
            push(EV_STANDUP, 0, p.id, impact);
        }
        if (impact > 35) push(EV_HIT, p.mat, p.id, impact);
    }
    (void)dt;
}

void Table::flipper_collide(Ball &b, Flipper &f, int side)
{
    float tx = f.px + cosf(f.a) * f.len, ty = f.py + sinf(f.a) * f.len;
    float dx = tx - f.px, dy = ty - f.py, l2 = dx * dx + dy * dy;
    float t = clampf(((b.x - f.px) * dx + (b.y - f.py) * dy) / l2, 0, 1);
    float qx = f.px + dx * t, qy = f.py + dy * t;
    float rr = f.r0 + (f.r1 - f.r0) * t;
    float ex = b.x - qx, ey = b.y - qy, d2 = ex * ex + ey * ey, minD = R + rr;
    if (d2 >= minD * minD || d2 < 1e-8f) return;
    float d = sqrtf(d2), nx = ex / d, ny = ey / d;
    b.x += nx * (minD - d);
    b.y += ny * (minD - d);
    // the flipper's surface moves: w x r at the contact
    float cx = qx + nx * rr - f.px, cy = qy + ny * rr - f.py;
    float sx = -cy * f.w, sy = cx * f.w;
    float rvx = b.vx - sx, rvy = b.vy - sy;
    float vn = rvx * nx + rvy * ny;
    if (vn >= 0) return;
    float e = E_FLIP + (fabsf(f.w) > 5 ? 0.1f : -0.1f);   // a flip is lively; a resting flipper deadens (catches)
    rvx -= (1 + e) * vn * nx;
    rvy -= (1 + e) * vn * ny;
    // grip: the rubber drags the ball along a little
    float ttx = -ny, tty = nx, vt = rvx * ttx + rvy * tty;
    rvx -= ttx * vt * 0.06f;
    rvy -= tty * vt * 0.06f;
    b.vx = rvx + sx;
    b.vy = rvy + sy;
    if (-vn > 60) push(EV_FLIPHIT, 0, (uint8_t)side, -vn);
}

// ---------------------------------------------------------------- a step
void Table::step(float dt)
{
    for (float &c : bump_cool) c -= dt;
    for (float &c : sling_cool) c -= dt;
    // flippers
    for (Flipper &f : fl) {
        bool up = f.held && !tilted;
        float target = up ? f.up : f.rest;
        float d = target - f.a;
        if (fabsf(d) < 1e-5f) { f.w = 0; continue; }
        float dir = d > 0 ? 1.f : -1.f;
        if (f.w * dir < 0) f.w = 0;   // reversing
        if (up) f.w += dir * FL_ACC * dt; else f.w += dir * FL_RACC * dt;
        float mx = up ? FL_MAXW : FL_RETW;
        if (fabsf(f.w) > mx) f.w = dir * mx;
        float na = f.a + f.w * dt;
        if ((target - na) * dir <= 0) { na = target; f.w = 0; }
        f.a = na;
    }
    // the plunger
    if (pulling) {
        pull = fminf(1, pull + dt * 1.4f);
        plunger_y = PB_PLUNGER_Y + pull * 16;
    }
    if (plunger_prim >= 0) prims[plunger_prim].ay = prims[plunger_prim].by = plunger_y;
    // balls
    for (int i = 0; i < PB_MAXBALLS; i++) {
        Ball &b = ball[i];
        if (b.mode == BM_OFF || b.mode == BM_LOCKED) continue;
        if (b.mode == BM_HELD) {   // sinking into the black hole
            b.x += (PB_SAUCER_X - b.x) * fminf(1, dt * 18);
            b.y += (PB_SAUCER_Y - b.y) * fminf(1, dt * 18);
            b.vx = b.vy = 0;
            b.held_t += dt;
            continue;
        }
        b.vy += g * dt;
        float drag = 1 - 0.06f * dt;
        b.vx *= drag; b.vy *= drag;
        float sp2 = b.vx * b.vx + b.vy * b.vy;
        if (sp2 > VMAX * VMAX) { float k = VMAX / sqrtf(sp2); b.vx *= k; b.vy *= k; }
        b.x += b.vx * dt;
        b.y += b.vy * dt;
        collide(b, dt);
        if (b.y > oy - 30) {
            flipper_collide(b, fl[0], 0);
            flipper_collide(b, fl[1], 1);
        }
        // the black hole grabs a ball that rolls over it slowly enough
        if (b.cool > 0) b.cool -= dt;
        else {
            float sx = b.x - PB_SAUCER_X, sy = b.y - PB_SAUCER_Y;
            if (sx * sx + sy * sy < 12 * 12 && b.vx * b.vx + b.vy * b.vy < 1250 * 1250) {
                b.mode = BM_HELD;
                b.held_t = 0;
                push(EV_SAUCER, 0, (uint8_t)i, sqrtf(b.vx * b.vx + b.vy * b.vy));
            }
        }
        // switches
        uint32_t now = 0;
        for (int s = 0; s < nsens; s++)
            if (b.x >= sens[s].x0 && b.x <= sens[s].x1 && b.y >= sens[s].y0 && b.y <= sens[s].y1) now |= 1u << sens[s].sw;
        uint32_t entered = now & ~b.sens;
        b.sens = now;
        for (int s = 0; entered; s++, entered >>= 1)
            if (entered & 1) push(EV_SWITCH, (uint8_t)s, (uint8_t)i, b.vy);
        // gone?
        if (b.y > oy + PB_DRAIN_Y) { b.mode = BM_OFF; push(EV_DRAIN, 0, (uint8_t)i, 0); continue; }
        if (b.x < -80 || b.x > 720 || b.y < -80 || b.y > 1250) { b.mode = BM_OFF; push(EV_LOST, 0, (uint8_t)i, 0); continue; }
        // stuck somewhere? (not resting on the plunger or a raised flipper)
        float sp = sqrtf(b.vx * b.vx + b.vy * b.vy);
        bool resting = (b.x > 561 && b.y > PB_PLUNGER_Y - 60) || fl[0].held || fl[1].held;
        if (sp < 20 && !resting) {
            b.still_t += dt;
            if (b.still_t > 4) { b.vy = -700; b.vx = (b.x < 300 ? 250 : -250); b.still_t = 0; push(EV_HIT, MAT_BUMPER, 98, 500); }
        } else b.still_t = 0;
    }
    // balls against each other
    for (int i = 0; i < PB_MAXBALLS; i++)
        for (int j = i + 1; j < PB_MAXBALLS; j++) {
            Ball &a = ball[i], &c = ball[j];
            if (a.mode != BM_FREE || c.mode != BM_FREE) continue;
            float dx = c.x - a.x, dy = c.y - a.y, d2 = dx * dx + dy * dy;
            if (d2 >= 4 * R * R || d2 < 1e-6f) continue;
            float d = sqrtf(d2), nx = dx / d, ny = dy / d, pen = 2 * R - d;
            a.x -= nx * pen / 2; a.y -= ny * pen / 2;
            c.x += nx * pen / 2; c.y += ny * pen / 2;
            float rv = (c.vx - a.vx) * nx + (c.vy - a.vy) * ny;
            if (rv >= 0) continue;
            float j2 = -(1 + 0.9f) * rv / 2;
            a.vx -= j2 * nx; a.vy -= j2 * ny;
            c.vx += j2 * nx; c.vy += j2 * ny;
            if (-rv > 50) push(EV_HIT, 200, 0, -rv);
        }
}

}  // namespace phys
