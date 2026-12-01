// The Cardputer's vital signs: battery, temperature, CPU load per core, memory, uptime, the clock.
#include "app.h"
#include "hw.h"
#include "weather.h"
#include "theme.h"
#include "driver/temperature_sensor.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <time.h>
#include <string.h>

Status g_st;

namespace sys {
static temperature_sensor_handle_t s_ts;
static uint32_t s_idle_last[2], s_total_last;

uint16_t accent() { return th::ACCENTS[g_prefs.accent % 6]; }

void start()
{
    memset(&g_st, 0, sizeof g_st);
    g_st.battery = -1;
    g_st.cp.temp_c10 = -1000;
    g_st.cyd.temp_c10 = -1000;
    temperature_sensor_config_t c = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    if (temperature_sensor_install(&c, &s_ts) == ESP_OK) temperature_sensor_enable(s_ts);
}

// CPU load: how much of the last second each core's idle task did NOT get
static void load()
{
    static TaskStatus_t st[40];
    uint32_t total = 0;
    UBaseType_t n = uxTaskGetSystemState(st, 40, &total);
    uint32_t idle[2] = {0, 0};
    for (UBaseType_t i = 0; i < n; i++) {
        if (!strncmp(st[i].pcTaskName, "IDLE", 4)) {
            int core = st[i].pcTaskName[4] == '1' ? 1 : 0;
            idle[core] = st[i].ulRunTimeCounter;
        }
    }
    uint32_t dt = total - s_total_last;
    if (s_total_last && dt > 0) {
        for (int c = 0; c < 2; c++) {
            uint32_t di = idle[c] - s_idle_last[c];
            int busy = 100 - (int)((uint64_t)di * 100 / dt);
            g_st.cp.cpu[c] = (uint8_t)(busy < 0 ? 0 : busy > 100 ? 100 : busy);
        }
    }
    s_total_last = total;
    s_idle_last[0] = idle[0], s_idle_last[1] = idle[1];
}

void sample()
{
    g_st.battery = (int8_t)hw::battery_pct();
    g_st.charging = hw::battery_charging();   // above a full cell's voltage: on USB power
    float t;
    if (s_ts && temperature_sensor_get_celsius(s_ts, &t) == ESP_OK) g_st.cp.temp_c10 = (int16_t)(t * 10);
    g_st.cp.heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    g_st.cp.heap_min = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    g_st.cp.uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
    load();
    // the clock: set from the network (SNTP); local time = UTC + the time zone
    time_t now = time(nullptr);
    if (now > 1700000000) g_st.epoch = (uint32_t)(now + g_prefs.tz_min * 60 + (g_prefs.dst ? 3600 : 0));
    else g_st.epoch = 0;
    g_st.accent = g_prefs.accent;
    g_st.brightness_cyd = g_prefs.bright_cyd;
    g_st.volume = g_prefs.volume;
    weather::fill(g_st.wx);
}
}  // namespace sys
