// The CYD panel (ILI9341 on SPI2) and its touch controller (XPT2046, bit-banged), from TinyDeck Flight.
// Built with CYD_C5 or CYD_S3, that board takes their place (lgfx_cyd_c5.h / lgfx_cyd_s3.h, same names).
#pragma once
#ifdef CYD_C5
#include "lgfx_cyd_c5.h"
#elif defined(CYD_S3)
#include "lgfx_cyd_s3.h"
#else
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>
#ifndef DISPLAY_HZ
#define DISPLAY_HZ 80000000
#endif
#define CYD_W 320
#define CYD_H 240
#define CYD_ROTATION 3
#define CYD_BOARD_NAME "CYD ESP32-2432S028"
#define CYD_BACKLIGHT(pct) ((uint8_t)((pct) * 255 / 100))

class LGFX : public lgfx::LGFX_Device {
    lgfx::Panel_ILI9341 panel;
    lgfx::Bus_SPI bus;
    lgfx::Light_PWM light;

public:
    LGFX()
    {
        auto b = bus.config();
        b.spi_host = SPI2_HOST;
        b.spi_mode = 0;
        b.freq_write = DISPLAY_HZ;
        b.freq_read = 16000000;
        b.spi_3wire = false;
        b.use_lock = true;
        b.dma_channel = SPI_DMA_CH_AUTO;
        b.pin_sclk = 14;
        b.pin_mosi = 13;
        b.pin_miso = 12;
        b.pin_dc = 2;
        bus.config(b);
        panel.setBus(&bus);
        auto p = panel.config();
        p.pin_cs = 15;
        p.pin_rst = -1;
        p.pin_busy = -1;
        p.panel_width = 240;
        p.panel_height = 320;
        p.readable = true;
        p.invert = false;
        p.rgb_order = false;
        p.bus_shared = false;
        panel.config(p);
        auto l = light.config();
        l.pin_bl = 21;
        l.invert = false;
        l.freq = 12000;
        l.pwm_channel = 7;
        light.config(l);
        panel.setLight(&light);
        setPanel(&panel);
    }
    void setWriteHz(uint32_t hz)
    {
        auto b = bus.config();
        b.freq_write = hz;
        bus.config(b);
        bus.init();
    }
};
static LGFX tft;
static uint32_t displayHz = DISPLAY_HZ;
static const char *displayCheckLog80 = "-", *displayCheckLog40 = "-";

// Can this display take pixels this fast? Write a pattern, read it back (reads run slower, so they
// are trustworthy), compare. Wrong pixels mean the panel or wiring can't keep up.
static bool displayCheck(uint32_t hz)
{
    tft.setWriteHz(hz);
    const int W = 160, H = 8;
    static uint16_t out[W * H], in[W * H];
    uint32_t seed = 0x1234567u ^ hz;
    for (int i = 0; i < W * H; i++) { seed = seed * 1664525u + 1013904223u; out[i] = (uint16_t)(seed >> 16); }
    tft.pushImage(0, 0, W, H, out);
    tft.readRect(0, 0, W, H, in);
    int bad = 0;
    for (int i = 0; i < W * H; i++) {
        uint16_t a = out[i], b = in[i];
        int dr = (a >> 11) - (b >> 11), dg = ((a >> 5) & 63) - ((b >> 5) & 63), db = (a & 31) - (b & 31);
        if (dr < -1 || dr > 1 || dg < -1 || dg > 1 || db < -1 || db > 1) bad++;
    }
    return bad <= W * H / 200;   // allow a stray pixel or two
}
static void pickDisplaySpeed()
{
    displayHz = 40000000;
    bool fast = DISPLAY_HZ > 40000000 && displayCheck(DISPLAY_HZ);
    bool safe = displayCheck(40000000);   // the check means something only if it passes at the safe speed
    displayCheckLog80 = fast ? "pass" : "FAIL";
    displayCheckLog40 = safe ? "pass" : "FAIL";
    if (fast && safe) displayHz = DISPLAY_HZ;
    tft.setWriteHz(displayHz);
}
static Preferences prefs;

// ---------------------------------------------------------------- touch (XPT2046, calibration shared with Groove)
constexpr int T_CLK = 25, T_MOSI = 32, T_MISO = 39, T_CS = 33, T_IRQ = 36;
static float cal[6];
static bool calOk;

static int xpt(uint8_t cmd)
{
    digitalWrite(T_CS, LOW);
    for (int i = 7; i >= 0; i--) {
        digitalWrite(T_MOSI, (cmd >> i) & 1);
        digitalWrite(T_CLK, HIGH); delayMicroseconds(1);
        digitalWrite(T_CLK, LOW); delayMicroseconds(1);
    }
    uint32_t v = 0;
    for (int i = 0; i < 16; i++) {
        digitalWrite(T_CLK, HIGH); delayMicroseconds(1);
        v = v << 1 | digitalRead(T_MISO);
        digitalWrite(T_CLK, LOW); delayMicroseconds(1);
    }
    digitalWrite(T_CS, HIGH);
    if (v & 0x8000) return -1;
    return (v >> 3) & 0xFFF;
}

static bool touchXY(int *x, int *y)
{
    static uint32_t lastDown;
    static int px, py;
    int z1 = xpt(0xB0), z2 = xpt(0xC0);
    int z = (z1 > 0 && z2 >= 0) ? z1 + 4095 - z2 : 0;
    if (z > 350) {
        xpt(0xD0);
        int rx = xpt(0xD0);
        xpt(0x90);
        int ry = xpt(0x90);
        if (rx > 0 && ry > 0 && rx < 4095 && ry < 4095) { px = rx; py = ry; lastDown = millis(); }
    }
    xpt(0x80);
    if (!lastDown || millis() - lastDown > 50 || !calOk) return false;
    *x = constrain((int)(cal[0] * px + cal[1] * py + cal[2]), 0, CYD_W - 1);
    *y = constrain((int)(cal[3] * px + cal[4] * py + cal[5]), 0, CYD_H - 1);
    return true;
}

static void touch_begin()
{
    pinMode(T_CLK, OUTPUT); pinMode(T_MOSI, OUTPUT); pinMode(T_CS, OUTPUT); pinMode(T_MISO, INPUT); pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    prefs.begin("groove", true);   // the touch calibration TinyDeck Groove stored (same CYD)
    calOk = prefs.getBytes("cal", cal, sizeof cal) == sizeof cal;
    prefs.end();
}
#endif
