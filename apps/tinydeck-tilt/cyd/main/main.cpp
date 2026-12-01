// TILT WORLDS, the CYD: the upper board. The Cardputer sends the marble, the tilt, the gems and the
// clock 60 times a second, and a word when something happens; this side draws (its own sparks too).
#include "ili9341.h"
#include "tilt.h"
#include "render.h"
#include "levels.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_private/periph_ctrl.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>

static const uart_port_t PORT = UART_NUM_0;
static inline uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }
static const int BAND = 16;

static void tdk_home_feed(uint8_t c)
{
    static const char M[] = "!TDHOME!";
    static uint8_t k = 0;
    if (c == (uint8_t)M[k]) {
        if (++k < 8) return;
        k = 0;
        const esp_partition_t *home = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
        if (home && home != esp_ota_get_running_partition()) {
            esp_ota_set_boot_partition(home);
            vTaskDelay(pdMS_TO_TICKS(20));
            esp_restart();
        }
    } else k = c == '!' ? 1 : 0;
}

static void link_init()
{
    if (uart_is_driver_installed(PORT)) uart_driver_delete(PORT);
    periph_module_reset(PERIPH_UART0_MODULE);
    periph_module_enable(PERIPH_UART0_MODULE);
    uart_config_t uc = {};
    uc.baud_rate = TL_BAUD;
    uc.data_bits = UART_DATA_8_BITS;
    uc.parity = UART_PARITY_DISABLE;
    uc.stop_bits = UART_STOP_BITS_1;
    uc.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uc.source_clk = UART_SCLK_APB;
    uart_driver_install(PORT, 4096, 512, 0, nullptr, 0);
    for (int i = 0; i < 5 && uart_param_config(PORT, &uc) != ESP_OK; i++) vTaskDelay(pdMS_TO_TICKS(10));
    uart_set_pin(PORT, 1, 3, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    uart_set_baudrate(PORT, TL_BAUD);
}
static void send(uint8_t type, const void *p, int n)
{
    uint8_t b[32];
    int len = tl_frame(b, type, p, n);
    uart_write_bytes(PORT, b, len);
}

static World W;
static Scene SC;
static uint32_t s_heard, s_frames_in;
static void poll_link()
{
    static tl_parser_t ps;
    static uint8_t rx[512];
    size_t avail = 0;
    uart_get_buffered_data_len(PORT, &avail);
    while (avail) {
        int n = uart_read_bytes(PORT, rx, avail < sizeof rx ? avail : sizeof rx, 0);
        if (n <= 0) break;
        for (int i = 0; i < n; i++) {
            tdk_home_feed(rx[i]);
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!tl_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_heard = ms();
            s_frames_in++;
            if (type == TL_STATE && len >= (int)sizeof(TlState)) {
                TlState s;
                memcpy(&s, p, sizeof s);
                if (s.level < NLEVELS && (s.level != W.idx || !W.L)) { W.load(s.level); SC.npart = 0; }
                SC.s = s;
            } else if (type == TL_EVENT && len >= 7) {
                int16_t x = (int16_t)(p[2] | p[3] << 8), y = (int16_t)(p[4] | p[5] << 8);
                if (p[1] == 0) SC.spawn(p[0], 0, x, y, p[6]);
            } else if (type == TL_BRIGHT && len >= 1) lcd::backlight(p[0] * 100 / 255);
        }
        uart_get_buffered_data_len(PORT, &avail);
    }
}

static uint16_t *bands[3];
static void draw()
{
    lcd::frame_begin();
    for (int y = 0, b = 0; y < 240; y += BAND, b = (b + 1) % 3) {
        uint16_t *buf = bands[b];
        if (y < TOP_Y0) render_bar(SC, buf, y, y + BAND, false);
        else render_board(SC, 0, buf, 320, y, y + BAND, TOP_Y0, false);
        render_banner(SC, buf, 320, 240, y, y + BAND, true);
        lcd::band(buf, BAND);
    }
    lcd::wait();
}

extern "C" void app_main()
{
    link_init();
    nvs_flash_init();
    lcd::init();
    for (auto &b : bands) b = (uint16_t *)heap_caps_malloc(320 * BAND * 2, MALLOC_CAP_DMA);
    W.load(0);
    SC.w = &W;
    SC.s.mode = MODE_TITLE;
    vTaskPrioritySet(nullptr, 5);
    send(TL_HELLO, nullptr, 0);
    esp_ota_mark_app_valid_cancel_rollback();
    int64_t prev = esp_timer_get_time();
    uint32_t frames_seen = 0, frames_at = ms(), hello_at = 0, fps_at = ms(), fps = 0;
    for (;;) {
        poll_link();
        int64_t now_us = esp_timer_get_time();
        float dt = (now_us - prev) / 1e6f;
        prev = now_us;
        if (dt > 0.1f) dt = 0.1f;
        SC.t += dt;
        SC.step(dt);
        uint32_t now = ms();
        if (s_frames_in != frames_seen) { frames_seen = s_frames_in; frames_at = now; }
        else if (now - frames_at > 2000) { frames_at = now; link_init(); }
        if (now - s_heard > 1500 && now - hello_at > 1000) { hello_at = now; send(TL_HELLO, nullptr, 0); SC.s.mode = MODE_TITLE; }
        draw();
        fps++;
        if (now - fps_at > 2000) { uint8_t f = (uint8_t)(fps * 1000 / (now - fps_at)); send(TL_FPS, &f, 1); fps = 0; fps_at = now; }
    }
}
