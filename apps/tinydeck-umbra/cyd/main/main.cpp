// UMBRA, the CYD: the Light world. The Cardputer runs the game and sends a snapshot 60 times a
// second; this side keeps its own copy of the level, draws the Light world from each snapshot on
// core 1 while core 0 scales the previous frame 2x and pushes it to the panel by DMA.
//
// Touch: the finger reaches into the Light world (grab a crate, flip a lever, shoot at a spot).
//
// -DCYD_S3, the CYD-S3: the link at 5 Mbaud on IO43/44 (either way round), each frame sent turned in step
// with the panel's refresh (cyd_s3_idf.cpp: no tearing while the camera scrolls), and the capacitive glass
// with two fingers: one holds a crate while the other taps (a shot, a lever, a mirror). No calibration.
#include "ili9341.h"
#ifdef CYD_S3
#include "cyd_s3_idf.h"
#define LINK_BAUD cyds3::link_baud()
#else
#define LINK_BAUD UM_BAUD
#endif
#include "render.h"
#include "umbra.h"
#include "level.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_rom_sys.h"
#include "rom/ets_sys.h"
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
extern uint8_t g_check_bad[2], g_check_order, g_checks;
static const int LW = 160, LH = 120, BAND = 16;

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
    uint8_t buf[72];
    if (n > 64) return;
    int len = um_frame(buf, type, p, n);
    xSemaphoreTake(s_tx, portMAX_DELAY);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}

static um_state_t S;
static bool have_state;

static volatile bool s_shot_req;
static uint32_t state_at;
static uint32_t d_bytes, d_starts, d_frames, d_states, d_unpack_bad;   // link counters (waiting screen)
static volatile uint32_t d_ferr, d_ovf, d_full, d_brk, d_perr, d_rebaud;
static QueueHandle_t s_uq;

static void uart_ev_task(void *)
{
    uart_event_t e;
    for (;;)
        if (xQueueReceive(s_uq, &e, portMAX_DELAY)) {
            if (e.type == UART_FRAME_ERR) d_ferr++;
            else if (e.type == UART_FIFO_OVF) { d_ovf++; uart_flush_input(UART_NUM_0); }
            else if (e.type == UART_BUFFER_FULL) { d_full++; uart_flush_input(UART_NUM_0); }
            else if (e.type == UART_BREAK) d_brk++;
            else if (e.type == UART_PARITY_ERR) d_perr++;
        }
}

// read everything waiting; true if a new snapshot came
static bool poll_link(int wait_ms)
{
    static um_parser_t ps;
    static uint8_t rx[512];
    bool fresh = false;
    // block for the first byte only, then take whatever has arrived
    int n = uart_read_bytes(PORT, rx, 1, pdMS_TO_TICKS(wait_ms));
    while (n > 0) {
        d_bytes += n;
        for (int i = 0; i < n; i++) {
            tdk_home_feed(rx[i]);
            if (ps.state == 1 && rx[i] == 0x55) d_starts++;
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!um_feed(&ps, rx[i], &type, &p, &len)) continue;
            d_frames++;
#ifdef CYD_S3
            cyds3::link_heard();
#endif
            if (type == UM_STATE) {
                if (um_unpack(&S, p, len)) { fresh = true; have_state = true; state_at = ms(); d_states++; }
                else d_unpack_bad++;
            } else if (type == UM_BRIGHT && len >= 1) {
                lcd::backlight(p[0] * 100 / 255);
            } else if (type == 0x7E) {
                s_shot_req = true;
            } else if (type == UM_HELLO) {
                // nothing to do: the next snapshot says it all
            }
        }
        size_t more = 0;
        uart_get_buffered_data_len(PORT, &more);
        if (!more) break;
        n = uart_read_bytes(PORT, rx, more < sizeof rx ? more : sizeof rx, 0);
    }
    return fresh;
}

// ---------------------------------------------------------------- touch (XPT2046, the calibration TinyDeck Groove stored)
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

static void touch_task(void *)
{
    bool down = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(16));
        int x = 0, y = 0;
        bool d = touch_xy(&x, &y);
        if (d) {
            uint8_t m[3] = {1, (uint8_t)(x / 2), (uint8_t)(y / 2)};
            send(UM_TOUCH, m, 3);
        } else if (down) {
            uint8_t m[3] = {0, 0, 0};
            send(UM_TOUCH, m, 3);
        }
        down = d;
    }
}
#else
// The capacitive glass: the first finger down is the hand (it grabs, drags, taps, as on the classic CYD);
// a second finger landing meanwhile is a tap of its own (UM_TAP). When the hand lifts and another finger
// stays, that one is let be until every finger is off (else a held crate would jump to it).
static void touch_task(void *)
{
    bool down = false, wait_clear = false, second = false;
    int hx = 0, hy = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(12));
        int xs[2], ys[2];
        int n = cyds3::touch_read(xs, ys);
        if (n == 0) wait_clear = false;
        int hand = -1;
        if (n && !wait_clear) {
            if (!down) hand = 0;
            else {   // the finger nearest where the hand was
                int best = 1 << 30;
                for (int i = 0; i < n; i++) {
                    int d = (xs[i] - hx) * (xs[i] - hx) + (ys[i] - hy) * (ys[i] - hy);
                    if (d < best) best = d, hand = i;
                }
                if (best > 60 * 60) hand = -1, wait_clear = true;   // the hand lifted; this is the other finger
            }
        }
        if (hand >= 0) {
            hx = xs[hand], hy = ys[hand];
            uint8_t m[3] = {1, (uint8_t)(hx / 2), (uint8_t)(hy / 2)};
            send(UM_TOUCH, m, 3);
            bool two = n == 2;
            if (two && !second) {   // a second finger just landed: a tap there
                uint8_t t[2] = {(uint8_t)(xs[1 - hand] / 2), (uint8_t)(ys[1 - hand] / 2)};
                send(UM_TAP, t, 2);
            }
            second = two;
        } else {
            if (down) {
                uint8_t m[3] = {0, 0, 0};
                send(UM_TOUCH, m, 3);
            }
            second = false;
        }
        down = hand >= 0;
    }
}
#endif

// ---------------------------------------------------------------- frames on two cores
static uint16_t *fb[2];
static uint16_t *bands[3];   // three: two can be on the wire while the third is filled
static Render R;
static Render outR[2];      // what the output needs of each frame: its pixels and its row shifts
static Level L;
static TaskHandle_t out_task, main_task;
static volatile int out_k = -1;
static volatile uint32_t out_us;

static void output_task(void *)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        int k = out_k;
        uint32_t t0 = (uint32_t)esp_timer_get_time();
        lcd::frame_begin();
        for (int y = 0, b = 0; y < 240; y += BAND, b = (b + 1) % 3) {
            render_scale(outR[k], bands[b], y, y + BAND, 320, true);
            lcd::band(bands[b], BAND);   // at most two in flight: the one three bands ago is done
        }
        lcd::wait();
        out_us = (uint32_t)esp_timer_get_time() - t0;
        xTaskNotifyGive(main_task);
    }
}

// The link on UART0, from a clean slate. Launched from TinyDeck Home, the UART can come up still
// running at the boot loader's 115200 even though its divider reads back as 2 Mbaud: so the whole
// peripheral is reset first, and set up again whenever nothing intelligible arrives for a while.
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

// a request for everything, carrying the link counters and why the CYD last restarted
static void send_diag()
{
    uint32_t baud = 0;
    uart_get_baudrate(PORT, &baud);
    uint32_t v[14] = {UM_PROTO, d_bytes, d_starts, d_frames, d_states, d_unpack_bad, d_ferr, d_ovf, d_full, d_brk, d_perr,
                      baud / 100, d_rebaud, (uint32_t)esp_reset_reason()};
    uint8_t b[32];
    b[0] = UM_PROTO;
    for (int i = 1; i < 14; i++) { uint16_t x = v[i] > 65535 ? 65535 : (uint16_t)v[i]; b[1 + (i - 1) * 2] = x; b[2 + (i - 1) * 2] = x >> 8; }
    send(UM_REQ, b, 27);
}

// the last frame drawn, row by row (type 0x7F: u8 row, then 160 RGB565 pixels), plus what it was made of
static void send_shot(const uint16_t *f)
{
    static uint8_t buf[7 + 1 + 320 + 8];
    uint8_t info[8] = {S.mode, S.level, (uint8_t)L.idx, (uint8_t)(R.lv != nullptr), (uint8_t)(R.lv == &L), (uint8_t)have_state, S.world, 0};
    int n = um_frame(buf, 0x7D, info, 8);
    xSemaphoreTake(s_tx, portMAX_DELAY);
    uart_write_bytes(PORT, buf, n);
    for (int y = 0; y < LH; y++) {
        static uint8_t row[1 + 320];
        row[0] = (uint8_t)y;
        memcpy(row + 1, f + y * LW, 320);
        n = um_frame(buf, 0x7F, row, 321);
        uart_write_bytes(PORT, buf, n);
    }
    xSemaphoreGive(s_tx);
}

static void waiting_screen(uint32_t t)
{
    um_state_t s = {};
    s.mode = M_BOOT;
    s.tick = t / 16;
    R.fb = fb[0];
    const Level *keep = R.lv;   // the logo alone; the level stays loaded for when snapshots come back
    R.lv = nullptr;
    render_frame(R, s, 0.03f, nullptr);
    R.lv = keep;
    draw_text(R, 80 - text_width("waiting for the Cardputer") / 2, 92, "waiting for the Cardputer", 0x8410);
    char b[64];
    snprintf(b, sizeof b, "rx %lu  starts %lu  ok %lu", (unsigned long)d_bytes, (unsigned long)d_starts, (unsigned long)d_frames);
    draw_text(R, 80 - text_width(b) / 2, 103, b, 0x6B4D);
    uint32_t baud = 0;
    uart_get_baudrate(PORT, &baud);
    snprintf(b, sizeof b, "states %lu  bad %lu  baud %lu  fix %lu", (unsigned long)d_states, (unsigned long)d_unpack_bad,
             (unsigned long)baud, (unsigned long)d_rebaud);
    draw_text(R, 80 - text_width(b) / 2, 112, b, 0x6B4D);
}

extern "C" void app_main()
{
    s_tx = xSemaphoreCreateMutex();
#ifdef CYD_S3
    nvs_flash_init();   // before the link: what Home learned about the board (which way round the link is, VCOM)
#endif
    // the link first: the Cardputer may already be talking
    link_init();
#ifdef CYD_S3
    bool touch_ok = cyds3::touch_begin();
#else
    // touch calibration, from TinyDeck Groove (same CYD)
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
    for (auto &f : fb) f = (uint16_t *)heap_caps_malloc(LW * LH * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    for (auto &b : bands) b = (uint16_t *)heap_caps_malloc(320 * BAND * 2, MALLOC_CAP_DMA);
    if (!fb[0] || !fb[1] || !bands[0] || !bands[1] || !bands[2]) {
        lcd::fill(0x00F8);   // red: out of memory
        for (;;) vTaskDelay(1000);
    }
    render_init(R, LW, LH, W_LIGHT, fb[0]);
    for (auto &o : outR) { o.W = LW; o.H = LH; }
    main_task = xTaskGetCurrentTaskHandle();
    xTaskCreatePinnedToCore(output_task, "out", 4096, nullptr, 6, &out_task, 0);
#ifdef CYD_S3
    if (touch_ok)
#endif
        xTaskCreatePinnedToCore(touch_task, "touch", 3072, nullptr, 3, nullptr, 0);
    vTaskPrioritySet(nullptr, 5);
    send_diag();   // straight away: it carries why the CYD (re)started

    int k = 0;
    bool busy = false;   // the output task has a frame
    uint32_t last = ms(), fps_at = ms(), frames = 0, render_us = 0, last_req = 0;
    for (;;) {
        bool fresh = poll_link(have_state ? 20 : 30);
        uint32_t now = ms();
        // the link must run at 2 Mbaud: something once left it at the boot loader's 115200. Check, mend.
        // nothing intelligible for 2 s: set the link up again from scratch
#ifdef CYD_S3
        if (!d_frames) {   // nothing heard yet: maybe the wires are the other way round
            xSemaphoreTake(s_tx, portMAX_DELAY);
            cyds3::link_try_other(PORT);
            xSemaphoreGive(s_tx);
        }
#endif
        static uint32_t frames_seen, frames_at;
        if (d_frames != frames_seen) { frames_seen = d_frames; frames_at = now; }
        else if (now - frames_at > 2000) {
            frames_at = now;
            xSemaphoreTake(s_tx, portMAX_DELAY);
            link_init();
            xSemaphoreGive(s_tx);
            d_rebaud++;
        }
        static uint32_t baud_at;
        if (now - baud_at > 1000) {
            baud_at = now;
            uint32_t baud = 0;
            uint32_t want = LINK_BAUD;
            if (uart_get_baudrate(PORT, &baud) == ESP_OK && (baud < want * 98 / 100 || baud > want * 102 / 100)) {
                uart_set_baudrate(PORT, want);
                d_rebaud++;
            }
        }
        if (!have_state || now - state_at > 1500) {
            if (now - last_req > 700) { last_req = now; send_diag(); }
            if (busy) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); busy = false; }
            waiting_screen(now);
            if (s_shot_req) { s_shot_req = false; send_shot(fb[0]); }
            static bool confirmed_w;
            if (!confirmed_w) { confirmed_w = true; esp_ota_mark_app_valid_cancel_rollback(); }
            outR[0].fb = fb[0];
            memcpy(outR[0].rowshift, R.rowshift, sizeof R.rowshift);
            outR[0].veil = 0;
            out_k = 0;
            xTaskNotifyGive(out_task);
            busy = true;
            continue;
        }
        if (!fresh) continue;
        // the level this snapshot is in
        if (S.level < NLEVELS && (L.idx != S.level || R.lv != &L)) {
            if (busy) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); busy = false; }
            if (L.idx != S.level) L.load(S.level);
            render_level(R, &L);
        }
        L.gates = S.gates;
        float dt = (now - last) / 1000.0f;
        if (dt > 0.1f) dt = 0.1f;
        last = now;
        uint32_t t0 = (uint32_t)esp_timer_get_time();
        R.fb = fb[k];
        render_frame(R, S, dt, &L);
        render_us = (uint32_t)esp_timer_get_time() - t0;
        if (s_shot_req) { s_shot_req = false; send_shot(fb[k]); }
        // hand it over (wait for the frame before it to be out first)
        if (busy) ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        outR[k].fb = fb[k];
        memcpy(outR[k].rowshift, R.rowshift, sizeof R.rowshift);
        outR[k].veil = R.veil;
        out_k = k;
        xTaskNotifyGive(out_task);
        busy = true;
        k ^= 1;
        frames++;
        static bool confirmed;
        if (!confirmed) {   // Home's bootloader rolls back to Home unless the app says it's fine
            confirmed = true;
            esp_ota_mark_app_valid_cancel_rollback();
        }
        if (now - fps_at >= 2000) {
            uint8_t m[7] = {(uint8_t)(frames * 1000 / (now - fps_at)), (uint8_t)(render_us / 1000), (uint8_t)(out_us / 1000),
                            (uint8_t)(lcd::write_hz() / 1000000), g_check_bad[0], g_check_bad[1], g_check_order};
            send(UM_FPS, m, 7);
            fps_at = now;
            frames = 0;
        }
    }
}
