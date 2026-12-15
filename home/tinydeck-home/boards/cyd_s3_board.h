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
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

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

// The landscape rotation with the panel refreshing its own rows in their order: LovyanGFX's MADCTL for
// rotation 3 (0xB8) sets ML, which turns the refresh round; frames sent in the panel's row order (send_turned
// below) need it clear, and turning it back and forth made moving things flicker like the backlight. ML stays
// clear: 0xA8 (rotation 3) or 0x6C (rotation 1). Also forgets LovyanGFX's window after raw writes.
inline void landscape(lgfx::LGFX_Device &d)
{
    d.setRotation(rotation());
    d.startWrite();
    d.writeCommand(0x36);
    d.writeData(flip() ? 0x6C : 0xA8);
    d.endWrite();
}

// the display, as every CYD-S3 program starts it: the maker's panel, this panel's VCOM, the right way up
inline void begin(lgfx::LGFX_Device &d, uint8_t backlight = 180)
{
    d.init();
    landscape(d);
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
    // nothing heard yet, and a while gone: the other way round; after both ways, both again at the classic
    // CYD's 2 Mbaud (a Cardputer half that doesn't know it is talking to a CYD-S3), and so on
    int tries = 0;
    void try_other(HardwareSerial &s, uint32_t baud)
    {
        if (saved || millis() - since < 1500) return;
        swapped = !swapped;
        tries++;
        s.end();
        s.begin((tries & 2) ? 2000000 : baud, SERIAL_8N1, rx(), tx());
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

// ---------------------------------------------------------------- the link's speed
// An app's CYD-S3 half runs its link at 5 Mbaud; its Cardputer half does the same when TinyDeck Home says a
// CYD-S3 is attached (NVS "tdk"/"cydkind" = 2, written as Home starts the app), 2 Mbaud otherwise.
constexpr uint32_t LINK_BAUD = 5000000;

// ---------------------------------------------------------------- frames in step with the refresh
// The panel is portrait: it refreshes its own rows one after another, and each is a column of the landscape
// picture. A frame written row by row in landscape always had the refresh sweeping across it somewhere, so
// anything moving showed a seam, old on one side and new on the other. send_turned writes a frame in the
// panel's own row order (turned, 16 rows a piece, while the next piece is turned), from its first row to its
// last, started when the refresh can't meet it: written faster than the refresh shows rows (a narrow
// change), as the refresh nears the bottom; slower (a whole frame, ~51 us a row against ~38.7), just after
// it has passed the top. Each refresh then shows all of one frame. (TinyDeck Home does the same.)
struct Refresh {
    bool timed = false;
    float line_us = 38.7f;   // the refresh's time on one of the panel's rows
    int lines = 324, us = 12550;
};
inline Refresh &refresh() { static Refresh r; return r; }

// where the refresh is: 45h gives the scan line (high, low; LovyanGFX skips the dummy bit); two reads must agree
inline int scanline(lgfx::LGFX_Device &d)
{
    auto once = [&] {
        uint32_t sl = d.getPanel()->readCommand(0x45, 0, 2);
        return (int)(((sl & 0xFF) << 8 | (sl >> 8 & 0xFF)) & 0x3FF);
    };
    int a = once();
    for (int k = 0; k < 4; k++) {
        int b = once();
        if (b >= a && b - a <= 8) return b;
        a = b;
    }
    return a;
}

inline void measure_refresh(lgfx::LGFX_Device &d)
{
    Refresh &r = refresh();
    int hi = 0, wraps = 0, last = scanline(d);
    int64_t t0 = esp_timer_get_time(), first = 0, at = 0;
    while (wraps < 5 && esp_timer_get_time() - t0 < 200000) {
        int v = scanline(d);
        if (v > hi) hi = v;
        if (v < last - 100) { at = esp_timer_get_time(); if (!wraps) first = at; wraps++; }
        last = v;
    }
    r.timed = wraps >= 3 && hi >= 300 && hi < 400;
    if (r.timed) {
        r.lines = hi + 1;
        r.us = (int)((at - first) / (wraps - 1));
        r.line_us = (float)r.us / r.lines;
    }
}

// rows [ya, yb) of a landscape frame (320 x 240, panel byte order) to the panel, turned and in step
inline void send_turned(lgfx::LGFX_Device &d, const uint16_t *frame, int ya, int yb)
{
    static uint16_t *bounce[2];
    for (auto &b : bounce)
        if (!b) b = (uint16_t *)heap_caps_malloc(16 * H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!bounce[0] || !bounce[1] || ya >= yb) return;
    const int PH = W;               // the panel's rows
    const bool fl = flip();         // landscape rotation 1 (else 3)
    const int w = yb - ya, pxa = fl ? H - yb : ya;   // the rows that changed: the panel's columns
    const Refresh &r = refresh();
    if (r.timed) {   // start where the refresh can't meet the write
        float row_us = w * 16.0f / 80.0f + 4.5f, L = r.line_us;
        int N = r.lines, lo, hi;
        if (row_us < L) { lo = (int)(N * (1 - row_us / L)) + 8; if (lo > N - 4) lo = N - 4; hi = N; }
        else { lo = 2; hi = (int)(N - (PH - 1) * (row_us / L - 1)) - 20; if (hi < 12) hi = 12; }
        int64_t t0 = esp_timer_get_time();
        int s = scanline(d);
        while ((s < lo || s >= hi) && esp_timer_get_time() - t0 < r.us + 2000) s = scanline(d);
    }
    // the panel's own addressing (MADCTL 0x08, BGR) by its commands alone: LovyanGFX's rotation stays as it is,
    // so a touch read meanwhile is mapped as always
    lgfx::IBus *bus = ((lgfx::Panel_Device *)d.getPanel())->getBus();
    d.startWrite();
    d.writeCommand(0x36);
    d.writeData(0x08);
    for (int py = 0, k = 0; py < PH; k ^= 1) {
        int rows = PH - py < 16 ? PH - py : 16;
        uint16_t *b = bounce[k];   // (the other piece is still on its way)
        for (int rr = 0; rr < rows; rr++) {
            uint16_t *dst = b + rr * w;
            int y = py + rr;
            if (!fl) {   // the panel's (px, y) is the picture's (W - 1 - y, px)
                const uint16_t *src = frame + (W - 1 - y) + pxa * W;
                for (int c = 0; c < w; c++, src += W) dst[c] = *src;
            } else {     // the panel's (px, y) is the picture's (y, H - 1 - px)
                const uint16_t *src = frame + y + (H - 1 - pxa) * W;
                for (int c = 0; c < w; c++, src -= W) dst[c] = *src;
            }
        }
        d.waitDMA();
        d.writeCommand(0x2A);
        d.writeData16(pxa);
        d.writeData16(pxa + w - 1);
        d.writeCommand(0x2B);
        d.writeData16(py);
        d.writeData16(py + rows - 1);
        d.writeCommand(0x2C);
        bus->writeBytes((const uint8_t *)b, (uint32_t)w * rows * 2, true, true);
        py += rows;
    }
    d.waitDMA();
    d.endWrite();
    landscape(d);
}

// Two landscape frames in PSRAM for an app that draws continuously (a game, a 3D view): draw into back(),
// submit() hands it to a task that sends it turned and in step (above) while the next is drawn, and returns
// the other frame once that one has gone. The frames are kept whole: what wasn't drawn again stays as it was.
class Pusher {
public:
    bool begin(lgfx::LGFX_Device &d, int core = 0)
    {
        dev_ = &d;
        for (auto &f : f_) {
            f = (uint16_t *)heap_caps_malloc(W * H * 2, MALLOC_CAP_SPIRAM);
            if (!f) return false;
            memset(f, 0, W * H * 2);
        }
        free_ = xSemaphoreCreateBinary();
        xSemaphoreGive(free_);
        q_ = xQueueCreate(1, sizeof(Job));
        xTaskCreatePinnedToCore(task, "push", 4096, this, 5, nullptr, core);
        return true;
    }
    uint16_t *back() { return f_[back_]; }
    // rows [ya, yb) of back() changed: off they go; back() is the other frame (a copy of this one) on return
    void submit(int ya = 0, int yb = H)
    {
        xSemaphoreTake(free_, portMAX_DELAY);   // the frame before has gone
        Job j = {f_[back_], ya, yb};
        xQueueSend(q_, &j, portMAX_DELAY);
        // the next frame starts from this one (what isn't drawn again stays): copy the rows that changed
        int nb = back_ ^ 1;
        memcpy(f_[nb] + ya * W, f_[back_] + ya * W, (size_t)(yb - ya) * W * 2);
        back_ = nb;
    }
    void idle() { xSemaphoreTake(free_, portMAX_DELAY); xSemaphoreGive(free_); }   // nothing on its way
    uint32_t last_us() const { return last_us_; }

private:
    struct Job { const uint16_t *f; int ya, yb; };
    static void task(void *arg)
    {
        Pusher &p = *(Pusher *)arg;
        Job j;
        for (;;) {
            xQueueReceive(p.q_, &j, portMAX_DELAY);
            int64_t t0 = esp_timer_get_time();
            send_turned(*p.dev_, j.f, j.ya, j.yb);
            p.last_us_ = (uint32_t)(esp_timer_get_time() - t0);
            xSemaphoreGive(p.free_);
        }
    }
    lgfx::LGFX_Device *dev_ = nullptr;
    uint16_t *f_[2] = {};
    int back_ = 0;
    SemaphoreHandle_t free_ = nullptr;
    QueueHandle_t q_ = nullptr;
    volatile uint32_t last_us_ = 0;
};

}  // namespace cyds3
