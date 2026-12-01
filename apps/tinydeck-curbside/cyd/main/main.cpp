// CURBSIDE, the CYD: the lot from above. The Cardputer sends the frame's state 60 times a second;
// this side keeps the level's background (painted when the level changes) and draws each frame in
// bands of rows, core 0 taking one band and core 1 the next, while the DMA sends the bands before
// them to the panel, so it never shows half a frame of anything.
#include "ili9341.h"
#include "pk.h"
#include "scene.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_private/periph_ctrl.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include <math.h>

static const uart_port_t PORT = UART_NUM_0;
static const int BAND = scene::BAND, NBANDS = scene::NB;
static inline uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

// a crash three starts running sends the CYD back to TinyDeck Home, so it never gets stuck here
RTC_NOINIT_ATTR static uint32_t s_magic, s_streak;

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

// ---------------------------------------------------------------- the link
static void link_init()
{
    if (uart_is_driver_installed(PORT)) uart_driver_delete(PORT);
    periph_module_reset(PERIPH_UART0_MODULE);
    periph_module_enable(PERIPH_UART0_MODULE);
    uart_config_t uc = {};
    uc.baud_rate = PK_BAUD;
    uc.data_bits = UART_DATA_8_BITS;
    uc.parity = UART_PARITY_DISABLE;
    uc.stop_bits = UART_STOP_BITS_1;
    uc.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uc.source_clk = UART_SCLK_APB;
    uart_driver_install(PORT, 4096, 512, 0, nullptr, 0);
    for (int i = 0; i < 5 && uart_param_config(PORT, &uc) != ESP_OK; i++) vTaskDelay(pdMS_TO_TICKS(10));
    uart_set_pin(PORT, 1, 3, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    uart_set_baudrate(PORT, PK_BAUD);
}
static void send(uint8_t type, const void *p, int n)
{
    uint8_t b[32];
    int len = pk_frame(b, type, p, n);
    uart_write_bytes(PORT, b, len);
}

// the latest state, copied whole when a frame of it arrives
static uint8_t s_state[PK_MAXPAY];
static volatile int s_state_len;
static uint32_t s_heard, s_frames_in;
static void poll_link()
{
    static PkParser ps;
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
            if (!pk_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_heard = ms();
            if (type == PK_STATE && len >= (int)sizeof(PkState)) {
                const PkState &s = *(const PkState *)p;
                if ((int)(sizeof(PkState) + s.ncone * sizeof(PkCone)) <= len && s.level < 20 && s.car < 4) {
                    memcpy(s_state, p, len);
                    s_state_len = len;
                    s_frames_in++;
                }
            } else if (type == PK_BRIGHT && len >= 1) lcd::backlight(p[0] * 100 / 255);
        }
        uart_get_buffered_data_len(PORT, &avail);
    }
}

// ---------------------------------------------------------------- the two cores' bands
static uint16_t *s_col[4];
static SemaphoreHandle_t s_go, s_done;
static volatile int s_band1;   // the band for core 1; -1: half of a level's painting instead
static void band_task(void *)
{
    esp_task_wdt_add(nullptr);
    for (;;) {
        esp_task_wdt_reset();
        if (xSemaphoreTake(s_go, pdMS_TO_TICKS(1000)) != pdTRUE) continue;
        int b = s_band1;
        if (b < 0) scene::load_strips(1, 2, (uint8_t *)s_col[1]);
        else scene::band(s_col[b & 3], b * BAND, b * BAND + BAND);
        xSemaphoreGive(s_done);
    }
}
// a new level: its background painted by both cores (the band buffers are free between frames)
static void load_level(int level, int car)
{
    scene::load_begin(level, car);
    s_band1 = -1;
    xSemaphoreGive(s_go);
    scene::load_strips(0, 2, (uint8_t *)s_col[0]);
    xSemaphoreTake(s_done, portMAX_DELAY);
    scene::load_end();
}
static void draw()
{
    lcd::frame_begin();
    for (int b = 0; b < NBANDS; b += 2) {
        s_band1 = b + 1;
        xSemaphoreGive(s_go);
        scene::band(s_col[b & 3], b * BAND, b * BAND + BAND);
        xSemaphoreTake(s_done, portMAX_DELAY);
        lcd::band(s_col[b & 3], BAND);
        lcd::band(s_col[(b + 1) & 3], BAND);
        poll_link();
    }
    lcd::wait();
}

// before the Cardputer speaks: the first level, under the name
static int attract(uint8_t *buf)
{
    PkState &s = *(PkState *)buf;
    memset(&s, 0, sizeof s);
    s.level = 0, s.car = 0, s.phase = 0, s.flags = PF_TITLE, s.level_no = 1;
    s.x = 13.33f, s.y = 12.2f, s.a = -1.5708f;
    return sizeof s;
}

extern "C" void app_main()
{
    if (s_magic != 0x5C0A58u) { s_magic = 0x5C0A58u; s_streak = 0; }
    esp_reset_reason_t why = esp_reset_reason();
    bool crashed = why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT;
    s_streak = crashed ? s_streak + 1 : 0;
    if (s_streak >= 3) {
        s_streak = 0;
        const esp_partition_t *home = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
        if (home && home != esp_ota_get_running_partition()) { esp_ota_set_boot_partition(home); esp_restart(); }
    }
    link_init();
    esp_task_wdt_config_t wc = {};
    wc.timeout_ms = 5000;
    wc.trigger_panic = true;
    if (esp_task_wdt_reconfigure(&wc) != ESP_OK) esp_task_wdt_init(&wc);
    esp_task_wdt_add(nullptr);
    nvs_flash_init();
    lcd::init();
    for (int i = 0; i < 4; i++) s_col[i] = (uint16_t *)heap_caps_malloc(scene::W * BAND * 2, MALLOC_CAP_DMA);
    bool ok = s_col[0] && s_col[1] && s_col[2] && s_col[3] && scene::init();
    if (!ok) {
        lcd::fill(0x00F8);   // not enough memory: a red screen rather than a crash loop
        for (;;) { vTaskDelay(pdMS_TO_TICKS(1000)); esp_task_wdt_reset(); }
    }
    s_go = xSemaphoreCreateBinary();
    s_done = xSemaphoreCreateBinary();
    xTaskCreatePinnedToCore(band_task, "band", 6144, nullptr, 5, nullptr, 1);
    vTaskPrioritySet(nullptr, 5);
    send(PK_REQ, nullptr, 0);
    esp_ota_mark_app_valid_cancel_rollback();
    int64_t t_start = esp_timer_get_time();
    uint32_t fps_at = ms(), fps = 0, req_at = 0, bake_ms = 0, frames_seen = 0, frames_at = ms();
    float frame_ms = 16;
    static uint8_t frame[PK_MAXPAY];
    for (;;) {
        poll_link();
        uint32_t now = ms();
        float t = (esp_timer_get_time() - t_start) / 1e6f;
        if (s_frames_in != frames_seen) { frames_seen = s_frames_in; frames_at = now; }
        else if (now - frames_at > 2500 && s_frames_in) { frames_at = now; link_init(); }
        if (now - s_heard > 1500 && now - req_at > 1000) { req_at = now; send(PK_REQ, nullptr, 0); }
        esp_task_wdt_reset();
        int len;
        if (s_state_len && now - s_heard < 1500) { len = s_state_len; memcpy(frame, s_state, len); }
        else len = attract(frame);
        (void)len;
        const PkState &st = *(const PkState *)frame;
        if (st.level != scene::level() || st.car != scene::car()) {
            uint32_t b0 = ms();
            load_level(st.level, st.car);
            bake_ms = ms() - b0;
            esp_task_wdt_reset();
        }
        int64_t t0 = esp_timer_get_time();
        scene::prepare(st, (const PkCone *)(frame + sizeof(PkState)), t);
        draw();
        frame_ms += ((esp_timer_get_time() - t0) / 1000.0f - frame_ms) * 0.1f;
        fps++;
        if (now - fps_at > 2000) {
            uint8_t m[6] = {(uint8_t)(fps * 1000 / (now - fps_at)), (uint8_t)fminf(255, frame_ms), 0, 0, 0, 0};
            uint16_t kb = (uint16_t)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024), bk = (uint16_t)bake_ms;
            memcpy(m + 2, &kb, 2);
            memcpy(m + 4, &bk, 2);
            send(PK_INFO, m, 6);
            fps = 0;
            fps_at = now;
        }
    }
}
