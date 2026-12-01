// CLUMP, the CYD: the 3D world. The Cardputer sends the clump, the camera and whatever moved, 60
// times a second; this side builds the frame on core 1 and draws it in bands of rows, core 1 taking
// one band and core 0 the next, while the DMA sends the bands before them to the panel.
// It watches its own frame time and trades distance and detail for speed when it has to.
#include "ili9341.h"
#include "clump.h"
#include "scene.h"
#include "gfx.h"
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
#include "esp_attr.h"
#include "esp_task_wdt.h"

static const uart_port_t PORT = UART_NUM_0;

// ---- where it got to: kept in memory a restart doesn't clear, so a crash can be reported next time
RTC_NOINIT_ATTR static uint32_t s_crumb_magic, s_crumb, s_boots, s_streak;
static uint8_t s_last_reason, s_last_crumb;
static inline void crumb(uint32_t c) { s_crumb = c; }
void scene_crumb(int c) { crumb((uint32_t)c); }
static inline uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }
static const int BAND = 20, NBANDS = SCR_H / BAND;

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
    uc.baud_rate = CL_BAUD;
    uc.data_bits = UART_DATA_8_BITS;
    uc.parity = UART_PARITY_DISABLE;
    uc.stop_bits = UART_STOP_BITS_1;
    uc.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uc.source_clk = UART_SCLK_APB;
    uart_driver_install(PORT, 4096, 512, 0, nullptr, 0);
    for (int i = 0; i < 5 && uart_param_config(PORT, &uc) != ESP_OK; i++) vTaskDelay(pdMS_TO_TICKS(10));
    uart_set_pin(PORT, 1, 3, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    uart_set_baudrate(PORT, CL_BAUD);
}
static void send(uint8_t type, const void *p, int n)
{
    uint8_t b[32];
    int len = cl_frame(b, type, p, n);
    uart_write_bytes(PORT, b, len);
}

static Scene SC;
static uint32_t s_heard, s_frames_in;
static void poll_link()
{
    static cl_parser_t ps;
    static uint8_t rx[1024];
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
            if (!cl_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_heard = ms();
            s_frames_in++;
            if (type == CL_STATE) SC.apply(p, len);
            else if (type == CL_BRIGHT && len >= 1) lcd::backlight(p[0] * 100 / 255);
        }
        uart_get_buffered_data_len(PORT, &avail);
    }
}

// ---- the two cores' bands
static uint16_t *s_col[4];
static uint32_t *s_z[2];
static SemaphoreHandle_t s_go, s_done;
static volatile int s_band1;
static void band_task(void *)
{
    esp_task_wdt_add(nullptr);
    for (;;) {
        esp_task_wdt_reset();
        if (xSemaphoreTake(s_go, pdMS_TO_TICKS(1000)) != pdTRUE) continue;
        int b = s_band1;
        uint16_t *c = s_col[b & 3];
        gfx::band(c, s_z[1], b * BAND, b * BAND + BAND);
        SC.overlay(c, b * BAND, b * BAND + BAND);
        xSemaphoreGive(s_done);
    }
}
static void draw()
{
    lcd::frame_begin();
    for (int b = 0; b < NBANDS; b += 2) {
        crumb(20 + b);
        s_band1 = b + 1;
        xSemaphoreGive(s_go);
        uint16_t *c = s_col[b & 3];
        gfx::band(c, s_z[0], b * BAND, b * BAND + BAND);
        SC.overlay(c, b * BAND, b * BAND + BAND);
        xSemaphoreTake(s_done, portMAX_DELAY);
        lcd::band(s_col[b & 3], BAND);
        lcd::band(s_col[(b + 1) & 3], BAND);
        crumb(40 + b);
        poll_link();   // keep the UART's buffer from filling while we draw
    }
    lcd::wait();
}

extern "C" void app_main()
{
    if (s_crumb_magic != 0xC1A5C0DE) { s_crumb_magic = 0xC1A5C0DE; s_crumb = 0; s_boots = 0; s_streak = 0; }
    s_last_crumb = (uint8_t)s_crumb;
    esp_reset_reason_t why = esp_reset_reason();
    s_last_reason = (uint8_t)why;
    s_boots++;
    // a safety net: crashed (or hung) three starts running? Back to TinyDeck Home, so the CYD never gets stuck here
    bool crashed = why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT;
    s_streak = crashed ? s_streak + 1 : 0;
    if (s_streak >= 3) {
        s_streak = 0;
        const esp_partition_t *home = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
        if (home && home != esp_ota_get_running_partition()) { esp_ota_set_boot_partition(home); esp_restart(); }
    }
    crumb(1);
    link_init();
    // tell the Cardputer how the last start ended straight away (before anything here can go wrong)
    {
        uint16_t kb = (uint16_t)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024), boots = (uint16_t)s_boots;
        uint8_t d[10] = {s_last_reason, s_last_crumb, 0, 0, 0, 0, 0, 0, 0, 0};
        memcpy(d + 2, &boots, 2); memcpy(d + 4, &kb, 2);
        send(CL_DEBUG, d, 10);
    }
    // a hang counts as a crash too: the watchdog restarts it after 5 s without a frame
    esp_task_wdt_config_t wc = {};
    wc.timeout_ms = 5000;
    wc.trigger_panic = true;
    if (esp_task_wdt_reconfigure(&wc) != ESP_OK) esp_task_wdt_init(&wc);
    esp_task_wdt_add(nullptr);
    nvs_flash_init();
    lcd::init();
    for (int i = 0; i < 4; i++) s_col[i] = (uint16_t *)heap_caps_malloc(SCR_W * BAND * 2, MALLOC_CAP_DMA);
    for (int i = 0; i < 2; i++) s_z[i] = (uint32_t *)heap_caps_malloc(SCR_W * BAND * 4, MALLOC_CAP_8BIT);
    crumb(2);
    bool ok = s_col[0] && s_col[1] && s_col[2] && s_col[3] && s_z[0] && s_z[1] && gfx::init();
    if (!ok) {
        // not enough memory: say so (a red screen), don't crash and restart forever
        lcd::fill(0x00F8);
        for (;;) { vTaskDelay(pdMS_TO_TICKS(1000)); uint8_t m4[4] = {0, 0, 0, 0}; uint16_t kb = (uint16_t)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024); memcpy(m4 + 2, &kb, 2); send(CL_FPS, m4, 4); }
    }
    crumb(3);
    esp_task_wdt_reset();
    SC.init();
    SC.load(0);
    esp_task_wdt_reset();
    crumb(4);
    SC.s.mode = M_TITLE;
    s_go = xSemaphoreCreateBinary();
    s_done = xSemaphoreCreateBinary();
    if (xTaskCreatePinnedToCore(band_task, "band", 8192, nullptr, 5, nullptr, 0) != pdPASS) { lcd::fill(0x00F8); for (;;) vTaskDelay(1000); }
    crumb(5);
    vTaskPrioritySet(nullptr, 5);
    send(CL_HELLO, nullptr, 0);
    esp_ota_mark_app_valid_cancel_rollback();
    int64_t prev = esp_timer_get_time();
    uint32_t frames_seen = 0, frames_at = ms(), hello_at = 0, fps_at = ms(), fps = 0;
    float frame_ms = 30;
    for (;;) {
        poll_link();
        int64_t now_us = esp_timer_get_time();
        float dt = (now_us - prev) / 1e6f;
        prev = now_us;
        if (dt > 0.1f) dt = 0.1f;
        SC.step(dt);
        uint32_t now = ms();
        if (s_frames_in != frames_seen) { frames_seen = s_frames_in; frames_at = now; }
        else if (now - frames_at > 2000) { frames_at = now; link_init(); }
        if (now - s_heard > 1500 && now - hello_at > 1000) { hello_at = now; send(CL_HELLO, nullptr, 0); SC.s.mode = M_TITLE; }
        static uint32_t dbg_at;
        if (now - dbg_at > 1000) {
            // how the last start ended, and what there is now
            dbg_at = now;
            uint16_t kb = (uint16_t)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024), boots = (uint16_t)s_boots;
            uint16_t tr = (uint16_t)gfx::capacity(0), tx = (uint16_t)gfx::capacity(1);
            uint8_t d[10] = {s_last_reason, s_last_crumb};
            memcpy(d + 2, &boots, 2); memcpy(d + 4, &kb, 2); memcpy(d + 6, &tr, 2); memcpy(d + 8, &tx, 2);
            send(CL_DEBUG, d, 10);
        }
        crumb(10);
        esp_task_wdt_reset();
        int64_t t0 = esp_timer_get_time();
        crumb(11);
        SC.build();
        crumb(12);
        draw();
        crumb(13);
        float took = (esp_timer_get_time() - t0) / 1000.0f;
        frame_ms += (took - frame_ms) * 0.1f;
        // detail follows the frame time: aim for about 28 frames a second
        if (frame_ms > 38) SC.detail = SC.detail > 0.45f ? SC.detail - 0.02f : 0.45f;
        else if (frame_ms < 30) SC.detail = SC.detail < 1.0f ? SC.detail + 0.01f : 1.0f;
        // the patterns are the first thing to go when frames run slow, and come back when there is room
        gfx::textures(SC.detail > 0.72f);
        fps++;
        if (now - fps_at > 2000) {
            uint8_t m[4] = {(uint8_t)(fps * 1000 / (now - fps_at)), (uint8_t)(gfx::tris() / 32), 0, 0};
            uint16_t kb = (uint16_t)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024);
            memcpy(m + 2, &kb, 2);
            send(CL_FPS, m, 4);
            fps = 0;
            fps_at = now;
        }
    }
}
