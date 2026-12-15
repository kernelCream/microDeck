#include "wire.h"
#include "board.h"
#include "hw.h"
#include "esp_log.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include <string.h>
#include "tdk_return.h"

namespace wire {

static constexpr uart_port_t PORT = UART_NUM_1;
static bool s_up, s_want;
static uint32_t s_heard;
static int s_fps;
static pb_touch_t s_touch;

void start()
{
    uart_config_t cfg = {};
    cfg.baud_rate = tdk_link_baud();   // 5 Mbaud to a CYD-S3, 2 to the classic CYD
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
}

void send(uint8_t type, const void *p, int n)
{
    if (!s_up) return;
    uint8_t buf[320];
    int len = pb_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);   // (into the driver's ring: returns at once)
}

void poll()
{
    static pb_parser_t ps;
    uint8_t rx[64];
    int n = uart_read_bytes(PORT, rx, sizeof rx, 0);
    for (int i = 0; i < n; i++) {
        uint8_t type;
        const uint8_t *p;
        int len;
        if (!pb_feed(&ps, rx[i], &type, &p, &len)) continue;
        s_heard = hw::millis() | 1;
        if (type == PB_REQ) s_want = true;
        else if (type == PB_TOUCH && len >= (int)sizeof(pb_touch_t)) memcpy(&s_touch, p, sizeof s_touch);
        else if (type == PB_FPS && len >= 1) {
            s_fps = p[0];
            static uint32_t last;
            if (hw::millis() - last > 5000 && len >= 5) {
                last = hw::millis();
                uint16_t a, b;
                memcpy(&a, p + 1, 2); memcpy(&b, p + 3, 2);
                ESP_LOGI("wire", "CYD %d fps, %u rects a frame, %u us a frame", p[0], a, b);
            }
        }
    }
}
bool connected() { return s_heard && hw::millis() - s_heard < 3000; }
pb_touch_t touch()
{
    if (!connected()) s_touch.n = 0;   // (a finger lifted while the link was down)
    return s_touch;
}
int cyd_fps() { return connected() ? s_fps : 0; }
bool wants_all() { bool w = s_want; s_want = false; return w; }

}  // namespace wire
