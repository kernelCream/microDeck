// SUNCOAST: the game. See sim.h.
#include "sim.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <initializer_list>

namespace sim {

World W;

namespace {
using namespace city;
constexpr float PI = 3.14159265f;
const int DX[4] = {0, 1, 0, -1}, DZ[4] = {1, 0, -1, 0};
constexpr float STOP = 8.0f;           // where a lane meets a junction (m from its centre)
constexpr float PED_A = WALK - 1.4f;   // the sidewalk's middle, from the block's edge
constexpr float PED_L = P - 2 * PED_A; // a side of a block's round

inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float wrap_pi(float a) { while (a > PI) a -= 2 * PI; while (a < -PI) a += 2 * PI; return a; }
inline float approach(float v, float t, float rate, float dt) { float d = t - v, s = rate * dt; return fabsf(d) < s ? t : v + (d > 0 ? s : -s); }
inline float smooth(float v, float t, float rate, float dt) { return v + (t - v) * (1 - expf(-rate * dt)); }
uint32_t rnd() { uint32_t &s = W.rng; s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
float frand() { return (rnd() & 0xFFFFFF) / 16777216.0f; }
float frange(float a, float b) { return a + (b - a) * frand(); }

bool road_out(int i, int j, int d)
{
    switch (d) {
        case 0: return road_v(i, j);
        case 2: return road_v(i, j - 1);
        case 1: return road_h(j, i);
        default: return road_h(j, i - 1);
    }
}
// where a lane meets junction (i, j): arriving heading d, or leaving heading d
void lane_in(int d, int i, int j, float *x, float *z) { *x = i * (float)P + DZ[d] * LANE - DX[d] * STOP; *z = j * (float)P - DX[d] * LANE - DZ[d] * STOP; }
void lane_out(int d, int i, int j, float *x, float *z) { *x = i * (float)P + DZ[d] * LANE + DX[d] * STOP; *z = j * (float)P - DX[d] * LANE + DZ[d] * STOP; }

// ---------------------------------------------------------------- the city's solid things near a point
struct Box { float x0, z0, x1, z1, top; };
struct Circ { float x, z, r, top; };
int near_boxes(float x, float z, float rad, Box *out, int max)
{
    int n = 0;
    Bld b[MAX_BLD];
    int bx0 = (int)floorf((x - rad - WALK) / P), bx1 = (int)floorf((x + rad + WALK) / P);
    int bz0 = (int)floorf((z - rad - WALK) / P), bz1 = (int)floorf((z + rad + WALK) / P);
    for (int bz = bz0; bz <= bz1; bz++)
        for (int bx = bx0; bx <= bx1; bx++) {
            int k = buildings(bx, bz, b);
            for (int i = 0; i < k && n < max; i++) {
                float qx = clampf(x, b[i].x0, b[i].x1), qz = clampf(z, b[i].z0, b[i].z1);
                if ((qx - x) * (qx - x) + (qz - z) * (qz - z) > rad * rad) continue;
                out[n++] = {b[i].x0, b[i].z0, b[i].x1, b[i].z1, b[i].y0 + b[i].h};
            }
        }
    return n;
}
int near_props(float x, float z, float rad, Circ *out, int max)
{
    int n = 0;
    PropI p[MAX_PROP];
    int bx0 = (int)floorf((x - rad) / P), bx1 = (int)floorf((x + rad) / P);
    int bz0 = (int)floorf((z - rad) / P), bz1 = (int)floorf((z + rad) / P);
    for (int bz = bz0; bz <= bz1; bz++)
        for (int bx = bx0; bx <= bx1; bx++) {
            int k = props(bx, bz, p);
            for (int i = 0; i < k && n < max; i++) {
                if (p[i].kind == PR_BENCH) continue;
                float dx = p[i].x - x, dz = p[i].z - z;
                if (dx * dx + dz * dz > rad * rad) continue;
                out[n++] = {p[i].x, p[i].z, p[i].kind == PR_LAMP ? 0.15f : p[i].kind == PR_TREE ? 0.4f : 0.3f, 6};
            }
        }
    return n;
}
// push a circle out of the city's boxes and props; false if it is in the water
void collide_circle(float &x, float &z, float r)
{
    Box b[24];
    int n = near_boxes(x, z, r + 1, b, 24);
    for (int i = 0; i < n; i++) {
        float qx = clampf(x, b[i].x0, b[i].x1), qz = clampf(z, b[i].z0, b[i].z1);
        float dx = x - qx, dz = z - qz, d2 = dx * dx + dz * dz;
        if (d2 >= r * r) continue;
        if (d2 > 1e-8f) { float d = sqrtf(d2); x = qx + dx / d * r; z = qz + dz / d * r; }
        else {
            float l = x - b[i].x0, rr = b[i].x1 - x, bb = z - b[i].z0, t = b[i].z1 - z, m = fminf(fminf(l, rr), fminf(bb, t));
            if (m == l) x = b[i].x0 - r; else if (m == rr) x = b[i].x1 + r; else if (m == bb) z = b[i].z0 - r; else z = b[i].z1 + r;
        }
    }
    Circ c[16];
    int m = near_props(x, z, r + 1, c, 16);
    for (int i = 0; i < m; i++) {
        float dx = x - c[i].x, dz = z - c[i].z, rr = r + c[i].r, d2 = dx * dx + dz * dz;
        if (d2 >= rr * rr || d2 < 1e-8f) continue;
        float d = sqrtf(d2);
        x = c[i].x + dx / d * rr; z = c[i].z + dz / d * rr;
    }
}
bool inside_box(float x, float y, float z)
{
    Box b[16];
    int n = near_boxes(x, z, 0.3f, b, 16);
    for (int i = 0; i < n; i++)
        if (x > b[i].x0 - 0.3f && x < b[i].x1 + 0.3f && z > b[i].z0 - 0.3f && z < b[i].z1 + 0.3f && y < b[i].top + 0.3f) return true;
    return false;
}

// ---------------------------------------------------------------- traffic
float bez_len(float ax, float az, float cx, float cz, float bx, float bz)
{
    float l = 0, px = ax, pz = az;
    for (int k = 1; k <= 8; k++) {
        float t = k / 8.0f, u = 1 - t;
        float x = u * u * ax + 2 * u * t * cx + t * t * bx, z = u * u * az + 2 * u * t * cz + t * t * bz;
        l += hypotf(x - px, z - pz);
        px = x; pz = z;
    }
    return l;
}
void seg_straight(Traffic &t, float x0, float z0, float x1, float z1)
{
    t.seg = 0;
    t.p0x = x0; t.p0z = z0; t.p1x = x1; t.p1z = z1;
    t.len = fmaxf(0.01f, hypotf(x1 - x0, z1 - z0));
    t.s = 0;
}
// at the junction: which way next, and the curve through it
void seg_turn(Traffic &t)
{
    int d = t.dir, i = t.ni, j = t.nj;
    int opts[3], n = 0;
    const int TRY[3] = {d, (d + 1) & 3, (d + 3) & 3};
    for (int k : TRY) if (road_out(i, j, k)) opts[n++] = k;
    int d2;
    if (!n) d2 = (d + 2) & 3;                            // a dead end: turn round
    else {
        // mostly straight on
        uint32_t r = rnd() % 10;
        d2 = opts[0];
        if (n > 1 && (opts[0] != d || r >= 6)) d2 = opts[1 + (int)(rnd() % (uint32_t)(n - 1))];
        if (opts[0] != d) d2 = opts[rnd() % (uint32_t)n];
    }
    float ax, az, bx, bz;
    lane_in(d, i, j, &ax, &az);
    lane_out(d2, i, j, &bx, &bz);
    float cx, cz;
    if (d2 == d) { cx = (ax + bx) / 2; cz = (az + bz) / 2; }
    else if (d2 == ((d + 2) & 3)) { cx = i * (float)P + DX[d] * 2; cz = j * (float)P + DZ[d] * 2; }
    else { cx = i * (float)P + (DZ[d] + DZ[d2]) * LANE; cz = j * (float)P - (DX[d] + DX[d2]) * LANE; }
    t.seg = 1;
    t.p0x = ax; t.p0z = az; t.p1x = bx; t.p1z = bz; t.cx = cx; t.cz = cz;
    t.len = bez_len(ax, az, cx, cz, bx, bz);
    t.s = 0;
    t.dir = d2;
    t.ni = i + DX[d2];
    t.nj = j + DZ[d2];
}
void seg_pos(const Traffic &t, float s, float *x, float *z, float *yaw)
{
    float k = clampf(s / t.len, 0, 1);
    if (t.seg == 0) {
        *x = t.p0x + (t.p1x - t.p0x) * k; *z = t.p0z + (t.p1z - t.p0z) * k;
        *yaw = atan2f(t.p1x - t.p0x, t.p1z - t.p0z);
    } else {
        float u = 1 - k;
        *x = u * u * t.p0x + 2 * u * k * t.cx + k * k * t.p1x;
        *z = u * u * t.p0z + 2 * u * k * t.cz + k * k * t.p1z;
        float tx = 2 * u * (t.cx - t.p0x) + 2 * k * (t.p1x - t.cx), tz = 2 * u * (t.cz - t.p0z) + 2 * k * (t.p1z - t.cz);
        *yaw = atan2f(tx, tz);
    }
}
uint16_t random_look() { return (uint16_t)(rnd() & 0x3FFF); }

bool spawn_traffic(float px, float pz, float dmin, float dmax)
{
    int slot = -1;
    for (int i = 0; i < MAX_TRAFFIC; i++) if (!W.cars[i].live) { slot = i; break; }
    if (slot < 0) return false;
    float a = frand() * 2 * PI, d = frange(dmin, dmax);
    LanePos lp;
    if (!lane_near(px + sinf(a) * d, pz + cosf(a) * d, rnd(), &lp)) return false;
    float dd = hypotf(lp.x - px, lp.z - pz);
    if (dd < dmin * 0.6f) return false;
    for (auto &o : W.cars) if (o.live && hypotf(o.x - lp.x, o.z - lp.z) < 14) return false;
    if (W.p.in_car && hypotf(W.p.car.pos.x - lp.x, W.p.car.pos.z - lp.z) < 14) return false;
    Traffic &t = W.cars[slot];
    memset(&t, 0, sizeof t);
    t.live = true;
    t.id = (uint8_t)(W.next_id++ & 0xFF);
    uint32_t m = rnd() % 20;
    t.model = m < 7 ? CM_SEDAN : m < 10 ? CM_TAXI : m < 13 ? CM_PICKUP : m < 15 ? CM_VAN : m < 17 ? CM_CONVERT : CM_SPORT;
    t.color = t.model == CM_TAXI ? 5 : (uint8_t)(rnd() % 12);
    t.look = (uint8_t)rnd();
    t.state = T_DRIVE;
    t.cruise = frange(10.5f, 14.0f);
    t.speed = t.cruise * 0.7f;
    t.dir = lp.dir; t.ni = lp.ni; t.nj = lp.nj;
    float ex, ez;
    lane_in(t.dir, t.ni, t.nj, &ex, &ez);
    seg_straight(t, lp.x, lp.z, ex, ez);
    seg_pos(t, 0, &t.x, &t.z, &t.yaw);
    return true;
}

// a thing in the way, for the traffic's eyes: where, how wide, how long
struct Body { float x, z, hw, hl; int car; };
int bodies(Body *b, int max)
{
    int n = 0;
    for (int i = 0; i < MAX_TRAFFIC + MAX_PARKED && n < max; i++) {
        const Traffic &t = W.cars[i];
        if (t.live) b[n++] = {t.x, t.z, CAR_DIMS[t.model].hw, CAR_DIMS[t.model].hl, i};
    }
    if (W.p.in_car) b[n++] = {W.p.car.pos.x, W.p.car.pos.z, W.p.car.hw, W.p.car.hl, -1};
    else b[n++] = {W.p.x, W.p.z, 0.35f, 0.35f, -2};
    for (int i = 0; i < MAX_PEDS && n < max; i++)
        if (W.peds[i].live) b[n++] = {W.peds[i].x, W.peds[i].z, 0.3f, 0.3f, -3};
    return n;
}

void step_traffic(float dt)
{
    Body bs[48];
    int nb = bodies(bs, 48);
    for (int i = 0; i < MAX_TRAFFIC + MAX_PARKED; i++) {
        Traffic &t = W.cars[i];
        if (!t.live) continue;
        const CarDims &cd = CAR_DIMS[t.model];
        if (t.state != T_DRIVE) {
            // pushed: slides to a stop
            float v = hypotf(t.vx, t.vz);
            if (v > 0.01f) {
                float nv = fmaxf(0, v - 7 * dt);
                t.vx *= nv / v; t.vz *= nv / v;
                float ox = t.x, oz = t.z;
                t.x += t.vx * dt; t.z += t.vz * dt;
                collide_circle(t.x, t.z, cd.hw);
                if (hypotf(t.x - ox, t.z - oz) < v * dt * 0.3f) { t.vx = t.vz = 0; }
            }
            t.yaw += t.spin_v * dt;
            t.spin_v *= expf(-dt * 3);
            t.speed = 0;
            t.brake = false;
            t.stall_t += dt;
            continue;
        }
        float fx = sinf(t.yaw), fz = cosf(t.yaw);
        // what is ahead in the lane
        float want = t.cruise;
        if (t.seg == 1) want = fminf(want, (t.dir == t.ni - t.ni ? 0 : 0) + 7.5f);
        for (int k = 0; k < nb; k++) {
            if (bs[k].car == i) continue;
            float rx = bs[k].x - t.x, rz = bs[k].z - t.z;
            float along = rx * fx + rz * fz, lat = -rx * fz + rz * fx;
            if (along <= 0 || along > 32) continue;
            if (fabsf(lat) > cd.hw + bs[k].hw + 0.35f) continue;
            float gap = along - cd.hl - bs[k].hl;
            want = fminf(want, fmaxf(0, (gap - 2.2f) * 1.4f));
        }
        // a junction ahead: wait while another car is in it (or arriving first)
        if (t.seg == 0 && t.len - t.s < 9) {
            float nx = t.ni * (float)P, nz = t.nj * (float)P;
            bool busy = false;
            for (int k = 0; k < MAX_TRAFFIC + MAX_PARKED; k++) {
                const Traffic &o = W.cars[k];
                if (k == i || !o.live) continue;
                float ox = fabsf(o.x - nx), oz = fabsf(o.z - nz);
                if (ox < 6.5f && oz < 6.5f && (o.seg == 1 || o.state != T_DRIVE)) busy = true;
                // someone else arriving: the lower number goes first
                if (o.state == T_DRIVE && o.seg == 0 && o.ni == t.ni && o.nj == t.nj && o.dir != t.dir && o.len - o.s < 9 && k < i) busy = true;
            }
            if (W.p.in_car && fabsf(W.p.car.pos.x - nx) < 7 && fabsf(W.p.car.pos.z - nz) < 7) busy = true;
            if (busy && t.wait < 5) want = fminf(want, fmaxf(0, (t.len - t.s - 0.5f) * 1.2f));
        }
        if (t.speed < 0.3f && want < 0.3f) t.wait += dt;
        else t.wait = 0;
        // speed up gently, brake firmly
        t.brake = want < t.speed - 0.5f;
        t.speed = approach(t.speed, want, want > t.speed ? 2.6f : 7.0f, dt);
        // along the path
        t.s += t.speed * dt;
        while (t.s >= t.len) {
            float over = t.s - t.len;
            if (t.seg == 0) seg_turn(t);
            else {
                float ex, ez;
                lane_in(t.dir, t.ni, t.nj, &ex, &ez);
                seg_straight(t, t.p1x, t.p1z, ex, ez);
            }
            t.s = over;
        }
        float ny;
        seg_pos(t, t.s, &t.x, &t.z, &ny);
        float dy = wrap_pi(ny - t.yaw);
        t.steer = clampf(dy * 8, -0.5f, 0.5f);
        t.yaw = ny;
        t.wheel += t.speed * dt / 0.31f;
    }
}

// ---------------------------------------------------------------- people
inline float ped_bx(const Ped &p) { return p.bx * (float)P; }
void loop_pos(const Ped &p, float s, float *x, float *z, float *yaw)
{
    const float a = PED_A, b = P - PED_A;
    float L = PED_L;
    while (s < 0) s += 4 * L;
    while (s >= 4 * L) s -= 4 * L;
    int side = (int)(s / L);
    float u = s - side * L;
    float lx, lz, yw;
    switch (side) {
        case 0: lx = a + u; lz = a; yw = PI / 2; break;
        case 1: lx = b; lz = a + u; yw = 0; break;
        case 2: lx = b - u; lz = b; yw = -PI / 2; break;
        default: lx = a; lz = b - u; yw = PI; break;
    }
    *x = p.bx * (float)P + lx;
    *z = p.bz * (float)P + lz;
    *yaw = p.sgn > 0 ? yw : wrap_pi(yw + PI);
}
// the nearest place on a block's round
void join_loop(Ped &p, float x, float z)
{
    p.bx = (int)floorf(x / P); p.bz = (int)floorf(z / P);
    float lx = clampf(x - p.bx * P, PED_A, P - PED_A), lz = clampf(z - p.bz * P, PED_A, P - PED_A);
    float a = PED_A, b = P - PED_A, L = PED_L;
    float d0 = fabsf(lz - a), d1 = fabsf(lx - b), d2 = fabsf(lz - b), d3 = fabsf(lx - a);
    float m = fminf(fminf(d0, d1), fminf(d2, d3));
    if (m == d0) p.s = lx - a;
    else if (m == d1) p.s = L + (lz - a);
    else if (m == d2) p.s = 2 * L + (b - lx);
    else p.s = 3 * L + (b - lz);
    p.mode = PM_LOOP;
}
bool spawn_ped(float px, float pz, float dmin, float dmax)
{
    int slot = -1;
    for (int i = 0; i < MAX_PEDS; i++) if (!W.peds[i].live) { slot = i; break; }
    if (slot < 0) return false;
    float a = frand() * 2 * PI, d = frange(dmin, dmax);
    float x = px + sinf(a) * d, z = pz + cosf(a) * d;
    int bx = (int)floorf(x / P), bz = (int)floorf(z / P);
    if (!street(bx, bz)) return false;
    Ped &p = W.peds[slot];
    memset(&p, 0, sizeof p);
    p.live = true;
    p.id = (uint8_t)(W.next_id++ & 0xFF);
    p.look = random_look();
    p.sgn = (rnd() & 1) ? 1 : -1;
    p.speed = frange(1.1f, 1.6f);
    p.state = PS_WALK;
    join_loop(p, x, z);
    p.s = frange(0, 4 * PED_L);
    loop_pos(p, p.s, &p.x, &p.z, &p.yaw);
    return true;
}
void eject_driver(const Traffic &t)
{
    int slot = -1;
    for (int i = 0; i < MAX_PEDS; i++) if (!W.peds[i].live) { slot = i; break; }
    if (slot < 0) {
        // make room: the farthest person goes
        float far = -1;
        for (int i = 0; i < MAX_PEDS; i++) {
            float d = hypotf(W.peds[i].x - t.x, W.peds[i].z - t.z);
            if (d > far) { far = d; slot = i; }
        }
    }
    Ped &p = W.peds[slot];
    memset(&p, 0, sizeof p);
    p.live = true;
    p.id = (uint8_t)(W.next_id++ & 0xFF);
    p.look = (uint16_t)(t.look | (t.look << 7));
    // out of the driver's door (the left), then running along the nearest sidewalk away from you
    float lx = -cosf(t.yaw), lz = sinf(t.yaw);
    p.x = t.x + lx * (CAR_DIMS[t.model].hw + 0.6f);
    p.z = t.z + lz * (CAR_DIMS[t.model].hw + 0.6f);
    join_loop(p, p.x, p.z);
    p.mode = PM_CROSS;                     // first to the sidewalk
    float tx, tz, ty;
    loop_pos(p, p.s, &tx, &tz, &ty);
    p.tx = tx; p.tz = tz;
    p.sgn = 1;
    p.speed = 4.2f;
    p.state = PS_RUN;
    p.flee = true;
    p.t = 6;
}
void knock(Ped &p, float vx, float vz, float sp)
{
    p.state = PS_FALL;
    p.vx = vx * 0.8f; p.vz = vz * 0.8f;
    p.vy = 2.2f + sp * 0.12f;
    p.t = 0;
}
void step_peds(float dt)
{
    for (int i = 0; i < MAX_PEDS; i++) {
        Ped &p = W.peds[i];
        if (!p.live) continue;
        switch (p.state) {
            case PS_FALL: {
                p.x += p.vx * dt; p.z += p.vz * dt; p.y += p.vy * dt; p.vy -= 9.8f * dt;
                p.lean = fminf(1, p.lean + dt * 3.5f);
                collide_circle(p.x, p.z, 0.3f);
                if (p.y <= 0 && p.vy < 0) { p.y = 0; p.vx *= 0.3f; p.vz *= 0.3f; if (p.lean > 0.9f) { p.state = PS_DOWN; p.t = 0; } }
                continue;
            }
            case PS_DOWN:
                p.t += dt;
                p.x += p.vx * dt; p.z += p.vz * dt; p.vx *= expf(-dt * 5); p.vz *= expf(-dt * 5);
                if (p.t > 3.5f) { p.state = PS_STAND; p.t = 0; }
                continue;
            case PS_STAND:
                p.t += dt;
                p.lean = fmaxf(0, p.lean - dt * 2.5f);
                if (p.t > 1.0f && p.lean <= 0) {
                    // up again: away along the sidewalk, quickly
                    join_loop(p, p.x, p.z);
                    p.mode = PM_CROSS;
                    float ty;
                    loop_pos(p, p.s, &p.tx, &p.tz, &ty);
                    p.state = PS_RUN; p.speed = 3.8f; p.flee = true; p.t = 5;
                }
                continue;
            default: break;
        }
        if (p.flee) {
            p.t -= dt;
            if (p.t <= 0) { p.flee = false; p.state = PS_WALK; p.speed = frange(1.1f, 1.6f); }
        }
        if (p.mode == PM_CROSS) {
            float dx = p.tx - p.x, dz = p.tz - p.z, d = hypotf(dx, dz);
            if (d < 0.3f) {
                join_loop(p, p.tx, p.tz);
                // run away from the player along the round
                if (p.flee) {
                    float x1, z1, y1;
                    loop_pos(p, p.s + 1, &x1, &z1, &y1);
                    float ax = x1 - p.x, az = z1 - p.z, bx = p.x - W.p.x, bz = p.z - W.p.z;
                    p.sgn = ax * bx + az * bz >= 0 ? 1 : -1;
                }
                continue;
            }
            float step = fminf(d, p.speed * dt);
            p.x += dx / d * step; p.z += dz / d * step;
            p.yaw = atan2f(dx, dz);
        } else {
            float L = PED_L, s0 = p.s;
            p.s += p.sgn * p.speed * dt;
            if (p.s < 0) p.s += 4 * L;
            if (p.s >= 4 * L) p.s -= 4 * L;
            // past a corner: sometimes cross the street to the next block
            int c0 = (int)floorf(s0 / L), c1 = (int)floorf(p.s / L);
            if (c0 != c1 && !p.flee && (rnd() % 100) < 30) {
                int corner = p.sgn > 0 ? c1 : c0;   // 0 SW, 1 SE, 2 NE, 3 NW
                const int CX[4] = {0, 1, 1, 0}, CZ[4] = {0, 0, 1, 1};
                int ex = CX[corner & 3] ? 1 : -1, ez = CZ[corner & 3] ? 1 : -1;
                bool across_x = rnd() & 1;
                int nbx = p.bx + (across_x ? ex : 0), nbz = p.bz + (across_x ? 0 : ez);
                if (street(nbx, nbz)) {
                    float cx = p.bx * (float)P + (CX[corner & 3] ? P - PED_A : PED_A), cz = p.bz * (float)P + (CZ[corner & 3] ? P - PED_A : PED_A);
                    p.tx = cx + (across_x ? ex * 2 * PED_A : 0);
                    p.tz = cz + (across_x ? 0 : ez * 2 * PED_A);
                    p.mode = PM_CROSS;
                    continue;
                }
            }
            float yaw;
            loop_pos(p, p.s, &p.x, &p.z, &yaw);
            p.yaw = yaw;
        }
        p.anim += p.speed * dt * (p.state == PS_RUN ? 0.55f : 0.75f);
        if (p.anim > 1) p.anim -= 1;
    }
}

// ---------------------------------------------------------------- you
void get_in(int ci)
{
    Traffic &t = W.cars[ci];
    Player &p = W.p;
    if (t.state != T_PARKED) eject_driver(t);
    const CarDims &cd = CAR_DIMS[t.model];
    p.car.hw = cd.hw; p.car.hl = cd.hl; p.car.power = cd.power;
    p.car.place(t.x, t.z, t.yaw * 57.29578f);
    p.model = t.model; p.color = t.color;
    p.in_car = true;
    p.thr = p.brk = p.steer = 0;
    t.live = false;
    snprintf(W.hint, sizeof W.hint, "%s", cd.name);
}
void get_out()
{
    Player &p = W.p;
    phys::Car &c = p.car;
    float yaw = atan2f(c.rot.f.x, c.rot.f.z);
    // the car stays where it is, empty
    int slot = -1;
    float far = -1;
    for (int i = MAX_TRAFFIC; i < MAX_TRAFFIC + MAX_PARKED; i++) {
        if (!W.cars[i].live) { slot = i; break; }
        float d = hypotf(W.cars[i].x - c.pos.x, W.cars[i].z - c.pos.z);
        if (d > far) { far = d; slot = i; }
    }
    Traffic &t = W.cars[slot];
    memset(&t, 0, sizeof t);
    t.live = true;
    t.id = (uint8_t)(W.next_id++ & 0xFF);
    t.model = p.model; t.color = p.color;
    t.state = T_PARKED;
    t.x = c.pos.x; t.z = c.pos.z; t.yaw = yaw;
    t.vx = c.vel.x * 0.5f; t.vz = c.vel.z * 0.5f;
    // you: out of the left door (or the right, if a wall is there)
    float hw = c.hw + 0.7f;
    for (int side : {-1, 1}) {
        float x = c.pos.x + side * cosf(yaw) * hw, z = c.pos.z - side * sinf(yaw) * hw;
        if (!inside_box(x, 1, z) && mat_at(x, z) != M_WATER) { p.x = x; p.z = z; break; }
        p.x = x; p.z = z;
    }
    p.yaw = yaw;
    p.in_car = false;
    p.speed = 0;
    W.hint[0] = 0;
}

void step_on_foot(float dt, const Keys &k)
{
    Player &p = W.p;
    float turn = (k.right ? 1 : 0) - (k.left ? 1 : 0);
    p.yaw = wrap_pi(p.yaw + turn * 2.7f * dt);
    float want = k.fwd ? (k.sprint ? 6.2f : 2.1f) : k.back ? -1.3f : 0;
    p.speed = approach(p.speed, want, 12, dt);
    float ox = p.x, oz = p.z;
    p.x += sinf(p.yaw) * p.speed * dt;
    p.z += cosf(p.yaw) * p.speed * dt;
    // the city, the cars, the water
    collide_circle(p.x, p.z, 0.35f);
    for (auto &t : W.cars) {
        if (!t.live) continue;
        const CarDims &cd = CAR_DIMS[t.model];
        float rx = p.x - t.x, rz = p.z - t.z, fx = sinf(t.yaw), fz = cosf(t.yaw);
        float al = rx * fx + rz * fz, lt = rx * fz - rz * fx;
        float ea = cd.hl + 0.35f - fabsf(al), el = cd.hw + 0.35f - fabsf(lt);
        if (ea <= 0 || el <= 0) continue;
        if (el < ea) lt += lt > 0 ? el : -el; else al += al > 0 ? ea : -ea;
        p.x = t.x + fx * al + fz * lt;
        p.z = t.z + fz * al - fx * lt;
    }
    if (mat_at(p.x, p.z) == M_WATER) { p.x = ox; p.z = oz; }
    float moved = hypotf(p.x - ox, p.z - oz);
    p.anim += moved * (fabsf(p.speed) > 3 ? 0.32f : 0.62f);
    if (p.anim > 1) p.anim -= 1;
    // a car to get into?
    int best = -1;
    float bd = 4.2f;
    for (int i = 0; i < MAX_TRAFFIC + MAX_PARKED; i++) {
        const Traffic &t = W.cars[i];
        if (!t.live) continue;
        float d = hypotf(t.x - p.x, t.z - p.z) - CAR_DIMS[t.model].hw;
        if (d < bd) { bd = d; best = i; }
    }
    W.near_car = best >= 0;
    if (best >= 0) snprintf(W.hint, sizeof W.hint, "F  Get in");
    else W.hint[0] = 0;
    if (k.action && best >= 0) get_in(best);
}

void car_controls(float dt, const Keys &k)
{
    Player &p = W.p;
    phys::Car &c = p.car;
    phys::Input &in = p.in;
    float v = fabsf(c.speed);
    float target = (k.right ? 1.0f : 0.0f) - (k.left ? 1.0f : 0.0f);
    float slide = fabsf(c.drift_angle);
    float lock = 1.0f / (1 + v * v / 700.0f);
    lock = fmaxf(lock, fminf(1, slide / 30));
    float rate = 2.6f + 3.0f / (1 + v * 0.1f);
    bool returning = target == 0 || target * p.steer < 0;
    p.steer = approach(p.steer, target * lock, returning ? rate * 1.7f : rate, dt);
    float steer = p.steer;
    if (v > 5 && slide > 6) steer = clampf(steer + c.drift_angle / 55.0f * 0.5f, -1, 1);   // counter-steer help
    in.steer = steer;
    p.thr = approach(p.thr, k.fwd ? 1.0f : 0.0f, k.fwd ? 5.0f : 10.0f, dt);
    p.brk = approach(p.brk, k.back ? 1.0f : 0.0f, k.back ? 6.0f : 12.0f, dt);
    in.throttle = p.thr;
    in.brake = p.brk;
    in.handbrake = k.sprint ? 1.0f : 0.0f;
    in.abs = in.tcs = true;
    in.manual = false;
}

void fill_obstacles()
{
    phys::Car &c = W.p.car;
    phys::g_nobst = 0;
    auto add = [](const phys::Obstacle &o) { if (phys::g_nobst < phys::MAX_OBST) phys::g_obst[phys::g_nobst++] = o; };
    float x = c.pos.x, z = c.pos.z, reach = c.hl + 7;
    Box b[40];
    int n = near_boxes(x, z, reach, b, 40);
    for (int i = 0; i < n; i++) add({1, 0, 0, 0, b[i].x0, b[i].z0, b[i].x1, b[i].z1, b[i].top, -1});
    Circ ci[16];
    int m = near_props(x, z, reach, ci, 16);
    for (int i = 0; i < m; i++) add({0, ci[i].x, ci[i].z, ci[i].r, 0, 0, 0, 0, ci[i].top, -1});
    for (int i = 0; i < MAX_TRAFFIC + MAX_PARKED; i++) {
        const Traffic &t = W.cars[i];
        if (!t.live || hypotf(t.x - x, t.z - z) > reach + 3) continue;
        const CarDims &cd = CAR_DIMS[t.model];
        float fx = sinf(t.yaw), fz = cosf(t.yaw);
        for (float off : {cd.hl - cd.hw, 0.0f, -(cd.hl - cd.hw)}) add({0, t.x + fx * off, t.z + fz * off, cd.hw, 0, 0, 0, 0, cd.h, i});
    }
}

void step_in_car(float dt, const Keys &k)
{
    Player &p = W.p;
    phys::Car &c = p.car;
    car_controls(dt, k);
    fill_obstacles();
    // the physics at 500 Hz
    int sub = (int)ceilf(dt / 0.002f);
    float sdt = dt / sub;
    for (int i = 0; i < sub; i++) c.step(sdt, p.in);
    // what it hit
    if (c.hit_id >= 0 && c.hit_id < MAX_TRAFFIC + MAX_PARKED && c.hit_imp > 0.8f) {
        Traffic &t = W.cars[c.hit_id];
        if (t.live) {
            if (t.state == T_DRIVE) { t.state = T_STALLED; t.stall_t = 0; }
            t.vx -= c.hit_nx * c.hit_imp * 0.6f;
            t.vz -= c.hit_nz * c.hit_imp * 0.6f;
            t.spin_v += (frand() - 0.5f) * c.hit_imp * 0.25f;
        }
    }
    c.hit_id = -1;
    c.hit_imp = 0;
    // people in its way
    float fx = c.rot.f.x, fz = c.rot.f.z, fl = hypotf(fx, fz);
    if (fl > 0.1f) { fx /= fl; fz /= fl; }
    for (auto &pd : W.peds) {
        if (!pd.live || pd.state == PS_FALL || pd.state == PS_DOWN) continue;
        float rx = pd.x - c.pos.x, rz = pd.z - c.pos.z;
        float al = rx * fx + rz * fz, lt = rx * fz - rz * fx;
        if (fabsf(al) < c.hl + 0.3f && fabsf(lt) < c.hw + 0.3f) {
            float sp = hypotf(c.vel.x, c.vel.z);
            if (sp > 2.0f) knock(pd, c.vel.x, c.vel.z, sp);
            else { pd.x += (lt > 0 ? 1 : -1) * fz * 0.05f; pd.z -= (lt > 0 ? 1 : -1) * fx * 0.05f; }
        }
    }
    // in the water: a moment, then back on the shore
    if (c.pos.y < -0.6f) {
        if (p.splash_t <= 0) { p.splash_t = 2.5f; snprintf(W.hint, sizeof W.hint, "Splash!"); }
    }
    if (p.splash_t > 0) {
        p.splash_t -= dt;
        if (p.splash_t <= 0) {
            p.in_car = false;
            p.x = p.safe_x; p.z = p.safe_z;
            p.speed = 0;
            W.hint[0] = 0;
        }
    }
    // on its roof: F puts it back on its wheels
    if (k.action && (c.stuck_time > 1.5f || c.upside_down)) {
        float hd = c.heading_deg();
        c.place(c.pos.x, c.pos.z, hd);
    } else if (k.action && fabsf(c.speed) < 4 && p.splash_t <= 0) get_out();
    p.speed = c.speed;
}

// ---------------------------------------------------------------- the camera
void step_camera(float dt, const Keys &k)
{
    if (k.cam) W.cam_mode = (W.cam_mode + 1) % 3;
    const float DIST[3] = {1.0f, 1.45f, 2.2f};
    float sc = DIST[W.cam_mode];
    Player &p = W.p;
    float tx, ty, tz, yaw, d, h;
    if (p.in_car && p.splash_t <= 0) {
        phys::Car &c = p.car;
        tx = c.pos.x; ty = c.pos.y + 0.6f; tz = c.pos.z;
        yaw = atan2f(c.rot.f.x, c.rot.f.z);
        // look where it goes when it slides (not backwards when reversing)
        float vx = c.vel.x, vz = c.vel.z, v = hypotf(vx, vz);
        if (v > 4 && c.speed > 0) {
            float vy = atan2f(vx, vz);
            yaw = yaw + wrap_pi(vy - yaw) * 0.5f;
        }
        W.cam_yaw = W.cam_yaw + wrap_pi(yaw - W.cam_yaw) * (1 - expf(-dt * 4.5f));
        d = 7.4f * sc; h = 2.2f + 1.1f * sc;
    } else {
        tx = p.x; ty = 1.45f; tz = p.z;
        if (fabsf(p.speed) > 0.2f || true) W.cam_yaw = W.cam_yaw + wrap_pi(p.yaw - W.cam_yaw) * (1 - expf(-dt * 5.0f));
        d = 4.4f * sc; h = 0.75f + 0.75f * sc;
    }
    float fx = sinf(W.cam_yaw), fz = cosf(W.cam_yaw);
    float ex = tx - fx * d, ey = ty + h, ez = tz - fz * d;
    // not inside a building: come in along the line until clear
    float best = 1;
    for (int s = 1; s <= 12; s++) {
        float u = s / 12.0f;
        float x = tx + (ex - tx) * u, y = ty + (ey - ty) * u, z = tz + (ez - tz) * u;
        if (inside_box(x, y, z)) { best = (s - 1) / 12.0f; break; }
    }
    best = fmaxf(best, 0.25f);
    ex = tx + (ex - tx) * best; ey = ty + (ey - ty) * best; ez = tz + (ez - tz) * best;
    W.eye[0] = ex; W.eye[1] = ey; W.eye[2] = ez;
    float ahead = p.in_car ? 4.0f : 2.5f;
    W.at[0] = tx + fx * ahead; W.at[1] = ty + (p.in_car ? 0.4f : 0.1f); W.at[2] = tz + fz * ahead;
}

}  // namespace

// ---------------------------------------------------------------- the game
void init()
{
    city::init();
    W = World();
    W.rng = 0x51C0A57u;
    W.clock = 17.5f;
    Player &p = W.p;
    // on Ocean Drive's promenade, the sea behind you, a pink ragtop at the kerb
    p.x = 1541.5f; p.z = 770; p.yaw = -PI * 0.42f;
    p.look = 0x0E6B;
    p.safe_x = p.x; p.safe_z = p.z;
    Traffic &t = W.cars[MAX_TRAFFIC];
    t.live = true;
    t.id = 200;
    t.model = CM_CONVERT; t.color = 4;
    t.state = T_PARKED;
    t.x = 1536 + LANE; t.z = 774; t.yaw = 0;
    W.cam_yaw = p.yaw;
    W.next_id = 1;
    W.district = district(p.x, p.z);
    W.district_t = 0;
    for (int i = 0; i < 40; i++) spawn_traffic(p.x, p.z, 30, 170);
    for (int i = 0; i < 40; i++) spawn_ped(p.x, p.z, 8, 70);
    step_camera(0.016f, Keys{});
}

void step(float dt, const Keys &k)
{
    W.t += dt;
    W.clock += dt / 60.0f;
    if (W.clock >= 24) W.clock -= 24;
    Player &p = W.p;
    if (p.in_car) step_in_car(dt, k);
    else step_on_foot(dt, k);
    step_traffic(dt);
    step_peds(dt);
    float px = player_x(), pz = player_z();
    // the last dry place you stood
    if (!p.in_car || (p.car.pos.y > -0.3f && p.splash_t <= 0)) {
        p.safe_t += dt;
        uint8_t m = mat_at(px, pz);
        if (p.safe_t > 0.5f && m != M_WATER && m != M_BRIDGE) { p.safe_t = 0; p.safe_x = px; p.safe_z = pz; }
        if (p.in_car && m != M_WATER && m != M_BRIDGE) { p.safe_x = px - p.car.rot.f.x * 3; p.safe_z = pz - p.car.rot.f.z * 3; }
    }
    // keep the streets busy round you; let the far ones go
    for (int i = 0; i < MAX_TRAFFIC + MAX_PARKED; i++) {
        Traffic &t = W.cars[i];
        if (!t.live) continue;
        float d = hypotf(t.x - px, t.z - pz);
        if (d > (t.state == T_PARKED ? 320 : t.state == T_STALLED ? 90 : 230)) t.live = false;
        else if (t.state == T_DRIVE && t.wait > 8 && d > 45) t.live = false;   // stuck behind something: let it go
    }
    for (auto &pd : W.peds) if (pd.live && hypotf(pd.x - px, pd.z - pz) > 110) pd.live = false;
    int live = 0;
    for (int i = 0; i < MAX_TRAFFIC; i++) live += W.cars[i].live;
    if (live < MAX_TRAFFIC) spawn_traffic(px, pz, 90, 170);
    int lp = 0;
    for (auto &pd : W.peds) lp += pd.live;
    if (lp < MAX_PEDS) spawn_ped(px, pz, 35, 85);
    // where you are
    const char *dn = district(px, pz);
    if (dn != W.district) { W.district = dn; W.district_t = 0; }
    W.district_t += dt;
    step_camera(dt, k);
}

float player_x() { return W.p.in_car ? W.p.car.pos.x : W.p.x; }
float player_z() { return W.p.in_car ? W.p.car.pos.z : W.p.z; }
float player_heading() { return W.p.in_car ? atan2f(W.p.car.rot.f.x, W.p.car.rot.f.z) : W.p.yaw; }
float player_speed() { return W.p.in_car ? W.p.car.speed : W.p.speed; }

int pack(uint8_t *out, int max)
{
    ScState &s = *(ScState *)out;
    memset(&s, 0, sizeof s);
    s.t_ms = (uint32_t)(W.t * 1000);
    for (int i = 0; i < 3; i++) { s.eye[i] = W.eye[i]; s.at[i] = W.at[i]; }
    s.fov = 0.85f;
    s.sun = (uint8_t)(W.clock / 24 * 255);
    s.speed = fabsf(player_speed());
    int n = sizeof(ScState);
    auto cd = [](float v) { return (int16_t)lrintf(v * 5729.578f); };   // radians -> centi-degrees
    // the cars: yours first, then the nearest
    if (W.p.in_car && n + (int)sizeof(ScCar) <= max) {
        const phys::Car &c = W.p.car;
        ScCar &o = *(ScCar *)(out + n);
        memset(&o, 0, sizeof o);
        o.id = 255; o.model = W.p.model; o.color = W.p.color;
        o.flags = CF_PLAYER | CF_DRIVER | (W.p.in.brake > 0.2f ? CF_BRAKE : 0) | (c.gear < 0 ? CF_REVERSE : 0);
        o.x = c.pos.x; o.z = c.pos.z;
        o.y_cm = (int16_t)lrintf((c.pos.y - 0.62f) * 100);
        o.yaw = cd(atan2f(c.rot.f.x, c.rot.f.z));
        o.pitch = (int16_t)lrintf(c.pitch_deg() * 100);
        o.roll = (int16_t)lrintf(c.roll_deg() * 100);
        o.steer = (int8_t)lrintf(c.w[0].steer * 57.3f);
        o.spin = (uint8_t)((int)(c.w[2].spin / (2 * PI) * 256) & 255);
        o.look = (uint8_t)W.p.look;
        n += sizeof(ScCar);
        s.ncar++;
    }
    int order[MAX_TRAFFIC + MAX_PARKED], no = 0;
    float dist[MAX_TRAFFIC + MAX_PARKED];
    for (int i = 0; i < MAX_TRAFFIC + MAX_PARKED; i++) {
        if (!W.cars[i].live) continue;
        float d = hypotf(W.cars[i].x - W.eye[0], W.cars[i].z - W.eye[2]);
        if (d > 200) continue;
        int k = no++;
        while (k > 0 && dist[order[k - 1]] > d) { order[k] = order[k - 1]; k--; }
        order[k] = i;
        dist[i] = d;
    }
    for (int q = 0; q < no && s.ncar < SC_MAXCAR && n + (int)sizeof(ScCar) <= max; q++) {
        const Traffic &t = W.cars[order[q]];
        ScCar &o = *(ScCar *)(out + n);
        memset(&o, 0, sizeof o);
        o.id = t.id; o.model = t.model; o.color = t.color;
        o.flags = (t.state != T_PARKED ? CF_DRIVER : 0) | (t.brake ? CF_BRAKE : 0) | (t.state == T_STALLED ? CF_STALLED : 0);
        o.x = t.x; o.z = t.z;
        o.yaw = cd(t.yaw);
        o.steer = (int8_t)lrintf(t.steer * 57.3f);
        o.spin = (uint8_t)((int)(t.wheel / (2 * PI) * 256) & 255);
        o.look = t.look;
        n += sizeof(ScCar);
        s.ncar++;
    }
    // the people: you first
    if (!W.p.in_car && n + (int)sizeof(ScPed) <= max) {
        ScPed &o = *(ScPed *)(out + n);
        memset(&o, 0, sizeof o);
        o.id = 0; o.state = (uint8_t)((fabsf(W.p.speed) > 3 ? PS_RUN : fabsf(W.p.speed) > 0.2f ? PS_WALK : PS_STAND) | PS_PLAYER);
        o.look = W.p.look;
        o.x = W.p.x; o.z = W.p.z;
        o.yaw = cd(W.p.yaw);
        o.anim = (uint8_t)(W.p.anim * 255);
        n += sizeof(ScPed);
        s.nped++;
    }
    for (auto &p : W.peds) {
        if (!p.live || s.nped >= SC_MAXPED || n + (int)sizeof(ScPed) > max) continue;
        if (hypotf(p.x - W.eye[0], p.z - W.eye[2]) > 95) continue;
        ScPed &o = *(ScPed *)(out + n);
        memset(&o, 0, sizeof o);
        o.id = p.id; o.state = p.state; o.look = p.look;
        o.x = p.x; o.z = p.z; o.y_cm = (int16_t)lrintf(p.y * 100);
        o.yaw = cd(p.yaw);
        o.anim = (uint8_t)(p.anim * 255);
        o.lean = (uint8_t)(clampf(p.lean, 0, 1) * 255);
        n += sizeof(ScPed);
        s.nped++;
    }
    return n;
}

}  // namespace sim
