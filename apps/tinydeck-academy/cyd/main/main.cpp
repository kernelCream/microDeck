// TinyDeck Academy, the CYD: the page. The Cardputer sends a display list (rectangles, runs of text
// in the Liberation fonts and pictures, already laid out) and the cursor; this side draws them with
// the outline fonts, asks for the pictures it hasn't got, redraws only the bands that changed and
// sends back touches.
// -DCYD_S3, the CYD-S3: the link at 5 Mbaud on IO43/44 (either way round; pictures come in twice as fast),
// capacitive touch, and the changed rows sent turned, in step with the panel's refresh (cyd_s3_idf.cpp).
#include "ili9341.h"
#ifdef CYD_S3
#include "cyd_s3_idf.h"
#define LINK_BAUD cyds3::link_baud()
#else
#define LINK_BAUD WR_BAUD
#endif
#include "wr.h"
#include "render.h"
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
#include <string.h>
#include <stdlib.h>

static const uart_port_t PORT = UART_NUM_0;
static inline uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

// the fonts, built in (EMBED_FILES)
#define FONT(n) extern const uint8_t n##_start[] asm("_binary_" #n "_ttf_start");
FONT(serif0) FONT(serif1) FONT(serif2) FONT(serif3) FONT(sans0) FONT(sans1) FONT(sans2) FONT(sans3) FONT(mono0) FONT(mono1) FONT(mono2) FONT(mono3)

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
    int len = wr_frame(buf, type, p, n);
    xSemaphoreTake(s_tx, portMAX_DELAY);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}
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
    uart_driver_install(PORT, 16384, 1024, 0, nullptr, 0);
    for (int i = 0; i < 5 && uart_param_config(PORT, &uc) != ESP_OK; i++) vTaskDelay(pdMS_TO_TICKS(10));
#ifdef CYD_S3
    cyds3::link_pins(PORT);
#else
    uart_set_pin(PORT, 1, 3, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
#endif
    uart_set_baudrate(PORT, LINK_BAUD);
}

// two lists: the one shown and the one arriving
static uint8_t *s_show, *s_pend;
static int s_show_n, s_pend_n;
static uint16_t s_bg = 0xFFFF, s_pend_bg, s_pend_seq;
static bool s_pend_ok;
static struct { int x, y, w, h; uint16_t c; bool on; } s_cur, s_cur_drawn;
static bool s_new_list, s_cur_changed;
static uint32_t s_frames_in, s_heard_at;

// a picture arriving in pieces
static struct { uint32_t id, total, got; uint8_t *buf; } s_in;
static bool s_img_arrived;
static struct { uint32_t id, at; } s_asked[16];
static inline uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void img_piece(const uint8_t *p, int len)
{
    if (len < 12) return;
    uint32_t id = rd32(p), total = rd32(p + 4), off = rd32(p + 8);
    for (auto &a : s_asked) if (a.id == id) a.at = ms();   // it's coming: no need to ask again yet
    if (total == 0) { rnd::img_fail(id); s_img_arrived = true; return; }
    if (total > 96 * 1024) return;
    if (off == 0 || s_in.id != id || s_in.total != total) {
        if (off != 0) return;
        free(s_in.buf);
        s_in.buf = (uint8_t *)malloc(total);
        if (!s_in.buf) {   // room: the pictures drawn longest ago go
            rnd::img_trim((int)total + 16 * 1024);
            s_in.buf = (uint8_t *)malloc(total);
        }
        s_in.id = id;
        s_in.total = total;
        s_in.got = 0;
        if (!s_in.buf) { s_in.id = 0; return; }
    }
    if (off != s_in.got || off + (len - 12) > total) return;   // a piece went missing: asked again later
    memcpy(s_in.buf + off, p + 12, len - 12);
    s_in.got += len - 12;
    if (s_in.got == total) {
        rnd::img_add(id, s_in.buf, (int)total);
        free(s_in.buf);
        s_in = {};
        for (auto &a : s_asked) if (a.id == id) a = {};
        s_img_arrived = true;
    }
}
// the pictures on the page that aren't here: ask (again after 2 s)
static void ask_pictures()
{
    uint32_t miss[16];
    int n = rnd::img_missing(miss, 16);
    uint8_t m[24];
    int k = 0;
    uint32_t now = ms();
    for (int i = 0; i < n && k < 6; i++) {
        int slot = -1, empty = -1;
        for (int j = 0; j < 16; j++) {
            if (s_asked[j].id == miss[i]) slot = j;
            else if (!s_asked[j].id && empty < 0) empty = j;
        }
        if (slot >= 0 && now - s_asked[slot].at < 2000) continue;
        if (slot < 0) slot = empty >= 0 ? empty : (int)(now % 16);
        s_asked[slot] = {miss[i], now};
        memcpy(m + 4 * k++, &miss[i], 4);
    }
    if (k) send(W_IMG_NEED, m, 4 * k);
}

static void on_frame(uint8_t type, const uint8_t *p, int len)
{
    s_frames_in++;
    s_heard_at = ms();
#ifdef CYD_S3
    cyds3::link_heard();
#endif
    switch (type) {
        case W_BEGIN:
            if (len < 4) return;
            s_pend_seq = (uint16_t)(p[0] | p[1] << 8);
            s_pend_bg = (uint16_t)(p[2] | p[3] << 8);
            s_pend_n = 0;
            s_pend_ok = true;
            break;
        case W_ITEMS:
            if (!s_pend_ok) return;
            if (s_pend_n + len > WR_LIST_MAX) { s_pend_ok = false; return; }
            memcpy(s_pend + s_pend_n, p, len);
            s_pend_n += len;
            break;
        case W_END: {
            if (len < 6) return;
            uint16_t seq = (uint16_t)(p[0] | p[1] << 8);
            uint32_t n = p[2] | p[3] << 8 | p[4] << 16 | (uint32_t)p[5] << 24;
            if (!s_pend_ok || seq != s_pend_seq || n != (uint32_t)s_pend_n) { send(W_NEED, nullptr, 0); s_pend_ok = false; return; }
            uint8_t *t = s_show; s_show = s_pend; s_pend = t;
            s_show_n = s_pend_n;
            s_bg = s_pend_bg;
            s_pend_ok = false;
            s_new_list = true;
            break;
        }
        case W_CURSOR:
            if (len < 10) return;
            s_cur.x = (int16_t)(p[0] | p[1] << 8);
            s_cur.y = (int16_t)(p[2] | p[3] << 8);
            s_cur.h = (int16_t)(p[4] | p[5] << 8);
            s_cur.w = p[6] ? p[6] : 1;
            s_cur.c = (uint16_t)(p[7] | p[8] << 8);
            s_cur.on = p[9];
            s_cur_changed = true;
            break;
        case W_BRIGHT:
            if (len >= 1) lcd::backlight(p[0] * 100 / 255);
            break;
        case W_IMG_DATA:
            img_piece(p, len);
            break;
    }
}
static void poll_link(int wait_ms)
{
    static wr_parser_t ps;
    static uint8_t rx[1024];
    int n = uart_read_bytes(PORT, rx, 1, pdMS_TO_TICKS(wait_ms));
    while (n > 0) {
        for (int i = 0; i < n; i++) {
            tdk_home_feed(rx[i]);
            uint8_t type;
            const uint8_t *p;
            int len;
            if (wr_feed(&ps, rx[i], &type, &p, &len)) on_frame(type, p, len);
        }
        size_t more = 0;
        uart_get_buffered_data_len(PORT, &more);
        if (!more) break;
        n = uart_read_bytes(PORT, rx, more < sizeof rx ? more : sizeof rx, 0);
    }
}

// ---------------------------------------------------------------- touch (XPT2046, TinyDeck Groove's calibration)
#ifdef CYD_S3
static bool touch_xy(int *x, int *y)   // the CYD-S3's capacitive glass: the first finger
{
    int xs[2], ys[2];
    if (!cyds3::touch_read(xs, ys)) return false;
    *x = xs[0], *y = ys[0];
    return true;
}
#else
static const gpio_num_t T_CLK = GPIO_NUM_25, T_MOSI = GPIO_NUM_32, T_MISO = GPIO_NUM_39, T_CS = GPIO_NUM_33;
static float cal[6];
static bool cal_ok;
static inline void tdelay() { for (volatile int i = 0; i < 12; i = i + 1) {} }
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
static void touch_task(void *)
{
    bool down = false;
    int lx = 0, ly = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(16));
        int x = 0, y = 0;
        bool d = touch_xy(&x, &y);
        if (d) {
            uint8_t m[5] = {(uint8_t)(down ? 2 : 1), (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8)};
            send(W_TOUCH, m, 5);
            lx = x; ly = y;
        } else if (down) {
            uint8_t m[5] = {0, (uint8_t)lx, (uint8_t)(lx >> 8), (uint8_t)ly, (uint8_t)(ly >> 8)};
            send(W_TOUCH, m, 5);
        }
        down = d;
    }
}

// ---------------------------------------------------------------- drawing: only the bands that changed
static uint16_t *s_band[3];
static uint32_t s_hash[rnd::NBANDS];
static bool s_blink_on = true;
static void draw_bands(const bool *which)
{
    rnd::set_list(s_show, s_show_n, s_bg);
    rnd::set_cursor(s_cur.x, s_cur.y, s_cur.w, s_cur.h, s_cur.c, s_cur.on && s_blink_on);
    int b = 0;
    for (int k = 0; k < rnd::NBANDS;) {
        if (!which[k]) { k++; continue; }
        int e = k;
        while (e < rnd::NBANDS && which[e]) e++;
        lcd::rows_begin(k * rnd::BAND, e * rnd::BAND);
        for (int j = k; j < e; j++) {
            uint16_t *px = s_band[b];
            rnd::band(px, j * rnd::BAND, (j + 1) * rnd::BAND);
            for (int i = 0; i < WR_W * rnd::BAND; i++) px[i] = (uint16_t)(px[i] << 8 | px[i] >> 8);
            lcd::band(px, rnd::BAND);
            b = (b + 1) % 3;
        }
        lcd::wait();
        k = e;
    }
    s_cur_drawn = s_cur;
    s_cur_drawn.on = s_cur.on && s_blink_on;
}
static void mark_cursor(bool *which, int y, int h)
{
    if (h <= 0) return;
    int b0 = y / rnd::BAND, b1 = (y + h - 1) / rnd::BAND;
    for (int k = b0 < 0 ? 0 : b0; k <= b1 && k < rnd::NBANDS; k++) which[k] = true;
}
static void splash()
{
    // a white page with the name, until the Cardputer speaks
    static const uint8_t T[] = "Academy";
    const int TN = (int)sizeof T - 1;
    uint8_t list[64];
    int n = 0;
    list[n++] = IT_TEXT;
    int16_t x = (int16_t)((160 - rnd::text_width(face_of(FAM_SERIF, false, false), 26, (const char *)T, TN) / 2) * 4);
    list[n++] = (uint8_t)x; list[n++] = (uint8_t)(x >> 8);
    list[n++] = 120; list[n++] = 0;
    list[n++] = (uint8_t)face_of(FAM_SERIF, false, false);
    list[n++] = (uint8_t)(26 * 16); list[n++] = (uint8_t)((26 * 16) >> 8);
    uint16_t c = rgb565(0x202122);
    list[n++] = (uint8_t)c; list[n++] = (uint8_t)(c >> 8);
    list[n++] = 0; list[n++] = 0; list[n++] = 0;
    list[n++] = (uint8_t)TN;
    memcpy(list + n, T, TN);
    n += 9;
    memcpy(s_show, list, n);
    s_show_n = n;
    s_bg = 0xFFFF;
    bool all[rnd::NBANDS];
    for (bool &b : all) b = true;
    draw_bands(all);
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
    for (auto &b : s_band) b = (uint16_t *)heap_caps_malloc(WR_W * rnd::BAND * 2, MALLOC_CAP_DMA);
    s_show = (uint8_t *)heap_caps_malloc(WR_LIST_MAX, MALLOC_CAP_8BIT);
    s_pend = (uint8_t *)heap_caps_malloc(WR_LIST_MAX, MALLOC_CAP_8BIT);
    const uint8_t *fonts[12] = {serif0_start, serif1_start, serif2_start, serif3_start, sans0_start, sans1_start,
                                sans2_start, sans3_start, mono0_start, mono1_start, mono2_start, mono3_start};
    bool ok = s_band[0] && s_band[1] && s_band[2] && s_show && s_pend && rnd::init(fonts, 36 * 1024);
    // the pictures get what's left, less room for one arriving and for the link
    int spare = (int)heap_caps_get_free_size(MALLOC_CAP_8BIT) - 48 * 1024;
    rnd::img_budget(spare < 32 * 1024 ? 32 * 1024 : spare > 120 * 1024 ? 120 * 1024 : spare);
    if (!ok) {
        lcd::fill(0x00F8);
        for (;;) vTaskDelay(1000);
    }
    splash();
    xTaskCreatePinnedToCore(touch_task, "touch", 3072, nullptr, 3, nullptr, 0);
    vTaskPrioritySet(nullptr, 5);
    send(W_HELLO, nullptr, 0);
    esp_ota_mark_app_valid_cancel_rollback();

    uint32_t hello_at = ms(), frames_seen = 0, frames_at = ms(), blink_at = ms();
    for (;;) {
        poll_link(10);
        uint32_t now = ms();
#ifdef CYD_S3
        if (!s_frames_in) {   // nothing heard yet: maybe the wires are the other way round
            xSemaphoreTake(s_tx, portMAX_DELAY);
            cyds3::link_try_other(PORT);
            xSemaphoreGive(s_tx);
        }
#endif
        // nothing heard for 2 s: the link again from scratch
        if (s_frames_in != frames_seen) { frames_seen = s_frames_in; frames_at = now; }
        else if (now - frames_at > 2000) {
            frames_at = now;
            xSemaphoreTake(s_tx, portMAX_DELAY);
            link_init();
            xSemaphoreGive(s_tx);
        }
        if (now - s_heard_at > 1500 && now - hello_at > 1000) { hello_at = now; send(W_HELLO, nullptr, 0); }
        static uint32_t ask_at;
        if (now - ask_at > 1000) { ask_at = now; rnd::set_list(s_show, s_show_n, s_bg); ask_pictures(); }
        bool which[rnd::NBANDS] = {};
        bool any = false;
        if (s_new_list || s_img_arrived) {
            s_new_list = false;
            s_img_arrived = false;
            rnd::set_list(s_show, s_show_n, s_bg);
            ask_pictures();
            uint32_t h[rnd::NBANDS];
            rnd::hashes(h);
            for (int k = 0; k < rnd::NBANDS; k++) if (h[k] != s_hash[k]) { which[k] = true; s_hash[k] = h[k]; any = true; }
        }
        if (s_cur_changed) {
            s_cur_changed = false;
            s_blink_on = true;
            blink_at = now;
            mark_cursor(which, s_cur_drawn.y, s_cur_drawn.h);
            mark_cursor(which, s_cur.y, s_cur.h);
            any = true;
        }
        if (s_cur.on && now - blink_at > 530 && !any) {
            blink_at = now;
            s_blink_on = !s_blink_on;
            mark_cursor(which, s_cur.y, s_cur.h);
            any = true;
        }
        if (any) draw_bands(which);
    }
}
