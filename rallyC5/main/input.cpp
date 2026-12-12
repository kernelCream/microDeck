#include "input.h"
#include "touch.h"
#include "tilt.h"
#include "game.h"
#include "settings.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <math.h>

namespace input {
namespace {

QueueHandle_t s_ev;
volatile bool s_driving;
float s_steer, s_thr, s_brk;
float s_n[3];
bool s_neutral;
float s_tilt;
volatile int s_fx, s_fy, s_fdown;
// the current touch: where it started, so a tap in a corner is a button and not steering
bool s_was_down;
int s_zone;   // 0 drive, 1 pause, 2 camera
uint32_t s_t0;

inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
float approach(float v, float target, float rate, float dt)
{
    float d = target - v, step = rate * dt;
    return fabsf(d) < step ? target : v + (d > 0 ? step : -step);
}
uint32_t now_ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

int zone_of(int x, int y)
{
    if (y < ZONE_H && x < PAUSE_W) return 1;
    if (y < ZONE_H && x >= CAM_X) return 2;
    return 0;
}

void update(float dt)
{
    Input &in = game::in;
    const Car &car = game::car;
    int x = 0, y = 0;
    bool down = touch::read(&x, &y) && s_driving;
    s_fx = x, s_fy = y, s_fdown = down;
    // a tap in a corner: on lifting the finger
    if (down && !s_was_down) { s_zone = zone_of(x, y); s_t0 = now_ms(); }
    if (!down && s_was_down && s_zone && now_ms() - s_t0 < 800) {
        Event e = s_zone == 1 ? EV_PAUSE : EV_CAMERA;
        xQueueSend(s_ev, &e, 0);
    }
    s_was_down = down;
    bool drive = down && s_zone == 0;
    float v = fabsf(car.speed), slide = fabsf(car.drift_angle);
    // ---- tilt
    s_tilt = 0;
    bool tm = tilt_mode();
    float ax, ay, az;
    if (tm && tilt::read(&ax, &ay, &az)) {
        float g[3] = {ax, ay, az};
        if (!s_neutral) { s_n[0] = ax, s_n[1] = ay, s_n[2] = az; s_neutral = true; }
        // the angle about the chosen axis, from how the board was held when tilt was switched on
        int a = cfg.tilt_axis ? 1 : 0;   // the sensor axis that points across the screen
        int o = 2;                       // and the one out of it
        float roll = atan2f(g[a], g[o]) - atan2f(s_n[a], s_n[o]);
        float t = roll / (30 * 3.14159f / 180);
        t = fabsf(t) < 0.04f ? 0 : t;
        s_tilt = clampf(t, -1, 1) * (game::S.tilt_inv ? -1 : 1);
    }
    // ---- what the finger asks for
    float target = 0, thr = 1, brk = 0, hb = 0;
    if (tm) {
        target = s_tilt;
        if (drive) {
            if (x < 160) brk = 1, thr = 0;
            else hb = 1, thr = 0.6f;
        }
    } else if (drive) {
        if (x >= BRAKE_X0 && x < BRAKE_X1 && y >= BRAKE_Y) {
            brk = 1, thr = 0;
        } else {
            float d = (x - 160) / 118.0f;
            target = fabsf(d) < 0.08f ? 0 : clampf(d, -1, 1);
        }
    }
    // full lock is for slow corners: at speed it gives less (unless the car is sliding)
    float lock = 1.0f / (1 + v * v / 900.0f);
    lock = fmaxf(lock, fminf(1, slide / 30));
    if (game::S.assists == game::AS_OFF) lock = fmaxf(lock, 0.55f);
    float rate = tm ? 8.0f : 3.2f + 3.0f / (1 + v * 0.1f);
    bool returning = fabsf(target) < fabsf(s_steer) || target * s_steer < 0;
    s_steer = approach(s_steer, target * (tm ? 1 : lock), returning ? rate * 1.6f : rate, dt);
    float steer = clampf(s_steer, -1, 1);
    if (game::S.assists == game::AS_FULL && v > 5 && slide > 6) steer = clampf(steer + car.drift_angle / 55.0f * 0.5f, -1, 1);
    in.steer = steer;
    // the automatic throttle eases off on full lock, so a held corner doesn't push straight on
    thr *= 1 - 0.45f * fmaxf(0, fabsf(target) - 0.5f) / 0.5f;
    s_thr = approach(s_thr, thr, thr > s_thr ? 5.0f : 10.0f, dt);
    s_brk = approach(s_brk, brk, brk > s_brk ? 7.0f : 12.0f, dt);
    in.throttle = s_thr;
    in.brake = s_brk;
    in.handbrake = hb;
}

void task(void *)
{
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(10));
        update(0.01f);
    }
}

}  // namespace

void start()
{
    s_ev = xQueueCreate(8, sizeof(Event));
    xTaskCreate(task, "input", 4096, nullptr, 15, nullptr);
}

void set_driving(bool on)
{
    s_driving = on;
    if (!on) xQueueReset(s_ev);
}

Event next_event()
{
    Event e;
    return xQueueReceive(s_ev, &e, 0) == pdTRUE ? e : EV_NONE;
}

void center_tilt() { s_neutral = false; }
float tilt() { return s_tilt; }
bool tilt_mode() { return game::S.tilt && tilt::ok(); }

int finger(int *x, int *y)
{
    *x = s_fx, *y = s_fy;
    return s_fdown && s_zone == 0;
}

}  // namespace input
