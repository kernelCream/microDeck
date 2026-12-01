// The Cardputer's own panel: ST7789V2, 240x135 landscape, 40 MHz SPI with DMA. Settings as M5GFX's
// board_M5CardputerADV. The game picture is scaled from the 160x144 frame buffer while it is sent,
// two small DMA buffers in turn (one fills while the other is on the wire).
#include "lcd.h"
#include "board.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>

namespace {

class LGFX_Cardputer : public lgfx::LGFX_Device {
    lgfx::Panel_ST7789 _panel;
    lgfx::Bus_SPI _bus;
    lgfx::Light_PWM _light;

public:
    LGFX_Cardputer()
    {
        auto b = _bus.config();
        b.spi_host = SPI2_HOST;
        b.spi_mode = 0;
        b.freq_write = 40000000;
        b.freq_read = 16000000;
        b.spi_3wire = true;
        b.use_lock = true;
        b.dma_channel = SPI_DMA_CH_AUTO;
        b.pin_sclk = PIN_LCD_SCLK;
        b.pin_mosi = PIN_LCD_MOSI;
        b.pin_miso = -1;
        b.pin_dc = PIN_LCD_DC;
        _bus.config(b);
        _panel.setBus(&_bus);
        auto p = _panel.config();
        p.pin_cs = PIN_LCD_CS;
        p.pin_rst = PIN_LCD_RST;
        p.panel_width = 135;
        p.panel_height = 240;
        p.offset_x = 52;
        p.offset_y = 40;
        p.offset_rotation = 0;
        p.readable = false;
        p.invert = true;
        p.rgb_order = false;
        p.bus_shared = false;
        _panel.config(p);
        auto l = _light.config();
        l.pin_bl = PIN_LCD_BL;
        l.invert = false;
        l.freq = 256;   // the backlight driver stays dark at kHz rates
        l.pwm_channel = 7;
        l.offset = 16;
        _light.config(l);
        _panel.setLight(&_light);
        setPanel(&_panel);
    }
};

LGFX_Cardputer s_lcd;
SemaphoreHandle_t s_mux;

constexpr int CHUNK = 9;   // rows per DMA buffer: 135 = 15 x 9
uint16_t *s_buf[2];

int s_mode = -1, s_ow, s_oh, s_ox, s_srow0;
uint8_t s_xi[240], s_xw[240], s_yi[135], s_yw[135];

inline uint16_t sw(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

inline uint16_t lerp565(uint16_t a, uint16_t b, uint32_t w)
{
    if (!w) return a;
    uint32_t A = (a | (uint32_t)a << 16) & 0x07E0F81F;
    uint32_t B = (b | (uint32_t)b << 16) & 0x07E0F81F;
    uint32_t C = ((A * (32 - w) + B * w) >> 5) & 0x07E0F81F;
    return (uint16_t)(C | C >> 16);
}

void map_axis(int n, int src, uint8_t *idx, uint8_t *w, bool smooth)
{
    for (int i = 0; i < n; i++) {
        if (!smooth) {
            idx[i] = (uint8_t)((2 * i + 1) * src / (2 * n));
            w[i] = 0;
        } else {
            int f = ((2 * i + 1) * src * 16) / (2 * n) - 8;
            if (f < 0) f = 0;
            int k = f >> 4;
            if (k > src - 1) k = src - 1;
            idx[i] = (uint8_t)k;
            w[i] = k < src - 1 ? (uint8_t)((f & 15) * 2) : 0;
        }
    }
}

void build(int mode)
{
    if (mode == s_mode) return;
    s_mode = mode;
    s_srow0 = 0;
    switch (mode) {
        case SC_CROP:   // 1:1, the middle 135 of 144 rows
            s_ow = 160; s_oh = 135; s_ox = 40; s_srow0 = 4;
            for (int i = 0; i < 160; i++) { s_xi[i] = (uint8_t)i; s_xw[i] = 0; }
            for (int i = 0; i < 135; i++) { s_yi[i] = (uint8_t)i; s_yw[i] = 0; }
            break;
        case SC_STRETCH:
            s_ow = 240; s_oh = 135; s_ox = 0;
            map_axis(240, 160, s_xi, s_xw, true);
            map_axis(135, 144, s_yi, s_yw, true);
            break;
        default:        // 15/16 in both directions keeps the shape: 150x135
            s_ow = 150; s_oh = 135; s_ox = 45;
            map_axis(150, 160, s_xi, s_xw, mode == SC_SMOOTH);
            map_axis(135, 144, s_yi, s_yw, mode == SC_SMOOTH);
            break;
    }
}

// One source row resampled to the output width, native byte order (smooth modes).
uint16_t s_hrow[2][240];
int s_hy[2];
const uint16_t *hrow(const uint16_t *fb, int y)
{
    static int last = 0;   // never evict the row returned just before (the pair is blended)
    for (int i = 0; i < 2; i++)
        if (s_hy[i] == y) { last = i; return s_hrow[i]; }
    int i = last ^ 1;
    last = i;
    s_hy[i] = y;
    const uint16_t *src = fb + y * 160;
    uint16_t *d = s_hrow[i];
    for (int x = 0; x < s_ow; x++) {
        int k = s_xi[x];
        uint16_t a = sw(src[k]);
        d[x] = s_xw[x] ? lerp565(a, sw(src[k + 1]), s_xw[x]) : a;
    }
    return d;
}

}  // namespace

namespace lcd {

LGFX_Device &dev() { return s_lcd; }

void init()
{
    s_mux = xSemaphoreCreateRecursiveMutex();
    s_lcd.init();
    s_lcd.setRotation(1);
    s_lcd.fillScreen(0);
    for (auto &b : s_buf) b = (uint16_t *)heap_caps_malloc(240 * CHUNK * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
}

void lock() { xSemaphoreTakeRecursive(s_mux, portMAX_DELAY); }
void unlock() { xSemaphoreGiveRecursive(s_mux); }

void brightness(int pct)
{
    int v = pct <= 0 ? 0 : 20 + pct * 235 / 100;
    s_lcd.setBrightness(v > 255 ? 255 : v);
}

int game_x() { build(s_mode < 0 ? SC_SMOOTH : s_mode); return s_ox; }
int game_w() { return s_ow; }

void set_mode(int mode) { build(mode); }

// The picture in a box (the GAME page), smooth, any size up to 240x135.
void present_box(const uint16_t *fb, int bx, int by, int bw, int bh)
{
    static int kw, kh;
    static uint8_t xi[240], xw[240], yi[135], yw[135];
    if (bw <= 0 || bh <= 0 || bw > 240 || bh > 135) return;
    if (kw != bw || kh != bh) {
        map_axis(bw, 160, xi, xw, true);
        map_axis(bh, 144, yi, yw, true);
        kw = bw;
        kh = bh;
    }
    lock();
    s_lcd.startWrite();
    s_lcd.setAddrWindow(bx, by, bw, bh);
    int b = 0;
    uint16_t ra[240], rb[240];
    for (int y0 = 0; y0 < bh; y0 += CHUNK) {
        uint16_t *out = s_buf[b];
        b ^= 1;
        int rows = bh - y0 < CHUNK ? bh - y0 : CHUNK;
        for (int r = 0; r < rows; r++) {
            int oy = y0 + r, sy = yi[oy];
            const uint16_t *s0 = fb + sy * 160, *s1 = fb + (sy + 1 < 144 ? sy + 1 : sy) * 160;
            for (int x = 0; x < bw; x++) {
                int k = xi[x];
                uint16_t a0 = sw(s0[k]), a1 = sw(s1[k]);
                if (xw[x]) { a0 = lerp565(a0, sw(s0[k + 1]), xw[x]); a1 = lerp565(a1, sw(s1[k + 1]), xw[x]); }
                ra[x] = a0;
                rb[x] = a1;
            }
            uint16_t *d = out + r * bw;
            for (int x = 0; x < bw; x++) d[x] = sw(lerp565(ra[x], rb[x], yw[oy]));
        }
        s_lcd.writePixelsDMA(out, bw * rows, false);
    }
    s_lcd.endWrite();
    unlock();
}

void present(const uint16_t *fb, int mode)
{
    build(mode);
    s_hy[0] = s_hy[1] = -1;
    const bool smooth = mode == SC_SMOOTH || mode == SC_STRETCH;
    lock();
    s_lcd.startWrite();
    s_lcd.setAddrWindow(s_ox, 0, s_ow, s_oh);
    int b = 0;
    for (int y0 = 0; y0 < s_oh; y0 += CHUNK) {
        uint16_t *out = s_buf[b];
        b ^= 1;
        int rows = s_oh - y0 < CHUNK ? s_oh - y0 : CHUNK;
        for (int r = 0; r < rows; r++) {
            int oy = y0 + r;
            uint16_t *d = out + r * s_ow;
            int sy = s_srow0 + s_yi[oy];
            if (!smooth) {
                const uint16_t *src = fb + sy * 160;
                if (s_ow == 160) memcpy(d, src, 320);
                else for (int x = 0; x < s_ow; x++) d[x] = src[s_xi[x]];
                continue;
            }
            const uint16_t *a = hrow(fb, sy);
            int wy = s_yw[oy];
            if (!wy) {
                for (int x = 0; x < s_ow; x++) d[x] = sw(a[x]);
            } else {
                const uint16_t *c = hrow(fb, sy + 1);
                for (int x = 0; x < s_ow; x++) d[x] = sw(lerp565(a[x], c[x], wy));
            }
        }
        s_lcd.writePixelsDMA(out, s_ow * rows, false);
    }
    s_lcd.endWrite();
    unlock();
}

}  // namespace lcd
