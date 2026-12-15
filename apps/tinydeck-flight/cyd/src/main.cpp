// TinyDeck Flight, the CYD: the view out of the windshield. It renders the world itself from the
// airplane state the Cardputer sends 50 times a second (moving the airplane on smoothly between
// packets), on both of the ESP32's cores, a band of rows at a time, pushed to the panel by DMA
// while the next band renders.
//
// Touch: tap = next view, drag = look around, hold = the Cardputer's menu.
//
// Boards: the classic CYD (ESP32-2432S028), the CYD-C5 (-DCYD_C5) and the CYD-S3 (Hosyond ESP32-S3 2.8" IPS,
// -DCYD_S3: capacitive touch, link on IO43/44 either way round, the panel set up like TinyDeck Home's by
// home/tinydeck-home/boards/cyd_s3_board.h).
#include "tdk_return_cyd.h"
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include "flight.h"
#include "render.h"
#include "camera.h"
#include "cockpit.h"
#if defined(CYD_S3)
#include "cyd_s3_board.h"
#ifndef DISPLAY_HZ
#define DISPLAY_HZ 80000000
#endif
class LGFX : public cyds3::Device {
public:
    LGFX() : cyds3::Device(DISPLAY_HZ) {}
};
static LGFX tft;
static cyds3::Link s3link;   // the link's two pins, whichever way round they are
static uint32_t displayHz = DISPLAY_HZ;
static const char *displayCheckLog80 = "-", *displayCheckLog40 = "-";
static void pickDisplaySpeed() {}   // the maker's panel takes 80 MHz (Home checks it at every start)
#if defined(BENCH)
// the benchmark's prints, from every file (s3_usb_print.h is included into each), go to USB: UART0 is the link
#include <stdarg.h>
#undef printf
extern "C" int usb_printf(const char *f, ...)
{
    char b[256];
    va_list a;
    va_start(a, f);
    int n = vsnprintf(b, sizeof b, f, a);
    va_end(a);
    USBSerial.write((const uint8_t *)b, n < (int)sizeof b ? n : sizeof b - 1);
    return n;
}
#define printf usb_printf
#endif
#elif defined(CYD_C5)
// the CYD-C5 (NiceMCU-C5 2.8" IPS): its board, shared with Home (cyd_c5_board.h)
#include "cyd_c5_board.h"
#include "esp_cpu.h"
#define xthal_get_ccount() esp_cpu_get_cycle_count()
typedef LGFX_C5 LGFX;
static LGFX tft;
static uint32_t displayHz = C5_DISPLAY_HZ;
static const char *displayCheckLog80 = "-", *displayCheckLog40 = "-";
static void pickDisplaySpeed() {}
#else
#ifndef DISPLAY_HZ
#define DISPLAY_HZ 80000000   // tried at start-up and checked by reading back; 40 MHz if it fails
#endif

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
#endif
static Preferences prefs;
namespace F = lgfx::fonts;

// ---------------------------------------------------------------- link
static fl_state_t S;
static uint32_t S_at;            // millis() when S arrived
static bool haveState = false;
static char msgText[80];
static int msgKind;
static uint32_t msgUntil;

static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[32];
    int len = fl_frame(buf, type, p, n);
    Serial.write(buf, len);
}

static void pollLink()
{
    static fl_parser_t ps;
    while (Serial.available()) {
        uint8_t type;
        const uint8_t *p;
        int len;
        uint8_t c = (uint8_t)Serial.read();
        tdk_home_feed(c);
        if (!fl_feed(&ps, c, &type, &p, &len)) continue;
#ifdef CYD_S3
        s3link.heard();
#endif
        if (type == FL_STATE && len >= (int)sizeof(fl_state_t)) {
            memcpy(&S, p, sizeof S);
            S_at = millis();
            haveState = true;
        } else if (type == FL_MSG && len >= 2) {
            msgKind = p[0];
            int n = len - 2 < 79 ? len - 2 : 79;
            memcpy(msgText, p + 2, n);
            msgText[n] = 0;
            msgUntil = millis() + p[1] * 1000;
        }
    }
}

#if defined(CYD_S3)
// capacitive (FT6336): the first finger, in screen coordinates
static bool touchXY(int *x, int *y)
{
    cyds3::Touch t = cyds3::read_touch(tft);
    if (!t.n) return false;
    *x = t.x[0], *y = t.y[0];
    return true;
}
#elif defined(CYD_C5)
static bool touchXY(int *x, int *y) { return c5_touch_read(x, y); }
#else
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
    *x = constrain((int)(cal[0] * px + cal[1] * py + cal[2]), 0, RW - 1);
    *y = constrain((int)(cal[3] * px + cal[4] * py + cal[5]), 0, RH - 1);
    return true;
}

#endif
static void pollTouch()
{
    static bool down = false;
    static int x0, y0, lx;
    static uint32_t t0;
    static bool dragged, held;
    static float look_y = 0, look_p = 0;
    int x, y;
    bool d = touchXY(&x, &y);
    if (d && !down) { x0 = lx = x; y0 = y; t0 = millis(); dragged = held = false; }
    if (d) {
        if (abs(x - x0) > 12 || abs(y - y0) > 12) dragged = true;
        if (dragged) {   // drag to look around (sent as a look offset)
            look_y = constrain((x - x0) / 2.0f, -127.0f, 127.0f);
            look_p = constrain(-(y - y0) / 2.0f, -60.0f, 60.0f);
            int8_t m[2] = {(int8_t)look_y, (int8_t)look_p};
            static uint32_t last;
            if (millis() - last > 40) { last = millis(); send(FL_LOOK, m, 2); }
        } else if (!held && millis() - t0 > 700) {
            held = true;
            uint8_t w = 1;
            send(FL_TAP, &w, 1);   // the menu
        }
    } else if (down) {
        if (dragged) { int8_t m[2] = {0, 0}; send(FL_LOOK, m, 2); }
        else if (!held) { uint8_t w = 0; send(FL_TAP, &w, 1); }
    }
    down = d;
}

// ---------------------------------------------------------------- rendering on both cores
constexpr int BANDW = 32;   // the screen goes out in bands of 32 columns (voxel columns are screen columns)
static uint16_t *bufs[2];
static LGFX_Sprite over;          // draws text into a band buffer
static TaskHandle_t worker, mainTask;
static volatile int jobBX, jobBuf, jobX;   // the band's first column, its buffer, where core 0's part starts
static volatile uint32_t jobUs;           // how long core 0 took on it
// where each band is split between the cores, moved every frame so both finish together
static int split[RW / BANDW];   // columns core 1 takes from the band's left edge
static void balance(int band, uint32_t left, uint32_t right)
{
    int d = (int)right - (int)left;
    int step = (int)(d * 4.0f / (left + right + 1));
    if (step > 2) step = 2;
    if (step < -2) step = -2;
    int v = (split[band] + step * 2) & ~1;   // even: each core's range starts on an even column
    split[band] = v < 4 ? 4 : v > BANDW - 4 ? BANDW - 4 : v;
}

static volatile uint32_t workerUs;   // time core 0 spends rendering (benchmark)
static void workerTask(void *)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        uint32_t t = micros();
        render_band(bufs[jobBuf], jobBX, BANDW, jobX, jobBX + BANDW);
        uint32_t us = micros() - t;
        jobUs = us;
        workerUs += us;
        xTaskNotifyGive(mainTask);
    }
}

static void overlays(uint16_t *buf, int bx, const fl_state_t &s, bool cockpit)
{
    over.setBuffer(buf, BANDW, RH, 16);
    auto txt = [&](int x, int y, const char *t, const lgfx::IFont *f, uint16_t c, lgfx::textdatum_t d) {
        over.setFont(f);
        over.setTextDatum(d);
        over.setTextColor(c);
        over.drawString(t, x - bx, y);
    };
    auto box = [&](int x, int y, int w, int h, int r, uint16_t c) { if (x < bx + BANDW && x + w > bx) over.fillRoundRect(x - bx, y, w, h, r, c); };
    char b[64];
    if (cockpit) {
        // the cockpit itself (compass, instruments) is drawn by the renderer
    } else if (s.flags & FS_HUD) {
        snprintf(b, sizeof b, "%3.0f kt  %5.0f ft  %+.0f fpm  HDG %03.0f", s.ias_kt, s.alt_ft, s.vs_fpm, s.hdg_deg);
        box(0, 0, RW, 14, 0, 0x0000);
        txt(160, 7, b, &F::Font0, 0xFFE0, middle_center);
    }
    if (s.flags & FS_STALL) { box(124, 50, 72, 18, 4, 0xF800); txt(160, 59, "STALL", &F::Font2, 0xFFFF, middle_center); }
    if (msgText[0] && millis() < msgUntil) {
        uint16_t c = msgKind == 1 ? 0x03A0 : msgKind == 2 ? 0xA000 : 0x2124;
        int y = cockpit ? 40 : 30;
        box(20, y, RW - 40, 22, 6, c);
        if (bx < RW - 20 && bx + BANDW > 20) over.drawRoundRect(20 - bx, y, RW - 40, 22, 6, 0xFFFF);
        txt(160, y + 11, msgText, &F::Font2, 0xFFFF, middle_center);
    }
    if (s.flags & FS_CRASHED) {
        box(40, 100, 240, 36, 8, 0xA000);
        txt(160, 112, "CRASHED", &F::FreeSansBold9pt7b, 0xFFFF, middle_center);
        txt(160, 128, "Enter on Core 1 to try again", &F::Font0, 0xFFFF, middle_center);
    } else if (s.flags & FS_PAUSED) {
        box(110, 108, 100, 22, 6, 0x0000);
        txt(160, 119, "PAUSED", &F::Font2, 0xFFFF, middle_center);
    }
}

static void waiting()
{
    tft.fillScreen(0x3C7F);
    tft.fillRect(0, 150, RW, 90, 0x6BA8);
    tft.setTextDatum(middle_center);
    tft.setFont(&F::FreeSansBold12pt7b);
    tft.setTextColor(0xFFFF);
    tft.drawString("microDeck Flight", RW / 2, 90);
    tft.setFont(&F::Font2);
    tft.drawString("Cessna 172  -  waiting for Core 1...", RW / 2, 120);
}


#ifdef BENCH
#include "bench_scenes.h"
void cockpit_profile(const fl_state_t &s);
// The benchmark build: render the fixed test scenes through the real two-core path and print
// where the time goes, over the CYD's own USB at 115200. No Cardputer needed.
static int s_bench_detail = 1;
static void bench()
{
    static BenchScene sc[12];
    int n = bench_scenes(sc);
    for (;;) {
        printf("\n=== TinyDeck Flight CYD benchmark (ms per frame) ===\n");
        printf("detail: %s\n", s_bench_detail == 0 ? "fast" : s_bench_detail == 1 ? "balanced" : "sharp");
        printf("display: %u MHz (80 MHz check %s, 40 MHz check %s)\n", displayHz / 1000000, displayCheckLog80, displayCheckLog40);
        {
            uint32_t c0 = xthal_get_ccount(), t0 = micros();
            delay(100);
            uint32_t c1 = xthal_get_ccount(), t1 = micros();
            printf("CPU %u MHz (setting), measured %.1f MHz, APB %u\n", getCpuFrequencyMhz(), (c1 - c0) / (float)(t1 - t0), getApbFrequency());
            printf("heap free %u, largest block %u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        }
        printf("%-16s %6s %6s %6s %6s %6s  polys\n", "scene", "frame", "setup", "bg", "objs", "cockp");
        for (int i = 0; i < n; i++) {
            ChaseCam cc = {};
            fl_state_t s = sc[i].s;
            Camera cam = make_camera(s, sc[i].view, sc[i].look_yaw, 0, &cc, 1, 1);
            Scene scn = {&s, sc[i].view != VIEW_COCKPIT, sc[i].view == VIEW_COCKPIT, s.hdg_deg, sc[i].weather, sc[i].look_yaw, s_bench_detail};
            const int F = 6;
            render_rebuild_now();
            for (int warm = 0; warm < 6; warm++) {   // let the split settle
                render_begin(cam, scn);
                for (int bx = 0, b = 0; bx < RW; bx += BANDW, b ^= 1) {
                    int bi = bx / BANDW; jobBX = bx; jobBuf = b; jobX = bx + split[bi];
                    xTaskNotifyGive(worker);
                    uint32_t q0 = micros();
                    render_band(bufs[b], bx, BANDW, bx, bx + split[bi]);
                    uint32_t q1 = micros();
                    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                    balance(bi, q1 - q0, jobUs);
                }
            }
            uint32_t setup_us = 0, left_us = 0, wait_us = 0, dma_us = 0, t0 = micros();
            for (int k = 0; k < 3; k++) g_rstat[k] = 0;
            workerUs = 0;
            extern uint32_t g_skyus; g_skyus = 0;
            for (int f = 0; f < F; f++) {
                uint32_t a = micros();
                render_begin(cam, scn);
                setup_us += micros() - a;
                for (int bx = 0, b = 0; bx < RW; bx += BANDW, b ^= 1) {
                    int bi = bx / BANDW;
                    jobBX = bx; jobBuf = b; jobX = bx + split[bi];
                    xTaskNotifyGive(worker);
                    uint32_t q0 = micros();
                    render_band(bufs[b], bx, BANDW, bx, bx + split[bi]);
                    uint32_t q1 = micros();
                    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                    uint32_t q2 = micros();
                    balance(bi, q1 - q0, jobUs);
                    tft.waitDMA();
                    uint32_t q3 = micros();
                    left_us += q1 - q0; wait_us += q2 - q1; dma_us += q3 - q2;
                    tft.pushImageDMA(bx, 0, BANDW, RH, (lgfx::swap565_t *)bufs[b]);
                }
            }
            float fr = (micros() - t0) / 1000.0f / F;
            if (i == 0) printf("after the first frame: heap free %u, largest %u, allocated %d/127\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), render_memory_ok());
            printf("%-16s %6.1f %6.1f %6.1f %6.1f %6.1f  %4d | left %5.1f right %5.1f waitR %5.1f sky %5.1f\n", sc[i].name, fr, setup_us / 1000.0f / F,
                   g_rstat[0] / 1000.0f / F, g_rstat[1] / 1000.0f / F, g_rstat[2] / 1000.0f / F, render_poly_count(), left_us / 1000.0f / F,
                   workerUs / 1000.0f / F, wait_us / 1000.0f / F, g_skyus / 1000.0f / F);
        }
        for (int si : {0, 2, 7, 9}) {
            extern uint32_t g_lvsteps[5], g_lvdraws[5], g_lvus[5];
            for (int k = 0; k < 5; k++) g_lvsteps[k] = g_lvdraws[k] = g_lvus[k] = 0;
            ChaseCam cc = {};
            fl_state_t s = sc[si].s;
            Camera cam = make_camera(s, sc[si].view, 0, 0, &cc, 1, 1);
            Scene scn = {&s, sc[si].view != VIEW_COCKPIT, sc[si].view == VIEW_COCKPIT, s.hdg_deg, sc[si].weather, 0, 1};
            render_rebuild_now();
            render_begin(cam, scn);
            uint32_t t0 = micros();
            for (int bx = 0; bx < RW; bx += BANDW) render_band(bufs[0], bx, BANDW, bx, bx + BANDW);   // one core, whole frame
            printf("per map (%s, one core, whole frame %.1f ms): steps / slices / ms\n", sc[si].name, (micros() - t0) / 1000.0f);
            for (int k = 0; k < 5; k++) printf("  map %d: %6u %6u %6.1f\n", k, (unsigned)g_lvsteps[k], (unsigned)g_lvdraws[k], g_lvus[k] / 1000.0f);
        }
        printf("inner functions:\n");
        render_microbench();
        s_bench_detail = (s_bench_detail + 1) % 3;
        cockpit_profile(sc[1].s);
        delay(1500);
    }
}
#endif

void setup()
{
    setCpuFrequencyMhz(240);
#if defined(CYD_S3)
    // the world's maps in internal RAM while they fit (PSRAM is several times slower for the renderer's
    // reads); anything over 256 KB, or once internal RAM runs out, goes to PSRAM
    heap_caps_malloc_extmem_enable(256 * 1024);
    s3link.begin(Serial, cyds3::LINK_BAUD, 4096);
    USBSerial.setTxTimeoutMs(0);   // nobody listening: don't wait
    USBSerial.begin(115200);
    cyds3::begin(tft, 170);   // the maker's panel set-up, this panel's VCOM, the right way up
#else
    Serial.setRxBufferSize(4096);
    Serial.begin(FL_BAUD);
#endif
#if defined(CYD_S3)
#elif defined(CYD_C5)
    c5_touch_begin();
    tft.init();
    tft.setRotation(C5_ROTATION);
    tft.setBrightness(255);
#else
    pinMode(T_CLK, OUTPUT); pinMode(T_MOSI, OUTPUT); pinMode(T_CS, OUTPUT); pinMode(T_MISO, INPUT); pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    // the touch calibration TinyDeck Groove stored (same CYD), if there is one
    prefs.begin("groove", true);
    calOk = prefs.getBytes("cal", cal, sizeof cal) == sizeof cal;
    prefs.end();
    tft.init();
    tft.setRotation(3);
    tft.setBrightness(160);
#endif
    pickDisplaySpeed();
    for (auto &b : bufs) b = (uint16_t *)heap_caps_malloc(BANDW * RH * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    cockpit_init();
    for (int &v : split) v = BANDW / 2;
    over.setColorDepth(16);
    mainTask = xTaskGetCurrentTaskHandle();
    xTaskCreatePinnedToCore(workerTask, "render2", 10240, nullptr, 5, &worker, 0);   // the CYD-C5's one core: it takes turns
#ifdef BENCH
    tft.startWrite();
#ifndef CYD_S3
    Serial.end();
    Serial.begin(115200);
#endif
    delay(300);
    bench();
#endif
    waiting();
    tft.startWrite();   // held for good from here (the touch controller has its own pins): each frame's
                        // setup then overlaps the previous frame's last transfer
}

void loop()
{
    static uint32_t lastReq = 0, lastFps = 0, frames = 0;
    static ChaseCam cc;
    static uint32_t lastFrame = millis();
    pollLink();
    if (!haveState) {
#ifdef CYD_S3
        s3link.try_other(Serial, cyds3::LINK_BAUD);   // nothing heard yet: maybe the wires are the other way round
#endif
        if (millis() - lastReq > 500) { lastReq = millis(); send(FL_REQ, nullptr, 0); }
        delay(5);
        return;
    }
    pollTouch();
    // the airplane, moved on to now with its velocity
    fl_state_t s = S;
    float dt = (millis() - S_at) / 1000.0f;
    if (dt > 0.1f) dt = 0.1f;
    if (!(s.flags & (FS_PAUSED | FS_CRASHED))) { s.x += s.vx * dt; s.y += s.vy * dt; s.z += s.vz * dt; }
    if (s.flags & FS_CRASHED) s.shake = 0;
    float fdt = (millis() - lastFrame) / 1000.0f;
    lastFrame = millis();
    float zoom = s.reserved[0] ? s.reserved[0] / 50.0f : 1;
    Camera cam = make_camera(s, s.view, s.look_yaw, s.look_pitch, &cc, fdt, s.view == VIEW_COCKPIT ? zoom : 1);
    bool cockpit = s.view == VIEW_COCKPIT && fabsf(s.look_yaw) < 25;
    // reserved[1]: weather in bits 0-1, detail in bits 2-3 (0 from an older Cardputer: balanced)
    int det = (s.reserved[1] >> 2) & 3;
    Scene sc = {&s, s.view != VIEW_COCKPIT, s.view == VIEW_COCKPIT, s.hdg_deg, s.reserved[1] & 3, s.look_yaw, det == 0 ? 1 : det - 1};
    static uint32_t us_begin, us_render, us_join, us_over, us_dma;
    uint32_t t0 = micros();
    render_begin(cam, sc);
    us_begin += micros() - t0;
    for (int bx = 0, k = 0; bx < RW; bx += BANDW, k ^= 1) {
        int bi = bx / BANDW;
        jobBX = bx;
        jobBuf = k;
        jobX = bx + split[bi];
        xTaskNotifyGive(worker);                 // the right half on core 0
        uint32_t t1 = micros();
        render_band(bufs[k], bx, BANDW, bx, bx + split[bi]);   // the left part here, on core 1
        uint32_t t2 = micros();
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        balance(bi, t2 - t1, jobUs);
        uint32_t t3 = micros();
        overlays(bufs[k], bx, s, cockpit);
        uint32_t t4 = micros();
        tft.waitDMA();                           // the previous band is off the buffer we will reuse next
        uint32_t t5 = micros();
        us_render += t2 - t1; us_join += t3 - t2; us_over += t4 - t3; us_dma += t5 - t4;
        tft.pushImageDMA(bx, 0, BANDW, RH, (lgfx::swap565_t *)bufs[k]);
        pollLink();
    }
    frames++;   // (the bus stays ours: the next frame's setup overlaps this frame's last transfer)
    if (millis() - lastFps > 2000 && frames) {   // tell the Cardputer how fast we draw, and where the time goes
        uint8_t m[11];
        m[0] = (uint8_t)(frames * 1000 / (millis() - lastFps));
        uint16_t v[5] = {(uint16_t)(us_begin / frames / 100), (uint16_t)(us_render / frames / 100), (uint16_t)(us_join / frames / 100),
                         (uint16_t)(us_over / frames / 100), (uint16_t)(us_dma / frames / 100)};   // 0.1 ms units
        memcpy(m + 1, v, sizeof v);
        send(FL_FPS, m, sizeof m);
        lastFps = millis();
        frames = 0;
        us_begin = us_render = us_join = us_over = us_dma = 0;
    }
}
