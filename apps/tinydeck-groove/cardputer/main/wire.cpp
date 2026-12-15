#include "wire.h"
#include "song.h"
#include "quest.h"
#include "engine.h"
#include "board.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <string.h>
#include "tdk_return.h"


namespace wire {
namespace {

constexpr uart_port_t PORT = UART_NUM_1;
bool s_up, s_heard;
QueueHandle_t s_cmds;

void send(uint8_t type, const void *p, int n)
{
    if (!s_up) return;
    uint8_t local[620];   // on the caller's stack: two tasks may send at once
    int len = gv_frame(local, type, p, n);
    uart_write_bytes(PORT, local, len);   // the driver serialises whole writes
}

void on_frame(uint8_t type, const uint8_t *p, int len)
{
    s_heard = true;
    if (type == GV_REQ_SYNC) { send_all(); quest::resend(); return; }
    Cmd c = {};
    c.type = type;
    c.len = (uint8_t)(len > 8 ? 8 : len);
    memcpy(c.d, p, c.len);
    xQueueSend(s_cmds, &c, 0);
}

void task(void *)
{
    gv_parser_t ps = {};
    uint8_t rx[128];
    int64_t last_meter = 0;
    for (;;) {
        int n = uart_read_bytes(PORT, rx, sizeof rx, pdMS_TO_TICKS(5));
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *pl;
            int len;
            if (gv_feed(&ps, rx[i], &type, &pl, &len)) on_frame(type, pl, len);
        }
        engine::Event e;
        while (engine::next_event(&e)) {
            uint8_t m[4] = {e.step, e.pattern, e.trig, e.accent};
            send(GV_PLAY, m, 4);
        }
        int64_t now = esp_timer_get_time();
        if (now - last_meter > 33000) {
            last_meter = now;
            uint8_t m[GV_TRACKS + 1 + GV_BANDS];
            engine::levels(m);
            engine::spectrum(m + GV_TRACKS + 1);
            send(GV_METER, m, sizeof m);
        }
    }
}

}  // namespace

void start()
{
    s_cmds = xQueueCreate(32, sizeof(Cmd));
    uart_config_t cfg = {};
    cfg.baud_rate = tdk_link_baud();   // 5 Mbaud to a CYD-S3, 2 to the classic CYD
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(PORT, 2048, 4096, 0, nullptr, 0) != ESP_OK) return;
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    s_up = true;
    xTaskCreatePinnedToCore(task, "link", 6144, nullptr, 12, nullptr, 0);
    send_all();   // a CYD that is already up gets everything at once
}

bool connected() { return s_heard; }

bool next_cmd(Cmd *c) { return xQueueReceive(s_cmds, c, 0) == pdTRUE; }

void send_global() { send(GV_GLOBAL, &song::S.g, sizeof song::S.g); }

void send_params() { send(GV_ALLPARAMS, song::S.prm, sizeof song::S.prm); }

void send_param(int t, int p)
{
    uint8_t m[3] = {(uint8_t)t, (uint8_t)p, song::S.prm[t][p]};
    send(GV_PARAM, m, 3);
}

void send_step(int p, int t, int s)
{
    const gv_step_t &st = song::S.pat[p][t][s];
    uint8_t m[5] = {(uint8_t)p, (uint8_t)t, (uint8_t)s, st.f, st.n};
    send(GV_STEP, m, 5);
}

void send_pattern(int p)
{
    uint8_t m[1 + sizeof song::S.pat[0]];
    m[0] = (uint8_t)p;
    memcpy(m + 1, song::S.pat[p], sizeof song::S.pat[p]);
    send(GV_PATTERN, m, sizeof m);
}

void send_all()
{
    uint8_t v = GV_VERSION;
    send(GV_HELLO, &v, 1);
    send_global();
    send_pattern(song::S.g.pattern);
    send_params();
}

void toast(const char *msg) { send(GV_TOAST, msg, (int)strlen(msg)); }
void send_quest(const gv_quest_t &q) { send(GV_QUEST, &q, sizeof q); }
void send_ghost(const uint8_t *m, int n) { send(GV_GHOST, m, n); }
void send_map(const uint8_t *stars, int n) { send(GV_MAP, stars, n); }

}  // namespace wire
