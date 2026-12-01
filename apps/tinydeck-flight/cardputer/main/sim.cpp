#include "sim.h"
#include "nvs.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

namespace sim {

Settings S;
Fdm F;
Controls C;
volatile bool paused = false;
float look_yaw, look_pitch;
volatile int cyd_fps = -1;
static volatile int s_restart = -1;

const char *start_name(int w)
{
    static const char *const N[START_COUNT] = {"KTDK runway 27", "KTDK runway 09", "KLKF runway 36", "KLKF runway 18",
                                               "Final, KTDK 27", "In the air, 2500 ft"};
    return w >= 0 && w < START_COUNT ? N[w] : "?";
}

static void do_restart(int w)
{
    C = Controls();
    C.auto_rudder = S.auto_rudder;
    switch (w) {
        case START_KTDK09: F.reset_runway(0, true); break;
        case START_KLKF36: F.reset_runway(1, true); break;
        case START_KLKF18: F.reset_runway(1, false); break;
        case START_FINAL27:
            F.reset_final(0, false, 3700, 200, 70);
            C.flaps = 1;
            C.throttle = 0.3f;
            break;
        case START_AIR:
            F.reset_final(0, false, 5500, 600, 100);   // over the valley, east of TinyDeck Intl
            C.throttle = 0.72f;
            C.flaps = 0;
            F.flap_deg = 0;
            break;
        default: F.reset_runway(0, false); break;
    }
    // the trim that reset_final found goes on the trim wheel, so the yoke can stay centered
    if (w == START_FINAL27 || w == START_AIR) {
        C.trim = -F.de / (12 * 3.14159f / 180);
        if (C.trim > 1) C.trim = 1;
        if (C.trim < -1) C.trim = -1;
    }
    C.park = false;
    look_yaw = look_pitch = 0;
}

static void task(void *)
{
    const float dt = 0.004f;
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(4));
        int r = s_restart;
        if (r >= 0) { s_restart = -1; do_restart(r); }
        if (!paused) F.step(C, dt);
    }
}

void restart(int w) { s_restart = w; }

void start()
{
    do_restart(START_KTDK27);
    xTaskCreatePinnedToCore(task, "fdm", 6144, nullptr, 20, nullptr, 0);
}

void load_settings()
{
    memset(&S, 0, sizeof S);
    S.version = 4; S.auto_rudder = 1; S.hud = 1; S.volume = 70; S.zoom = 1; S.weather = 1; S.detail = 1;
    nvs_handle_t h;
    if (nvs_open("flight", NVS_READONLY, &h) != ESP_OK) return;
    Settings t;
    size_t n = sizeof t;
    if (nvs_get_blob(h, "set", &t, &n) == ESP_OK && n == sizeof t && t.version == 4) S = t;
    nvs_close(h);
    if (S.zoom < 1 || S.zoom > 4) S.zoom = 1;
}

void save_settings()
{
    nvs_handle_t h;
    if (nvs_open("flight", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "set", &S, sizeof S);
    nvs_commit(h);
    nvs_close(h);
}

}  // namespace sim
