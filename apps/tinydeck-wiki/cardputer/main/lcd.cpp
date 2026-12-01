#include "lcd.h"
#include "board.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <initializer_list>

namespace lcd {
static spi_device_handle_t s_dev;
static const int COL0 = 40, ROW0 = 53, W = 240;

static void cmd(uint8_t c, const uint8_t *d = nullptr, int n = 0)
{
    spi_transaction_t t = {};
    gpio_set_level((gpio_num_t)PIN_LCD_DC, 0);
    t.length = 8;
    t.tx_buffer = &c;
    spi_device_polling_transmit(s_dev, &t);
    if (n) {
        gpio_set_level((gpio_num_t)PIN_LCD_DC, 1);
        spi_transaction_t u = {};
        u.length = n * 8;
        u.tx_buffer = d;
        spi_device_polling_transmit(s_dev, &u);
    }
}
static void cmdv(uint8_t c, std::initializer_list<uint8_t> d) { cmd(c, d.begin(), (int)d.size()); }

void init()
{
    gpio_config_t g = {};
    g.pin_bit_mask = (1ULL << PIN_LCD_DC) | (1ULL << PIN_LCD_RST);
    g.mode = GPIO_MODE_OUTPUT;
    gpio_config(&g);
    spi_bus_config_t bus = {};
    bus.sclk_io_num = PIN_LCD_SCLK;
    bus.mosi_io_num = PIN_LCD_MOSI;
    bus.miso_io_num = -1;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = W * 2 * 32 + 16;
    spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
    spi_device_interface_config_t dc = {};
    dc.clock_speed_hz = 40000000;
    dc.mode = 0;
    dc.spics_io_num = PIN_LCD_CS;
    dc.queue_size = 2;
    dc.flags = SPI_DEVICE_NO_DUMMY;
    spi_bus_add_device(SPI2_HOST, &dc, &s_dev);
    // reset
    gpio_set_level((gpio_num_t)PIN_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level((gpio_num_t)PIN_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));
    cmdv(0xB2, {0x0c, 0x0c, 0x00, 0x33, 0x33});   // porch
    cmdv(0xB7, {0x35});                           // gate
    cmdv(0xBB, {0x28});                           // VCOM
    cmdv(0xC0, {0x0C});
    cmdv(0xC2, {0x01, 0xFF});
    cmdv(0xC3, {0x10});
    cmdv(0xC4, {0x20});
    cmdv(0xC6, {0x0f});                           // 60 Hz
    cmdv(0xD0, {0xa4, 0xa1});
    cmdv(0xB0, {0x00, 0xC0});
    cmdv(0xE0, {0xd0, 0x00, 0x02, 0x07, 0x0a, 0x28, 0x32, 0x44, 0x42, 0x06, 0x0e, 0x12, 0x14, 0x17});
    cmdv(0xE1, {0xd0, 0x00, 0x02, 0x07, 0x0a, 0x28, 0x31, 0x54, 0x47, 0x0e, 0x1c, 0x17, 0x1b, 0x1e});
    cmd(0x11);                                    // out of sleep
    vTaskDelay(pdMS_TO_TICKS(130));
    cmd(0x38);                                    // idle off
    cmd(0x21);                                    // inverted (this panel needs it)
    cmdv(0x3A, {0x55});                           // 16 bits a pixel
    cmdv(0x36, {0x6C});                           // landscape: MV MX MH, BGR
    cmd(0x29);                                    // on
    // the backlight: PWM at 256 Hz (its driver stays dark at kHz rates)
    ledc_timer_config_t tc = {};
    tc.speed_mode = LEDC_LOW_SPEED_MODE;
    tc.duty_resolution = LEDC_TIMER_8_BIT;
    tc.timer_num = LEDC_TIMER_3;
    tc.freq_hz = 256;
    tc.clk_cfg = LEDC_AUTO_CLK;
    ledc_timer_config(&tc);
    ledc_channel_config_t cc = {};
    cc.gpio_num = PIN_LCD_BL;
    cc.speed_mode = LEDC_LOW_SPEED_MODE;
    cc.channel = LEDC_CHANNEL_7;
    cc.timer_sel = LEDC_TIMER_3;
    cc.duty = 0;
    ledc_channel_config(&cc);
    // a black screen to start
    static uint16_t z[W * 9];
    for (int y = 0; y < 135; y += 9) push(z, y, 9);
}

void brightness(int pct)
{
    int v = pct <= 0 ? 0 : 20 + pct * 235 / 100;
    if (v > 255) v = 255;
    // as LovyanGFX's Light_PWM with offset 16
    int duty = v ? 16 + v * (255 - 16) / 255 : 0;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7);
}

void push(const uint16_t *be, int y, int h)
{
    int x0 = COL0, x1 = COL0 + W - 1, y0 = ROW0 + y, y1 = ROW0 + y + h - 1;
    cmdv(0x2A, {(uint8_t)(x0 >> 8), (uint8_t)x0, (uint8_t)(x1 >> 8), (uint8_t)x1});
    cmdv(0x2B, {(uint8_t)(y0 >> 8), (uint8_t)y0, (uint8_t)(y1 >> 8), (uint8_t)y1});
    cmd(0x2C);
    gpio_set_level((gpio_num_t)PIN_LCD_DC, 1);
    spi_transaction_t t = {};
    t.length = W * h * 16;
    t.tx_buffer = be;
    spi_device_transmit(s_dev, &t);
}
}  // namespace lcd
