// The UART link to the CYD (G3 TX / G4 RX, 2 Mbaud).
#include "app.h"
#include "board.h"
#include "hw.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include <string.h>
#include <math.h>

namespace lnk {
static constexpr uart_port_t PORT = UART_NUM_1;
static bool s_up;
static SemaphoreHandle_t s_tx;
static QueueHandle_t s_in;
static volatile uint32_t s_heard;
static volatile bool s_req;
static volatile int s_launch_ok = -1;
static volatile uint32_t s_rx_bytes, s_tx_bytes, s_rx_frames, s_errors;

void send(uint8_t type, const void *p, int n)
{
    if (!s_up || n > LINK_MAX) return;
    static uint8_t buf[LINK_MAX + 8];
    xSemaphoreTake(s_tx, portMAX_DELAY);
    int len = link_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
    s_tx_bytes += len;
    xSemaphoreGive(s_tx);
}
void stats(uint32_t *rx, uint32_t *tx, uint32_t *fr, uint32_t *err) { *rx = s_rx_bytes; *tx = s_tx_bytes; *fr = s_rx_frames; *err = s_errors; }

void page(uint8_t pg, uint8_t sel, uint8_t sub, int16_t arg, const char *title)
{
    PageMsg m = {pg, sel, sub, 0, arg, {0}};
    if (title) snprintf(m.title, sizeof m.title, "%s", title);
    send(L_PAGE, &m, sizeof m);
}

void toast(int kind, float secs, const char *text)
{
    uint8_t b[66];
    int n = (int)strlen(text);
    if (n > 62) n = 62;
    b[0] = (uint8_t)kind;
    b[1] = (uint8_t)fminf(255, secs * 10);
    memcpy(b + 2, text, n);
    send(L_TOAST, b, n + 2);
}

void menu(const MenuView &m)
{
    static uint8_t buf[LINK_MAX];
    int n = menu_pack(m, buf, sizeof buf);
    send(L_MENU, buf, n);
}

void text(const char *lines, int first)
{
    static uint8_t buf[LINK_MAX];
    int n = (int)strlen(lines);
    if (n > LINK_MAX - 1) n = LINK_MAX - 1;
    buf[0] = (uint8_t)first;
    memcpy(buf + 1, lines, n);
    send(L_TEXT, buf, n + 1);
}

void radio(uint8_t mode, uint8_t lo, uint8_t hi)
{
    RadioCmd c = {mode, lo, hi, 0};
    send(L_RADIO, &c, sizeof c);
}

bool cyd_alive() { return s_heard && hw::millis() - s_heard < 3000; }
bool take_req() { bool r = s_req; s_req = false; return r; }
bool take_launch_ok(int *app) { if (s_launch_ok < 0) return false; *app = s_launch_ok; s_launch_ok = -1; return true; }
bool next(In *m) { return s_in && xQueueReceive(s_in, m, 0) == pdTRUE; }

static void task(void *)
{
    link_parser_t ps = {};
    static uint8_t rx[256];
    uint32_t last_status = 0;
    // the CYD may still be running an app from before: send it home
    for (int k = 0; k < 3; k++) { uart_write_bytes(PORT, TDK_HOME_MAGIC, 8); vTaskDelay(pdMS_TO_TICKS(30)); }
    uint8_t v = LINK_PROTO;
    send(L_HELLO, &v, 1);
    for (;;) {
        int n = uart_read_bytes(PORT, rx, sizeof rx, pdMS_TO_TICKS(10));
        if (n > 0) s_rx_bytes += n;
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!link_feed(&ps, rx[i], &type, &p, &len)) { s_errors = ps.errors; continue; }
            s_rx_frames++;
            s_heard = hw::millis();
            g_st.link_ok = 1;
            switch (type) {
                case L_REQ: s_req = true; { uint8_t v = LINK_PROTO; send(L_HELLO, &v, 1); } last_status = 0; break;
                case L_YSTAT: if (len >= (int)sizeof(ChipInfo)) memcpy(&g_st.cyd, p, sizeof(ChipInfo)); break;
                case L_LAUNCH_OK: if (len >= 1) s_launch_ok = p[0]; break;
                case L_YSYS: sys_receive(g_sys, CHIP_CYD, p, len); break;
                default: {
                    In m;
                    m.type = type;
                    m.len = (uint8_t)(len < (int)sizeof m.data ? len : sizeof m.data);
                    memcpy(m.data, p, m.len);
                    xQueueSend(s_in, &m, 0);
                }
            }
        }
        uint32_t now = hw::millis();
        if (!cyd_alive()) g_st.link_ok = 0;
        if (now - last_status > 500) {
            last_status = now;
            send(L_STATUS, &g_st, sizeof g_st);
        }
    }
}

void start()
{
    s_tx = xSemaphoreCreateMutex();
    s_in = xQueueCreate(24, sizeof(In));
    uart_config_t cfg = {};
    cfg.baud_rate = LINK_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(PORT, 4096, 4096, 0, nullptr, 0) != ESP_OK) return;
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    s_up = true;
    xTaskCreatePinnedToCore(task, "link", 4096, nullptr, 14, nullptr, 0);
}
}  // namespace lnk
