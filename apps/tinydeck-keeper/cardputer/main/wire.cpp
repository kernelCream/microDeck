#include "wire.h"
#include "game.h"
#include "board.h"
#include "hw.h"
#include "keeper.h"
#include "esp_log.h"
#include "nvs.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include <string.h>

namespace wire {

static constexpr uart_port_t PORT = UART_NUM_1;
static bool s_up;
static volatile uint32_t s_heard_at;
static volatile int s_fps;
static QueueHandle_t s_taps, s_looks;
static SemaphoreHandle_t s_tx;
static kp_state_t s_state;
static SemaphoreHandle_t s_state_mux;

static void send(uint8_t type, const void *p, int n)
{
    if (!s_up) return;
    uint8_t buf[320];
    int len = kp_frame(buf, type, p, n);
    xSemaphoreTake(s_tx, portMAX_DELAY);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}

// the CYD TinyDeck Home saw up there: a CYD-S3 (2) takes the link at 5 Mbaud, and the view 40 times a second
static bool s_s3;
static bool cyd_is_s3()
{
    nvs_handle_t h;
    uint8_t k = 0;
    if (nvs_open("tdk", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "cydkind", &k); nvs_close(h); }
    return k == 2;
}

static void task(void *)
{
    kp_parser_t ps = {};
    uint8_t rx[64];
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(s_s3 ? 25 : 50));   // 40 or 20 Hz
        int n = uart_read_bytes(PORT, rx, sizeof rx, 0);
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!kp_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_heard_at = hw::millis() | 1;
            if (type == KP_TAP && len >= 1) { int w = p[0]; xQueueSend(s_taps, &w, 0); }
            else if (type == KP_LOOK && len >= 2) { int16_t m = (int16_t)((int8_t)p[0] << 8 | (uint8_t)(int8_t)p[1]); xQueueSend(s_looks, &m, 0); }
            else if (type == KP_FPS && len >= 1) {
                s_fps = p[0];
                static uint32_t lastlog;
                if (hw::millis() - lastlog > 6000 && len >= 5) {
                    lastlog = hw::millis();
                    uint16_t a, b;
                    memcpy(&a, p + 1, 2); memcpy(&b, p + 3, 2);
                    ESP_LOGI("wire", "CYD %d fps | setup %.1f ms, render %.1f ms", p[0], a / 10.0f, b / 10.0f);
                }
            }
        }
        kp_state_t s;
        xSemaphoreTake(s_state_mux, portMAX_DELAY);
        game::fill_view(&s_state);
        s = s_state;
        xSemaphoreGive(s_state_mux);
        send(KP_STATE, &s, sizeof s);
    }
}

void start()
{
    s_taps = xQueueCreate(8, sizeof(int));
    s_looks = xQueueCreate(16, sizeof(int16_t));
    s_tx = xSemaphoreCreateMutex();
    s_state_mux = xSemaphoreCreateMutex();
    uart_config_t cfg = {};
    s_s3 = cyd_is_s3();
    cfg.baud_rate = s_s3 ? KP_BAUD_S3 : KP_BAUD;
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
    send(KP_MSG, b, n + 2);
}

bool next_tap(int *what) { return s_taps && xQueueReceive(s_taps, what, 0) == pdTRUE; }
bool next_look(int *dyaw, int *dpitch)
{
    int16_t m;
    if (!s_looks || xQueueReceive(s_looks, &m, 0) != pdTRUE) return false;
    *dyaw = (int8_t)(m >> 8);
    *dpitch = (int8_t)(m & 0xFF);
    return true;
}
bool connected() { return s_heard_at && hw::millis() - s_heard_at < 3000; }
int cyd_fps() { return connected() ? s_fps : 0; }

}  // namespace wire
