// TinyDeck GPS: a compass without a magnetometer. The Cardputer ADV has a gyro, not a magnetic sensor, so
// north comes from elsewhere and the gyro keeps it while you turn:
//   - the GPS course, whenever you move (walking or driving: the deck facing the way you go),
//   - the sun: point the top of the deck at it (S),
//   - you: face north and say so (N).
// The gyro's turn is taken about gravity (the accelerometer), so the deck can be held at any angle, and
// its bias is learnt whenever the deck lies still. Plain C++: the Cardputer runs it, the PC can test it.
#pragma once
#include <math.h>
#include <stdint.h>

enum { HS_NONE, HS_GPS, HS_SUN, HS_NORTH };   // where north came from
static const char *const HS_NAME[4] = {"", "GPS course", "the sun", "you (N)"};

struct Compass {
    bool have;
    float heading;      // degrees clockwise from north, where the top of the deck points
    int src;            // HS_*
    uint32_t set_at;    // ms, when north was last set
    float turned;       // degrees turned by the gyro since then (its scale error grows with it)
    bool moving_gps;    // the GPS course is steering it now
    // the gyro
    bool up_ok, bias_ok;
    float up[3], alp[3], glp[3], bias[3];
    float still_s;
};

static inline float cmp_wrap(float d) { d = fmodf(d + 180, 360); return d < 0 ? d + 180 : d - 180; }
static inline float cmp_norm(float h) { h = fmodf(h, 360); return h < 0 ? h + 360 : h; }

// one IMU sample: a in g, g in degrees a second, dt in seconds
static inline void cmp_imu(Compass &c, const float a[3], const float g[3], float dt)
{
    if (!c.up_ok) {
        for (int i = 0; i < 3; i++) c.up[i] = c.alp[i] = a[i], c.glp[i] = g[i];
        c.up_ok = true;
        return;
    }
    float da = 0, dg = 0;
    for (int i = 0; i < 3; i++) {
        c.alp[i] += (a[i] - c.alp[i]) * 0.1f;
        c.glp[i] += (g[i] - c.glp[i]) * 0.1f;
        c.up[i] += (a[i] - c.up[i]) * 0.03f;
        da += (a[i] - c.alp[i]) * (a[i] - c.alp[i]);
        dg += (g[i] - c.glp[i]) * (g[i] - c.glp[i]);
    }
    // lying still: the gyro reads only its bias (steady, and once known, close to it: a smooth slow turn
    // on a table is steady too, and must not be learnt as bias)
    float db = 0;
    for (int i = 0; i < 3; i++) db += (c.glp[i] - c.bias[i]) * (c.glp[i] - c.bias[i]);
    bool still = da < 0.015f * 0.015f && dg < 0.8f * 0.8f && (!c.bias_ok || db < 1.5f * 1.5f);
    c.still_s = still ? c.still_s + dt : 0;
    if (c.still_s > 0.6f) {
        float k = c.bias_ok ? 0.02f : 1.0f;
        for (int i = 0; i < 3; i++) c.bias[i] += (c.glp[i] - c.bias[i]) * k;
        c.bias_ok = true;
    }
    float n = sqrtf(c.up[0] * c.up[0] + c.up[1] * c.up[1] + c.up[2] * c.up[2]);
    if (n < 0.5f || !c.bias_ok) return;
    // the turn about "up": counter-clockwise seen from above is positive, a compass counts the other way
    float yaw = 0;
    for (int i = 0; i < 3; i++) yaw += (g[i] - c.bias[i]) * c.up[i] / n;
    if (c.still_s > 0.3f) yaw = 0;   // resting: no creep
    if (!c.have) return;
    c.heading = cmp_norm(c.heading - yaw * dt);
    c.turned += fabsf(yaw * dt);
}

// north from somewhere (HS_SUN, HS_NORTH): the top of the deck points at az
static inline void cmp_set(Compass &c, float az, int src, uint32_t now)
{
    c.have = true;
    c.heading = cmp_norm(az);
    c.src = src;
    c.set_at = now;
    c.turned = 0;
}

// a GPS fix, once a second: moving steadily enough, its course is where the deck points
static inline void cmp_gps(Compass &c, bool have_speed, float kmh, float course, float hdop, bool imu, uint32_t now)
{
    c.moving_gps = have_speed && kmh > 4 && hdop < 5;
    if (!c.moving_gps) return;
    if (!c.have || !imu) cmp_set(c, course, HS_GPS, now);
    else {   // the gyro has the quick turns, the course the long run
        c.heading = cmp_norm(c.heading + cmp_wrap(course - c.heading) * 0.35f);
        c.src = HS_GPS;
        c.set_at = now;
        c.turned = 0;
    }
}

// about how far off it may be, degrees
static inline int cmp_error(const Compass &c, uint32_t now)
{
    if (!c.have) return 180;
    float age_min = (now - c.set_at) / 60000.0f;
    float e = (c.src == HS_GPS ? 8 : 5) + age_min * 1.5f + c.turned * 0.02f;
    return e > 90 ? 90 : (int)lroundf(e);
}

// a direction seen from the deck: "ahead", "right", "behind left"...
static inline const char *cmp_rel(float target, float heading)
{
    float r = cmp_wrap(target - heading), a = fabsf(r);
    if (a < 15) return "ahead";
    if (a > 165) return "behind";
    if (a < 60) return r > 0 ? "ahead right" : "ahead left";
    if (a < 120) return r > 0 ? "right" : "left";
    return r > 0 ? "behind right" : "behind left";
}
