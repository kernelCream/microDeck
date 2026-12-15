#include "wire.h"
#include "sim.h"
#include "flight.h"
#include "board.h"
#include "hw.h"
#include "esp_log.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <string.h>
#include <math.h>
#include "tdk_return.h"

namespace wire {

volatile float touch_look_yaw, touch_look_pitch;
static constexpr uart_port_t PORT = UART_NUM_1;
static bool s_up, s_heard;
static QueueHandle_t s_taps;

static void send(uint8_t type, const void *p, int n)
{
    if (!s_up) return;
    uint8_t buf[320];
    int len = fl_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
}

static void send_state()
{
    const Fdm &F = sim::F;
    const Controls &C = sim::C;
    fl_state_t s = {};
    s.t_ms = hw::millis();
    s.x = F.pe; s.y = -F.pd; s.z = F.pn;        // NED -> world (x east, y up, z north)
    s.vx = F.ve; s.vy = -F.vd; s.vz = F.vn;
    s.hdg_deg = F.hdg; s.pitch_deg = F.pitch; s.roll_deg = F.roll;
    s.ias_kt = F.ias_kt; s.alt_ft = F.alt_ft; s.vs_fpm = F.vs_fpm; s.rpm = F.rpm;
    s.aileron = C.ail; s.elevator = C.elev; s.rudder = C.rud;
    s.look_yaw = sim::look_yaw; s.look_pitch = sim::look_pitch;
    s.flaps = (uint8_t)(F.flap_deg / 10 + 0.5f);
    s.throttle = (uint8_t)(C.throttle * 100 + 0.5f);
    s.view = sim::S.view;
    s.flags = (F.on_ground ? FS_GROUND : 0) | (F.crashed ? FS_CRASHED : 0) | (sim::paused ? FS_PAUSED : 0) |
              (F.stall_warn > 0.3f ? FS_STALL : 0) | (C.brake > 0.5f ? FS_BRAKES : 0) | (sim::S.hud ? FS_HUD : 0) |
              (C.park ? FS_PARK : 0) | FS_ENGINE;
    s.shake = (uint8_t)(F.buffet * 255);
    s.tod = sim::S.tod;
    s.reserved[0] = (uint8_t)(sim::S.zoom * 50);   // zoom x50
    s.reserved[1] = (uint8_t)((sim::S.weather & 3) | (((sim::S.detail % 3) + 1) << 2));   // weather, detail+1
    send(FL_STATE, &s, sizeof s);
}

static void task(void *)
{
    fl_parser_t ps = {};
    uint8_t rx[64];
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(20));   // 50 Hz
        int n = uart_read_bytes(PORT, rx, sizeof rx, 0);
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!fl_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_heard = true;
            if (type == FL_TAP && len >= 1) { int w = p[0]; xQueueSend(s_taps, &w, 0); }
            else if (type == FL_LOOK && len >= 2) { touch_look_yaw = (int8_t)p[0] * 1.5f; touch_look_pitch = (int8_t)p[1] * 1.0f; }
            else if (type == FL_FPS && len >= 1) {
                sim::cyd_fps = p[0];
                static uint32_t last;
                if (hw::millis() - last > 6000) {
                    last = hw::millis();
                    if (len >= 11) {
                        uint16_t v[5];
                        memcpy(v, p + 1, sizeof v);
                        ESP_LOGI("wire", "CYD %d fps | per frame: setup %.1f ms, render (left half) %.1f, wait other core %.1f, overlays %.1f, wait screen %.1f",
                                 p[0], v[0] / 10.0f, v[1] / 10.0f, v[2] / 10.0f, v[3] / 10.0f, v[4] / 10.0f);
                    } else ESP_LOGI("wire", "CYD draws %d fps", p[0]);
                }
            }
        }
        send_state();
    }
}

void start()
{
    s_taps = xQueueCreate(8, sizeof(int));
    uart_config_t cfg = {};
    cfg.baud_rate = tdk_link_baud();   // 5 Mbaud to a CYD-S3, 2 to the classic CYD
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(PORT, 1024, 2048, 0, nullptr, 0) != ESP_OK) return;
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    s_up = true;
    xTaskCreatePinnedToCore(task, "wire", 4096, nullptr, 14, nullptr, 0);
}

void msg(int kind, int secs, const char *text)
{
    uint8_t b[80];
    int n = (int)strlen(text);
    if (n > 76) n = 76;
    b[0] = (uint8_t)kind;
    b[1] = (uint8_t)secs;
    memcpy(b + 2, text, n);
    send(FL_MSG, b, n + 2);
}

bool next_tap(int *what) { return s_taps && xQueueReceive(s_taps, what, 0) == pdTRUE; }
bool connected() { return s_heard; }

}  // namespace wire
