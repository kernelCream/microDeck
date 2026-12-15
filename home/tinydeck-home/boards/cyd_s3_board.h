// The CYD-S3: the deck's top screen since 2026-12-11, the Hosyond ESP32-S3 2.8" IPS board (ESP32-S3
// N16R8; sold as ES3C28P / "2.8_ESP32S3"). One file for TinyDeck Home and every app's CYD half built for it
// (PlatformIO env `cyd-s3`: -DCYD_S3 -I<this folder>), so the panel, touch and link are set up one way.
//
//   ILI9341V 240x320 IPS   SPI2: SCK 12, MOSI 11, MISO 13, CS 10, DC 46; reset = EN; backlight 45 (PWM)
//   FT6336G touch          I2C: SDA 16, SCL 15, INT 17, RST 18, address 0x38, two fingers
//   link (UART connector)  IO43 / IO44 (UART0), either way round
//
// What Home learns about this board, the apps read too (NVS "cyds3"): which way up it sits ("flip"),
// this panel's VCOM ("vcom"), and which way round the link's wires are ("swap").
#pragma once
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>

namespace cyds3 {

constexpr int W = 320, H = 240;
constexpr int LINK_A = 43, LINK_B = 44;
constexpr uint8_t MAKER_VCOM = 0xBD;

// The panel is an ILI9341V on an IPS glass: it wants its maker's values (read out of the demo firmware the
// board shipped with), not LovyanGFX's (for TN modules) nor Espressif's generic ones. VCOM (C5, C7) matters
// most: a wrong one leaves a DC bias on the liquid crystal, so pictures stick and what was there a moment
// ago shows through. B6 keeps LovyanGFX's gate scan direction, so its rotations stay as it expects.
struct Panel : public lgfx::Panel_ILI9341 {
    const uint8_t *getInitCommands(uint8_t listno) const override
    {
        static constexpr uint8_t list0[] = {
            0xCF, 3, 0x00, 0xC1, 0x30,               // power control B
            0xED, 4, 0x64, 0x03, 0x12, 0x81,         // power-on sequence
            0xE8, 3, 0x85, 0x00, 0x78,               // driver timing A
            0xCB, 5, 0x39, 0x2C, 0x00, 0x34, 0x02,   // power control A
            0xF7, 1, 0x20,                           // pump ratio
            0xEA, 2, 0x00, 0x00,                     // driver timing B
            0xC0, 1, 0x13,                           // power control 1 (GVDD)
            0xC1, 1, 0x13,                           // power control 2
            0xC5, 2, 0x22, 0x35,                     // VCOM 1: the maker's
            0xC7, 1, 0xBD,                           // VCOM offset: the maker's (this panel's, from NVS, after)
            0xF6, 2, 0x01, 0x30,                     // interface control
            0xB1, 2, 0x00, 0x1B,                     // frame rate: 70 Hz
            0xF2, 1, 0x00,                           // 3-gamma off
            0x26, 1, 0x01,                           // gamma curve 1
            0xE0, 15, 0x0F, 0x35, 0x31, 0x0B, 0x0E, 0x06, 0x49, 0xA7, 0x33, 0x07, 0x0F, 0x03, 0x0C, 0x0A, 0x00,
            0xE1, 15, 0x00, 0x0A, 0x0F, 0x04, 0x11, 0x08, 0x36, 0x58, 0x4D, 0x07, 0x10, 0x0C, 0x32, 0x34, 0x0F,
            0xB6, 3, 0x08, 0xC2, 0x27,               // display function control (LovyanGFX's scan direction)
            0x11, 0 + CMD_INIT_DELAY, 120,           // out of sleep
            0x13, 0,                                 // normal display
            0x29, 0 + CMD_INIT_DELAY, 100,           // on
            0xFF, 0xFF,
        };
        return listno == 0 ? list0 : nullptr;
    }
    // what setRotation(r) sends as MADCTL: for writing in another rotation without changing LovyanGFX's own
    uint8_t madctl(int r) const { return getMadCtl(r & 7) | MAD_BGR; }
};

class Device : public lgfx::LGFX_Device {
    Panel panel;
    lgfx::Bus_SPI bus;
    lgfx::Light_PWM light;
    lgfx::Touch_FT5x06 touch;

public:
    explicit Device(uint32_t hz = 80000000)
    {
        auto b = bus.config();
        b.spi_host = SPI2_HOST;
        b.spi_mode = 0;
        b.freq_write = hz;
        b.freq_read = 16000000;
        b.spi_3wire = false;
        b.use_lock = true;
        b.dma_channel = SPI_DMA_CH_AUTO;
        b.pin_sclk = 12;
        b.pin_mosi = 11;
        b.pin_miso = 13;
        b.pin_dc = 46;
        bus.config(b);
        panel.setBus(&bus);
        auto p = panel.config();
        p.pin_cs = 10;
        p.pin_rst = -1;
        p.pin_busy = -1;
        p.panel_width = 240;
        p.panel_height = 320;
        p.readable = true;
        p.invert = true;       // IPS
        p.rgb_order = false;   // BGR
        p.bus_shared = false;
        panel.config(p);
        auto l = light.config();
        l.pin_bl = 45;
        l.invert = false;
        l.freq = 12000;
        l.pwm_channel = 7;
        light.config(l);
        panel.setLight(&light);
        auto t = touch.config();
        t.i2c_port = 0;
        t.i2c_addr = 0x38;
        t.pin_sda = 16;
        t.pin_scl = 15;
        t.pin_int = 17;
        t.pin_rst = 18;
        t.freq = 400000;
        t.x_min = 0;
        t.x_max = 239;
        t.y_min = 0;
        t.y_max = 319;
        t.bus_shared = false;
        t.offset_rotation = 2;   // the touch's axes are the picture's turned round
        touch.config(t);
        panel.setTouch(&touch);
        setPanel(&panel);
    }
    uint8_t madctl(int r) const { return panel.madctl(r); }
    void setWriteHz(uint32_t hz)
    {
        auto b = bus.config();
        b.freq_write = hz;
        bus.config(b);
        bus.init();
    }
};

// ---------------------------------------------------------------- what Home learned about this board
inline bool flip()   // turned 180 from the usual
{
    Preferences p;
    p.begin("cyds3", true);
    bool f = p.getBool("flip", false);
    p.end();
    return f;
}
inline int rotation() { return flip() ? 1 : 3; }   // landscape, the way the deck holds it

inline uint8_t vcom()
{
    Preferences p;
    p.begin("cyds3", true);
    uint8_t v = p.getUChar("vcom", MAKER_VCOM);
    p.end();
    return v;
}
inline void send_vcom(lgfx::LGFX_Device &d, uint8_t v)
{
    d.waitDMA();
    d.startWrite();
    d.writeCommand(0xC7);
    d.writeData(v);
    d.endWrite();
}

// the display, as every CYD-S3 program starts it: the maker's panel, this panel's VCOM, the right way up
inline void begin(lgfx::LGFX_Device &d, uint8_t backlight = 180)
{
    d.init();
    d.setRotation(rotation());
    uint8_t v = vcom();
    if (v != MAKER_VCOM) send_vcom(d, v);
    d.setBrightness(backlight);
}

// ---------------------------------------------------------------- the link
// The UART connector's two data pins, either way round. link_begin uses the way that worked last time;
// until a frame comes, link_try_other (every ~1.5 s) swaps them; link_heard keeps the one that worked.
struct Link {
    bool swapped = false, saved = false;
    uint32_t since = 0;
    int rx() const { return swapped ? LINK_A : LINK_B; }
    int tx() const { return swapped ? LINK_B : LINK_A; }
    void begin(HardwareSerial &s, uint32_t baud, size_t rxbuf)
    {
        Preferences p;
        p.begin("cyds3", true);
        swapped = p.getBool("swap", false);
        p.end();
        s.setRxBufferSize(rxbuf);
        s.begin(baud, SERIAL_8N1, rx(), tx());
        since = millis();
    }
    // nothing heard yet, and a while gone: the other way round
    void try_other(HardwareSerial &s, uint32_t baud)
    {
        if (saved || millis() - since < 1500) return;
        swapped = !swapped;
        s.end();
        s.begin(baud, SERIAL_8N1, rx(), tx());
        since = millis();
    }
    // a whole frame came in: this way round works (kept for next time)
    void heard()
    {
        if (saved) return;
        saved = true;
        Preferences p;
        p.begin("cyds3", false);
        if (p.getBool("swap", false) != swapped) p.putBool("swap", swapped);
        p.end();
    }
};

// ---------------------------------------------------------------- touch: up to two fingers
struct Touch {
    int n = 0;          // fingers down
    int x[2], y[2];     // screen coordinates (the rotation applied)
};
inline Touch read_touch(lgfx::LGFX_Device &d)
{
    Touch t;
    lgfx::touch_point_t tp[2];
    int n = d.getTouch(tp, 2);
    for (int i = 0; i < n && i < 2; i++) {
        t.x[t.n] = tp[i].x < 0 ? 0 : tp[i].x >= W ? W - 1 : tp[i].x;
        t.y[t.n] = tp[i].y < 0 ? 0 : tp[i].y >= H ? H - 1 : tp[i].y;
        t.n++;
    }
    return t;
}

}  // namespace cyds3
