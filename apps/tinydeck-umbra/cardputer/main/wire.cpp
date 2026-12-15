#include "wire.h"
#include "board.h"
#include "hw.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include "esp_log.h"
#include "nvs.h"

namespace wire {

volatile uint8_t cyd_fps, cyd_render_ms, cyd_out_ms, cyd_mhz;
static const uart_port_t PORT = UART_NUM_1;
static SemaphoreHandle_t s_tx;
static volatile uint32_t s_heard;
static volatile bool s_req;
static volatile bool s_down;
static volatile int s_x, s_y;
static volatile uint32_t s_touch_at;
static volatile bool s_tap;
static volatile int s_tap_x, s_tap_y;
static bool s_up;
static volatile uint32_t s_tx_frames, s_tx_bytes, s_rx_bytes;
volatile uint16_t cyd_diag[13];   // what the CYD says it receives (from its requests)
volatile bool cyd_diag_new;

void send(uint8_t type, const void *p, int n)
{
    if (!s_up) return;
    static uint8_t buf[UM_MAXPAY + 8];
    xSemaphoreTake(s_tx, portMAX_DELAY);
    int len = um_frame(buf, type, p, n);
    int w = uart_write_bytes(PORT, buf, len);
    s_tx_frames++;
    if (w > 0) s_tx_bytes += w;
    xSemaphoreGive(s_tx);
}

void send_state(const um_state_t &s)
{
    static uint8_t pk[UM_MAXPAY];
    int n = um_pack(&s, pk);
    send(UM_STATE, pk, n);
}

static void rx_task(void *)
{
    um_parser_t ps = {};
    uint8_t rx[64];
    for (;;) {
        int n = uart_read_bytes(PORT, rx, 1, pdMS_TO_TICKS(20));
        if (n > 0) {
            size_t more = 0;
            uart_get_buffered_data_len(PORT, &more);
            if (more) n += uart_read_bytes(PORT, rx + 1, more < sizeof rx - 1 ? more : sizeof rx - 1, 0);
        }
        if (n > 0) s_rx_bytes += n;
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!um_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_heard = hw::millis();
            switch (type) {
                case UM_REQ:
                    s_req = true;
                    if (len >= 27) { for (int k = 0; k < 13; k++) cyd_diag[k] = p[1 + k * 2] | p[2 + k * 2] << 8; cyd_diag_new = true; }
                    break;
                case UM_TOUCH:
                    if (len >= 3) { s_down = p[0]; s_x = p[1]; s_y = p[2]; s_touch_at = hw::millis(); }
                    break;
                case UM_TAP:
                    if (len >= 2) { s_tap_x = p[0]; s_tap_y = p[1]; s_tap = true; }
                    break;
                case UM_FPS:
                    ESP_LOGI("wire", "UM_FPS frame, %d bytes: %02x %02x %02x %02x", len, len > 0 ? p[0] : 0, len > 1 ? p[1] : 0, len > 2 ? p[2] : 0, len > 3 ? p[3] : 0);
                    if (len >= 4) { cyd_fps = p[0]; cyd_render_ms = p[1]; cyd_out_ms = p[2]; cyd_mhz = p[3]; }
                    break;
                default: break;
            }
        }
        static uint32_t log_at;
        if (hw::millis() - log_at > 1000) {
            log_at = hw::millis();
            ESP_LOGI("wire", "CYD report: %u fps, render %u ms, out %u ms, %u MHz", cyd_fps, cyd_render_ms, cyd_out_ms, cyd_mhz);
            ESP_LOGI("wire", "sent %u frames %u bytes, heard %u bytes | CYD got: bytes %u starts %u frames %u states %u bad %u ferr %u ovf %u full %u brk %u baud %u00 fixes %u reset %u",
                     (unsigned)s_tx_frames, (unsigned)s_tx_bytes, (unsigned)s_rx_bytes, cyd_diag[0], cyd_diag[1], cyd_diag[2], cyd_diag[3], cyd_diag[4],
                     cyd_diag[5], cyd_diag[6], cyd_diag[7], cyd_diag[8], cyd_diag[10], cyd_diag[11], cyd_diag[12]);
        }
        // a touch that stopped being reported has ended
        if (s_down && hw::millis() - s_touch_at > 120) s_down = false;
    }
}

void start()
{
    s_tx = xSemaphoreCreateMutex();
    uart_config_t cfg = {};
    uint8_t kind = 0;   // the CYD TinyDeck Home saw up there: a CYD-S3 (2) takes the link at 5 Mbaud
    nvs_handle_t h;
    if (nvs_open("tdk", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "cydkind", &kind); nvs_close(h); }
    cfg.baud_rate = kind == 2 ? UM_BAUD_S3 : UM_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(PORT, 1024, 4096, 0, nullptr, 0) != ESP_OK) return;
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    s_up = true;
    xTaskCreatePinnedToCore(rx_task, "wire", 6144, nullptr, 11, nullptr, 0);
    uint8_t v = UM_PROTO;
    send(UM_HELLO, &v, 1);
}

bool connected() { return s_heard && hw::millis() - s_heard < 3000; }
Touch touch() { return {s_down, s_x, s_y}; }
bool take_tap(int *x, int *y)
{
    if (!s_tap) return false;
    *x = s_tap_x, *y = s_tap_y;
    s_tap = false;
    return true;
}
bool take_req() { bool r = s_req; s_req = false; return r; }

}  // namespace wire
