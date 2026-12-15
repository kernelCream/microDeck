// The CYD-S3 for the ESP-IDF apps: the panel, frames in step with its refresh, touch, the link (cyd_s3_idf.h).
//
//   ILI9341V 240x320 IPS   SPI2: SCK 12, MOSI 11, MISO 13, CS 10, DC 46; reset = EN; backlight 45 (PWM)
//   FT6336G touch          I2C: SDA 16, SCL 15, RST 18, address 0x38
//   link                   UART0 on IO43 / IO44, either way round
//
// Frames: the panel is portrait and refreshes its own rows one after another; each is a column of the
// landscape picture. Written row by row in landscape, a frame always had the refresh sweeping across it, so
// anything moving showed a seam. Here the rows an app sends are gathered into a frame in PSRAM, and a task
// sends it in the panel's own row order (turned, 16 rows a piece, the next turned while one goes by DMA),
// from its first row to its last, started where the refresh can't meet it: written faster than the refresh
// shows rows (a few changed rows), as the refresh nears the bottom; slower (a whole frame, ~52 us a row
// against ~38.7), just after it has passed the top. MADCTL's ML stays clear throughout (turning the refresh
// round and back made moving things flicker). TinyDeck Home does the same (home/tinydeck-home/cyd/S3.md).
#include "ili9341.h"
#include "cyd_s3_idf.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/i2c_master.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include <string.h>
#include <stdlib.h>

uint8_t g_check_bad[2], g_check_order, g_checks;   // (the classic driver's start-up check, for the apps' logs)

namespace {

constexpr int P_MOSI = 11, P_MISO = 13, P_SCLK = 12, P_CS = 10, P_DC = 46, P_BL = 45;
constexpr int W = 320, H = 240, PH = 320, PIECE = 16;
spi_device_handle_t s_fast, s_slow;
uint32_t s_hz = 40000000;
bool s_flip;
uint8_t s_madctl = 0xA8;

uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

void IRAM_ATTR pre_cb(spi_transaction_t *t) { gpio_set_level((gpio_num_t)P_DC, (int)(intptr_t)t->user); }
inline void cs(int v) { gpio_set_level((gpio_num_t)P_CS, v); }

void cmd_raw(spi_device_handle_t d, uint8_t c)
{
    spi_transaction_t t = {};
    t.length = 8;
    t.flags = SPI_TRANS_USE_TXDATA;
    t.tx_data[0] = c;
    t.user = (void *)0;
    spi_device_polling_transmit(d, &t);
}
void data_raw(spi_device_handle_t d, const uint8_t *p, int n)
{
    if (n <= 0) return;
    spi_transaction_t t = {};
    t.length = n * 8;
    if (n <= 4) { t.flags = SPI_TRANS_USE_TXDATA; memcpy(t.tx_data, p, n); }
    else t.tx_buffer = p;
    t.user = (void *)1;
    spi_device_polling_transmit(d, &t);
}
void cmd(spi_device_handle_t d, uint8_t c) { cs(0); cmd_raw(d, c); cs(1); }
void cmd_data(spi_device_handle_t d, uint8_t c, const uint8_t *p, int n) { cs(0); cmd_raw(d, c); data_raw(d, p, n); cs(1); }
void window(spi_device_handle_t d, int x0, int y0, int x1, int y1)   // with CS already low
{
    uint8_t ca[4] = {(uint8_t)(x0 >> 8), (uint8_t)x0, (uint8_t)(x1 >> 8), (uint8_t)x1};
    uint8_t pa[4] = {(uint8_t)(y0 >> 8), (uint8_t)y0, (uint8_t)(y1 >> 8), (uint8_t)y1};
    cmd_raw(d, 0x2A); data_raw(d, ca, 4);
    cmd_raw(d, 0x2B); data_raw(d, pa, 4);
}

spi_device_handle_t add(int hz, int queue)
{
    spi_device_interface_config_t dc = {};
    dc.clock_speed_hz = hz;
    dc.mode = 0;
    dc.spics_io_num = -1;
    dc.queue_size = queue;
    dc.pre_cb = pre_cb;
    dc.flags = SPI_DEVICE_HALFDUPLEX;
    spi_device_handle_t h = nullptr;
    spi_bus_add_device(SPI2_HOST, &dc, &h);
    return h;
}

// what TinyDeck Home learned about this board (NVS "cyds3", written by Arduino's Preferences: u8 values)
uint8_t nvs_u8(const char *key, uint8_t dflt)
{
    nvs_handle_t h;
    uint8_t v = dflt;
    esp_err_t e = nvs_open("cyds3", NVS_READONLY, &h);
    if (e == ESP_ERR_NVS_NOT_INITIALIZED && nvs_flash_init() == ESP_OK) e = nvs_open("cyds3", NVS_READONLY, &h);
    if (e == ESP_OK) {
        if (nvs_get_u8(h, key, &v) != ESP_OK) v = dflt;
        nvs_close(h);
    }
    return v;
}

// Write a pattern fast, read it back slowly: wrong pixels mean the panel can't take that speed.
bool check(spi_device_handle_t wr)
{
    const int CW = 64, CH = 4, N = CW * CH;
    uint16_t *be = (uint16_t *)heap_caps_malloc(N * 2, MALLOC_CAP_DMA);
    uint16_t *out = (uint16_t *)heap_caps_malloc(N * 2, MALLOC_CAP_8BIT);
    uint8_t *in = (uint8_t *)heap_caps_malloc(((1 + N * 3) + 3) & ~3, MALLOC_CAP_DMA);
    if (!out || !in || !be) { free(out); free(in); free(be); return false; }
    uint32_t seed = 0x1234567u ^ (uint32_t)(intptr_t)wr;
    for (int i = 0; i < N; i++) { seed = seed * 1664525u + 1013904223u; out[i] = (uint16_t)(seed >> 16); be[i] = (uint16_t)(out[i] << 8 | out[i] >> 8); }
    cs(0);
    window(wr, 0, 0, CW - 1, CH - 1);
    cmd_raw(wr, 0x2C);
    data_raw(wr, (const uint8_t *)be, N * 2);
    cs(1);
    cs(0);
    window(s_slow, 0, 0, CW - 1, CH - 1);
    cmd_raw(s_slow, 0x2E);
    spi_transaction_t t = {};
    t.rxlength = (((1 + N * 3) + 3) & ~3) * 8;
    t.rx_buffer = in;
    t.user = (void *)1;
    spi_device_polling_transmit(s_slow, &t);
    cs(1);
    int bad[2] = {0, 0};
    for (int i = 0; i < N; i++) {
        uint16_t a = out[i];
        const uint8_t *p = in + 1 + i * 3;
        for (int o = 0; o < 2; o++) {
            int r = p[o ? 2 : 0] >> 3, g = p[1] >> 2, b = p[o ? 0 : 2] >> 3;
            int dr = (a >> 11) - r, dg = ((a >> 5) & 63) - g, db = (a & 31) - b;
            if (dr < -1 || dr > 1 || dg < -1 || dg > 1 || db < -1 || db > 1) bad[o]++;
        }
    }
    free(out); free(in); free(be);
    int k = wr == s_fast ? 0 : 1;
    g_check_bad[k] = (uint8_t)(bad[0] < bad[1] ? bad[0] : bad[1]);
    g_checks++;
    return (bad[0] < bad[1] ? bad[0] : bad[1]) <= N / 100;
}

// ---------------------------------------------------------------- the refresh
bool s_timed;
float s_line_us = 38.7f;
int s_lines = 324, s_refresh_us = 12550;

// 45h: one dummy bit, then the scan line's high and low bytes; two reads must agree
int scanline_once()
{
    cs(0);
    cmd_raw(s_slow, 0x45);
    spi_transaction_t t = {};
    t.rxlength = 24;
    t.flags = SPI_TRANS_USE_RXDATA;
    t.user = (void *)1;
    spi_device_polling_transmit(s_slow, &t);
    cs(1);
    uint32_t v = (uint32_t)t.rx_data[0] << 16 | (uint32_t)t.rx_data[1] << 8 | t.rx_data[2];
    return (int)((v >> 7) & 0x3FF);
}
int scanline()
{
    int a = scanline_once();
    for (int k = 0; k < 4; k++) {
        int b = scanline_once();
        if (b >= a && b - a <= 8) return b;
        a = b;
    }
    return a;
}
void measure_refresh()
{
    int hi = 0, wraps = 0, last = scanline();
    int64_t t0 = esp_timer_get_time(), first = 0, at = 0;
    while (wraps < 5 && esp_timer_get_time() - t0 < 200000) {
        int v = scanline();
        if (v > hi) hi = v;
        if (v < last - 100) { at = esp_timer_get_time(); if (!wraps) first = at; wraps++; }
        last = v;
    }
    s_timed = wraps >= 3 && hi >= 300 && hi < 400;
    if (s_timed) {
        s_lines = hi + 1;
        s_refresh_us = (int)((at - first) / (wraps - 1));
        s_line_us = (float)s_refresh_us / s_lines;
    }
}

// waits for the refresh to be where the panel's rows (w pixels each) can be written without meeting it
void wait_for_refresh(int w)
{
    if (!s_timed) return;
    const float L = s_line_us, row_us = w * 16.0f / (s_hz / 1e6f) + 5.0f;
    const int N = s_lines;
    int lo, hi;
    if (row_us < L) { lo = (int)(N * (1 - row_us / L)) + 8; if (lo > N - 4) lo = N - 4; hi = N; }
    else { lo = 2; hi = (int)(N - (PH - 1) * (row_us / L - 1)) - 20; if (hi < 12) hi = 12; }
    const int64_t t0 = esp_timer_get_time();
    for (;;) {
        int s = scanline();
        if ((s >= lo && s < hi) || esp_timer_get_time() - t0 > s_refresh_us + 2000) return;
        int to_go = s < lo ? lo - s : N - s + lo;   // rows until the window opens
        int us = (int)(to_go * L);
        if (us > 2500) vTaskDelay(pdMS_TO_TICKS(us / 1000 - 1));   // (the other tasks on this core run meanwhile)
    }
}

// ---------------------------------------------------------------- frames
uint16_t *s_f[2];          // two landscape frames, panel byte order (PSRAM)
int s_back;
int s_wy0, s_wy1, s_wy;    // the rows being gathered into the back frame
uint16_t *s_bounce[2];     // the turned pieces (internal, DMA)
SemaphoreHandle_t s_free;  // given while no frame is on its way
QueueHandle_t s_q;
struct Job { const uint16_t *f; int ya, yb; };

void send_turned(const uint16_t *frame, int ya, int yb)
{
    const int w = yb - ya, pxa = s_flip ? H - yb : ya;   // the rows that changed: the panel's columns
    wait_for_refresh(w);
    const uint8_t portrait = 0x08;   // the panel's own rows and columns, BGR
    cmd_data(s_fast, 0x36, &portrait, 1);
    cs(0);
    window(s_fast, pxa, 0, pxa + w - 1, PH - 1);
    cmd_raw(s_fast, 0x2C);
    static spi_transaction_t tr[2];
    int inflight = 0;
    for (int py = 0, k = 0; py < PH; k ^= 1) {
        if (inflight == 2) {   // the piece that used this buffer has gone
            spi_transaction_t *r;
            spi_device_get_trans_result(s_fast, &r, portMAX_DELAY);
            inflight--;
        }
        int rows = PH - py < PIECE ? PH - py : PIECE;
        uint16_t *b = s_bounce[k];
        for (int rr = 0; rr < rows; rr++) {
            uint16_t *dst = b + rr * w;
            int y = py + rr;
            if (!s_flip) {   // the panel's (px, y) is the picture's (W - 1 - y, px)
                const uint16_t *src = frame + (W - 1 - y) + pxa * W;
                for (int c = 0; c < w; c++, src += W) dst[c] = *src;
            } else {         // turned: the picture's (y, H - 1 - px)
                const uint16_t *src = frame + y + (H - 1 - pxa) * W;
                for (int c = 0; c < w; c++, src -= W) dst[c] = *src;
            }
        }
        memset(&tr[k], 0, sizeof tr[k]);
        tr[k].length = (size_t)w * rows * 16;
        tr[k].tx_buffer = b;
        tr[k].user = (void *)1;
        spi_device_queue_trans(s_fast, &tr[k], portMAX_DELAY);
        inflight++;
        py += rows;
    }
    while (inflight > 0) {
        spi_transaction_t *r;
        spi_device_get_trans_result(s_fast, &r, portMAX_DELAY);
        inflight--;
    }
    cs(1);
    cmd_data(s_fast, 0x36, &s_madctl, 1);   // landscape again (ML clear)
}

void push_task(void *)
{
    Job j;
    for (;;) {
        xQueueReceive(s_q, &j, portMAX_DELAY);
        send_turned(j.f, j.ya, j.yb);
        xSemaphoreGive(s_free);
    }
}

// rows [ya, yb) of the back frame are done: off they go, and the other frame (kept whole) is drawn into next
void submit(int ya, int yb)
{
    if (ya >= yb) return;
    xSemaphoreTake(s_free, portMAX_DELAY);   // the frame before has gone
    Job j = {s_f[s_back], ya, yb};
    xQueueSend(s_q, &j, portMAX_DELAY);
    int nb = s_back ^ 1;
    memcpy(s_f[nb] + ya * W, s_f[s_back] + ya * W, (size_t)(yb - ya) * W * 2);
    s_back = nb;
}

// ---------------------------------------------------------------- touch
i2c_master_dev_handle_t s_touch;

// ---------------------------------------------------------------- the link
bool s_swapped, s_heard, s_saved, s_pins_read;
uint32_t s_pins_at;

}  // namespace

namespace lcd {

void backlight(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    int d = 8 + pct * 247 / 100;   // the IPS panel goes dark below ~8
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, d > 255 ? 255 : d);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

uint32_t write_hz() { return s_hz; }

void init()
{
    gpio_config_t g = {};
    g.pin_bit_mask = (1ULL << P_DC) | (1ULL << P_CS);
    g.mode = GPIO_MODE_OUTPUT;
    gpio_config(&g);
    cs(1);
    ledc_timer_config_t tc = {};
    tc.speed_mode = LEDC_LOW_SPEED_MODE;
    tc.duty_resolution = LEDC_TIMER_8_BIT;
    tc.timer_num = LEDC_TIMER_0;
    tc.freq_hz = 12000;
    tc.clk_cfg = LEDC_AUTO_CLK;
    ledc_timer_config(&tc);
    ledc_channel_config_t cc = {};
    cc.gpio_num = P_BL;
    cc.speed_mode = LEDC_LOW_SPEED_MODE;
    cc.channel = LEDC_CHANNEL_0;
    cc.timer_sel = LEDC_TIMER_0;
    cc.duty = 0;
    ledc_channel_config(&cc);

    spi_bus_config_t bc = {};
    bc.mosi_io_num = P_MOSI;
    bc.miso_io_num = P_MISO;
    bc.sclk_io_num = P_SCLK;
    bc.quadwp_io_num = -1;
    bc.quadhd_io_num = -1;
    bc.max_transfer_sz = PIECE * H * 2;
    spi_bus_initialize(SPI2_HOST, &bc, SPI_DMA_CH_AUTO);
    spi_device_handle_t f80 = add(80000000, 3), f40 = add(40000000, 3);
    s_slow = add(16000000, 1);

    // the maker's values for this IPS glass (LovyanGFX's left a DC bias: pictures stuck), with this panel's
    // VCOM as Home tuned it, and which way up Home holds the board
    s_flip = nvs_u8("flip", 0) != 0;
    s_madctl = s_flip ? 0x6C : 0xA8;   // as Home: rotation 1 (turned) or 3, BGR; no ML
    cmd(f40, 0x01);
    vTaskDelay(pdMS_TO_TICKS(150));
    static uint8_t init_cmds[] = {
        0xCF, 3, 0x00, 0xC1, 0x30,
        0xED, 4, 0x64, 0x03, 0x12, 0x81,
        0xE8, 3, 0x85, 0x00, 0x78,
        0xCB, 5, 0x39, 0x2C, 0x00, 0x34, 0x02,
        0xF7, 1, 0x20,
        0xEA, 2, 0x00, 0x00,
        0xC0, 1, 0x13,
        0xC1, 1, 0x13,
        0xC5, 2, 0x22, 0x35,
        0xC7, 1, 0xBD,
        0xF6, 2, 0x01, 0x30,
        0xB1, 2, 0x00, 0x1B,
        0xF2, 1, 0x00,
        0x26, 1, 0x01,
        0xE0, 15, 0x0F, 0x35, 0x31, 0x0B, 0x0E, 0x06, 0x49, 0xA7, 0x33, 0x07, 0x0F, 0x03, 0x0C, 0x0A, 0x00,
        0xE1, 15, 0x00, 0x0A, 0x0F, 0x04, 0x11, 0x08, 0x36, 0x58, 0x4D, 0x07, 0x10, 0x0C, 0x32, 0x34, 0x0F,
        0xB6, 3, 0x08, 0xC2, 0x27,
        0x00};
    for (uint8_t *p = init_cmds; *p; p += 2 + p[1])
        if (p[0] == 0xC7) p[2] = nvs_u8("vcom", 0xBD);
    for (const uint8_t *p = init_cmds; *p; p += 2 + p[1]) cmd_data(f40, p[0], p + 2, p[1]);
    cmd(f40, 0x11);   // out of sleep
    vTaskDelay(pdMS_TO_TICKS(120));
    s_fast = f40;
    uint8_t v = 0x55;
    cmd_data(f40, 0x3A, &v, 1);   // 16 bits a pixel
    cmd_data(f40, 0x36, &s_madctl, 1);
    cmd(f40, 0x21);               // inverted: an IPS panel
    cmd(f40, 0x13);
    cmd(f40, 0x29);               // on
    vTaskDelay(pdMS_TO_TICKS(50));
    bool fast = check(f80);
    s_fast = fast ? f80 : f40;
    s_hz = fast ? 80000000 : 40000000;
    g_check_order = fast;
    measure_refresh();

    for (auto &b : s_bounce) b = (uint16_t *)heap_caps_malloc(PIECE * H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    for (auto &f : s_f) {
        f = (uint16_t *)heap_caps_malloc(W * H * 2, MALLOC_CAP_SPIRAM);
        if (f) memset(f, 0, W * H * 2);
    }
    s_free = xSemaphoreCreateBinary();
    xSemaphoreGive(s_free);
    s_q = xQueueCreate(1, sizeof(Job));
    xTaskCreatePinnedToCore(push_task, "push", 4096, nullptr, 7, nullptr, 0);
    fill(0);
    // the light on, as the classic driver does (and cyd_s3_board.h's 180 / 255): an app whose Cardputer half
    // never sends a brightness, or sent it before this side was listening, would stay dark
    backlight(70);
}

void rows_begin(int y0, int y1)
{
    s_wy0 = s_wy = y0 < 0 ? 0 : y0;
    s_wy1 = y1 > H ? H : y1;
}

void frame_begin() { rows_begin(0, H); }

// rows of the window, in order: gathered into the back frame; the last of them sends it
void band(const uint16_t *px, int rows)
{
    if (!s_f[0] || !s_f[1]) return;
    if (s_wy + rows > s_wy1) rows = s_wy1 - s_wy;
    if (rows <= 0) return;
    memcpy(s_f[s_back] + s_wy * W, px, (size_t)rows * W * 2);
    s_wy += rows;
    if (s_wy >= s_wy1) submit(s_wy0, s_wy1);
}

// band() has copied its rows already, so the app's buffers are free at once; the frame itself goes on
// being sent while the app draws the next (submit waits for it before handing over another)
void wait() {}

void fill(uint16_t be)
{
    if (!s_f[0] || !s_f[1]) return;
    uint16_t *f = s_f[s_back];
    for (int i = 0; i < W * H; i++) f[i] = be;
    submit(0, H);
}

}  // namespace lcd

namespace cyds3 {

void link_pins(uart_port_t port)
{
    if (!s_pins_read) { s_pins_read = true; s_swapped = nvs_u8("swap", 0) != 0; }   // (Home's: RX IO43, TX IO44)
    uart_set_pin(port, s_swapped ? 44 : 43, s_swapped ? 43 : 44, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);   // TX, RX
    s_pins_at = ms();
}

void link_heard()
{
    if (s_heard) return;
    s_heard = true;
    if (s_saved) return;
    s_saved = true;
    nvs_handle_t h;
    if (nvs_open("cyds3", NVS_READWRITE, &h) != ESP_OK) return;
    uint8_t was = 0;
    if (nvs_get_u8(h, "swap", &was) != ESP_OK || was != (uint8_t)s_swapped) {
        nvs_set_u8(h, "swap", (uint8_t)s_swapped);
        nvs_commit(h);
    }
    nvs_close(h);
}

// after both ways round, both again at the classic CYD's 2 Mbaud (a Cardputer half that doesn't know it is
// talking to a CYD-S3), and so on
static int s_baud = LINK_BAUD;
int link_baud() { return s_baud; }

void link_try_other(uart_port_t port)
{
    static int tries;
    if (s_heard || ms() - s_pins_at < 1500) return;
    s_swapped = !s_swapped;
    tries++;
    s_baud = (tries & 2) ? 2000000 : LINK_BAUD;
    uart_set_baudrate(port, s_baud);
    link_pins(port);
}

bool touch_begin()
{
    gpio_config_t g = {};
    g.pin_bit_mask = 1ULL << 18;
    g.mode = GPIO_MODE_OUTPUT;
    gpio_config(&g);
    gpio_set_level(GPIO_NUM_18, 0);   // a reset, then it runs
    vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level(GPIO_NUM_18, 1);
    vTaskDelay(pdMS_TO_TICKS(150));
    i2c_master_bus_config_t bc = {};
    bc.i2c_port = I2C_NUM_0;
    bc.sda_io_num = GPIO_NUM_16;
    bc.scl_io_num = GPIO_NUM_15;
    bc.clk_source = I2C_CLK_SRC_DEFAULT;
    bc.glitch_ignore_cnt = 7;
    bc.flags.enable_internal_pullup = true;
    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&bc, &bus) != ESP_OK) return false;
    i2c_device_config_t dc = {};
    dc.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dc.device_address = 0x38;
    dc.scl_speed_hz = 400000;
    return i2c_master_bus_add_device(bus, &dc, &s_touch) == ESP_OK;
}

// The touch's raw axes are the panel's portrait ones turned round: (rx, ry) is the landscape picture's
// (ry, 239 - rx), or (319 - ry, rx) turned (as LovyanGFX maps it for Home, offset_rotation 2).
int touch_read(int x[2], int y[2])
{
    if (!s_touch) return 0;
    uint8_t reg = 0x02, b[11];   // touches, then each point: x hi, x lo, y hi, y lo, weight, area
    if (i2c_master_transmit_receive(s_touch, &reg, 1, b, sizeof b, 10) != ESP_OK) return 0;
    int n = b[0] & 0x0F;
    if (n > 2) n = 0;
    for (int i = 0; i < n; i++) {
        const uint8_t *p = b + 1 + i * 6;
        int rx = (p[0] & 0x0F) << 8 | p[1], ry = (p[2] & 0x0F) << 8 | p[3];
        int sx = s_flip ? 319 - ry : ry, sy = s_flip ? rx : 239 - rx;
        x[i] = sx < 0 ? 0 : sx > 319 ? 319 : sx;
        y[i] = sy < 0 ? 0 : sy > 239 ? 239 : sy;
    }
    return n;
}

}  // namespace cyds3
