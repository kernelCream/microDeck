// Core 1's panel: an ST7789V2, 240 x 135, set up as M5Stack's own library does.
#include "hw.h"
#include "bus.h"
#include "gfx.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace lcd {
constexpr int W = bus::LW, H = bus::LH, OX = 40, OY = 53;
static spi_device_handle_t s_dev, s_ask;   // s_ask: the same panel, slowly enough to hear it answer
static SemaphoreHandle_t s_mx;
static uint8_t *s_row;       // one row on its way, high bytes first (DMA)
static int s_wx = -1, s_we = -1, s_wy = -1;   // the open window: columns [wx, we), the row that comes next in it

static void IRAM_ATTR dc(spi_transaction_t *t) { gpio_set_level((gpio_num_t)PIN_LCD_DC, (int)(intptr_t)t->user); }
static void take() { xSemaphoreTake(s_mx, portMAX_DELAY); gpio_set_level((gpio_num_t)PIN_LCD_CS, 0); }
static void give() { gpio_set_level((gpio_num_t)PIN_LCD_CS, 1); s_wx = -1; xSemaphoreGive(s_mx); }
static void tx(const uint8_t *p, size_t n, int data)
{
    spi_transaction_t t = {};
    t.length = n * 8;
    t.user = (void *)(intptr_t)data;
    if (n <= 4) { t.flags = SPI_TRANS_USE_TXDATA; memcpy(t.tx_data, p, n); }
    else t.tx_buffer = p;
    spi_device_polling_transmit(s_dev, &t);
}
static void cmd(uint8_t c, std::initializer_list<uint8_t> d = {})
{
    tx(&c, 1, 0);
    uint8_t b[16];
    size_t n = 0;
    for (uint8_t v : d) b[n++] = v;
    if (n) tx(b, n, 1);
}
static void window(int x, int e, int y)
{
    // rows run on to the bottom: the next row of the same width needs no new window
    if (x == s_wx && e == s_we && y == s_wy) return;
    const int a = x + OX, b = e - 1 + OX, c = y + OY, d = H - 1 + OY;
    if (x != s_wx || e != s_we) cmd(0x2A, {(uint8_t)(a >> 8), (uint8_t)a, (uint8_t)(b >> 8), (uint8_t)b});
    cmd(0x2B, {(uint8_t)(c >> 8), (uint8_t)c, (uint8_t)(d >> 8), (uint8_t)d});
    cmd(0x2C);
    s_wx = x, s_we = e, s_wy = y;
}
static void span(int x, int n, int y) { window(x, x + n, y); tx(s_row, (size_t)n * 2, 1); s_wy++; }

bool draw(const uint8_t *p, size_t n)
{
    take();
    int x0 = 0, x1 = 0, row = -1;   // pixels gathered for the row being read
    auto out = [&] { if (x1 > x0) span(x0, x1 - x0, row); x0 = x1; };
    const bool ok = bus::decode(p, n, [&](int x, int y, int k, const uint8_t *px, uint16_t c) {
        if (y != row || x != x1) { out(); row = y, x0 = x1 = x; }
        uint8_t *o = s_row + (x - x0) * 2;
        if (px) for (int i = 0; i < k; i++) o[i * 2] = px[i * 2 + 1], o[i * 2 + 1] = px[i * 2];
        else for (int i = 0; i < k; i++) o[i * 2] = (uint8_t)(c >> 8), o[i * 2 + 1] = (uint8_t)c;
        x1 = x + k;
    });
    out();
    give();
    return ok;
}

void message(const char *title, const char *text)
{
    constexpr int BH = 56;
    Color *px = (Color *)malloc(W * BH * 2);
    if (!px) return;
    Gfx g(px, W, BH);
    g.fill(hex(0x101418));
    g.text_in({0, 0, W, 30}, title, F20, hex(0xE8EAED), CENTER);
    g.text_in({0, 34, W, 20}, text, F12, hex(0x9AA0A6), CENTER);
    take();
    for (int y = 0; y < H; y++) {
        const int k = y - (H - BH) / 2;
        const Color bg = hex(0x101418);
        for (int x = 0; x < W; x++) { const Color c = k >= 0 && k < BH ? px[k * W + x] : bg; s_row[x * 2] = (uint8_t)(c >> 8), s_row[x * 2 + 1] = (uint8_t)c; }
        span(0, W, y);
    }
    give();
    free(px);
}

static uint8_t s_rate = 0x01;   // C6h: 109 refreshes a second; it was 0Fh, 60, then 05h, 88. Half of that is how often the polarity comes round, and 30 is seen
constexpr int ROWS = 344;       // of a refresh: 320 and the 12 before and after them (B2h)
static bool s_timed;
static float s_row_us = 26.6f, s_light_hz = 328;
static int s_off_duty = 25;     // the light's driver needs 300 us of every pulse before there's any light
static bool s_tied = true;      // the light's pulses to the refresh; not while another rate is being tried
static SemaphoreHandle_t s_timing;
static int s_pct = 70;
void light(int pct)
{
    s_pct = pct;
    const uint32_t d = pct <= 0 ? 0 : (uint32_t)(s_off_duty + (pct > 100 ? 100 : pct) * (256 - s_off_duty) / 100);   // at the most it's simply on
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, d);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}
static bool s_off;
void off()
{
    s_off = true;
    light(0);
    take();
    cmd(0x28), cmd(0x10);
    give();
}

// What the panel says about itself (its register 0x0A): awake, showing, its pump running.
static uint8_t power_mode()
{
    take();
    const uint8_t c = 0x0A;
    spi_transaction_t t = {};
    t.length = 8, t.flags = SPI_TRANS_USE_TXDATA, t.tx_data[0] = c, t.user = (void *)0;
    spi_device_polling_transmit(s_ask, &t);
    spi_transaction_t r = {};
    r.rxlength = 8, r.flags = SPI_TRANS_USE_RXDATA, r.user = (void *)1;
    spi_device_polling_transmit(s_ask, &r);
    give();
    return r.rx_data[0];
}
static bool is_on(uint8_t v) { return (v & 0x97) == 0x94; }
static int row_once()   // which one is being refreshed (45h): 1 to 333, and 1 for as long as nothing is
{
    take();
    const uint8_t c = 0x45;
    spi_transaction_t t = {};
    t.length = 8, t.flags = SPI_TRANS_USE_TXDATA, t.tx_data[0] = c, t.user = (void *)0;
    spi_device_polling_transmit(s_ask, &t);
    spi_transaction_t r = {};
    r.rxlength = 24, r.flags = SPI_TRANS_USE_RXDATA, r.user = (void *)1;
    spi_device_polling_transmit(s_ask, &r);
    give();
    return (int)(((uint32_t)r.rx_data[0] << 16 | (uint32_t)r.rx_data[1] << 8 | r.rx_data[2]) >> 7 & 0x1FF);
}
static int row()   // two readings that agree: one taken while the number changes can be anything
{
    int a = row_once();
    for (int k = 0; k < 4; k++) { const int b = row_once(); if (b >= a && b - a <= 4) return b; a = b; }
    return a;
}
static void time_refresh()
{
    int last = row(), n = 0, us[7];
    const int64_t t0 = esp_timer_get_time();
    int64_t at = 0;
    while (n < 7 && esp_timer_get_time() - t0 < 200000) {
        const int v = row();
        if (v < last - 200) {
            const int64_t now = esp_timer_get_time();
            const int d = (int)(now - at);
            if (at && d > 6000 && d < 22000) {   // in order: the middle one counts
                int k = n++;
                for (; k > 0 && us[k - 1] > d; k--) us[k] = us[k - 1];
                us[k] = d;
            }
            at = now;
        }
        last = v;
    }
    s_timed = n >= 3;
    s_row_us = s_timed ? (float)us[n / 2] / ROWS : (float)(250 + (s_rate & 31) * 16) / 10;   // or what the datasheet says
}
// The light goes on and off some 300 times a second (its driver stays dark at kHz rates). Beside a refresh that has nothing to do with it that
// beats, a few times a second: flicker. So it's three times the refresh, and stays that: the panel's clock isn't a steady one.
static void light_rate(float hz)
{
    s_light_hz = hz;
    s_off_duty = (int)(hz * 256 * 300 / 1e6f + 0.5f);
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"   // ledc_set_freq knows whole Hz only, which beats too, slowly
    ledc_timer_set(LEDC_LOW_SPEED_MODE, LEDC_TIMER_0, (uint32_t)(40e6f / hz + 0.5f), 8, LEDC_SCLK);   // the crystal's 40 MHz; in 256ths, for 256 steps
#pragma GCC diagnostic pop
}
static float tied_rate() { return 3e6f / (s_row_us * ROWS); }
static int64_t s_mark_us;
static int s_mark, s_odd;
// The refresh against where it was a second ago. Called often; it does something about once a second.
void follow()
{
    static int64_t next;
    static int early = 3;
    if (!s_timed || s_off || esp_timer_get_time() < next || xSemaphoreTake(s_timing, 0) != pdTRUE) return;
    const int64_t a = esp_timer_get_time();
    row_once();   // the panel answers with where it was when it was asked the time before: 5 ms ago here
    const int64_t b = esp_timer_get_time();
    const int l = row_once(), again = row_once();
    if (l > 20 && l < 320 && again >= l && again - l <= 6 && b - a < 120) {   // (it's looked at again in 5 ms if not)
        const int64_t at = (a + b) / 2, dt = at - s_mark_us;
        const int was = s_mark;
        const bool usable = s_mark_us && dt < 1500000;
        s_mark = l, s_mark_us = at, next = at + (early > 0 ? 100000 : 1000000);
        if (early) early--;
        if (usable) {
            const float turns = roundf(((float)dt / s_row_us - (float)(l - was)) / ROWS), us = (float)dt / (turns * ROWS + (float)(l - was));
            if (turns >= 1 && fabsf(us / s_row_us - 1) < 0.004f) {
                s_odd = 0, s_row_us = us;
                if (s_tied && fabsf(tied_rate() / s_light_hz - 1) > 0.0002f) light_rate(tied_rate());
            } else if (++s_odd >= 4) s_odd = 0, s_mark_us = 0, early = 3, time_refresh();
        }
    }
    xSemaphoreGive(s_timing);
}
void rate(int refresh, int hz)
{
    xSemaphoreTake(s_timing, portMAX_DELAY);
    s_rate = (uint8_t)(refresh & 31);
    take();
    cmd(0xC6, {s_rate});
    give();
    vTaskDelay(pdMS_TO_TICKS(40));
    time_refresh();
    s_tied = !hz, s_mark_us = 0;
    light_rate(hz ? (float)hz : tied_rate());
    xSemaphoreGive(s_timing);
    light(s_pct);
}
static uint8_t s_first;
static int s_tries;
static bool s_hears;
// From nothing to awake, not showing yet. Its select line must be high while it's reset, or it takes the commands that follow for something else and
// sleeps on. Switched on, the pin starts low; esp_restart() leaves it as it was, high: so the screen was dark until a restart.
static void wake()
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    gpio_set_level((gpio_num_t)PIN_LCD_CS, 1);
    gpio_set_level((gpio_num_t)PIN_LCD_RST, 1);   // (both cores share the supply: it settles before the panel is asked for anything)
    vTaskDelay(pdMS_TO_TICKS(30));
    gpio_set_level((gpio_num_t)PIN_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level((gpio_num_t)PIN_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(125));
    gpio_set_level((gpio_num_t)PIN_LCD_CS, 0);
    cmd(0xB2, {0x0C, 0x0C, 0x00, 0x33, 0x33}), cmd(0xB7, {0x35}), cmd(0xBB, {0x28}), cmd(0xC0, {0x0C}), cmd(0xC2, {0x01, 0xFF});
    cmd(0xC3, {0x10}), cmd(0xC4, {0x20}), cmd(0xC6, {s_rate}), cmd(0xD0, {0xA4, 0xA1}), cmd(0xB0, {0x00, 0xC0});
    cmd(0xE0, {0xD0, 0x00, 0x02, 0x07, 0x0A, 0x28, 0x32, 0x44, 0x42, 0x06, 0x0E, 0x12, 0x14, 0x17});
    cmd(0xE1, {0xD0, 0x00, 0x02, 0x07, 0x0A, 0x28, 0x31, 0x54, 0x47, 0x0E, 0x1C, 0x17, 0x1B, 0x1E});
    cmd(0x11);
    vTaskDelay(pdMS_TO_TICKS(130));
    cmd(0x38), cmd(0x3A, {0x55}), cmd(0x36, {0x64 | 0x08}), cmd(0x21);   // 16 bits a pixel, on its side, blue first, inverted
    give();
}

void init()
{
    s_mx = xSemaphoreCreateMutex(), s_timing = xSemaphoreCreateMutex();
    gpio_set_level((gpio_num_t)PIN_LCD_CS, 1);   // before it's an output: see wake()
    gpio_config_t g = {};
    g.pin_bit_mask = 1ull << PIN_LCD_DC | 1ull << PIN_LCD_RST | 1ull << PIN_LCD_CS, g.mode = GPIO_MODE_OUTPUT;
    gpio_config(&g);
    ledc_timer_config_t t = {};
    t.speed_mode = LEDC_LOW_SPEED_MODE, t.duty_resolution = LEDC_TIMER_8_BIT, t.timer_num = LEDC_TIMER_0;
    t.freq_hz = 328;   // until the refresh has been timed: light_rate()
    t.clk_cfg = LEDC_USE_XTAL_CLK;   // the same after any kind of start
    ledc_timer_config(&t);
    ledc_channel_config_t c = {};
    c.gpio_num = PIN_LCD_BL, c.speed_mode = LEDC_LOW_SPEED_MODE, c.channel = LEDC_CHANNEL_0, c.timer_sel = LEDC_TIMER_0;
    ledc_channel_config(&c);
    spi_bus_config_t b = {};
    b.mosi_io_num = PIN_LCD_MOSI, b.miso_io_num = -1, b.sclk_io_num = PIN_LCD_SCLK, b.quadwp_io_num = b.quadhd_io_num = -1;
    b.max_transfer_sz = W * 2 + 8;
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &b, SPI_DMA_CH_AUTO));
    spi_device_interface_config_t d = {};
    d.clock_speed_hz = 40000000, d.spics_io_num = -1, d.queue_size = 1, d.pre_cb = dc;
    d.flags = SPI_DEVICE_HALFDUPLEX | SPI_DEVICE_3WIRE;
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &d, &s_dev));
    d.clock_speed_hz = 5000000;
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &d, &s_ask));
    s_row = (uint8_t *)heap_caps_malloc(W * 2, MALLOC_CAP_DMA);

    for (s_tries = 1; ; s_tries++) {
        wake();
        message("microDeck", "Starting");
        take();
        cmd(0x29);
        give();
        vTaskDelay(pdMS_TO_TICKS(10));
        s_first = power_mode();
        if (is_on(s_first)) { s_hears = true; break; }
        if (s_tries == 3) break;   // it can't be heard, or it's broken: go on as if all were well
    }
    time_refresh();
    light_rate(tied_rate());
    light(70);
}

void report(char *said, size_t n) { snprintf(said, n, "panel %02x, %s after %d; a refresh in %d us%s, light at %.1f Hz", s_first, s_hears ? "on" : "no answer", s_tries, (int)(s_row_us * ROWS), s_timed ? "" : " (not measured)", (double)s_light_hz); }
bool tend(char *said, size_t n)
{
    static int bad;
    if (!s_hears || s_off) return false;
    const uint8_t v = power_mode();
    if (is_on(v)) { bad = 0; return false; }
    if (++bad < 2) return false;
    bad = 0;
    wake();
    take();
    cmd(0x29);
    give();
    const uint8_t now = power_mode();
    snprintf(said, n, "the panel had gone off (%02x): set up again (%02x)", v, now);
    return true;
}
}
