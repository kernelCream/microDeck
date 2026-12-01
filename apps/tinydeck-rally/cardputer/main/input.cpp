#include "input.h"
#include "kbd.h"
#include "game.h"
#include "imu.h"
#include <math.h>

namespace input {
namespace {

float s_steer, s_thr, s_brk;
float s_n_ax, s_n_az;
bool s_neutral;
float s_tilt;

inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
float approach(float v, float target, float rate, float dt)
{
    float d = target - v, step = rate * dt;
    return fabsf(d) < step ? target : v + (d > 0 ? step : -step);
}

}  // namespace

void center_tilt() { s_neutral = false; }
float tilt() { return s_tilt; }

void update(float dt)
{
    using namespace kbd;
    uint64_t h = held();
    Input &in = game::in;
    const Car &car = game::car;
    bool fn = is_held(h, K_FN);
    float v = fabsf(car.speed);
    // ---- steering
    float target = 0;
    if (!fn) {
        if (is_held(h, K_COMMA) || is_held(h, K_A)) target -= 1;
        if (is_held(h, K_SLASH) || is_held(h, K_D)) target += 1;
    }
    // full lock is for slow corners: at speed a key gives less (unless the car is sliding, when you
    // need all of it to catch the slide)
    float slide = fabsf(car.drift_angle);
    float lock = 1.0f / (1 + v * v / 900.0f);
    lock = fmaxf(lock, fminf(1, slide / 30));
    if (game::S.assists == game::AS_OFF) lock = fmaxf(lock, 0.55f);
    float rate = 2.4f + 3.0f / (1 + v * 0.1f);   // per second
    bool returning = target == 0 || target * s_steer < 0;
    s_steer = approach(s_steer, target * lock, returning ? rate * 1.6f : rate, dt);
    // tilt: the angle of the Cardputer from how it was held when tilt was switched on
    s_tilt = 0;
    float ax, ay, az;
    if (game::S.tilt && imu::read(&ax, &ay, &az)) {
        if (!s_neutral) { s_n_ax = ax; s_n_az = az; s_neutral = true; }
        float roll = atan2f(ax, az) - atan2f(s_n_ax, s_n_az);
        float t = roll / (35 * 3.14159f / 180);
        t = fabsf(t) < 0.04f ? 0 : t;
        s_tilt = clampf(t, -1, 1) * (game::S.tilt_inv ? -1 : 1);
    }
    float steer = clampf(s_steer + s_tilt, -1, 1);
    // counter-steer help (full assists): the wheels turn into a slide a little by themselves
    if (game::S.assists == game::AS_FULL && v > 5 && slide > 6) steer = clampf(steer + car.drift_angle / 55.0f * 0.5f, -1, 1);
    in.steer = steer;
    // ---- pedals
    bool up = !fn && (is_held(h, K_SEMI) || is_held(h, K_W));
    bool down = !fn && (is_held(h, K_DOT) || is_held(h, K_S));
    s_thr = approach(s_thr, up ? 1.0f : 0.0f, up ? 6.0f : 10.0f, dt);
    s_brk = approach(s_brk, down ? 1.0f : 0.0f, down ? 7.0f : 12.0f, dt);
    in.throttle = s_thr;
    in.brake = s_brk;
    in.handbrake = (!fn && (is_held(h, K_SPACE) || is_held(h, K_ALT) || is_held(h, K_OPT))) ? 1.0f : 0.0f;
}

}  // namespace input
