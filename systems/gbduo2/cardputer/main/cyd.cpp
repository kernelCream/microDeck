// The CYD second screen. Outside a game, through the panel link (A5 6B frames, as cyd-mirror spoke it;
// ported from NucleoOS' extdisp_link): LovyanGFX drives an ILI9341 as usual, but its bus packs every
// command and pixel run into link frames on UART1 at 2 Mbaud; the CYD writes them to its panel as they
// come and sends touch samples back. In a game the same UART carries the game link (A5 47, gl.h): a
// reader task here hands those frames to the leader.
#include "cyd.h"
#include "board.h"
#include "settings.h"
#include "gl.h"
#include "leader.h"
#include "home.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdlib.h>

static const char *TAG = "cyd";

namespace {

constexpr uart_port_t PORT = UART_NUM_1;
constexpr int MAXP = 640;   // the CYD accepts payloads up to 646 bytes
enum : uint8_t { L_HELLO = 0x10, L_SEQ = 0x11, L_RLE16 = 0x13, L_REPEAT = 0x14, L_BL = 0x15 };
enum : uint8_t { C_HELLO = 0x90, C_TOUCH = 0x91, C_ERR = 0x92 };

bool s_uart = false;
bool s_hello = false;
bool s_lockstep = false;   // the CYD's firmware runs the game itself (GBDuo 2)
GlLeader *s_leader;
bool s_connected = false;
volatile bool s_reset = false;
bool s_down = false;
int s_rx = 0, s_ry = 0;
int64_t s_touch_us = 0;
uint32_t s_rx_bytes = 0;

uint16_t crc16(const uint8_t *p, size_t n, uint16_t c = 0xFFFF)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

// buf: 5 header bytes, n payload bytes, 2 spare; one uart_write_bytes per frame.
void send_framed(uint8_t *buf, uint8_t type, size_t n)
{
    buf[0] = 0xA5; buf[1] = 0x6B; buf[2] = type; buf[3] = (uint8_t)n; buf[4] = (uint8_t)(n >> 8);
    uint16_t c = crc16(buf + 2, 3 + n);
    buf[5 + n] = (uint8_t)c;
    buf[6 + n] = (uint8_t)(c >> 8);
    uart_write_bytes(PORT, buf, 7 + n);
}

void on_frame(uint8_t type, const uint8_t *p, int len)
{
    if (type == C_HELLO) {
        s_hello = true;
        s_lockstep = len >= 4 && p[3] >= 3;
    }
    else if (type == C_TOUCH && len >= 5) {
        s_down = p[0] != 0;
        s_rx = p[1] | p[2] << 8;
        s_ry = p[3] | p[4] << 8;
        s_touch_us = esp_timer_get_time();
    } else if (type == C_ERR) {
        s_reset = true;   // a frame was lost: the picture there is wrong, redraw it all
    }
}

GlParser s_ps(64, 32);   // the CYD only ever sends small frames

void feed(uint8_t c)
{
    uint8_t type;
    const uint8_t *p;
    int len;
    int r = s_ps.feed(c, &type, &p, &len);
    if (r == 0x6B) on_frame(type, p, len);
    else if (r == GL_SYNC1 && s_leader) s_leader->on_frame(type, p, len);
}

// Everything the CYD sends, as it comes: the game link needs its answers within a millisecond or two.
void rx_task(void *)
{
    static uint8_t b[256];
    for (;;) {
        int n = uart_read_bytes(PORT, b, sizeof b, pdMS_TO_TICKS(2));
        if (n > 0) s_rx_bytes += n;
        for (int i = 0; i < n; i++) feed(b[i]);
    }
}

void poll_rx(int wait_ms)
{
    if (wait_ms > 0) vTaskDelay(pdMS_TO_TICKS(wait_ms));
}

class Bus_Link : public lgfx::IBus {
    uint8_t _buf[5 + MAXP + 2];
    uint8_t *_pkt = _buf + 5;
    int _n = 0;
    uint8_t _type = 0;
    int _chunk = -1, _cnt = 0;
    bool _chunk_data = false;
    uint8_t *_dma = nullptr;
    uint32_t _dma_len = 0;
    uint8_t _px[480];

    void close()
    {
        if (_type && _n) send_framed(_buf, _type, _n);
        _type = 0;
        _n = 0;
        _chunk = -1;
    }
    void ensure(uint8_t type, int room)
    {
        if (_type != type || _n + room > MAXP) { close(); _type = type; }
    }
    void seq(bool data, const uint8_t *b, uint32_t len)
    {
        while (len) {
            if (_type != L_SEQ || _n + 2 > MAXP) { close(); _type = L_SEQ; }
            if (_chunk < 0 || _chunk_data != data || _cnt == 128) {
                _chunk = _n++;
                _chunk_data = data;
                _cnt = 0;
            }
            uint32_t k = 128 - _cnt;
            if (k > (uint32_t)(MAXP - _n)) k = MAXP - _n;
            if (k > len) k = len;
            memcpy(_pkt + _n, b, k);
            _n += k; _cnt += k; b += k; len -= k;
            _pkt[_chunk] = (data ? 0x80 : 0x00) | (uint8_t)(_cnt - 1);
        }
    }
    void rle16(const uint8_t *b, uint32_t len)
    {
        const uint32_t px = len >> 1;
        auto same = [b](uint32_t a, uint32_t c) { return b[2 * a] == b[2 * c] && b[2 * a + 1] == b[2 * c + 1]; };
        uint32_t i = 0;
        while (i < px) {
            uint32_t j = i + 1;
            while (j < px && j - i < 128 && same(i, j)) j++;
            if (j - i >= 3) {
                ensure(L_RLE16, 3);
                _pkt[_n++] = 0x80 | (uint8_t)(j - i - 1);
                _pkt[_n++] = b[2 * i];
                _pkt[_n++] = b[2 * i + 1];
                i = j;
                continue;
            }
            ensure(L_RLE16, 3);
            uint32_t room = (MAXP - _n - 1) / 2, k = i + 1;
            while (k < px && k - i < 128 && k - i < room) {
                if (k + 2 < px && same(k, k + 1) && same(k, k + 2)) break;
                k++;
            }
            _pkt[_n++] = (uint8_t)(k - i - 1);
            memcpy(_pkt + _n, b + 2 * i, 2 * (k - i));
            _n += 2 * (k - i);
            i = k;
        }
    }

public:
    lgfx::bus_type_t busType() const override { return lgfx::bus_type_t::bus_unknown; }
    bool init() override { return true; }
    void release() override {}
    void beginTransaction() override {}
    void endTransaction() override { close(); }
    void wait() override { close(); }
    bool busy() const override { return false; }
    void initDMA() override {}
    void addDMAQueue(const uint8_t *data, uint32_t length) override { writeBytes(data, length, true, true); }
    void execDMAQueue() override {}
    uint8_t *getDMABuffer(uint32_t length) override
    {
        if (length > _dma_len) {
            uint8_t *p = (uint8_t *)realloc(_dma, length);
            if (!p) return _dma_len ? _dma : nullptr;
            _dma = p;
            _dma_len = length;
        }
        return _dma;
    }
    void flush() override { close(); }
    bool writeCommand(uint32_t data, uint_fast8_t bit_length) override
    {
        uint8_t b[4] = {(uint8_t)data, (uint8_t)(data >> 8), (uint8_t)(data >> 16), (uint8_t)(data >> 24)};
        seq(false, b, bit_length >> 3);
        return true;
    }
    void writeData(uint32_t data, uint_fast8_t bit_length) override
    {
        uint8_t b[4] = {(uint8_t)data, (uint8_t)(data >> 8), (uint8_t)(data >> 16), (uint8_t)(data >> 24)};
        seq(true, b, bit_length >> 3);
    }
    void writeDataRepeat(uint32_t data, uint_fast8_t bit_length, uint32_t count) override
    {
        if (!count) return;
        close();
        uint8_t *p = _pkt;
        p[0] = (uint8_t)bit_length;
        for (int i = 0; i < 4; i++) p[1 + i] = (uint8_t)(data >> (8 * i));
        for (int i = 0; i < 4; i++) p[5 + i] = (uint8_t)(count >> (8 * i));
        send_framed(_buf, L_REPEAT, 9);
    }
    void writePixels(lgfx::pixelcopy_t *pc, uint32_t length) override
    {
        const uint32_t bytes = pc->dst_bits >> 3, step = sizeof _px / (bytes ? bytes : 1);
        while (length) {
            uint32_t k = length < step ? length : step;
            pc->fp_copy(_px, 0, k, pc);
            writeBytes(_px, k * bytes, true, false);
            length -= k;
        }
    }
    void writeBytes(const uint8_t *data, uint32_t length, bool dc, bool use_dma) override
    {
        (void)use_dma;
        if (!dc) seq(false, data, length);
        else if (length >= 8 && !(length & 1)) rle16(data, length);
        else seq(true, data, length);
    }
    void beginRead() override {}
    void endRead() override {}
    uint32_t readData(uint_fast8_t) override { return 0; }
    bool readBytes(uint8_t *, uint32_t, bool) override { return false; }
    void readPixels(void *, lgfx::pixelcopy_t *, uint32_t) override {}
};

// MADCTL for this CYD, checked on the hardware: rows/columns exchanged (MV) and, with MV set, MY
// flips left-right, so MV|MY is the right way up (MV alone showed it mirrored). Turned 180 that is
// MV|MX. lgfx adds the BGR bit itself.
class Panel_CYD : public lgfx::Panel_ILI9341 {
public:
    uint8_t getMadCtl(uint8_t r) const override { return (r & 3) == 3 ? (0x20 | 0x40) : (0x20 | 0x80); }
};

class LGFX_CYD : public lgfx::LGFX_Device {
public:
    Panel_CYD panel;
    Bus_Link bus;
    LGFX_CYD()
    {
        panel.setBus(&bus);
        auto p = panel.config();
        p.pin_cs = -1;
        p.pin_rst = -1;
        p.pin_busy = -1;
        p.panel_width = 240;
        p.panel_height = 320;
        p.readable = false;
        p.invert = false;
        p.rgb_order = false;
        p.bus_shared = false;
        panel.config(p);
        setPanel(&panel);
    }
};

LGFX_CYD *s_dev;

bool uart_up()
{
    if (s_uart) return true;
    uart_config_t cfg = {};
    cfg.baud_rate = home::link_baud();
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    esp_err_t e = uart_driver_install(PORT, 4096, 16384, 0, nullptr, 0);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "link UART: install %s (free internal %u, largest %u)", esp_err_to_name(e),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        return false;
    }
    esp_err_t e2 = uart_param_config(PORT, &cfg), e3 = ESP_OK;
    if (e2 == ESP_OK) e3 = uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (e2 != ESP_OK || e3 != ESP_OK) {
        ESP_LOGE(TAG, "link UART: config %s, pins %s", esp_err_to_name(e2), esp_err_to_name(e3));
        uart_driver_delete(PORT);
        return false;
    }
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    s_uart = true;
    xTaskCreatePinnedToCore(rx_task, "cydrx", 4096, nullptr, 19, nullptr, 0);
    return true;
}

}  // namespace

namespace cyd {

bool probe()
{
    if (!uart_up()) return false;
    // No uart_flush_input() here: rx_task (priority 19) holds the UART's receive lock through every
    // read and takes it straight back, so this task would wait for it forever. rx_task drains the
    // line anyway; stale bytes just pass through the parser.
    s_hello = false;
    uint32_t heard0 = s_rx_bytes;
    uint8_t hello[7];
    const int64_t t0 = esp_timer_get_time();
    // A CYD that is still booting announces itself ('R' every second), which buys it more time.
    while (!s_hello) {
        const int64_t ms = (esp_timer_get_time() - t0) / 1000;
        if (ms > (s_rx_bytes != heard0 ? 2500 : 300)) break;
        send_framed(hello, L_HELLO, 0);
        for (int i = 0; i < 10 && !s_hello; i++) poll_rx(10);
    }
    if (!s_hello) {
        ESP_LOGW(TAG, "CYD silent (%u bytes heard during the hello, %u in all)", (unsigned)(s_rx_bytes - heard0),
                 (unsigned)s_rx_bytes);
        return false;
    }
    if (!s_dev) s_dev = new LGFX_CYD();
    s_connected = true;
    s_reset = false;
    s_dev->init();
    s_dev->setRotation(g_set.cyd_rot ? 3 : 1);
    s_dev->fillScreen(0);
    backlight(g_set.cyd_bright);
    ESP_LOGI(TAG, "CYD answered on G3/G4 (%s)", s_lockstep ? "GBDuo 2: the game runs on it" : "older firmware: the game stays here");
    return true;
}

bool connected() { return s_connected; }
bool has_lockstep() { return s_connected && s_lockstep; }
bool uart_ready() { return uart_up(); }
void write(const uint8_t *p, int n) { if (s_uart) uart_write_bytes(PORT, p, n); }
void set_leader(GlLeader *l) { s_leader = l; }
LGFX_Device *dev() { return s_dev; }

void set_rotation(bool turned)
{
    if (!s_connected) return;
    s_dev->setRotation(turned ? 3 : 1);
}

void backlight(int pct)
{
    if (!s_uart) return;
    uint8_t b[8];
    int v = pct * 255 / 100;
    b[5] = (uint8_t)(v < 8 ? 8 : v > 255 ? 255 : v);
    send_framed(b, L_BL, 1);
}

void poll() { poll_rx(0); }

bool take_reset()
{
    if (!s_reset) return false;
    s_reset = false;
    return true;
}

bool touch_raw(int *rx, int *ry)
{
    poll_rx(0);
    if (s_down && (esp_timer_get_time() - s_touch_us) / 1000 > 150) s_down = false;   // a lost lift
    if (s_down) { *rx = s_rx; *ry = s_ry; }
    return s_down;
}

bool touch(int *x, int *y)
{
    int rx, ry;
    if (!touch_raw(&rx, &ry)) return false;
    if (!g_set.cal_ok) {
        // Uncalibrated guess for a CYD at this rotation; Settings > Calibrate touch fixes it.
        *x = (ry - 300) * CYD_W / 3500;
        *y = (rx - 300) * CYD_H / 3500;
    } else {
        const int32_t *c = g_set.cal;
        *x = (int)(((int64_t)c[0] * rx + (int64_t)c[1] * ry + c[2]) >> 16);
        *y = (int)(((int64_t)c[3] * rx + (int64_t)c[4] * ry + c[5]) >> 16);
    }
    if (*x < 0) *x = 0;
    if (*x >= CYD_W) *x = CYD_W - 1;
    if (*y < 0) *y = 0;
    if (*y >= CYD_H) *y = CYD_H - 1;
    return true;
}

bool calibrate(const int sx[3], const int sy[3], const int rx[3], const int ry[3])
{
    // Solve x = a*rx + b*ry + c (and the same for y) through three points.
    double d = (double)(rx[0] - rx[2]) * (ry[1] - ry[2]) - (double)(rx[1] - rx[2]) * (ry[0] - ry[2]);
    if (d > -1000 && d < 1000) return false;
    auto solve = [&](const int *s, int32_t *out) {
        double a = ((s[0] - s[2]) * (double)(ry[1] - ry[2]) - (s[1] - s[2]) * (double)(ry[0] - ry[2])) / d;
        double b = ((s[1] - s[2]) * (double)(rx[0] - rx[2]) - (s[0] - s[2]) * (double)(rx[1] - rx[2])) / d;
        double c = s[2] - a * rx[2] - b * ry[2];
        out[0] = (int32_t)(a * 65536);
        out[1] = (int32_t)(b * 65536);
        out[2] = (int32_t)(c * 65536);
    };
    solve(sx, g_set.cal);
    solve(sy, g_set.cal + 3);
    g_set.cal_ok = 1;
    return true;
}

}  // namespace cyd
