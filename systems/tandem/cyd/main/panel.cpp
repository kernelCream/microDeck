// The panel: 240 x 320, on its side. Its refresh goes over its own rows, which are the picture's columns, so a frame
// sent row by row would always have the refresh crossing it. The desktop's frame is sent in the panel's row order
// instead, turned 16 rows at a time, starting where the refresh can't meet it: no seam when something moves. Worked out
// for microDeck Home (home/tinydeck-home/boards/cyd_s3_idf.cpp, S3.md); the start-up values are the maker's.
//
// Only what's different from the picture before goes out, so a still screen is left alone: not a byte is sent to it. And
// the panel stays in one orientation from the start on (36h): that register also says which way it's refreshed.
#include "board.h"
#include "wm.h"
#include "os.h"
#include "core1.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <algorithm>
#include <atomic>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <utility>

namespace {
constexpr int P_MOSI = 11, P_MISO = 13, P_SCLK = 12, P_CS = 10, P_DC = 46, P_BL = 45;
constexpr int W = 320, H = 240, PH = 320, PIECE = 16;
spi_device_handle_t s_fast, s_slow;
uint32_t s_hz = 40000000;
bool s_turned;
uint8_t s_vcom = 0xBD;
uint8_t s_rate = 0x15;       // B1h: 15h is about 100 refreshes a second here, the maker's 1Bh 80. Each one turns the polarity over, so what
                             // flickers does it at half of that, and 40 can be seen on dark colours

void IRAM_ATTR dc(spi_transaction_t *t) { gpio_set_level((gpio_num_t)P_DC, (int)(intptr_t)t->user); }
void cs(int v) { gpio_set_level((gpio_num_t)P_CS, v); }
void tx(spi_device_handle_t d, const uint8_t *p, int n, int data)
{
    if (n <= 0) return;
    spi_transaction_t t = {};
    t.length = (size_t)n * 8;
    if (n <= 4) { t.flags = SPI_TRANS_USE_TXDATA; memcpy(t.tx_data, p, (size_t)n); }
    else t.tx_buffer = p;
    t.user = (void *)(intptr_t)data;
    spi_device_polling_transmit(d, &t);
}
void raw(spi_device_handle_t d, uint8_t c) { tx(d, &c, 1, 0); }
void cmd(spi_device_handle_t d, uint8_t c, const uint8_t *p = nullptr, int n = 0) { cs(0); raw(d, c); tx(d, p, n, 1); cs(1); }
void window(spi_device_handle_t d, int x0, int y0, int x1, int y1)   // with CS low already
{
    const uint8_t a[4] = {(uint8_t)(x0 >> 8), (uint8_t)x0, (uint8_t)(x1 >> 8), (uint8_t)x1}, b[4] = {(uint8_t)(y0 >> 8), (uint8_t)y0, (uint8_t)(y1 >> 8), (uint8_t)y1};
    raw(d, 0x2A), tx(d, a, 4, 1), raw(d, 0x2B), tx(d, b, 4, 1);
}
spi_device_handle_t add(int hz, int queue)
{
    spi_device_interface_config_t c = {};
    c.clock_speed_hz = hz, c.spics_io_num = -1, c.queue_size = queue, c.pre_cb = dc, c.flags = SPI_DEVICE_HALFDUPLEX;
    spi_device_handle_t h = nullptr;
    spi_bus_add_device(SPI2_HOST, &c, &h);
    return h;
}

// Written at the speed in question and read back slowly: how many pixels came back wrong. Stripes, solid black and white, and
// noise: the edges that are hardest on the wire.
constexpr int CHECK_W = 64, CHECK_H = 16, CHECK_N = CHECK_W * CHECK_H, ROUNDS = 6;
int wrong(spi_device_handle_t at)
{
    constexpr int RX = ((1 + CHECK_N * 3) + 3) & ~3;
    uint16_t *be = (uint16_t *)heap_caps_malloc(CHECK_N * 2, MALLOC_CAP_DMA);
    uint8_t *in = (uint8_t *)heap_caps_malloc(RX, MALLOC_CAP_DMA);
    int all = be && in ? 0 : CHECK_N * ROUNDS;
    uint32_t r = 0x1234567;
    for (int k = 0; be && in && k < ROUNDS; k++) {
        for (int i = 0; i < CHECK_N; i++) {
            r = r * 1664525u + 1013904223u;
            be[i] = k == 0 ? (uint16_t)(i & 1 ? 0xFFFF : 0) : k == 1 ? (uint16_t)0xAAAA : k == 2 ? (uint16_t)(i & 2 ? 0x5555 : 0xAAAA) : (uint16_t)(r >> 16);
        }
        cs(0), window(at, 0, 0, CHECK_W - 1, CHECK_H - 1), raw(at, 0x2C), tx(at, (const uint8_t *)be, CHECK_N * 2, 1), cs(1);
        cs(0), window(s_slow, 0, 0, CHECK_W - 1, CHECK_H - 1), raw(s_slow, 0x2E);
        spi_transaction_t t = {};
        t.rxlength = RX * 8, t.rx_buffer = in, t.user = (void *)1;
        spi_device_polling_transmit(s_slow, &t);
        cs(1);
        int bad[2] = {};
        for (int i = 0; i < CHECK_N; i++) {
            const uint16_t a = __builtin_bswap16(be[i]);
            const uint8_t *p = in + 1 + i * 3;
            for (int o = 0; o < 2; o++) bad[o] += abs((a >> 11) - (p[o ? 2 : 0] >> 3)) > 1 || abs((a >> 5 & 63) - (p[1] >> 2)) > 1 || abs((a & 31) - (p[o ? 0 : 2] >> 3)) > 1;
        }
        all += std::min(bad[0], bad[1]);
    }
    free(be), free(in);
    return all;
}
char s_said[200];   // what was found at the start, for dmesg

// ---------------------------------------------------------------- where the refresh is
SemaphoreHandle_t s_bus;   // whoever talks to the panel
bool s_timed;
float s_line_us = 38.7f;
int s_lines = 324, s_refresh_us = 12550;
int line_once()   // 45h: a bit of nothing, then the row
{
    cs(0);
    raw(s_slow, 0x45);
    spi_transaction_t t = {};
    t.rxlength = 24, t.flags = SPI_TRANS_USE_RXDATA, t.user = (void *)1;
    spi_device_polling_transmit(s_slow, &t);
    cs(1);
    return (int)(((uint32_t)t.rx_data[0] << 16 | (uint32_t)t.rx_data[1] << 8 | t.rx_data[2]) >> 7 & 0x3FF);
}
int line()   // two readings that agree
{
    int a = line_once();
    for (int k = 0; k < 4; k++) { const int b = line_once(); if (b >= a && b - a <= 8) return b; a = b; }
    return a;
}
void time_refresh()
{
    int hi = 0, n = 0, last = line(), us[7];
    int64_t t0 = esp_timer_get_time(), at = 0;
    while (n < 7 && esp_timer_get_time() - t0 < 200000) {
        const int v = line();
        if (v > hi) hi = v;
        if (v < last - 100) {
            const int64_t now = esp_timer_get_time();
            if (at) {   // in order
                const int d = (int)(now - at);
                int k = n++;
                for (; k > 0 && us[k - 1] > d; k--) us[k] = us[k - 1];
                us[k] = d;
            }
            at = now;
        }
        last = v;
    }
    // the middle one: now and then a turn is missed, and that one is twice as long
    s_timed = n >= 3 && hi >= 300 && hi < 400;
    if (!s_timed) return;
    s_lines = hi > 318 && hi < 324 ? 324 : hi + 1;   // (its last rows, which aren't shown, are easily missed)
    s_refresh_us = us[n / 2], s_line_us = (float)s_refresh_us / (float)s_lines;
}
// The panel's clock is its own, and slows by 2 % or so as it gets warm. So the time a row takes is measured again and again, from where
// the refresh is now and where it was a second ago: exact to a few parts in 100,000. True: there's a new value.
int64_t s_mark_us;
int s_mark, s_odd;
bool follow_refresh()   // with s_bus
{
    if (!s_timed) return false;
    int64_t a = 0, b = 0;
    int l = 0;
    for (int k = 0; k < 8; k++) {   // one that nothing came between, and that the next one bears out
        a = esp_timer_get_time(), l = line_once(), b = esp_timer_get_time();
        const int next = line_once();
        if (b - a < 80 && next >= l && next - l <= 4) break;
        if (k == 7) return false;
    }
    const int64_t at = (a + b) / 2, dt = at - s_mark_us;
    const int was = s_mark;
    const bool usable = s_mark_us && dt < 1500000;
    s_mark = l, s_mark_us = at;
    if (!usable) return false;
    const float turns = roundf(((float)dt / s_line_us - (float)(l - was)) / (float)s_lines), rows = turns * (float)s_lines + (float)(l - was);
    if (rows < 100) return false;
    const float us = (float)dt / rows;
    if (fabsf(us / s_line_us - 1) > 0.004f) {   // not likely: a wrong reading, or else the start was wrong
        if (++s_odd >= 4) s_odd = 0, s_mark_us = 0, time_refresh();
        return false;
    }
    s_odd = 0, s_line_us = us, s_refresh_us = (int)(us * (float)s_lines + 0.5f);
    return true;
}
// Until n of the panel's rows from `from` on, w pixels each, can be written without meeting it. How far it's ahead of the row
// being written, going round, mustn't pass nothing or a whole turn on the way.
void wait_for_gap(int from, int n, int w)
{
    if (!s_timed) return;
    const float L = s_line_us, row = (float)w * 16 / ((float)s_hz / 1e6f) + 5;
    const int N = s_lines, gains = (int)((float)n * (row / L - 1));   // on the writing, by its end (below 0: it's the slower one)
    int lo = 8 + (gains < 0 ? -gains : 0), hi = N - 8 - (gains > 0 ? gains : 0);
    if (lo > N - 12) lo = N - 12;     // can't be done without: at least the longest way
    if (hi < lo + 4) hi = lo + 4;
    const int64_t t0 = esp_timer_get_time();
    for (;;) {
        const int ahead = ((line() - from) % N + N) % N;
        if ((ahead >= lo && ahead <= hi) || esp_timer_get_time() - t0 > s_refresh_us + 2000) return;
        const int us = (int)((float)((lo - ahead + N) % N) * L);
        if (us > 2500) vTaskDelay(pdMS_TO_TICKS(us / 1000 - 1));
    }
}

// ---------------------------------------------------------------- the light
// Its pulses get into the voltages of the row being refreshed. At a rate of its own (it was 12 kHz) each row meets another part of the
// pulse, which shows as faint stripes across the picture, wandering, most of all on dark colours. At one pulse a row all of them meet the
// same part, and there's nothing to see.
int s_light_hz = 26000, s_light = 75;
bool s_tied = true;   // to the rows; not while another rate is being tried
void light_now()
{
    // its switch needs 2.6 us of every pulse before there's any light; at the most it's simply on
    const int off = std::min(128, s_light_hz * 256 / 385000 + 1), v = std::min(s_light, 100);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, v <= 0 ? 0 : (uint32_t)(off + v * (256 - off) / 100));
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}
void light_rate(int hz)
{
    if (ledc_set_freq(LEDC_LOW_SPEED_MODE, LEDC_TIMER_0, (uint32_t)hz) == ESP_OK) s_light_hz = hz;
    light_now();
}
int row_rate() { return s_timed ? (int)(1e6f / s_line_us + 0.5f) : 33000; }
void keep_step(void *)
{
    for (int k = 0;; k++) {
        vTaskDelay(pdMS_TO_TICKS(k < 3 ? 100 : 1000));
        xSemaphoreTake(s_bus, portMAX_DELAY);
        const bool got = follow_refresh();
        xSemaphoreGive(s_bus);
        if (got && s_tied && abs(row_rate() - s_light_hz) > s_light_hz / 2500) light_rate(row_rate());   // (its divider's steps are about that)
    }
}

// ---------------------------------------------------------------- frames
Color *s_back, *s_sent;     // what the desktop draws into; the copy that's on its way
uint16_t *s_piece[2];       // turned, high bytes first (DMA)
SemaphoreHandle_t s_free;
QueueHandle_t s_q;
struct Job { const Color *px; int xa, ya, xb, yb; };   // columns [xa, xb), rows [ya, yb) of the picture
std::atomic<const Color *> s_flying;   // the picture that's going out
std::atomic<uint32_t> s_frames, s_pixels;

void send_turned(const Color *f, int xa, int ya, int xb, int yb)   // xa, xb in 16s, ya, yb in 2s
{
    const int w = yb - ya, px0 = s_turned ? H - yb : ya, pa = s_turned ? xa : W - xb, pb = s_turned ? xb : W - xa;   // the panel's rows [pa, pb)
    wait_for_gap(pa, pb - pa, w);
    s_frames++, s_pixels += (uint32_t)(w * (pb - pa));
    cs(0);
    window(s_fast, px0, pa, px0 + w - 1, pb - 1);
    raw(s_fast, 0x2C);
    static spi_transaction_t tr[2];
    spi_transaction_t *r;
    int flying = 0;
    for (int py = pa, k = 0; py < pb; py += PIECE, k ^= 1) {
        if (flying == 2) spi_device_get_trans_result(s_fast, &r, portMAX_DELAY), flying--;
        uint16_t *d = s_piece[k];
        // The panel's (px, y) is the picture's (W - 1 - y, px), or (y, H - 1 - px) the other way up. Two pixels are read and written
        // at a time, two rows of the panel together: the picture is in the slow memory. w is even, and so are the rows' ends.
        const int step = s_turned ? -W : W;
        for (int y = py; y < py + PIECE; y += 2) {
            const Color *s = s_turned ? f + y + (H - 1 - px0) * W : f + (W - 2 - y) + px0 * W;
            uint32_t *a = (uint32_t *)(d + (y - py) * w), *b = (uint32_t *)(d + (y - py + 1) * w);
            if (s_turned) std::swap(a, b);
            for (int c = 0; c < w; c += 2, s += 2 * step) {
                const uint32_t p = *(const uint32_t *)s, q = *(const uint32_t *)(s + step);   // the right-hand pixel in the high half
                const uint32_t hi = p >> 16 | (q & 0xFFFF0000u), lo = (p & 0xFFFF) | q << 16;
                *a++ = (hi & 0x00FF00FFu) << 8 | (hi >> 8 & 0x00FF00FFu);
                *b++ = (lo & 0x00FF00FFu) << 8 | (lo >> 8 & 0x00FF00FFu);
            }
        }
        tr[k] = {};
        tr[k].length = (size_t)w * PIECE * 16, tr[k].tx_buffer = s_piece[k], tr[k].user = (void *)1;
        spi_device_queue_trans(s_fast, &tr[k], portMAX_DELAY);
        flying++;
    }
    while (flying--) spi_device_get_trans_result(s_fast, &r, portMAX_DELAY);
    cs(1);
}
void push(void *)
{
    for (Job j;;) {
        xQueueReceive(s_q, &j, portMAX_DELAY);
        xSemaphoreTake(s_bus, portMAX_DELAY);
        send_turned(j.px, j.xa, j.ya, j.xb, j.yb);
        s_flying = nullptr;
        xSemaphoreGive(s_bus);
        xSemaphoreGive(s_free);
    }
}

// What the panel shows is s_sent, but for the rows [s_past, s_past_end) of a game's picture that went out past it. PROBES of
// that picture's rows tell whether the next one moves as much.
int s_past, s_past_end;
constexpr int PROBES = 12;
Color *s_probe;
int probe_row(int k) { return 10 + k * (H - 12) / PROBES; }

// Copies what's new in rows [y0, y1) and sends the box round it. s_free is taken; it's given back if there's nothing.
void send_new(const Color *px, int y0, int y1)
{
    int xa = W, xb = 0, ya = H, yb = 0;
    for (int y = y0; y < y1; y++) {
        const uint32_t *a = (const uint32_t *)(px + y * W);
        uint32_t *b = (uint32_t *)(s_sent + y * W);
        int l = 0, r = W / 2;
        if (y < s_past || y >= s_past_end) {
            while (l < r && a[l] == b[l]) l++;
            if (l == r) continue;
            while (a[r - 1] == b[r - 1]) r--;
        }
        memcpy(b + l, a + l, (size_t)(r - l) * 4);
        xa = std::min(xa, l * 2), xb = std::max(xb, r * 2), ya = std::min(ya, y), yb = std::max(yb, y + 1);
    }
    if (y0 <= s_past && y1 >= s_past_end) s_past = s_past_end = 0;
    if (xa >= xb) { xSemaphoreGive(s_free); return; }
    const Job j = {s_sent, xa & ~(PIECE - 1), ya & ~1, (xb + PIECE - 1) & ~(PIECE - 1), (yb + 1) & ~1};   // (send_turned's steps)
    xQueueSend(s_q, &j, portMAX_DELAY);
}
}  // namespace

namespace disp {
Color *back() { return s_back; }
void flip(int y0, int y1)
{
    if (y0 < 0) y0 = 0;
    if (y1 > H) y1 = H;
    if (y0 >= y1) return;
    xSemaphoreTake(s_free, portMAX_DELAY);   // the frame before is out
    static int64_t whole;   // all of it once a minute: a pixel that went wrong isn't there for good
    if (const int64_t now = esp_timer_get_time(); now - whole > 60000000) whole = now, s_past = 0, s_past_end = H;
    send_new(s_back, y0, y1);
}
void show(const Color *px, int y0, int y1, const Color *first)
{
    y0 &= ~1, y1 = (y1 + 1) & ~1;
    int moved = 0;   // a blinking cursor, or a whole new picture?
    for (int k = 0; k < PROBES; k++) {
        const int y = probe_row(k);
        if (y < y0 || y >= y1 || !memcmp(s_probe + k * W, px + y * W, W * 2)) continue;
        memcpy(s_probe + k * W, px + y * W, W * 2), moved++;
    }
    xSemaphoreTake(s_free, portMAX_DELAY);
    if (moved < PROBES / 2) { send_new(px, y0, y1); return; }
    if (s_past == s_past_end) s_past = y0, s_past_end = y1; else s_past = std::min(s_past, y0), s_past_end = std::max(s_past_end, y1);
    s_flying = first;
    const Job j = {px, 0, y0, W, y1};
    xQueueSend(s_q, &j, portMAX_DELAY);
}
void let_go(const Color *first)
{
    if (first && s_flying != first) return;
    xSemaphoreTake(s_free, portMAX_DELAY);
    xSemaphoreGive(s_free);
}
void light(int top, int low)
{
    s_light = top;
    light_now();
    c1::light(low);
}
void lower(const Color *px) { c1::blit_frame(px); }
void vcom(int v)
{
    const uint8_t c = 0x80 | (uint8_t)(v & 0x7F);
    if (!v) { dev::set_nvs_u8("vcom", s_vcom); return; }
    s_vcom = c;
    xSemaphoreTake(s_bus, portMAX_DELAY);
    cmd(s_fast, 0xC7, &c, 1);
    xSemaphoreGive(s_bus);
}
int vcom() { return s_vcom & 0x7F; }
std::string about() { return os::format("%s; now %d us, light at %d Hz%s, vcom %d; %u pictures, %u kB sent", s_said, s_refresh_us, s_light_hz, s_tied ? " with the rows" : "", s_vcom & 0x7F, (unsigned)s_frames, (unsigned)(s_pixels / 512)); }
}

namespace panel {
void off()
{
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
    xSemaphoreTake(s_bus, portMAX_DELAY);   // kept: nothing is sent any more
    cmd(s_fast, 0x28), cmd(s_fast, 0x10);
}

void init()
{
    gpio_config_t g = {};
    g.pin_bit_mask = 1ull << P_DC | 1ull << P_CS, g.mode = GPIO_MODE_OUTPUT;
    gpio_config(&g);
    cs(1);
    ledc_timer_config_t t = {};
    t.speed_mode = LEDC_LOW_SPEED_MODE, t.duty_resolution = LEDC_TIMER_8_BIT, t.timer_num = LEDC_TIMER_0, t.freq_hz = (uint32_t)s_light_hz, t.clk_cfg = LEDC_USE_APB_CLK;
    ledc_timer_config(&t);
    ledc_channel_config_t c = {};
    c.gpio_num = P_BL, c.speed_mode = LEDC_LOW_SPEED_MODE, c.channel = LEDC_CHANNEL_0, c.timer_sel = LEDC_TIMER_0;
    ledc_channel_config(&c);
    spi_bus_config_t b = {};
    b.mosi_io_num = P_MOSI, b.miso_io_num = P_MISO, b.sclk_io_num = P_SCLK, b.quadwp_io_num = b.quadhd_io_num = -1;
    b.max_transfer_sz = PIECE * H * 2;
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &b, SPI_DMA_CH_AUTO));
    spi_device_handle_t f80 = add(80000000, 3), f40 = add(40000000, 3);
    s_slow = add(16000000, 1);
    s_fast = f40;

    s_turned = dev::nvs_u8("flip", 0);
    const uint8_t vcom = s_vcom = dev::nvs_u8("vcom", 0xBD), upright = 0x08, deep = 0x55;
    cmd(f40, 0x01);
    vTaskDelay(pdMS_TO_TICKS(150));
    const uint8_t I[] = {
        0xCF, 3, 0x00, 0xC1, 0x30, 0xED, 4, 0x64, 0x03, 0x12, 0x81, 0xE8, 3, 0x85, 0x00, 0x78, 0xCB, 5, 0x39, 0x2C, 0x00, 0x34, 0x02,
        0xF7, 1, 0x20, 0xEA, 2, 0x00, 0x00, 0xC0, 1, 0x13, 0xC1, 1, 0x13, 0xC5, 2, 0x22, 0x35, 0xC7, 1, vcom, 0xF6, 2, 0x01, 0x30,
        0xB1, 2, 0x00, s_rate, 0xF2, 1, 0x00, 0x26, 1, 0x01,
        0xE0, 15, 0x0F, 0x35, 0x31, 0x0B, 0x0E, 0x06, 0x49, 0xA7, 0x33, 0x07, 0x0F, 0x03, 0x0C, 0x0A, 0x00,
        0xE1, 15, 0x00, 0x0A, 0x0F, 0x04, 0x11, 0x08, 0x36, 0x58, 0x4D, 0x07, 0x10, 0x0C, 0x32, 0x34, 0x0F,
        0xB6, 3, 0x08, 0xC2, 0x27, 0};
    for (const uint8_t *p = I; *p; p += 2 + p[1]) {
        uint8_t d[16];   // (from the stack: DMA can't read flash)
        memcpy(d, p + 2, p[1]);
        cmd(f40, p[0], d, p[1]);
    }
    cmd(f40, 0x11);
    vTaskDelay(pdMS_TO_TICKS(120));
    cmd(f40, 0x3A, &deep, 1), cmd(f40, 0x36, &upright, 1), cmd(f40, 0x21), cmd(f40, 0x13);
    const int slow = wrong(f40), fast = wrong(f80);   // (reading back has its own mistakes)
    if (fast <= slow + 1) s_fast = f80, s_hz = 80000000;
    time_refresh();
    light_rate(row_rate());
    snprintf(s_said, sizeof s_said, "panel: %d MHz (%d of %d wrong at 80, %d at 40), a refresh in %d us, %s", (int)(s_hz / 1000000), fast, CHECK_N * ROUNDS, slow, s_refresh_us, s_timed ? "in step" : "not in step");

    for (auto &p : s_piece) p = (uint16_t *)heap_caps_malloc(PIECE * H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    s_back = (Color *)heap_caps_calloc(W * H, 2, MALLOC_CAP_SPIRAM), s_sent = (Color *)heap_caps_calloc(W * H, 2, MALLOC_CAP_SPIRAM);
    s_free = xSemaphoreCreateBinary(), s_bus = xSemaphoreCreateMutex();
    s_q = xQueueCreate(1, sizeof(Job));
    s_probe = (Color *)heap_caps_calloc(PROBES * W, 2, MALLOC_CAP_SPIRAM);
    send_turned(s_sent, 0, 0, W, H);
    cmd(s_fast, 0x29);
    xSemaphoreGive(s_free);
    xTaskCreatePinnedToCore(push, "panel", 4096, nullptr, 7, nullptr, 0);
    xTaskCreatePinnedToCore(keep_step, "panel-step", 3072, nullptr, 6, nullptr, 0);
}
}

// For trying things out on the real screens, from the console: panel [rate|light|vcom|invert|lower] ... None of it is kept.
static int panel_main(int argc, char **argv)
{
    const std::string what = argc > 1 ? argv[1] : "";
    const int v = argc > 2 ? (int)strtol(argv[2], nullptr, 0) : 0;
    if (argc < 2) { os::printf("%s\n", disp::about().c_str()); return 0; }
    if (what == "light" && argc == 3 && v >= 0 && v <= 100000) s_tied = v < 1000, light_rate(s_tied ? row_rate() : v);   // 0: one pulse a row
    else if (what == "vcom" && argc == 3 && v > 0 && v < 128) disp::vcom(v);
    else if (what == "lower" && argc == 4) c1::panel_rate(v, atoi(argv[3]));
    else if ((what == "rate" && argc == 3 && v >= 0x10 && v <= 0x1F) || (what == "invert" && argc == 3 && v >= 0 && v <= 7)) {
        const uint8_t d[2] = {0, (uint8_t)v}, i = (uint8_t)v;
        xSemaphoreTake(s_bus, portMAX_DELAY);
        if (what == "rate") {
            cmd(s_fast, 0xB1, d, 2);
            vTaskDelay(pdMS_TO_TICKS(50));
            time_refresh(), s_mark_us = 0;
            if (s_tied) light_rate(row_rate());
        } else cmd(s_fast, 0xB4, &i, 1);
        xSemaphoreGive(s_bus);
        os::printf("a refresh in %d us, %d rows, light at %d Hz\n", s_refresh_us, s_lines, s_light_hz);
    } else {
        os::eprintf("usage: panel [rate 0x10-0x1f | light HZ (0: with the rows) | vcom 1-127 | invert 0-7 | lower RATE LIGHT_HZ (0: as measured)]\n");
        return 1;
    }
    return 0;
}
DCMD_ALIAS(panel, "panel", panel_main, 6, "how the screens are driven, and trying other ways")
