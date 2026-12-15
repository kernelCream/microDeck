// ILI9341 on the CYD's HSPI pins (all on the IO_MUX, so 80 MHz is possible); from Curbside's driver.
// Two device handles share the bus: a fast one for pixels, a slow one for reading back (the start-up
// speed check). Chip select goes high between windows, as LovyanGFX does: the panel re-aligns on it,
// so a glitched clock edge can't throw it off for good.
//
// The CYD-S3 (Hosyond ESP32-S3 2.8" IPS, CONFIG_IDF_TARGET_ESP32S3): an ILI9341V on an IPS glass, set up
// with its maker's values and this panel's VCOM, as TinyDeck Home does (home/tinydeck-home/cyd/S3.md),
// colours inverted (IPS), and turned 180 when Home says the deck holds it that way (NVS "cyds3"/"flip").
// Its refresh's scan line can be read (45h): the game is sent in step with it (video.cpp).
#include "ili9341.h"
#include "sdkconfig.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdlib.h>

namespace lcd {
namespace {

#if CONFIG_IDF_TARGET_ESP32S3
constexpr int P_MOSI = 11, P_MISO = 13, P_SCLK = 12, P_CS = 10, P_DC = 46, P_BL = 45;
#else
constexpr int P_MOSI = 13, P_MISO = 12, P_SCLK = 14, P_CS = 15, P_DC = 2, P_BL = 21;
#endif
spi_device_handle_t s_fast, s_slow;
uint32_t s_hz = 40000000;
int s_inflight;
spi_transaction_t s_tr[3];
int s_tri;
uint8_t s_madctl = 0xA8;   // MV | MY | BGR: the right way up on the deck (GBDuo's checked setting)
bool s_link_cs;            // the panel link holds CS low
bool s_flip;               // the CYD-S3 turned 180 (Home's setting): every orientation turned with it
bool s_turned;             // the orientation in use is the turned one (the game's or the link's)

#ifdef GBD_SELFTEST
// QEMU has no model of the panel's SPI host: the pixels go nowhere, everything else runs as on the CYD.
static inline esp_err_t fake_tx(spi_transaction_t *t) { (void)t; return ESP_OK; }
static inline esp_err_t fake_result(spi_transaction_t **r) { *r = nullptr; return ESP_OK; }
#define spi_device_polling_transmit(d, t) fake_tx(t)
#define spi_device_queue_trans(d, t, w) fake_tx(t)
#define spi_device_get_trans_result(d, r, w) fake_result(r)
#endif

void IRAM_ATTR pre_cb(spi_transaction_t *t) { gpio_set_level((gpio_num_t)P_DC, (int)(intptr_t)t->user); }

inline void cs(int v) { gpio_set_level((gpio_num_t)P_CS, v); }

void drain()
{
    while (s_inflight > 0) {
        spi_transaction_t *r;
        spi_device_get_trans_result(s_fast, &r, portMAX_DELAY);
        s_inflight--;
    }
}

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

spi_device_handle_t add(int hz)
{
    spi_device_interface_config_t dc = {};
    dc.clock_speed_hz = hz;
    dc.mode = 0;
    dc.spics_io_num = -1;
    dc.queue_size = 3;
    dc.pre_cb = pre_cb;
    dc.flags = SPI_DEVICE_HALFDUPLEX;
    spi_device_handle_t h = nullptr;
    spi_bus_add_device(SPI2_HOST, &dc, &h);
    return h;
}

// Write a pattern fast, read it back slowly: wrong pixels mean the panel can't take that speed.
bool check(spi_device_handle_t wr)
{
    const int CW = 64, CH = 4, N = CW * CH;
    uint16_t *out = (uint16_t *)heap_caps_malloc(N * 2, MALLOC_CAP_DMA);
    uint8_t *in = (uint8_t *)heap_caps_malloc(((1 + N * 3) + 3) & ~3, MALLOC_CAP_DMA);
    uint16_t *be = (uint16_t *)heap_caps_malloc(N * 2, MALLOC_CAP_DMA);
    if (!out || !in || !be) { free(out); free(in); free(be); return false; }
    uint32_t seed = 0x1234567u ^ (uint32_t)(intptr_t)wr;
    for (int i = 0; i < N; i++) { seed = seed * 1664525u + 1013904223u; out[i] = (uint16_t)(seed >> 16); }
    for (int i = 0; i < N; i++) be[i] = (uint16_t)(out[i] << 8 | out[i] >> 8);
    cs(0);
    window(wr, 0, 0, CW - 1, CH - 1);
    cmd_raw(wr, 0x2C);
    data_raw(wr, (const uint8_t *)be, N * 2);
    cs(1);
    cs(0);
    window(s_slow, 0, 0, CW - 1, CH - 1);
    cmd_raw(s_slow, 0x2E);
    spi_transaction_t t = {};
    int rl = ((1 + N * 3) + 3) & ~3;
    t.rxlength = rl * 8;
    t.length = 0;
    t.rx_buffer = in;
    t.user = (void *)1;
    spi_device_polling_transmit(s_slow, &t);
    cs(1);
    // the panel may hand the colours back as B G R: count both ways, keep the better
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
    int b = bad[0] < bad[1] ? bad[0] : bad[1];
    return b <= N / 100;
}

void send_settings()
{
    uint8_t v = 0x55;
    cmd_data(s_fast, 0x3A, &v, 1);   // 16 bits a pixel
    cmd_data(s_fast, 0x36, &s_madctl, 1);
#if CONFIG_IDF_TARGET_ESP32S3
    cmd(s_fast, 0x21);               // inverted: an IPS panel
#else
    cmd(s_fast, 0x20);               // no inversion
#endif
    cmd(s_fast, 0x29);               // on
}

#if CONFIG_IDF_TARGET_ESP32S3
// what TinyDeck Home learned about this board (NVS "cyds3", written by Arduino's Preferences: u8 values)
uint8_t nvs_u8(const char *key, uint8_t dflt)
{
    nvs_handle_t h;
    uint8_t v = dflt;
    if (nvs_open("cyds3", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, key, &v) != ESP_OK) v = dflt;
        nvs_close(h);
    }
    return v;
}
#endif

}  // namespace

void backlight(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, pct * 255 / 100);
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
    bc.max_transfer_sz = W * 16 * 2;
    spi_bus_initialize(SPI2_HOST, &bc, SPI_DMA_CH_AUTO);
    spi_device_handle_t f80 = add(80000000), f40 = add(40000000);
    s_slow = add(16000000);

#if CONFIG_IDF_TARGET_ESP32S3
    // the maker's values for this IPS glass (read out of the demo firmware the board shipped with; LovyanGFX's
    // left a DC bias: pictures stuck), with this panel's VCOM as Home tuned it (home/boards/cyd_s3_board.h)
    s_flip = nvs_u8("flip", 0) != 0;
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
        0xC7, 1, 0xBD,   // (this panel's, below)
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
#else
    // the same set-up as LovyanGFX's Panel_ILI9341 (which the library screens use over the link)
    cmd(f40, 0x01);
    vTaskDelay(pdMS_TO_TICKS(150));
    static const uint8_t init_cmds[] = {
        0xEF, 3, 0x03, 0x80, 0x02,
        0xCF, 3, 0x00, 0xC1, 0x30,
        0xED, 4, 0x64, 0x03, 0x12, 0x81,
        0xE8, 3, 0x85, 0x00, 0x78,
        0xCB, 5, 0x39, 0x2C, 0x00, 0x34, 0x02,
        0xF7, 1, 0x20,
        0xEA, 2, 0x00, 0x00,
        0xC0, 1, 0x23,
        0xC1, 1, 0x10,
        0xC5, 2, 0x3E, 0x28,
        0xC7, 1, 0x86,
        0xB1, 2, 0x00, 0x13,
        0xF2, 1, 0x00,
        0x26, 1, 0x01,
        0xE0, 15, 0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1, 0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00,
        0xE1, 15, 0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1, 0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F,
        0xB6, 3, 0x08, 0xC2, 0x27,
        0x00};
#endif
    for (const uint8_t *p = init_cmds; *p;) {
        uint8_t c = *p++, n = *p++;
        cmd_data(f40, c, p, n);
        p += n;
    }
    cmd(f40, 0x11);   // out of sleep
    vTaskDelay(pdMS_TO_TICKS(120));
    cmd(f40, 0x38);
    s_fast = f40;
    set_rotation(false);   // (sends the settings)
    vTaskDelay(pdMS_TO_TICKS(50));
    // can it take 80 MHz? A random pattern read back exactly can't be luck.
    bool fast = check(f80);
    s_fast = fast ? f80 : f40;
    s_hz = fast ? 80000000 : 40000000;
    fill(0, 0, W, H, 0);
}

// The landscape MADCTL for an orientation: MV | MX (turned 180) or MV | MY, BGR. No ML (the refresh's
// direction) and no MH: the panel refreshes its own rows in their order, which the game's frames are timed to.
uint8_t madctl_for(bool turned) { return (turned ^ s_flip) ? 0x68 : 0xA8; }

void set_rotation(bool turned)
{
    wait();
    if (s_link_cs) link_end();
    s_turned = turned ^ s_flip;
    s_madctl = madctl_for(turned);
    send_settings();
}

bool turned_now() { return s_turned; }

uint8_t link_madctl(uint8_t v)
{
    v &= 0x20 | 0x40 | 0x80 | 0x08;   // MV MX MY BGR: how pixels are addressed, not how the panel refreshes
    if (s_flip) v ^= 0x40 | 0x80;     // turned 180 as Home holds the board
    s_turned = (v & 0xC0) == 0x40;    // MV|MX: the turned way round
    return v;
}

void portrait(bool on)
{
    wait();
    if (s_link_cs) link_end();
    uint8_t v = on ? 0x08 : s_madctl;   // 0x08: the panel's own rows and columns, BGR
    cmd_data(s_fast, 0x36, &v, 1);
}

// a landscape row as the panel holds it: 320 pixels, 3 bytes each as it hands them back (for checking)
bool read_row(int y, uint8_t *rgb)
{
    static uint8_t *in;
    const int rl = ((1 + W * 3) + 3) & ~3;
    if (!in) in = (uint8_t *)heap_caps_malloc(rl, MALLOC_CAP_DMA);
    if (!in) return false;
    wait();
    if (s_link_cs) link_end();
    cs(0);
    window(s_slow, 0, y, W - 1, y);
    cmd_raw(s_slow, 0x2E);
    spi_transaction_t t = {};
    t.rxlength = rl * 8;
    t.length = 0;
    t.rx_buffer = in;
    t.user = (void *)1;
    spi_device_polling_transmit(s_slow, &t);
    cs(1);
    memcpy(rgb, in + 1, W * 3);
    return true;
}

int scanline()
{
#if CONFIG_IDF_TARGET_ESP32S3
    // 45h: one dummy bit, then the line's high and low bytes; read twice, the two must agree
    auto once = [] {
        cs(0);
        cmd_raw(s_slow, 0x45);
        spi_transaction_t t = {};
        t.rxlength = 24;
        t.length = 0;
        t.flags = SPI_TRANS_USE_RXDATA;
        t.user = (void *)1;
        spi_device_polling_transmit(s_slow, &t);
        cs(1);
        uint32_t v = (uint32_t)t.rx_data[0] << 16 | (uint32_t)t.rx_data[1] << 8 | t.rx_data[2];
        return (int)((v >> 7) & 0x3FF);
    };
    wait();
    int a = once();
    for (int k = 0; k < 4; k++) {
        int b = once();
        if (b >= a && b - a <= 8) return b;
        a = b;
    }
    return a;
#else
    return -1;
#endif
}

void window_begin(int x, int y, int w, int h)
{
    wait();
    if (s_link_cs) link_end();
    cs(0);
    window(s_fast, x, y, x + w - 1, y + h - 1);
    cmd_raw(s_fast, 0x2C);
}

void band(const uint16_t *px, int npix)
{
    if (s_inflight >= 2) {
        spi_transaction_t *r;
        spi_device_get_trans_result(s_fast, &r, portMAX_DELAY);
        s_inflight--;
    }
    spi_transaction_t &t = s_tr[s_tri];
    s_tri = (s_tri + 1) % 3;
    memset(&t, 0, sizeof t);
    t.length = npix * 16;
    t.tx_buffer = px;
    t.user = (void *)1;
    spi_device_queue_trans(s_fast, &t, portMAX_DELAY);
    s_inflight++;
}

void wait()
{
    if (s_inflight > 0) {
        drain();
        cs(1);
    } else if (!s_link_cs) cs(1);
}

void fill(int x, int y, int w, int h, uint16_t be)
{
    static uint16_t *row;
    if (!row) row = (uint16_t *)heap_caps_malloc(W * 8 * 2, MALLOC_CAP_DMA);
    if (!row || w <= 0 || h <= 0) return;
    for (int i = 0; i < W * 8; i++) row[i] = be;
    window_begin(x, y, w, h);
    int left = w * h;
    while (left > 0) {
        int k = left < W * 8 ? left : W * 8;
        band(row, k);
        drain();   // the same buffer goes again
        left -= k;
    }
    wait();
}

// ---- the panel link -----------------------------------------------------------------------------
void link_cmd(uint8_t c)
{
    if (!s_link_cs) { wait(); cs(0); s_link_cs = true; }
    cmd_raw(s_fast, c);
}

void link_data(const uint8_t *p, int n)
{
    if (!s_link_cs) { wait(); cs(0); s_link_cs = true; }
    // the link's payload is not DMA memory: go through a DMA bounce buffer for long runs
    static uint8_t *bounce;
    if (!bounce) bounce = (uint8_t *)heap_caps_malloc(1024, MALLOC_CAP_DMA);
    while (n > 0) {
        int k = n < 1024 ? n : 1024;
        if (k <= 4 || !bounce) data_raw(s_fast, p, k);
        else { memcpy(bounce, p, k); data_raw(s_fast, bounce, k); }
        p += k;
        n -= k;
    }
}

void link_repeat(const uint8_t *pat, int plen, uint32_t count)
{
    if (plen <= 0 || plen > 4 || !count) return;
    static uint8_t *buf;
    if (!buf) buf = (uint8_t *)heap_caps_malloc(1536, MALLOC_CAP_DMA);
    if (!buf) return;
    if (!s_link_cs) { wait(); cs(0); s_link_cs = true; }
    int per = 1536 / plen;
    for (int i = 0; i < per; i++) memcpy(buf + i * plen, pat, plen);
    while (count) {
        uint32_t k = count < (uint32_t)per ? count : (uint32_t)per;
        data_raw(s_fast, buf, (int)(k * plen));
        count -= k;
    }
}

void link_end()
{
    if (!s_link_cs) return;
    cs(1);
    s_link_cs = false;
}

}  // namespace lcd
