// TinyDeck Sky, the CYD: the sky itself. The Cardputer works out where everything is (Astronomy
// Engine) and sends the view 30 times a second; this side projects 5,000 stars, the constellations,
// the Milky Way, the planets and the Moon, and draws them.
//
//   core 1   reads the link, prepares the next frame (projection, culling, labels)
//   core 0   draws the prepared frame band by band and sends each band to the panel by DMA
//
// Touch: drag to look around, tap a star / planet / nebula to pick it (the Cardputer tells you about it).
// -DCYD_S3, the CYD-S3: the link at 5 Mbaud on IO43/44 (either way round), capacitive touch with two
// fingers (pinch to zoom), and each frame sent turned, in step with the panel's refresh (cyd_s3_idf.cpp).
#include "ili9341.h"
#ifdef CYD_S3
#include "cyd_s3_idf.h"
#define LINK_BAUD cyds3::link_baud()
#else
#define LINK_BAUD SK_BAUD
#endif
#include "sky.h"
#include "sky_render.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_private/periph_ctrl.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include <string.h>
#include <stdio.h>
#include <math.h>

static const uart_port_t PORT = UART_NUM_0;
static inline uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

// ---------------------------------------------------------------- TinyDeck Home: the way back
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
static SemaphoreHandle_t s_tx;
static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[32];
    if (n > 24) return;
    int len = sk_frame(buf, type, p, n);
    xSemaphoreTake(s_tx, portMAX_DELAY);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}

static sk_view_t s_view;
static bool s_have_view;
static uint32_t s_view_at, s_frames_in;

static bool poll_link(int wait_ms)
{
    static sk_parser_t ps;
    static uint8_t rx[512];
    bool fresh = false;
    int n = uart_read_bytes(PORT, rx, 1, pdMS_TO_TICKS(wait_ms));
    while (n > 0) {
        for (int i = 0; i < n; i++) {
            tdk_home_feed(rx[i]);
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!sk_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_frames_in = s_frames_in + 1;
#ifdef CYD_S3
            cyds3::link_heard();
#endif
            if (type == SK_VIEW && len == (int)sizeof(sk_view_t)) {
                memcpy(&s_view, p, sizeof s_view);
                fresh = true; s_have_view = true; s_view_at = ms();
            } else if (type == SK_BRIGHT && len >= 1) lcd::backlight(p[0] * 100 / 255);
        }
        size_t more = 0;
        uart_get_buffered_data_len(PORT, &more);
        if (!more) break;
        n = uart_read_bytes(PORT, rx, more < sizeof rx ? more : sizeof rx, 0);
    }
    return fresh;
}

// UART0 from a clean slate (launched from Home it can come up at the boot loader's 115200)
static void link_init()
{
    if (uart_is_driver_installed(PORT)) uart_driver_delete(PORT);
    periph_module_reset(PERIPH_UART0_MODULE);
    periph_module_enable(PERIPH_UART0_MODULE);
    uart_config_t uc = {};
    uc.baud_rate = LINK_BAUD;
    uc.data_bits = UART_DATA_8_BITS;
    uc.parity = UART_PARITY_DISABLE;
    uc.stop_bits = UART_STOP_BITS_1;
    uc.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uc.source_clk = UART_SCLK_APB;
    uart_driver_install(PORT, 8192, 1024, 0, nullptr, 0);
    for (int i = 0; i < 5 && uart_param_config(PORT, &uc) != ESP_OK; i++) vTaskDelay(pdMS_TO_TICKS(10));
#ifdef CYD_S3
    cyds3::link_pins(PORT);
#else
    uart_set_pin(PORT, 1, 3, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
#endif
    uart_set_baudrate(PORT, LINK_BAUD);
}

// ---------------------------------------------------------------- touch (XPT2046, TinyDeck Groove's calibration)
#ifndef CYD_S3
static const gpio_num_t T_CLK = GPIO_NUM_25, T_MOSI = GPIO_NUM_32, T_MISO = GPIO_NUM_39, T_CS = GPIO_NUM_33;
static float cal[6];
static bool cal_ok;

static inline void tdelay() { for (volatile int i = 0; i < 12; i++) {} }
static int xpt(uint8_t c)
{
    gpio_set_level(T_CS, 0);
    for (int i = 7; i >= 0; i--) {
        gpio_set_level(T_MOSI, (c >> i) & 1);
        gpio_set_level(T_CLK, 1); tdelay();
        gpio_set_level(T_CLK, 0); tdelay();
    }
    uint32_t v = 0;
    for (int i = 0; i < 16; i++) {
        gpio_set_level(T_CLK, 1); tdelay();
        v = v << 1 | gpio_get_level(T_MISO);
        gpio_set_level(T_CLK, 0); tdelay();
    }
    gpio_set_level(T_CS, 1);
    if (v & 0x8000) return -1;
    return (v >> 3) & 0xFFF;
}
static bool touch_xy(int *x, int *y)
{
    static uint32_t last;
    static int px, py;
    int z1 = xpt(0xB0), z2 = xpt(0xC0);
    int z = (z1 > 0 && z2 >= 0) ? z1 + 4095 - z2 : 0;
    if (z > 350) {
        xpt(0xD0);
        int rx = xpt(0xD0);
        xpt(0x90);
        int ry = xpt(0x90);
        if (rx > 0 && ry > 0 && rx < 4095 && ry < 4095) { px = rx; py = ry; last = ms(); }
    }
    xpt(0x80);
    if (!last || ms() - last > 50 || !cal_ok) return false;
    int sx = (int)(cal[0] * px + cal[1] * py + cal[2]), sy = (int)(cal[3] * px + cal[4] * py + cal[5]);
    *x = sx < 0 ? 0 : sx > 319 ? 319 : sx;
    *y = sy < 0 ? 0 : sy > 239 ? 239 : sy;
    return true;
}
#endif

struct Tap { int16_t x, y; };
static QueueHandle_t s_taps;
#ifdef CYD_S3
// The capacitive screen: one finger drags the sky round and taps pick, as on the classic CYD; two fingers
// pinch the field of view (the Cardputer is told the spread's ratio; it lets go of the drag meanwhile).
static void touch_task(void *)
{
    bool down = false, pinch = false;
    int x0 = 0, y0 = 0, lx = 0, ly = 0, moved = 0;
    float spread0 = 0;
    uint32_t t0 = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(12));
        int xs[2], ys[2];
        int n = cyds3::touch_read(xs, ys);
        if (n == 2) {
            float dx = (float)(xs[1] - xs[0]), dy = (float)(ys[1] - ys[0]), s = sqrtf(dx * dx + dy * dy);
            if (down && !pinch) {   // the drag ends where it was
                uint8_t m[5] = {0, (uint8_t)lx, (uint8_t)(lx >> 8), (uint8_t)ly, (uint8_t)(ly >> 8)};
                send(SK_TOUCH, m, 5);
            }
            if (!pinch) { pinch = true; spread0 = s; }
            else if (s > 20 && spread0 > 20 && fabsf(s - spread0) > 3) {
                int r = (int)(spread0 / s * 1000);   // fingers apart: a narrower field (zoom in)
                r = r < 500 ? 500 : r > 2000 ? 2000 : r;
                uint8_t m[2] = {(uint8_t)r, (uint8_t)(r >> 8)};
                send(SK_ZOOM, m, 2);
                spread0 = s;
            }
            down = true;
            moved = 100;   // not a tap
            continue;
        }
        if (n == 1 && pinch) { down = false; continue; }   // one finger left from a pinch: nothing until it lifts
        if (n == 0) pinch = false;
        bool d = n == 1;
        int x = xs[0], y = ys[0];
        if (d) {
            if (!down) { x0 = x; y0 = y; t0 = ms(); moved = 0; }
            moved = moved > abs(x - x0) + abs(y - y0) ? moved : abs(x - x0) + abs(y - y0);
            uint8_t m[5] = {(uint8_t)(down ? 2 : 1), (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8)};
            send(SK_TOUCH, m, 5);
            lx = x; ly = y;
        } else if (down) {
            uint8_t m[5] = {0, (uint8_t)lx, (uint8_t)(lx >> 8), (uint8_t)ly, (uint8_t)(ly >> 8)};
            send(SK_TOUCH, m, 5);
            if (moved < 10 && ms() - t0 < 500) { Tap t = {(int16_t)x0, (int16_t)y0}; xQueueSend(s_taps, &t, 0); }
        }
        down = d;
    }
}
#else
static void touch_task(void *)
{
    bool down = false;
    int x0 = 0, y0 = 0, lx = 0, ly = 0, moved = 0;
    uint32_t t0 = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(16));
        int x = 0, y = 0;
        bool d = touch_xy(&x, &y);
        if (d) {
            if (!down) { x0 = x; y0 = y; t0 = ms(); moved = 0; }
            moved = moved > abs(x - x0) + abs(y - y0) ? moved : abs(x - x0) + abs(y - y0);
            uint8_t m[5] = {(uint8_t)(down ? 2 : 1), (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8)};
            send(SK_TOUCH, m, 5);
            lx = x; ly = y;
        } else if (down) {
            uint8_t m[5] = {0, (uint8_t)lx, (uint8_t)(lx >> 8), (uint8_t)ly, (uint8_t)(ly >> 8)};
            send(SK_TOUCH, m, 5);
            if (moved < 10 && ms() - t0 < 500) { Tap t = {(int16_t)x0, (int16_t)y0}; xQueueSend(s_taps, &t, 0); }
        }
        down = d;
    }
}
#endif

// ---------------------------------------------------------------- frames on two cores
static SkyFrame *F[2];
static uint16_t *bands[3];
static SemaphoreHandle_t s_go, s_done;
static volatile int s_out;
static volatile uint32_t s_out_us;

static void output_task(void *)
{
    for (;;) {
        xSemaphoreTake(s_go, portMAX_DELAY);
        const SkyFrame &f = *F[s_out];
        uint32_t t0 = (uint32_t)esp_timer_get_time();
        lcd::frame_begin();
        for (int y = 0, b = 0; y < SKH; y += SK_BAND, b = (b + 1) % 3) {
            sky_band(f, bands[b], y, y + SK_BAND, true);
            lcd::band(bands[b], SK_BAND);
        }
        lcd::wait();
        s_out_us = (uint32_t)esp_timer_get_time() - t0;
        xSemaphoreGive(s_done);
    }
}

// before the Cardputer speaks: a slowly turning sky of its own, and a word
static void waiting_frame(SkyFrame &f, uint32_t now)
{
    static sk_view_t v;
    memset(&v, 0, sizeof v);
    // the sky turning about the pole at 40 deg north, with no Sun
    float a = now * 0.00004f, la = 40 * 0.0174533f;
    float c = cosf(a), s = sinf(a), cl = cosf(la), sl = sinf(la);
    // equatorial -> horizon: spin by a, then tilt by the latitude (x north, y west, z up)
    float m[9] = {-sl * c, -sl * s, cl, s, -c, 0, cl * c, cl * s, sl};
    memcpy(v.m, m, sizeof m);
    v.az = 180; v.alt = 35; v.fov = 140;
    v.flags = VF_LINES | VF_MILKY | VF_CONNAMES | VF_GROUND;
    sky_prepare(f, v, now / 1000.0f);
    auto lab = [&](int x, int y, const char *t, uint16_t col, int font) {
        if (f.nlab >= SK_MAXLAB) return;
        Lab &l = f.lab[f.nlab++];
        l.x = (int16_t)x; l.y = (int16_t)y; l.txt = t; l.col = col; l.font = (uint8_t)font; l.shadow = 1;
    };
    lab(104, 112, "TinyDeck Sky", 0xFFFF, 2);
    lab(86, 134, "waiting for the Cardputer", 0x9CF3, 1);
}

extern "C" void app_main()
{
    s_tx = xSemaphoreCreateMutex();
#ifdef CYD_S3
    nvs_flash_init();   // (what Home learned about the board: which way round the link is, the panel's VCOM)
    link_init();
    cyds3::touch_begin();
#else
    link_init();
    if (nvs_flash_init() == ESP_OK) {
        nvs_handle_t h;
        if (nvs_open("groove", NVS_READONLY, &h) == ESP_OK) {
            size_t n = sizeof cal;
            cal_ok = nvs_get_blob(h, "cal", cal, &n) == ESP_OK && n == sizeof cal;
            nvs_close(h);
        }
    }
    gpio_config_t g = {};
    g.pin_bit_mask = (1ULL << T_CLK) | (1ULL << T_MOSI) | (1ULL << T_CS);
    g.mode = GPIO_MODE_OUTPUT;
    gpio_config(&g);
    g.pin_bit_mask = (1ULL << T_MISO) | (1ULL << GPIO_NUM_36);
    g.mode = GPIO_MODE_INPUT;
    gpio_config(&g);
    gpio_set_level(T_CS, 1);
#endif

    lcd::init();
    for (auto &b : bands) b = (uint16_t *)heap_caps_malloc(SKW * SK_BAND * 2, MALLOC_CAP_DMA);
    for (auto &f : F) f = (SkyFrame *)heap_caps_malloc(sizeof(SkyFrame), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    sky_init();
    if (!F[0] || !F[1] || !bands[0] || !bands[1] || !bands[2]) {
        lcd::fill(0x00F8);   // red: out of memory
        for (;;) vTaskDelay(1000);
    }
    s_go = xSemaphoreCreateBinary();
    s_done = xSemaphoreCreateBinary();
    s_taps = xQueueCreate(4, sizeof(Tap));
    xTaskCreatePinnedToCore(output_task, "out", 4096, nullptr, 6, nullptr, 0);
    xTaskCreatePinnedToCore(touch_task, "touch", 3072, nullptr, 3, nullptr, 0);
    vTaskPrioritySet(nullptr, 5);
    send(SK_REQ, nullptr, 0);

    int k = 0, shown = -1;
    bool busy = false;
    uint32_t fps_at = ms(), frames = 0, prep_us = 0, frames_seen = 0, frames_at = ms(), last_req = 0;
    bool confirmed = false;
    for (;;) {
        bool fresh = poll_link(s_have_view ? 10 : 30);
        uint32_t now = ms();
        // nothing intelligible for 2 s: the link again from scratch
#ifdef CYD_S3
        if (!s_frames_in) {   // nothing heard yet: maybe the wires are the other way round
            xSemaphoreTake(s_tx, portMAX_DELAY);
            cyds3::link_try_other(PORT);
            xSemaphoreGive(s_tx);
        }
#endif
        if (s_frames_in != frames_seen) { frames_seen = s_frames_in; frames_at = now; }
        else if (now - frames_at > 2000) {
            frames_at = now;
            xSemaphoreTake(s_tx, portMAX_DELAY);
            link_init();
            xSemaphoreGive(s_tx);
        }
        // taps pick from the frame on the screen
        Tap t;
        while (xQueueReceive(s_taps, &t, 0) == pdTRUE)
            if (shown >= 0 && s_have_view) {
                uint16_t id = 0;
                int kind = sky_pick(*F[shown], t.x, t.y, &id);
                uint8_t m[3] = {(uint8_t)kind, (uint8_t)id, (uint8_t)(id >> 8)};
                send(SK_PICK, m, 3);
            }
        bool waiting = !s_have_view || now - s_view_at > 1500;
        if (waiting && now - last_req > 700) { last_req = now; send(SK_REQ, nullptr, 0); }
        if (!fresh && !waiting) continue;
        // the next frame, while the last is drawn
        uint32_t t0 = (uint32_t)esp_timer_get_time();
        if (waiting) waiting_frame(*F[k], now);
        else sky_prepare(*F[k], s_view, now / 1000.0f);
        prep_us = (uint32_t)esp_timer_get_time() - t0;
        if (busy) xSemaphoreTake(s_done, portMAX_DELAY);
        s_out = k;
        shown = k;
        xSemaphoreGive(s_go);
        busy = true;
        k ^= 1;
        frames++;
        if (!confirmed) { confirmed = true; esp_ota_mark_app_valid_cancel_rollback(); }
        if (now - fps_at >= 2000) {
            uint8_t m[3] = {(uint8_t)(frames * 1000 / (now - fps_at)), (uint8_t)(prep_us / 1000), (uint8_t)(s_out_us / 1000)};
            send(SK_FPS, m, 3);
            fps_at = now;
            frames = 0;
        }
    }
}
