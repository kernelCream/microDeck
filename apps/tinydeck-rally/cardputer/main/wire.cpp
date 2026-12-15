#include "wire.h"
#include "game.h"
#include "rally.h"
#include "board.h"
#include "hw.h"
#include "esp_log.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include <string.h>
#include <math.h>
#include "tdk_return.h"

namespace wire {

static constexpr uart_port_t PORT = UART_NUM_1;
static bool s_up;
static volatile uint32_t s_heard_ms;
static QueueHandle_t s_taps;
static SemaphoreHandle_t s_tx;

static void send(uint8_t type, const void *p, int n)
{
    if (!s_up) return;
    uint8_t buf[320];
    int len = rl_frame(buf, type, p, n);
    xSemaphoreTake(s_tx, portMAX_DELAY);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}

static inline int16_t q15(float v) { return (int16_t)lrintf(fmaxf(-1, fminf(1, v)) * 32767); }

static void send_state()
{
    using namespace game;
    const Car &c = car;
    rl_state_t s = {};
    s.t_ms = hw::millis();
    s.race_ms = (uint32_t)(race_t * 1000);
    s.x = c.pos.x; s.y = c.pos.y; s.z = c.pos.z;
    s.vx = c.vel.x; s.vy = c.vel.y; s.vz = c.vel.z;
    s.fwd[0] = q15(c.rot.f.x); s.fwd[1] = q15(c.rot.f.y); s.fwd[2] = q15(c.rot.f.z);
    s.up[0] = q15(c.rot.u.x); s.up[1] = q15(c.rot.u.y); s.up[2] = q15(c.rot.u.z);
    for (int k = 0; k < 3; k++) {
        float w = k == 0 ? c.angv.x : k == 1 ? c.angv.y : c.angv.z;
        s.angv[k] = (int16_t)lrintf(fmaxf(-32, fminf(32, w)) * 1000);
    }
    for (int i = 0; i < 4; i++) {
        const Wheel &w = c.w[i];
        s.w[i].comp = (int16_t)lrintf(w.comp * 1000);
        s.w[i].steer = (int16_t)lrintf(w.steer * 57.29578f * 100);
        s.w[i].spin = (uint16_t)((int32_t)lrintf(w.spin / 6.2831853f * 65536) & 0xFFFF);
        s.w[i].skid = (uint8_t)lrintf(fminf(1, w.contact ? w.skid : 0) * 255);
        s.w[i].surf = w.surf;
    }
    s.rpm = (uint16_t)c.rpm;
    s.gear = (uint8_t)(c.gear < 0 ? 0 : c.gear + 1);
    s.kmh = (uint8_t)fminf(255, fabsf(c.speed) * 3.6f);
    s.cam = S.cam;
    s.flags = (phase == PH_RACE ? RS_RUNNING : 0) | (in.brake > 0.1f ? RS_BRAKE : 0) | (c.gear < 0 ? RS_REVERSE : 0) |
              (paused ? RS_PAUSED : 0) | (phase == PH_MENU || phase == PH_LOADING ? RS_MENU : 0) | (phase == PH_FINISHED ? RS_FINISHED : 0);
    s.stage = (uint8_t)stage_idx;
    s.damage = (uint8_t)(c.damage * 255);
    s.hit = (uint8_t)(fminf(1, c.hit) * 255);
    s.scrape = (uint8_t)(fminf(1, c.scrape) * 255);
    s.antilag = (uint8_t)(fminf(1, c.antilag) * 255);
    s.boost = (uint8_t)(fminf(1, c.boost) * 255);
    float gx, gy, gz, gh, gp, gr;
    if (S.ghost && (phase == PH_RACE || phase == PH_FINISHED) && ghost_pose(race_t, &gx, &gy, &gz, &gh, &gp, &gr)) {
        s.flags |= RS_GHOST;
        s.ghost_x = gx; s.ghost_y = gy; s.ghost_z = gz;
        s.ghost_hdg = (int16_t)lrintf((gh > 180 ? gh - 360 : gh) * 100);
        s.ghost_pitch = (int16_t)lrintf(gp * 100);
        s.ghost_roll = (int16_t)lrintf(gr * 100);
    }
    send(RL_STATE, &s, sizeof s);
}

static void send_notes()
{
    const PaceNote *n[2];
    float d[2];
    int k = game::phase == game::PH_RACE || game::phase == game::PH_COUNTDOWN ? game::upcoming_notes(n, d, 2) : 0;
    uint8_t b[1 + 2 * 4];
    int m = 0;
    // a note is shown from a few seconds before it (more at speed)
    float ahead = fmaxf(70.0f, fabsf(game::car.speed) * 4.5f);
    for (int i = 0; i < k; i++) {
        if (d[i] > ahead) break;
        b[1 + m * 4] = (uint8_t)n[i]->dir;
        b[2 + m * 4] = n[i]->grade;
        b[3 + m * 4] = n[i]->flags;
        b[4 + m * 4] = (uint8_t)fminf(255, fmaxf(0, d[i] / 4));
        m++;
    }
    b[0] = (uint8_t)m;
    send(RL_NOTE, b, 1 + m * 4);
}

static void task(void *)
{
    rl_parser_t ps = {};
    uint8_t rx[64];
    TickType_t last = xTaskGetTickCount();
    int tick = 0;
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(16));   // ~60 Hz
        int n = uart_read_bytes(PORT, rx, sizeof rx, 0);
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!rl_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_heard_ms = hw::millis();
            if (type == RL_TAP && len >= 1) { int w = p[0]; xQueueSend(s_taps, &w, 0); }
            else if (type == RL_FPS && len >= 1) game::cyd_fps = p[0];
            else if (type == RL_READY && len >= 1) game::cyd_ready = p[0];
            else if (type == RL_REQ) { game::cyd_ready = -1; uint8_t v = RL_PROTO; send(RL_HELLO, &v, 1); }
        }
        send_state();
        if (++tick % 6 == 0) send_notes();   // 10 times a second
    }
}

void start()
{
    s_taps = xQueueCreate(8, sizeof(int));
    s_tx = xSemaphoreCreateMutex();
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

void banner(int kind, float secs, const char *text)
{
    uint8_t b[66];
    int n = (int)strlen(text);
    if (n > 62) n = 62;
    b[0] = (uint8_t)kind;
    b[1] = (uint8_t)fminf(255, secs * 10);
    memcpy(b + 2, text, n);
    send(RL_BANNER, b, n + 2);
}

void stage(int idx)
{
    uint8_t m = (uint8_t)idx;
    send(RL_STAGE, &m, 1);
}

bool next_tap(int *what) { return s_taps && xQueueReceive(s_taps, what, 0) == pdTRUE; }
bool connected() { return s_heard_ms && hw::millis() - s_heard_ms < 3000; }

}  // namespace wire
