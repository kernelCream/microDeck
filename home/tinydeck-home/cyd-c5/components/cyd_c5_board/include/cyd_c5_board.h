// The CYD-C5 board (NiceMCU-C5 2.8" IPS, ESP32-C5), for every CYD side built for it: Home and the apps'
// halves. ST7789 panel, CST816D touch (one finger), the link's pins (arduino_compat's Serial).
//
//   ST7789    SCK 6, MOSI 7, CS 5, DC 4, backlight 25 (PWM), reset with the chip; no MISO (no read-back)
//   CST816D   SDA 24, SCL 23, INT 1, address 0x15
//   link      UART0 on the 4-pin UART connector (IO11 / IO12, either way round: Home finds which and
//             keeps it in NVS "c5link"/"swap"; Serial.begin uses it)
#pragma once
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include "driver/i2c_master.h"

#define C5_W 320
#define C5_H 240
#define C5_ROTATION 1          // landscape, as the deck holds it
#ifndef C5_DISPLAY_HZ
#define C5_DISPLAY_HZ 80000000 // IO6/IO7 are the C5's IOMUX SPI pins
#endif
// the backlight from a brightness percentage: a square-root curve, full at 100
#define C5_BACKLIGHT(pct) ((uint8_t)(255.0f * sqrtf((pct) > 100 ? 1.0f : (pct) / 100.0f)))

class LGFX_C5 : public lgfx::LGFX_Device {
    lgfx::Panel_ST7789 panel;
    lgfx::Bus_SPI bus;
    lgfx::Light_PWM light;

public:
    LGFX_C5()
    {
        auto b = bus.config();
        b.spi_host = SPI2_HOST;
        b.spi_mode = 0;
        b.freq_write = C5_DISPLAY_HZ;
        b.freq_read = 16000000;
        b.spi_3wire = false;
        b.use_lock = true;
        b.dma_channel = SPI_DMA_CH_AUTO;
        b.pin_sclk = 6;
        b.pin_mosi = 7;
        b.pin_miso = -1;
        b.pin_dc = 4;
        bus.config(b);
        panel.setBus(&bus);
        auto p = panel.config();
        p.pin_cs = 5;
        p.pin_rst = -1;
        p.pin_busy = -1;
        p.panel_width = 240;
        p.panel_height = 320;
        p.readable = false;
        p.invert = true;     // IPS: the factory firmware turns inversion on
        p.rgb_order = false;
        p.bus_shared = false;
        panel.config(p);
        auto l = light.config();
        l.pin_bl = 25;
        l.invert = false;
        l.freq = 12000;
        l.pwm_channel = 0;
        light.config(l);
        panel.setLight(&light);
        setPanel(&panel);
    }
};

// ---- touch (CST816D). Its axes as fitted come from the two-tap setup rallyC5 did on this board (NVS
// "rc5"/"tcal"); these defaults are that setup's result.
struct C5TouchCal { uint8_t swap; float ax, bx, ay, by; };
inline C5TouchCal &c5_touch_cal() { static C5TouchCal c = {1, 0.816f, 28.7f, -0.918f, 218.7f}; return c; }
inline i2c_master_dev_handle_t &c5_touch_dev() { static i2c_master_dev_handle_t d = nullptr; return d; }

// false: no touch panel answered
inline bool c5_touch_begin()
{
    i2c_master_bus_config_t bc = {};
    bc.i2c_port = 0;
    bc.sda_io_num = GPIO_NUM_24;
    bc.scl_io_num = GPIO_NUM_23;
    bc.clk_source = I2C_CLK_SRC_DEFAULT;
    bc.glitch_ignore_cnt = 7;
    bc.flags.enable_internal_pullup = true;
    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&bc, &bus) != ESP_OK) return false;
    i2c_device_config_t dc = {};
    dc.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dc.device_address = 0x15;
    dc.scl_speed_hz = 400000;
    if (i2c_master_bus_add_device(bus, &dc, &c5_touch_dev()) != ESP_OK) return false;
    bool ok = i2c_master_probe(bus, 0x15, 50) == ESP_OK;
    if (ok) {
        uint8_t no_sleep[2] = {0xFE, 0x01};   // asleep it answers nothing
        i2c_master_transmit(c5_touch_dev(), no_sleep, 2, 50);
    }
    Preferences p;
    C5TouchCal c;
    if (p.begin("rc5", true) && p.getBytes("tcal", &c, sizeof c) == sizeof c) c5_touch_cal() = c;
    p.end();
    return ok;
}

// the test console's taps (the firmware's USB console sets these; zero otherwise)
inline volatile int &c5_fake_x() { static volatile int v = -1; return v; }
inline volatile int &c5_fake_y() { static volatile int v = -1; return v; }
inline volatile uint32_t &c5_fake_until() { static volatile uint32_t v = 0; return v; }

// a finger on the screen (landscape pixels); a finger reads as lifted for a poll now and then, so a
// touch is held for 50 ms as the CYD's code did
inline bool c5_touch_read(int *x, int *y)
{
    static uint32_t lastDown;
    static int sx, sy;
    if (millis() < c5_fake_until()) { *x = c5_fake_x(), *y = c5_fake_y(); return true; }
    if (c5_touch_dev()) {
        uint8_t reg = 0x01, b[6];
        if (i2c_master_transmit_receive(c5_touch_dev(), &reg, 1, b, 6, 10) == ESP_OK && (b[1] & 0x0F)) {
            const C5TouchCal &k = c5_touch_cal();
            int px = (b[2] & 0x0F) << 8 | b[3], py = (b[4] & 0x0F) << 8 | b[5];
            float u = k.swap ? py : px, v = k.swap ? px : py;
            sx = constrain((int)(k.ax * u + k.bx), 0, C5_W - 1);
            sy = constrain((int)(k.ay * v + k.by), 0, C5_H - 1);
            lastDown = millis();
        }
    }
    if (!lastDown || millis() - lastDown > 50) return false;
    *x = sx, *y = sy;
    return true;
}
