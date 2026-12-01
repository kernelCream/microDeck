#include "fdm.h"
#include "flight.h"
#include "terrain.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

namespace {

constexpr float G = 9.80665f;
constexpr float D2R = 3.14159265f / 180.0f, R2D = 180.0f / 3.14159265f;
constexpr float KT = 1.0f / 0.514444f;          // m/s -> kt
// Cessna 172 (Roskam / JSBSim c172 class numbers)
constexpr float MASS = 1043.0f, S = 16.2f, B = 10.9f, CBAR = 1.49f;
constexpr float IXX = 1285.0f, IYY = 1825.0f, IZZ = 2667.0f;
constexpr float CL0 = 0.25f, CLA = 5.143f, CLQ = 3.9f, CLDE = 0.43f;
constexpr float CD0 = 0.031f, KIND = 0.054f;
constexpr float CYB = -0.31f, CYDR = 0.187f;
constexpr float CLB = -0.089f, CLP = -0.47f, CLR = 0.096f, CLDA = 0.178f, CLDR = 0.0147f;
constexpr float CM0 = 0.04f, CMA = -0.89f, CMQ = -12.4f, CMDE = -1.28f;
constexpr float CNB = 0.065f, CNP = -0.03f, CNR = -0.099f, CNDA = -0.053f, CNDR = -0.0657f;
constexpr float DE_MAX = 25 * D2R, DA_MAX = 18 * D2R, DR_MAX = 16 * D2R;
constexpr float TRIM_MAX = 12 * D2R;
constexpr float ALPHA_STALL = 15.5f * D2R;
// flaps 0/10/20/30: extra lift, drag and pitch (the 172 balloons when flaps go down)
inline float flap_cl(float f) { return 0.60f * f / 30.0f; }
inline float flap_cd(float f) { return 0.0018f * f + 0.00004f * f * f; }
inline float flap_cm(float f) { return 0.0022f * f; }

// gear and other ground contact points, body FRD from the CG (m)
struct Point { float x, y, z; int kind; };   // kind 0 nose, 1 main, 2 strike (prop, tips, tail)
const Point POINTS[] = {
    {1.35f, 0, 1.15f, 0}, {-0.55f, -1.25f, 1.15f, 1}, {-0.55f, 1.25f, 1.15f, 1},
    {1.95f, 0, 0.88f, 2},                      // prop tip
    {-0.4f, -5.45f, -1.0f, 2}, {-0.4f, 5.45f, -1.0f, 2},   // wingtips
    {-5.6f, 0, -0.05f, 2},                     // tail
};

inline float rho_at(float h) { float t = 1 - 2.2558e-5f * h; return 1.225f * powf(t > 0.2f ? t : 0.2f, 4.256f); }
inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

// body -> NED rotation of v by quaternion
inline void rot(const float q[4], const float v[3], float o[3])
{
    float w = q[0], x = q[1], y = q[2], z = q[3];
    float m00 = 1 - 2 * (y * y + z * z), m01 = 2 * (x * y - w * z), m02 = 2 * (x * z + w * y);
    float m10 = 2 * (x * y + w * z), m11 = 1 - 2 * (x * x + z * z), m12 = 2 * (y * z - w * x);
    float m20 = 2 * (x * z - w * y), m21 = 2 * (y * z + w * x), m22 = 1 - 2 * (x * x + y * y);
    o[0] = m00 * v[0] + m01 * v[1] + m02 * v[2];
    o[1] = m10 * v[0] + m11 * v[1] + m12 * v[2];
    o[2] = m20 * v[0] + m21 * v[1] + m22 * v[2];
}
inline void rot_t(const float q[4], const float v[3], float o[3])   // NED -> body
{
    float qc[4] = {q[0], -q[1], -q[2], -q[3]};
    rot(qc, v, o);
}

void from_euler(float yaw, float pitch, float roll, float &a, float &b, float &c, float &d)
{
    float cy = cosf(yaw / 2), sy = sinf(yaw / 2), cp = cosf(pitch / 2), sp = sinf(pitch / 2), cr = cosf(roll / 2), sr = sinf(roll / 2);
    a = cr * cp * cy + sr * sp * sy;
    b = sr * cp * cy - cr * sp * sy;
    c = cr * sp * cy + sr * cp * sy;
    d = cr * cp * sy - sr * sp * cy;
}

// Where world (x east, z north) falls on a runway: along from the low end's threshold, across.
bool on_runway_at(float east, float north, int *idx, float *along, float *across)
{
    for (int i = 0; i < FL_NRUNWAYS; i++) {
        const fl_runway_t &rw = FL_RUNWAYS[i];
        float h = rw.hdg * D2R;
        float dx = east - rw.x, dz = north - rw.z;
        float a = dx * sinf(h) + dz * cosf(h);          // along the low-number heading
        float c = dx * cosf(h) - dz * sinf(h);          // to the right of it
        if (fabsf(a) <= rw.len / 2 && fabsf(c) <= rw.wid / 2 + 2) {
            if (idx) *idx = i;
            if (along) *along = a + rw.len / 2;
            if (across) *across = c;
            return true;
        }
    }
    return false;
}

}  // namespace

const char *runway_name(int i, bool low_end, char *buf, int n)
{
    snprintf(buf, n, "%s %02d", FL_RUNWAYS[i].ident, low_end ? FL_RUNWAYS[i].num_lo : FL_RUNWAYS[i].num_hi);
    return buf;
}

// ----------------------------------------------------------------------------- starts
void Fdm::reset_runway(int idx, bool low_end)
{
    const fl_runway_t &rw = FL_RUNWAYS[idx];
    float h = rw.hdg + (low_end ? 0 : 180);
    float hr = rw.hdg * D2R;
    float back = rw.len / 2 - 40;                      // just past the threshold
    float s = low_end ? -back : back;
    pe = rw.x + sinf(hr) * s;
    pn = rw.z + cosf(hr) * s;
    pd = -1.06f;
    vn = ve = vd = 0;
    from_euler(h * D2R, 0.0f, 0, q0, q1, q2, q3);
    p = q = r = 0;
    rpm = 700;
    flap_deg = 0;
    de = da = dr = 0;
    on_ground = true;
    crashed = false;
    crash_reason[0] = 0;
    mains_prev = true;
    air_time = 0;
    scoring = false;
    last_td = {};
    time = 0;
    derive();
}

void Fdm::reset_final(int idx, bool low_end, float dist_m, float alt_m, float kt)
{
    const fl_runway_t &rw = FL_RUNWAYS[idx];
    float h = rw.hdg + (low_end ? 0 : 180);
    float hr = rw.hdg * D2R;
    float s = (rw.len / 2 + dist_m) * (low_end ? -1 : 1);   // out on the extended centerline
    pe = rw.x + sinf(hr) * s;
    pn = rw.z + cosf(hr) * s;
    pd = -alt_m;
    float v = kt / KT;
    float gamma = -atanf(alt_m / (dist_m + 300));     // toward the aiming point
    // trimmed: alpha for the lift this speed needs (flaps 10), elevator from Cm = 0
    float rho = rho_at(alt_m);
    float cl = MASS * G * cosf(gamma) / (0.5f * rho * v * v * S);
    float alpha = (cl - CL0 - flap_cl(10)) / CLA;
    vn = cosf(h * D2R) * v * cosf(gamma);
    ve = sinf(h * D2R) * v * cosf(gamma);
    vd = -v * sinf(gamma);
    from_euler(h * D2R, alpha + gamma, 0, q0, q1, q2, q3);
    p = q = r = 0;
    rpm = 1700;
    flap_deg = 10;
    de = -(CM0 + CMA * alpha + flap_cm(10)) / CMDE;
    da = dr = 0;
    on_ground = false;
    crashed = false;
    crash_reason[0] = 0;
    mains_prev = false;
    air_time = 10;
    scoring = true;
    bounce_count = 0;
    last_td = {};
    time = 0;
    derive();
}

// ----------------------------------------------------------------------------- the step
void Fdm::step(const Controls &c, float dt)
{
    if (crashed) return;
    time += dt;
    terrain_init();   // (once)
    // the land under us (the wheels stand on it), and what stands on it (buildings, tree tops)
    float gh = terrain_ground(pe, pn);
    uint8_t smat;
    float sh = terrain_surface(pe, pn, &smat);
    ground_h = gh;
    const float qv[4] = {q0, q1, q2, q3};
    float vel_ned[3] = {vn, ve, vd}, vb[3];
    rot_t(qv, vel_ned, vb);
    float u = vb[0], v = vb[1], w = vb[2];
    float V = sqrtf(u * u + v * v + w * w);
    float h = -pd;
    float rho = rho_at(h > 0 ? h : 0);
    float qbar = 0.5f * rho * V * V;
    float a = V > 1 ? atan2f(w, u) : 0;
    float bt = V > 1 ? asinf(clampf(v / V, -1, 1)) : 0;
    float inv2v = V > 3 ? 1.0f / (2 * V) : 0;

    // control surfaces follow the stick at a finite rate; trim adds to the elevator
    float de_cmd = -c.elev * DE_MAX - c.trim * TRIM_MAX;
    float rud_in = c.rud;
    if (c.auto_rudder && !on_ground && V > 15) rud_in = clampf(rud_in + bt * 6.0f, -1, 1);   // ball centered
    if (c.auto_rudder && on_ground) rud_in = clampf(rud_in + c.ail * 0.9f, -1, 1);           // steer with the yoke
    float da_cmd = c.ail * DA_MAX, dr_cmd = -rud_in * DR_MAX;
    float rate = 60 * D2R * dt;
    de += clampf(de_cmd - de, -rate, rate);
    da += clampf(da_cmd - da, -rate, rate);
    dr += clampf(dr_cmd - dr, -rate, rate);
    // flaps: the 172's electric motor, about 3 degrees a second
    float flap_target = 10.0f * (c.flaps < 0 ? 0 : c.flaps > 3 ? 3 : c.flaps);
    flap_deg += clampf(flap_target - flap_deg, -3.2f * dt, 3.2f * dt);

    // --- aerodynamics
    float CL;
    float a_st = ALPHA_STALL - flap_deg * 0.05f * D2R;   // flaps stall a little earlier (1.5 deg at 30)
    float CLmax = CL0 + CLA * a_st + flap_cl(flap_deg);
    float CLlin = CL0 + CLA * a + flap_cl(flap_deg);
    bool stalled = false;
    if (a <= a_st - 2 * D2R) CL = CLlin;
    else if (a <= a_st) {   // round the top of the curve
        float t = (a - (a_st - 2 * D2R)) / (2 * D2R);
        CL = CLlin - t * t * 0.08f;
    } else {
        stalled = true;
        float over = a - a_st;
        CL = (CLmax - 0.08f) - over * 2.6f;
        if (CL < 0.75f * cosf(a)) CL = 0.75f * cosf(a) * (a > 0 ? 1 : -1);
    }
    if (a < -15 * D2R) CL = -0.6f;
    CL += CLQ * q * CBAR * inv2v + CLDE * de;
    // ground effect: less induced drag within a wingspan of the ground (the float before touchdown)
    float hw = agl_m + 1.2f;
    float ge = hw < B ? (16 * hw / B) * (16 * hw / B) / (1 + (16 * hw / B) * (16 * hw / B)) : 1;
    float CD = CD0 + flap_cd(flap_deg) + KIND * ge * CL * CL + (stalled ? 0.6f * sinf(a) * sinf(a) + 0.05f : 0);
    float CY = CYB * bt + CYDR * dr;
    float L = qbar * S * CL, D = qbar * S * CD, Y = qbar * S * CY;
    float ca = cosf(a), sa = sinf(a);
    float F[3] = {-D * ca + L * sa, Y, -D * sa - L * ca};
    // moments
    float pb = p * B * inv2v, qc = q * CBAR * inv2v, rb = r * B * inv2v;
    float Cl = CLB * bt + CLP * pb + CLR * rb + CLDA * da + CLDR * dr;
    float Cm = CM0 + CMA * a + CMQ * qc + CMDE * de + flap_cm(flap_deg);
    float Cn = CNB * bt + CNP * pb + CNR * rb + CNDA * da + CNDR * dr;
    if (stalled) {   // a stalled wing drops: roll off one way, picked once per stall
        if (drop_bias == 0) drop_bias = (rand() & 1) ? 1.0f : -1.0f;
        Cl += drop_bias * 0.012f * (1 + sinf(time * 7));
        Cm -= 0.04f;   // the nose falls
    } else drop_bias = 0;
    float M[3] = {qbar * S * B * Cl, qbar * S * CBAR * Cm, qbar * S * B * Cn};

    // --- engine and fixed-pitch propeller
    float thr = clampf(c.throttle, 0, 1);
    float rpm_target = 620 + thr * (1650 + V * 11.0f) + V * 2.0f;
    if (rpm_target > 2780) rpm_target = 2780;
    rpm += (rpm_target - rpm) * clampf(dt / 0.5f, 0, 1);
    float sigma = rho / 1.225f;
    float power = 0.04f + 0.96f * thr;
    float T = 2250.0f * power * sigma * (1 - (V / 104.0f) * (V / 104.0f));
    if (T < -150) T = -150;
    F[0] += T;
    M[2] += -T * 0.012f * (1 - V / 70.0f > 0 ? 1 - V / 70.0f : 0);   // P-factor: left-turning at low speed

    // --- ground
    on_ground = false;
    bool mains = false;
    float shake = 0;
    float ground_mu = 0.02f;
    int rw_i;
    on_runway = on_runway_at(pe, pn, &rw_i, nullptr, nullptr);
    if (!on_runway) ground_mu = 0.06f;   // grass
    float wb[3] = {p, q, r};
    for (const Point &pt : POINTS) {
        float rb_[3] = {pt.x, pt.y, pt.z}, rn[3];
        rot(qv, rb_, rn);
        float depth = pd + rn[2] + gh;   // NED down of the point below the land; > 0 is in it
        if (depth <= 0) continue;
        if (depth > 0.8f) {   // the land rose faster than any gear could take: a hillside
            snprintf(crash_reason, sizeof crash_reason, "Flew into terrain");
            crashed = true;
            vn = ve = vd = 0;
            return;
        }
        // point velocity: v + w x r (body), in NED
        float wr[3] = {wb[1] * pt.z - wb[2] * pt.y, wb[2] * pt.x - wb[0] * pt.z, wb[0] * pt.y - wb[1] * pt.x}, wrn[3];
        rot(qv, wr, wrn);
        float pv[3] = {vn + wrn[0], ve + wrn[1], vd + wrn[2]};
        if (pt.kind == 2) {
            if (pt.x > 1.5f) snprintf(crash_reason, sizeof crash_reason, "Prop strike");
            else if (pt.x < -5) snprintf(crash_reason, sizeof crash_reason, "Tail strike");
            else snprintf(crash_reason, sizeof crash_reason, "Wingtip hit the ground");
            if (pt.x < -5 && pv[2] < 2.5f && depth < 0.3f) { crash_reason[0] = 0; }   // a light tail scrape survives
            else { crashed = true; vn = ve = vd = 0; return; }
        }
        if (pv[2] > 4.6f) {   // ~900 fpm into the gear: it folds
            snprintf(crash_reason, sizeof crash_reason, "Hard landing: gear collapsed");
            crashed = true;
            vn = ve = vd = 0;
            return;
        }
        on_ground = true;
        if (pt.kind == 1) mains = true;
        float Fn = 38000.0f * depth + 5200.0f * pv[2];
        if (Fn < 0) Fn = 0;
        // wheel frame on the ground: rolling along the heading (+ nosewheel steering), sideways across it
        float yaw = atan2f(2 * (q0 * q3 + q1 * q2), 1 - 2 * (q2 * q2 + q3 * q3));
        if (pt.kind == 0) yaw += -dr / DR_MAX * 12 * D2R;   // steer with the rudder pedals
        float fx = cosf(yaw), fy = sinf(yaw);
        float vroll = pv[0] * fx + pv[1] * fy, vlat = -pv[0] * fy + pv[1] * fx;
        float mu = ground_mu;
        if (pt.kind == 1) mu += (c.park ? 0.8f : c.brake * 0.55f);
        float Froll = -mu * Fn * vroll / (fabsf(vroll) + 0.3f);
        float Flat = clampf(-vlat * 4000.0f, -0.8f * Fn, 0.8f * Fn);
        float fn_ned[3] = {Froll * fx - Flat * fy, Froll * fy + Flat * fx, -Fn}, fb[3];
        rot_t(qv, fn_ned, fb);
        F[0] += fb[0]; F[1] += fb[1]; F[2] += fb[2];
        M[0] += pt.y * fb[2] - pt.z * fb[1];
        M[1] += pt.z * fb[0] - pt.x * fb[2];
        M[2] += pt.x * fb[1] - pt.y * fb[0];
        shake += fabsf(vroll) * (on_runway ? 0.01f : 0.03f);
    }
    // water: the lake or the river
    if (on_ground && smat == TM_WATER && !on_runway) {
        snprintf(crash_reason, sizeof crash_reason, "Ditched in the water");
        crashed = true;
        return;
    }
    // buildings and trees
    if (sh > gh + 2 && h < sh + 0.5f) {
        snprintf(crash_reason, sizeof crash_reason, tm_building(smat) ? "Hit a building" : "Flew into the trees");
        crashed = true;
        vn = ve = vd = 0;
        return;
    }
    step_dt = dt;
    touchdown_check(mains);

    // --- integrate (semi-implicit Euler)
    float Fn_[3];
    rot(qv, F, Fn_);
    vn += Fn_[0] / MASS * dt;
    ve += Fn_[1] / MASS * dt;
    vd += (Fn_[2] / MASS + G) * dt;
    pn += vn * dt;
    pe += ve * dt;
    pd += vd * dt;
    // rotational: Euler's equations with a diagonal inertia
    p += (M[0] - (IZZ - IYY) * q * r) / IXX * dt;
    q += (M[1] - (IXX - IZZ) * p * r) / IYY * dt;
    r += (M[2] - (IYY - IXX) * p * q) / IZZ * dt;
    float dq0 = 0.5f * (-q1 * p - q2 * q - q3 * r), dq1 = 0.5f * (q0 * p + q2 * r - q3 * q);
    float dq2 = 0.5f * (q0 * q - q1 * r + q3 * p), dq3 = 0.5f * (q0 * r + q1 * q - q2 * p);
    q0 += dq0 * dt; q1 += dq1 * dt; q2 += dq2 * dt; q3 += dq3 * dt;
    float n = 1.0f / sqrtf(q0 * q0 + q1 * q1 + q2 * q2 + q3 * q3);
    q0 *= n; q1 *= n; q2 *= n; q3 *= n;

    stall_warn = clampf((a - (a_st - 5 * D2R)) / (4 * D2R), 0, 1) * (V > 10 && !on_ground ? 1 : 0);
    buffet = clampf(shake + (stalled && !on_ground ? 0.5f : 0) + stall_warn * 0.15f, 0, 1);
    g_load = -F[2] / (MASS * G);
    alpha = a;
    beta = bt;
    derive();
}

void Fdm::derive()
{
    float vel_ned[3] = {vn, ve, vd}, vb[3];
    const float qv[4] = {q0, q1, q2, q3};
    rot_t(qv, vel_ned, vb);
    float V = sqrtf(vb[0] * vb[0] + vb[1] * vb[1] + vb[2] * vb[2]);
    float h = -pd;
    tas = V;
    ias_kt = (vb[0] > 0 ? vb[0] : 0) * sqrtf(rho_at(h > 0 ? h : 0) / 1.225f) * KT;
    alt_ft = h * 3.28084f;
    agl_m = h - ground_h - 1.06f;
    float vs = -vd * 196.85f;
    vs_fpm += (vs - vs_fpm) * 0.08f;   // the VSI lags a little, like the real one
    roll = atan2f(2 * (q0 * q1 + q2 * q3), 1 - 2 * (q1 * q1 + q2 * q2)) * R2D;
    pitch = asinf(clampf(2 * (q0 * q2 - q3 * q1), -1, 1)) * R2D;
    hdg = atan2f(2 * (q0 * q3 + q1 * q2), 1 - 2 * (q2 * q2 + q3 * q3)) * R2D;
    if (hdg < 0) hdg += 360;
    turn_rate = (r * cosf(roll * D2R) + q * sinf(roll * D2R)) * R2D;   // deg/s, for the turn coordinator
    slip = vb[1] / (V > 5 ? V : 5);
}

void Fdm::touchdown_check(bool mains_now)
{
    if (!mains_now) air_time += step_dt;
    if (mains_now && !mains_prev) {
        if (air_time > 3.0f) {   // a real landing (not a bump on the takeoff roll)
            Touchdown td = {};
            td.valid = true;
            td.fpm = vd * 196.85f;
            td.ias_kt = ias_kt;
            int idx = -1;
            float along = 0, across = 0;
            td.on_runway = on_runway_at(pe, pn, &idx, &along, &across);
            td.runway = idx;
            if (idx >= 0) {
                // measure from the threshold we landed past: which way are we going?
                float h = FL_RUNWAYS[idx].hdg * D2R;
                float dir = vn * cosf(h) + ve * sinf(h);
                td.along_m = dir >= 0 ? along : FL_RUNWAYS[idx].len - along;
                td.offset_m = across;
            }
            td.bounces = 0;
            last_td = td;
            bounce_count = 0;
        } else if (air_time > 0.4f && last_td.valid) last_td.bounces++;
        air_time = 0;
    }
    mains_prev = mains_now;
}
