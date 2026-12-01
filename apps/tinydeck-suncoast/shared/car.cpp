#include "car.h"
#include "city.h"
#include <string.h>
#include <initializer_list>

namespace phys {
Obstacle g_obst[MAX_OBST];
int g_nobst;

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

// the ground under a point: height, normal, surface. The city is flat: streets, sidewalks and lots at
// 0, the water below its seawalls.
void ground_at(float x, float z, float *h, V3 *n, uint8_t *surf)
{
    float rd;
    uint8_t m = city::mat_at(x, z, &rd);
    *n = V3(0, 1, 0);
    *h = m == city::M_WATER ? city::WATER_Y : 0;
    switch (m) {
        case city::M_GRASS: *surf = SF_GRASS; break;
        case city::M_SAND: *surf = SF_SAND; break;
        case city::M_WATER: *surf = SF_SAND; break;
        default: *surf = SF_TARMAC; break;
    }
}
inline float ground_h(float x, float z) { return city::height_at(x, z); }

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
        for (float dz : {-1.22f, 1.28f}) g += ground_h(x + rot.r.x * dx + rot.f.x * dz, z + rot.r.z * dx + rot.f.z * dz) * 0.25f;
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
    damage = hit = scrape = 0;
    hit_id = -1;
    hit_imp = 0;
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
    float te = engine_torque(rpm) * power * thr * (0.62f + 0.38f * boost) * (1 - damage * 0.25f);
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
            drive = engine_torque(rpm) * power * thr * (0.62f + 0.38f * boost) * ratio * 0.9f;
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
        float dist = (hp.y - g) / upy;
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
        float sa = atan2f(vy, vxn);
        float sy = tanf(sa) / peak;
        float fxa = 0, fya = 0;
        for (int k = 0; k < SUB; k++) {
            float kappa = (wh.omega * WHEEL_R - vx) / vxn;
            float sx = kappa / (peak * 0.75f);
            float s = sqrtf(sx * sx + sy * sy);
            // how much grip there is comes from the total slip; which way it points leans toward the side
            // when the wheel spins or locks, so a spinning tyre on gravel still holds a line (and drifts)
            float sxd = sx / (1 + 0.45f * fabsf(sx));
            float sd = sqrtf(sxd * sxd + sy * sy);
            float f = sd > 1e-4f ? mu * load * grip_curve(s, sf.falloff) / sd : 0;
            fx = f * sxd;
            fy = -f * sy;
            float td = tq_drive;
            // traction control trims the drive when the tyre spins past its best slip
            if (in.tcs && sx > 0.9f && td > 0) td *= fmaxf(0, 1 - (sx - 0.9f) * 1.5f);
            float dw = (td - fx * WHEEL_R) / IW * sdt;
            wh.omega += dw;
            // brakes: they can stop the wheel but never turn it backwards. ABS lets go of the foot brake
            // (not the handbrake) when the tyre slides past its best slip
            float bt = foot_tq;
            if (in.abs && sx < -0.95f && vx > 2) bt *= 0.1f;
            float db = (bt + hand_tq) / IW * sdt;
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
        float g = ground_h(p.x, p.z);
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
    // ---- buildings, palms, other cars, people: the body as circles along its length
    hit *= expf(-dt * 5);
    float cr = hw + 0.02f;
    for (int k = 0; k < g_nobst; k++) {
        const Obstacle &o = g_obst[k];
        for (float off : {hl - cr, 0.0f, -(hl - cr)}) {
            V3 c = pos + rot.f * off;
            if (c.y - 0.5f > o.top) continue;
            float nx, nz, pen;
            if (o.box) {
                // the nearest point of the box
                float qx = c.x < o.x0 ? o.x0 : c.x > o.x1 ? o.x1 : c.x;
                float qz = c.z < o.z0 ? o.z0 : c.z > o.z1 ? o.z1 : c.z;
                float dx = c.x - qx, dz = c.z - qz, d2 = dx * dx + dz * dz;
                if (d2 >= cr * cr) continue;
                if (d2 > 1e-8f) { float d = sqrtf(d2); nx = dx / d; nz = dz / d; pen = cr - d; }
                else {
                    // the centre is inside: out the nearest side
                    float l = c.x - o.x0, r = o.x1 - c.x, b = c.z - o.z0, t = o.z1 - c.z, m = fminf(fminf(l, r), fminf(b, t));
                    nx = m == l ? -1 : m == r ? 1 : 0; nz = m == b ? -1 : m == t ? 1 : 0;
                    if (nx && nz) nz = 0;
                    pen = m + cr;
                }
            } else {
                float dx = c.x - o.x, dz = c.z - o.z, rr = cr + o.r, d2 = dx * dx + dz * dz;
                if (d2 >= rr * rr) continue;
                float d = sqrtf(d2) + 1e-4f;
                nx = dx / d; nz = dz / d; pen = rr - d;
            }
            V3 nrm(nx, 0, nz);
            V3 cp = c - nrm * cr;
            V3 r = cp - pos;
            V3 vp = vel + cross(angv, r);
            float vn = dot(vp, nrm);
            // something soft (a person) barely slows the car: the game knocks them over
            bool soft = o.id >= 1000;
            if (!soft) pos += nrm * pen;
            if (vn < 0) {
                if (o.id >= 0 && -vn > hit_imp) { hit_id = o.id; hit_imp = -vn; hit_nx = nx; hit_nz = nz; }
                if (soft) { vel = vel * 0.995f; continue; }
                float e = 0.2f;
                // another car takes half the blow (it is about as heavy)
                float share = o.id >= 0 ? 0.5f : 1.0f;
                float j = -(1 + e) * vn * M * 0.55f * share;
                V3 J = nrm * j;
                vel += J * (1 / M);
                angv += apply_inv_inertia(rot, cross(r, J)) * 0.6f;
                V3 vt = vp - nrm * vn;
                vel -= vt * 0.2f;
                float sev = -vn;
                if (sev > 3.5f) damage = fminf(1, damage + (sev - 3.5f) * 0.01f);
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

}  // namespace phys
