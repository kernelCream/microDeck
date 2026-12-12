// The Cardputer's panel: ST7789V2 240x135, settings as M5GFX's board_M5CardputerADV.
#include "esp_heap_caps.h"
#include "lcd.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "board.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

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
        b.freq_write = 80000000;   // a frame in ~6.5 ms (40 MHz took 13: the panel's scan overtook it mid-frame, a tear)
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
        p.readable = true;   // it can be read over its one data line (3-wire): the refresh's scan line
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

// Where the panel's refresh is: its scan line, 0 .. ~294; the rows on show are 40 .. 279 (the panel is
// portrait: a landscape column is one of its rows).
int scanline_once()
{
    uint32_t sl = s_lcd.getPanel()->readCommand(0x45, 1, 2);
    return (int)(((sl & 0xFF) << 8 | (sl >> 8 & 0xFF)) & 0x3FF);
}
// its two bytes are read one after the other: a line that ticks over in between (255 -> 256) reads as ~0.
// Two reads that agree are believed.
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

// A whole landscape frame (240 x 135, panel byte order), sent in step with the refresh. The panel refreshes
// its own rows, which run across the landscape picture: a frame written row by row in landscape always had
// the refresh crossing it somewhere, so a moving icon showed half old, half new. Here the frame goes in the
// panel's own row order, turned in 16-row pieces, starting while the refresh is outside the rows on show:
// the write (~6.5 ms) runs ahead of the refresh the whole way down and is never caught half done.
// (on the heap, made on the first whole frame and given back with it: a page that needs the memory, like
// Bluetooth, draws in strips and doesn't use them)
uint16_t *s_piece[2];
bool push_frame(LGFX_Device *dev, const void *px, int w, int h)
{
    if (dev != &s_lcd || w != 240 || h != 135) return false;
    for (auto &p : s_piece)
        if (!p && !(p = (uint16_t *)heap_caps_malloc(135 * 16 * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL))) return false;
    const uint16_t *L = (const uint16_t *)px;
    // wait (at most a frame) for the refresh to leave the rows on show; two reads that agree
    int64_t t0 = esp_timer_get_time();
    while (esp_timer_get_time() - t0 < 20000) {
        int a = scanline();
        if (a < 34 || a > 282) break;
    }
    s_lcd.setRotation(0);
    s_lcd.startWrite();
    for (int py = 0, k = 0; py < 240; py += 16, k ^= 1) {
        uint16_t *b = s_piece[k];   // the other piece is still on its way (DMA)
        for (int r = 0; r < 16; r++) {
            const uint16_t *src = L + py + r;
            uint16_t *dst = b + r * 135;
            for (int x = 0; x < 135; x++) dst[x] = src[(134 - x) * 240];
        }
        s_lcd.pushImageDMA(0, py, 135, 16, (const lgfx::swap565_t *)b);
    }
    s_lcd.waitDMA();
    s_lcd.endWrite();
    s_lcd.setRotation(1);
    return true;
}
}  // namespace

namespace lcd {
LGFX_Device &dev() { return s_lcd; }
void release_frame_buffers()
{
    s_lcd.waitDMA();
    for (auto &p : s_piece) { free(p); p = nullptr; }
}
void init()
{
    s_mux = xSemaphoreCreateRecursiveMutex();
    s_lcd.init();
    s_lcd.setRotation(1);
    // the panel refreshes at ~111 Hz instead of 60 (ST7789 FRCTRL2 = 1): a frame sent while it scans tears
    // for half as long, and moving pictures look steadier
    s_lcd.startWrite();
    s_lcd.writeCommand(0xC6);
    s_lcd.writeData(0x01);
    s_lcd.endWrite();
    s_lcd.fillScreen(0);
    // the refresh: how long one takes (for the log)
    int last = scanline(), wraps = 0;
    int64_t t0 = esp_timer_get_time(), first = 0;
    while (wraps < 3 && esp_timer_get_time() - t0 < 200000) {
        int v = scanline();
        if (v < last - 100) { if (!wraps) first = esp_timer_get_time(); wraps++; }
        last = v;
    }
    if (wraps >= 3) ESP_LOGI("lcd", "the panel refreshes every %d us", (int)((esp_timer_get_time() - first) / 2));
    gfx_frame_pusher() = push_frame;
}
void lock() { xSemaphoreTakeRecursive(s_mux, portMAX_DELAY); }
void unlock() { xSemaphoreGiveRecursive(s_mux); }
void brightness(int pct)
{
    int v = pct <= 0 ? 0 : 20 + pct * 235 / 100;
    s_lcd.setBrightness(v > 255 ? 255 : v);
}
}  // namespace lcd
