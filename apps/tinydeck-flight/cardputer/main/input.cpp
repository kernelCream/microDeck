// The pilot's hands, every 4 ms. Held keys move the yoke smoothly (it springs back to center when
// you let go, like a real one with no trim); the throttle and flaps move in steps; tilt control
// reads the motion sensor relative to how you held the Cardputer when you switched it on.
#include "input.h"
#include "kbd.h"
#include "sim.h"
#include "imu.h"
#include <math.h>

namespace input {
namespace {

float s_elev, s_ail, s_rud;
float s_n_ax, s_n_ay, s_n_az;
bool s_neutral;
float s_tilt_e, s_tilt_a;

inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

float approach(float v, float target, float up, float down, float dt)
{
    float rate = (fabsf(target) > fabsf(v) && (target * v >= 0)) ? up : down;
    float d = target - v;
    float step = rate * dt;
    return fabsf(d) < step ? target : v + (d > 0 ? step : -step);
}

}  // namespace

void center_tilt() { s_neutral = false; }
float tilt_elev() { return s_tilt_e; }
float tilt_ail() { return s_tilt_a; }

void update(float dt)
{
    using namespace kbd;
    uint64_t h = held();
    Controls &c = sim::C;
    bool fn = is_held(h, K_FN);
    bool fine = is_held(h, K_SHIFT);
    float auth = fine ? 0.4f : 1.0f;
    // yoke: up = push (nose down), down = pull, like every flight sim
    float te = 0, ta = 0, tr = 0;
    if (!fn) {
        if (is_held(h, K_SEMI) || is_held(h, K_E)) te -= auth;
        if (is_held(h, K_DOT) || is_held(h, K_S)) te += auth;
        if (is_held(h, K_COMMA) || is_held(h, K_A)) ta -= auth;
        if (is_held(h, K_SLASH) || is_held(h, K_D)) ta += auth;
        if (is_held(h, K_Z)) tr -= 1;
        if (is_held(h, K_X)) tr += 1;
    }
    s_elev = approach(s_elev, te, 2.2f, 4.0f, dt);
    s_ail = approach(s_ail, ta, 3.0f, 5.0f, dt);
    s_rud = approach(s_rud, tr, 3.0f, 5.0f, dt);
    // tilt: the angle of the Cardputer from where it was held at the start
    s_tilt_e = s_tilt_a = 0;
    float ax, ay, az;
    if (sim::S.tilt && imu::read(&ax, &ay, &az)) {
        if (!s_neutral) { s_n_ax = ax; s_n_ay = ay; s_n_az = az; s_neutral = true; }
        float roll = atan2f(ax, az) - atan2f(s_n_ax, s_n_az);
        float pitch = atan2f(ay, az) - atan2f(s_n_ay, s_n_az);
        auto shape = [](float a) {   // +-28 degrees of tilt = full deflection, a small dead zone, soft in the middle
            float v = a / (28 * 3.14159f / 180);
            float d = 0.06f;
            v = fabsf(v) < d ? 0 : (v > 0 ? v - d : v + d) / (1 - d);
            v = clampf(v, -1, 1);
            return v * (0.4f + 0.6f * fabsf(v));
        };
        s_tilt_a = shape(roll) * (sim::S.tilt_inv_roll ? -1 : 1);
        s_tilt_e = shape(pitch) * (sim::S.tilt_inv_pitch ? -1 : 1);
    }
    c.elev = clampf(s_elev + s_tilt_e, -1, 1);
    c.ail = clampf(s_ail + s_tilt_a, -1, 1);
    c.rud = s_rud;
    // trim wheel, brakes
    if (!fn && is_held(h, K_LBRACKET)) c.trim = clampf(c.trim - 0.35f * dt, -1, 1);
    if (!fn && is_held(h, K_RBRACKET)) c.trim = clampf(c.trim + 0.35f * dt, -1, 1);
    c.brake = (is_held(h, K_SPACE) || is_held(h, K_B)) ? 1.0f : 0.0f;
    c.auto_rudder = sim::S.auto_rudder;
}

}  // namespace input
