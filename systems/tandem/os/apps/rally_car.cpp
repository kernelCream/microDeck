// Rally's car (rally/car.h).
#include "rally/fast.h"
#include "rally/car.h"
#include "rally/stage.h"
#include <string.h>
#include <initializer_list>

namespace rally {

// friction, peak slip (rad), how much grip is lost past the peak, rolling resistance, deep-surface drag, bumps (m)
// Loose surfaces peak late and keep their grip in a slide: that is what makes gravel drifts controllable.
const Surf SURFS[SF_COUNT] = {
    {0.78f, 0.20f, 0.05f, 0.022f, 0.00f, 0.012f},   // gravel
    {1.08f, 0.11f, 0.22f, 0.012f, 0.00f, 0.003f},   // tarmac
    {0.52f, 0.17f, 0.08f, 0.020f, 0.00f, 0.008f},   // snow (packed, on the road)
    {0.70f, 0.22f, 0.06f, 0.040f, 0.05f, 0.022f},   // dirt verge
    {0.58f, 0.20f, 0.12f, 0.060f, 0.10f, 0.028f},   // grass
    {0.55f, 0.26f, 0.04f, 0.090f, 0.22f, 0.020f},   // sand
    {0.85f, 0.15f, 0.15f, 0.030f, 0.00f, 0.040f},   // rock
    {0.22f, 0.10f, 0.25f, 0.010f, 0.00f, 0.003f},   // ice
};
const float GEAR_RATIO[GEARS + 1] = {3.20f, 3.30f, 2.20f, 1.65f, 1.30f, 1.06f, 0.88f};

namespace {
constexpr float M = 1250, G = 9.81f;
constexpr float IX = 1700, IY = 1900, IZ = 480;   // about the body axes: x right (pitch), y up (yaw), z forward (roll)
constexpr float REST = 0.34f, TRAVEL = 0.27f;
constexpr float K = 42000, C = 3800, ARB_F = 16000, ARB_R = 11000;
constexpr float IW = 1.1f;
constexpr float MAX_STEER = 0.56f;   // 32 degrees of lock
constexpr float CDA = 0.72f, RHO = 1.2f;

float engine_torque(float rpm)
{
    // a 2.0 litre turbo four: 420 Nm from 3500 to 5500, 300 kW
    float r = rpm / 1000;
    if (r < 1) return 120;
    if (r < 3.5f) return 120 + (r - 1) / 2.5f * 300;
    if (r < 5.5f) return 420;
    if (r < 7.5f) return 420 - (r - 5.5f) * 48;
    return 300;
}

// The land where the car is, every half metre, kept while it's near: four wheels and the body ask for it 500 times a second,
// and each answer would be a search for the road and three layers of noise.
constexpr int PN = 16;               // points across: 8 m
constexpr float PER_M = 2;
struct Spot { int16_t x, z; float h, d; };   // height; distance from the road's centre
Spot g_spot[PN * PN];
void forget_ground() { for (auto &s : g_spot) s.x = INT16_MIN; }
inline const Spot &spot(int x, int z)
{
    Spot &s = g_spot[(z & (PN - 1)) * PN + (x & (PN - 1))];
    if (s.x != x || s.z != z) s.x = (int16_t)x, s.z = (int16_t)z, s.h = g_stage.ground((float)x / PER_M, (float)z / PER_M, &s.d);
    return s;
}
struct At { int x, z; float u, v; };
inline At at_of(float x, float z)
{
    x *= PER_M, z *= PER_M;
    int i = (int)x, k = (int)z;
    i -= x < (float)i, k -= z < (float)k;
    return {i, k, x - (float)i, z - (float)k};
}
inline float across(float a, float b, float c, float d, float u, float v) { a += (b - a) * u, c += (d - c) * u; return a + (c - a) * v; }
float land_at(float x, float z)
{
    if (g_stage.test_surface >= 0) return 0;
    const At a = at_of(x, z);
    return across(spot(a.x, a.z).h, spot(a.x + 1, a.z).h, spot(a.x, a.z + 1).h, spot(a.x + 1, a.z + 1).h, a.u, a.v);
}

// the ground under a point: height, normal, surface
void ground_at(float x, float z, float *h, V3 *n, uint8_t *surf)
{
    const Stage &st = g_stage;
    if (st.test_surface >= 0) { *h = 0; *n = V3(0, 1, 0); *surf = (uint8_t)st.test_surface; return; }
    const At a = at_of(x, z);
    const Spot &s00 = spot(a.x, a.z), &s10 = spot(a.x + 1, a.z), &s01 = spot(a.x, a.z + 1), &s11 = spot(a.x + 1, a.z + 1);
    float g = across(s00.h, s10.h, s01.h, s11.h, a.u, a.v);
    // the slope from here to half a metre on, each way
    const float gx = across(s10.h, spot(a.x + 2, a.z).h, s11.h, spot(a.x + 2, a.z + 1).h, a.u, a.v), gz = across(s01.h, s11.h, spot(a.x, a.z + 2).h, spot(a.x + 1, a.z + 2).h, a.u, a.v);
    *n = norm(V3(-(gx - g) * PER_M, 1, -(gz - g) * PER_M));
    const float d = across(s00.d, s10.d, s01.d, s11.d, a.u, a.v);
    uint8_t s;
    if (d < st.half_w) s = st.theme == TH_TARMAC ? SF_TARMAC : st.theme == TH_SNOW ? SF_SNOW : SF_GRAVEL;
    else if (d < st.half_w + 2.2f) s = st.theme == TH_SNOW ? SF_SNOW : st.theme == TH_DESERT ? SF_SAND : SF_DIRT;
    else {
        float slope = root(n->x * n->x + n->z * n->z) * inv(n->y);
        if (slope > 0.75f) s = SF_ROCK;
        else s = st.theme == TH_SNOW ? SF_SNOW : st.theme == TH_DESERT ? SF_SAND : SF_GRASS;
    }
    // the road's texture: washboard and stones (none on tarmac)
    float b = SURFS[s].bump;
    if (b > 0) g += b * (stage_noise(x * 0.45f, z * 0.45f) - 0.5f) * 2;   // undulations a couple of metres long
    *h = g;
    *surf = s;
}

// the tyre curve: grip against normalised slip (1 = the peak)
inline float grip_curve(float s, float falloff)
{
    if (s <= 1) return s * (2 - s);
    return 1 - falloff * (1 - expf(-(s - 1) * 1.3f));
}

V3 apply_inv_inertia(const M3 &R, const V3 &t)
{
    V3 b = R.to_body(t);
    return R.to_world(V3(b.x / IX, b.y / IY, b.z / IZ));
}

// objects near the car, refreshed now and then
struct Near { float x, z, r, top; uint8_t kind; int cx, cz; };
Near g_near[48];
int g_nnear = 0;
float g_near_t = 0;
int g_broken[24][2];
int g_nbroken = 0;

void refresh_near(const V3 &p)
{
    g_nnear = 0;
    int cx0 = ifloor(p.x / OBJ_CELL), cz0 = ifloor(p.z / OBJ_CELL);
    for (int cz = cz0 - 2; cz <= cz0 + 2; cz++)
        for (int cx = cx0 - 2; cx <= cx0 + 2; cx++) {
            Obj o[2];
            int k = g_stage.objects(cx, cz, o);
            for (int i = 0; i < k && g_nnear < 48; i++) {
                if (o[i].r <= 0) continue;
                bool broken = false;
                for (int b = 0; b < g_nbroken; b++)
                    if (g_broken[b][0] == cx && g_broken[b][1] == cz) broken = true;
                if (broken) continue;
                g_near[g_nnear++] = {o[i].x, o[i].z, o[i].r, o[i].y + o[i].size, o[i].kind, cx, cz};
            }
        }
}
}  // namespace

float Car::heading_deg() const
{
    float h = atan2f(rot.f.x, rot.f.z) * 57.29578f;
    return h < 0 ? h + 360 : h;
}
float Car::pitch_deg() const { return asinf(fmaxf(-1, fminf(1, rot.f.y))) * 57.29578f; }
float Car::roll_deg() const { return asinf(fmaxf(-1, fminf(1, -rot.r.y))) * 57.29578f; }

void Car::place(float x, float z, float heading)
{
    float hr = heading * 0.0174533f;
    rot.f = V3(sinf(hr), 0, cosf(hr));
    rot.u = V3(0, 1, 0);
    rot.orthonormalize();
    float g = 0;
    for (float dx : {-0.78f, 0.78f})
        for (float dz : {-1.22f, 1.28f}) g += g_stage.ground(x + rot.r.x * dx + rot.f.x * dz, z + rot.r.z * dx + rot.f.z * dz) * 0.25f;
    // the height where the springs carry the car's weight
    const float static_comp = M * G / 4 / K;
    pos = V3(x, g + WHEEL_R + REST - static_comp + 0.15f, z);
    vel = angv = V3();
    static const V3 HP[4] = {V3(-0.78f, -0.15f, 1.28f), V3(0.78f, -0.15f, 1.28f), V3(-0.78f, -0.15f, -1.22f), V3(0.78f, -0.15f, -1.22f)};
    for (int i = 0; i < 4; i++) {
        w[i] = Wheel();
        w[i].hp = HP[i];
        w[i].comp = static_comp;
    }
    rpm = IDLE;
    gear = 1;
    boost = 0;
    steer = 0;
    airtime = 0;
    stuck_time = 0;
    upside_down = false;
    g_nnear = 0;
    g_near_t = 0;
    g_nbroken = 0;
    forget_ground();   // it may be another stage
}

void Car::step(float dt, Input &in)
{
    const float steer_rad = in.steer * MAX_STEER;
    w[0].steer = w[1].steer = steer_rad;
    // Ackermann: the inside wheel turns a little more
    if (steer_rad > 0) w[1].steer *= 1.08f;
    else w[0].steer *= 1.08f;
    steer = in.steer;

    V3 F(0, -M * G, 0), T;
    // ---- gearbox
    if (in.neutral) gear = 0;
    if (shift_timer > 0) shift_timer -= dt;
    if (in.shift && shift_timer <= 0) {
        int ng = gear + in.shift;
        if (ng >= -1 && ng <= GEARS) { gear = ng; shift_timer = 0.12f; }
        in.shift = 0;
    }
    float fwd_speed = dot(vel, rot.f);
    speed = fwd_speed;
    if (!in.manual && shift_timer <= 0) {
        // automatic: shifts on the road speed (not the revs of spinning wheels), and selects reverse
        // when you hold the brake standing still
        float vw = fabsf(fwd_speed) / WHEEL_R;   // the wheel speed the road says
        auto rpm_in = [&](int g) { return vw * GEAR_RATIO[g] * FINAL_DRIVE * 9.5493f; };
        if (gear >= 1 && gear < GEARS && rpm_in(gear) > 7000) { gear++; shift_timer = 0.12f; }
        else if (gear > 1 && rpm_in(gear - 1) < (in.throttle > 0.5f ? 6200 : 4500)) { gear--; shift_timer = 0.10f; }
        if (gear >= 1 && fabsf(fwd_speed) < 0.8f && in.brake > 0.5f && in.throttle < 0.1f) { gear = -1; shift_timer = 0.2f; }
        if (gear == -1 && in.throttle > 0.5f && fabsf(fwd_speed) < 1.0f) { gear = 1; shift_timer = 0.2f; }
        if (gear == 0 && !in.neutral) gear = 1;
    }
    // in reverse the pedals swap: the brake key drives backwards
    float thr = in.throttle, brk = in.brake;
    if (gear == -1 && !in.manual) { thr = in.brake; brk = in.throttle; }

    // ---- engine and clutch
    float ratio = gear == 0 ? 0 : (gear < 0 ? -GEAR_RATIO[0] : GEAR_RATIO[gear]) * FINAL_DRIVE;
    float wavg = (w[0].omega + w[1].omega + w[2].omega + w[3].omega) * 0.25f;
    float rpm_w = fabsf(wavg * ratio) * 9.5493f;
    // turbo: spools above 2800 rpm on throttle
    float spool = (thr > 0.3f && rpm > 2800) ? 1.0f : 0.0f;
    boost += (spool - boost) * dt * (spool > boost ? 2.2f : 5.0f);
    bool limiter = rpm >= REDLINE;
    float te = engine_torque(rpm) * thr * (0.62f + 0.38f * boost) * (1 - damage * 0.25f);
    if (limiter || shift_timer > 0) te = 0;
    te -= (1 - thr) * (30 + rpm * 0.006f);   // engine braking
    if (thr < 0.1f && rpm > 4500 && boost > 0.5f) antilag = 1;
    antilag *= expf(-dt * 4);
    float drive = 0;   // torque at the wheels (all four)
    if (gear != 0 && shift_timer <= 0) {
        float launch = 1800 + 3200 * thr;
        // the clutch only slips to pull away (first or reverse); above that it is engaged
        if (rpm_w < launch && thr > 0.05f && (gear == 1 || gear == -1)) {
            // the clutch slips: the engine sits at its launch revs, the wheels get its torque
            rpm += (launch - rpm) * fminf(1, dt * 12);
            drive = engine_torque(rpm) * thr * (0.62f + 0.38f * boost) * ratio * 0.9f;
        } else {
            rpm = fmaxf(rpm_w, IDLE);
            drive = te * ratio * 0.9f;
        }
    } else {
        float target = IDLE + thr * (REDLINE - IDLE);
        rpm += (target - rpm) * fminf(1, dt * 6);
        if (limiter) rpm = REDLINE - 200;
    }
    if (rpm > REDLINE + 150) rpm = REDLINE + 150;

    // ---- wheels: suspension, tyres
    bool any = false;
    int ncontact = 0;
    float axle_avg_f = (w[0].omega + w[1].omega) * 0.5f, axle_avg_r = (w[2].omega + w[3].omega) * 0.5f;
    float hb = in.handbrake;
    V3 normals[4];
    for (int i = 0; i < 4; i++) {
        Wheel &wh = w[i];
        V3 hp = pos + rot.to_world(wh.hp);
        float g;
        V3 &n = normals[i];
        ground_at(hp.x, hp.z, &g, &n, &wh.surf);
        float upy = fmaxf(rot.u.y, 0.25f);
        float dist = (hp.y - g) * inv(upy);
        float comp = REST - (dist - WHEEL_R);
        float prev = wh.comp;
        if (comp <= 0 || rot.u.y < 0.2f) {
            wh.contact = false;
            wh.comp = 0;
            wh.comp_v = 0;
            wh.load = 0;
            wh.skid *= 0.9f;
            // a free wheel slows down (bearing drag) and still takes drive torque
            float tq = (i < 2 ? 0.45f : 0.55f) * 0.5f * drive;
            wh.omega += (tq / IW - wh.omega * 0.4f) * dt;
            if (brk > 0 || (i >= 2 && hb > 0)) wh.omega *= 0.8f;
            wh.spin += wh.omega * dt;
            continue;
        }
        any = true;
        ncontact++;
        wh.contact = true;
        wh.comp = comp;
        // the tyre's own give smooths what the damper feels
        wh.comp_v += ((comp - prev) / dt - wh.comp_v) * 0.35f;
        float fs = K * fminf(comp, TRAVEL) + C * wh.comp_v;
        if (comp > TRAVEL) fs += K * 25 * (comp - TRAVEL);   // the bump stop
        wh.load = fminf(fmaxf(fs, 0), 60000);
        wh.contact_pt = hp - rot.u * dist;
        wh.contact_pt.y = g;
    }
    // anti-roll bars move load from the outside to the inside wheel
    float arb_f = ARB_F * (w[0].comp - w[1].comp), arb_r = ARB_R * (w[2].comp - w[3].comp);
    if (w[0].contact) w[0].load = fmaxf(0, w[0].load + arb_f);
    if (w[1].contact) w[1].load = fmaxf(0, w[1].load - arb_f);
    if (w[2].contact) w[2].load = fmaxf(0, w[2].load + arb_r);
    if (w[3].contact) w[3].load = fmaxf(0, w[3].load - arb_r);

    float deep_drag = 0;
    for (int i = 0; i < 4; i++) {
        Wheel &wh = w[i];
        if (!wh.contact) continue;
        const Surf &sf = SURFS[wh.surf];
        const V3 &n = normals[i];
        V3 r = wh.contact_pt - pos;
        V3 vc = vel + cross(angv, r);
        V3 fw = rot.f * cosf(wh.steer) + rot.r * sinf(wh.steer);
        V3 fwd = norm(fw - n * dot(fw, n));
        V3 side = cross(n, fwd);
        float vx = dot(vc, fwd), vy = dot(vc, side);
        float load = wh.load;
        float mu = sf.mu * (1 - damage * 0.12f);
        float peak = sf.peak;
        float tq_drive = (i < 2 ? 0.45f : 0.55f) * 0.5f * drive;
        // the limited-slip couplings keep the wheels of an axle (and the axles) together
        float axle = i < 2 ? axle_avg_f : axle_avg_r;
        tq_drive -= 35 * (wh.omega - axle) + 20 * (axle - wavg);
        float foot_tq = brk * (i < 2 ? 1900.0f : 1250.0f);
        float hand_tq = i >= 2 ? hb * 3800 : 0;
        // the wheel's spin is stiff against the road: integrate it in small steps
        float fx = 0, fy = 0;
        const int SUB = 8;
        float sdt = dt / SUB;
        float vxn = fmaxf(fabsf(vx), 1.5f);
        const float per_v = inv(vxn), per_peak = inv(peak * 0.75f), per_iw = sdt / IW;
        float sa = atan2f(vy, vxn);
        float sy = vy * per_v * inv(peak);   // the tangent of the slip angle
        float fxa = 0, fya = 0;
        for (int k = 0; k < SUB; k++) {
            float kappa = (wh.omega * WHEEL_R - vx) * per_v;
            float sx = kappa * per_peak;
            float s = root(sx * sx + sy * sy);
            // how much grip there is comes from the total slip; which way it points leans toward the side
            // when the wheel spins or locks, so a spinning tyre on gravel still holds a line (and drifts)
            float sxd = sx * inv(1 + 0.45f * fabsf(sx));
            float sd = root(sxd * sxd + sy * sy);
            float f = sd > 1e-4f ? mu * load * grip_curve(s, sf.falloff) * inv(sd) : 0;
            fx = f * sxd;
            fy = -f * sy;
            float td = tq_drive;
            // traction control trims the drive when the tyre spins past its best slip
            if (in.tcs && sx > 0.9f && td > 0) td *= fmaxf(0, 1 - (sx - 0.9f) * 1.5f);
            float dw = (td - fx * WHEEL_R) * per_iw;
            wh.omega += dw;
            // brakes: they can stop the wheel but never turn it backwards. ABS lets go of the foot brake
            // (not the handbrake) when the tyre slides past its best slip
            float bt = foot_tq;
            if (in.abs && sx < -0.95f && vx > 2) bt *= 0.1f;
            float db = (bt + hand_tq) * per_iw;
            if (fabsf(wh.omega) <= db) wh.omega = 0;
            else wh.omega -= wh.omega > 0 ? db : -db;
            fxa += fx, fya += fy;
            wh.slip_ratio = kappa;
        }
        fx = fxa / SUB, fy = fya / SUB;
        wh.slip_angle = sa;
        // rolling resistance, and the drag of soft ground
        fx -= sf.roll * load * (vx > 0 ? 1 : -1) * fminf(1, fabsf(vx));
        deep_drag += sf.drag * load / (M * G) * 0.25f;
        float slide = fabsf(wh.slip_ratio) * 3 + fabsf(sa) * 2.5f;
        wh.skid += (fminf(1, slide * fminf(1, fabsf(vx) * 0.3f + fabsf(vy) * 0.3f)) - wh.skid) * fminf(1, dt * 15);
        wh.spin += wh.omega * dt;
        V3 ft = fwd * fx + side * fy + rot.u * wh.load;
        F += ft;
        T += cross(r, ft);
    }
    // ---- the body: aero, soft-ground drag
    float v = len(vel);
    if (v > 0.01f) {
        F -= vel * (0.5f * RHO * CDA * v);
        F -= vel * (deep_drag * M * 0.9f);
    }
    F -= rot.u * (0.5f * RHO * 0.25f * v * v);   // a little downforce
    // the body against the ground (rollovers, high-centring, scraping)
    static const V3 BODY[8] = {V3(-0.88f, -0.05f, 2.05f), V3(0.88f, -0.05f, 2.05f), V3(-0.88f, -0.05f, -2.0f), V3(0.88f, -0.05f, -2.0f),
                               V3(-0.75f, 0.95f, 0.9f), V3(0.75f, 0.95f, 0.9f), V3(-0.75f, 0.95f, -1.0f), V3(0.75f, 0.95f, -1.0f)};
    scrape *= expf(-dt * 6);
    for (auto &bp : BODY) {
        V3 p = pos + rot.to_world(bp);
        float g = land_at(p.x, p.z);
        if (p.y >= g) continue;
        float pen = g - p.y;
        V3 r = p - pos;
        V3 vp = vel + cross(angv, r);
        float nf = fminf(fmaxf(0, 120000 * pen - 9000 * vp.y), 80000);
        V3 tang(vp.x, 0, vp.z);
        float tl = len(tang);
        V3 fr = tl > 0.01f ? tang * (-0.55f * nf / tl) : V3();
        V3 f = V3(0, nf, 0) + fr;
        F += f;
        T += cross(r, f);
        scrape = fmaxf(scrape, fminf(1, tl * 0.15f));
    }
    // ---- trees, rocks and poles
    g_near_t -= dt;
    if (g_near_t <= 0) { refresh_near(pos); g_near_t = 0.15f; }
    hit *= expf(-dt * 5);
    for (int k = 0; k < g_nnear; k++) {
        Near &o = g_near[k];
        for (float off : {1.45f, 0.0f, -1.40f}) {
            V3 c = pos + rot.f * off;
            float dx = c.x - o.x, dz = c.z - o.z;
            float rr = 0.92f + o.r;
            float d2 = dx * dx + dz * dz;
            if (d2 >= rr * rr || c.y > o.top) continue;
            float d = sqrtf(d2) + 1e-4f;
            V3 nrm(dx / d, 0, dz / d);
            V3 cp = c - nrm * 0.92f;
            V3 r = cp - pos;
            V3 vp = vel + cross(angv, r);
            float vn = dot(vp, nrm);
            if (o.kind == OB_POLE) {
                // marker poles snap
                if (vn < -1 && g_nbroken < 24) { g_broken[g_nbroken][0] = o.cx; g_broken[g_nbroken][1] = o.cz; g_nbroken++; }
                vel = vel * 0.985f;
                hit = fmaxf(hit, 0.25f);
                o.r = 0;
                break;
            }
            pos += nrm * (rr - d);
            if (vn < 0) {
                float e = 0.25f;
                float j = -(1 + e) * vn * M * 0.55f;
                V3 J = nrm * j;
                vel += J * (1 / M);
                angv += apply_inv_inertia(rot, cross(r, J)) * 0.6f;
                // friction along the obstacle
                V3 vt = vp - nrm * vn;
                vel -= vt * 0.25f;
                float sev = -vn;
                if (sev > 2.5f) damage = fminf(1, damage + (sev - 2.5f) * 0.012f);
                hit = fmaxf(hit, fminf(1, sev / 12));
            }
        }
    }
    // ---- integrate (with sanity limits: nothing on a stage may fling the car)
    vel += F * (dt / M);
    float vl = len(vel);
    if (vl > 90) vel = vel * (90 / vl);
    float al = len(angv);
    if (al > 12) angv = angv * (12 / al);
    pos += vel * dt;
    V3 alpha = apply_inv_inertia(rot, T);
    angv += alpha * dt;
    angv = angv * (1 - 0.15f * dt);
    rot.r += cross(angv, rot.r) * dt;
    rot.u += cross(angv, rot.u) * dt;
    rot.f += cross(angv, rot.f) * dt;
    rot.orthonormalize();
    airtime = any ? 0 : airtime + dt;
    upside_down = rot.u.y < 0.1f;
    // drift angle: where the car points against where it goes
    V3 hv(vel.x, 0, vel.z);
    float hs = len(hv);
    if (hs > 3) {
        V3 hf = norm(V3(rot.f.x, 0, rot.f.z));
        float c = dot(hf, hv) / hs;
        float s = (hf.z * hv.x - hf.x * hv.z) / hs;   // + when the car moves to the right of where it points
        drift_angle = atan2f(s, c) * 57.29578f;
    } else drift_angle = 0;
    // stuck (on its roof, or not moving with the wheels off the ground)
    if (upside_down || (ncontact < 2 && hs < 0.5f)) stuck_time += dt;
    else stuck_time = 0;
}
}  // namespace rally
