// The Cardputer's panel: ST7789V2 240x135, settings as M5GFX's board_M5CardputerADV.
#include "lcd.h"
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
        b.freq_write = 80000000;   // (as TinyDeck Home runs it: a frame's pixels out twice as fast)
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
}  // namespace

namespace lcd {
LGFX_Device &dev() { return s_lcd; }
void init()
{
    s_mux = xSemaphoreCreateRecursiveMutex();
    s_lcd.init();
    s_lcd.setRotation(1);
    s_lcd.fillScreen(0);
}
void lock() { xSemaphoreTakeRecursive(s_mux, portMAX_DELAY); }
void unlock() { xSemaphoreGiveRecursive(s_mux); }
void brightness(int pct)
{
    int v = pct <= 0 ? 0 : 20 + pct * 235 / 100;
    s_lcd.setBrightness(v > 255 ? 255 : v);
}
}  // namespace lcd
