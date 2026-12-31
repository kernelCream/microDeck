// The rally car: a rigid body on four suspended wheels, with slip-based tyres, a turbo engine, a six-speed gearbox and
// four-wheel drive. Stepped 500 times a second.
#pragma once
#include <stdint.h>
#include <math.h>
#include "fast.h"

namespace rally {

struct V3 {
    float x = 0, y = 0, z = 0;
    V3() {}
    V3(float a, float b, float c) : x(a), y(b), z(c) {}
    V3 operator+(const V3 &o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(const V3 &o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float k) const { return {x * k, y * k, z * k}; }
    V3 &operator+=(const V3 &o) { x += o.x, y += o.y, z += o.z; return *this; }
    V3 &operator-=(const V3 &o) { x -= o.x, y -= o.y, z -= o.z; return *this; }
};
inline float dot(const V3 &a, const V3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(const V3 &a, const V3 &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float len(const V3 &a) { return root(dot(a, a)); }
inline V3 norm(const V3 &a) { const float l2 = dot(a, a); return l2 > 1e-18f ? a * inv_root(l2) : V3(0, 1, 0); }

// A rotation: body axes in world coordinates (x right, y up, z forward).
struct M3 {
    V3 r, u, f;
    V3 to_world(const V3 &b) const { return r * b.x + u * b.y + f * b.z; }
    V3 to_body(const V3 &w) const { return {dot(w, r), dot(w, u), dot(w, f)}; }
    void orthonormalize()
    {
        f = norm(f);
        r = norm(cross(u, f));
        u = cross(f, r);
    }
};

struct Input {
    float throttle = 0, brake = 0, steer = 0, handbrake = 0;   // 0..1 (steer -1 left .. +1 right)
    int shift = 0;            // +1 up, -1 down (manual gearbox), for one tick
    bool manual = false;
    bool abs = true, tcs = true;
    bool neutral = false;     // held in neutral (the start line: the engine revs freely)   // assists: anti-lock brakes, traction control (cut wheelspin)
    bool reset = false;       // put the car back on the road
};

struct Wheel {
    V3 hp;                    // hardpoint, body frame
    float comp = 0, comp_v = 0;
    float load = 0;           // N
    float omega = 0;          // rad/s
    float spin = 0;           // rad (for drawing)
    float steer = 0;          // rad
    float slip_ratio = 0, slip_angle = 0;
    float skid = 0;           // 0..1: how hard the tyre is sliding (sound, dust)
    uint8_t surf = 0;
    bool contact = false;
    V3 contact_pt;            // world
};

struct Surf { float mu, peak, falloff, roll, drag, bump; };   // friction, slip at the peak, beyond it, rolling resistance, deep-surface drag, bumpiness (m)
extern const Surf SURFS[];

struct Car {
    // ---- state
    V3 pos, vel, angv;        // CG (world m, m/s); angular velocity (world, rad/s)
    M3 rot;
    Wheel w[4];               // FL FR RL RR
    float rpm = 900, boost = 0;
    int gear = 1;             // -1 reverse, 0 neutral, 1..6
    float shift_timer = 0;    // gear change in progress (s)
    float steer = 0;          // smoothed steering -1..1
    float damage = 0;         // 0..1
    float airtime = 0;
    float hit = 0;            // the last impact's strength (for sound/shake), decays
    float scrape = 0;         // the body on the ground
    float antilag = 0;        // backfire pops after lifting at high rpm
    bool upside_down = false;
    float stuck_time = 0;
    float speed = 0;          // m/s along the car
    float drift_angle = 0;    // deg, the angle between where the car points and where it goes
    // ---- the stage it drives on (set by the game)
    float ground_eps = 0;

    void place(float x, float z, float heading_deg);   // on the ground, standing still
    void step(float dt, Input &in);
    float kmh() const { return speed * 3.6f; }
    float heading_deg() const;
    float pitch_deg() const;
    float roll_deg() const;
};

constexpr float WHEEL_R = 0.31f;
constexpr int GEARS = 6;
extern const float GEAR_RATIO[GEARS + 1];   // [0] = reverse
constexpr float FINAL_DRIVE = 4.1f, REDLINE = 7400, IDLE = 900;
}  // namespace rally
