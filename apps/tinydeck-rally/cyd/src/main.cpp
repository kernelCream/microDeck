// TinyDeck Rally, the CYD: the stage in 3D. The Cardputer drives the car and sends its state 60 times
// a second; this side builds the same stage from its index and draws it around the car, on both of
// the ESP32's cores, a band of rows at a time, pushed to the panel by DMA while the next band renders.
//
// Touch: tap = next camera, hold = pause.
//
// Two boards: the classic CYD (ESP32-2432S028: resistive touch, link on P1) and the CYD-S3 (Hosyond ESP32-S3
// 2.8" IPS, -DCYD_S3: capacitive touch, link on IO43/44 either way round, the panel set up by
// home/tinydeck-home/boards/cyd_s3_board.h like TinyDeck Home).
#include "tdk_return_cyd.h"
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include "rally.h"
#include "stage.h"
#include "render.h"
#include "camera.h"
#ifndef DISPLAY_HZ
#define DISPLAY_HZ 80000000   // tried at start-up and checked by reading back; 40 MHz if it fails
#endif

#ifdef CYD_S3
#include "cyd_s3_board.h"
class LGFX : public cyds3::Device {
public:
    LGFX() : cyds3::Device(DISPLAY_HZ) {}
};
static cyds3::Link s3link;   // the link's two pins, whichever way round they are
#if defined(BENCH)
// the benchmark's prints go to USB (UART0 is the link on this board)
#include <stdarg.h>
static int usb_printf(const char *f, ...)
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
#else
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
#endif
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
namespace F = lgfx::fonts;

// ---------------------------------------------------------------- link
static rl_state_t S;
static uint32_t S_at;            // millis() when S arrived
static bool haveState = false;
static int builtStage = -1, wantStage = -1;
static char bannerText[64];
static int bannerKind;
static uint32_t bannerUntil;
struct NoteShown { int8_t dir; uint8_t grade, flags, dist; };
static NoteShown notes[2];
static int nnotes = 0;

static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[32];
    int len = rl_frame(buf, type, p, n);
    Serial.write(buf, len);
}

static void pollLink()
{
    static rl_parser_t ps;
    while (Serial.available()) {
        uint8_t type;
        const uint8_t *p;
        int len;
        uint8_t c = (uint8_t)Serial.read();
        tdk_home_feed(c);
        if (!rl_feed(&ps, c, &type, &p, &len)) continue;
#ifdef CYD_S3
        s3link.heard();
#endif
        if (type == RL_STATE && len >= (int)sizeof(rl_state_t)) {
            memcpy(&S, p, sizeof S);
            S_at = millis();
            haveState = true;
            wantStage = S.stage;
        } else if (type == RL_BANNER && len >= 2) {
            bannerKind = p[0];
            int n = len - 2 < 63 ? len - 2 : 63;
            memcpy(bannerText, p + 2, n);
            bannerText[n] = 0;
            bannerUntil = millis() + p[1] * 100;
        } else if (type == RL_NOTE && len >= 1) {
            nnotes = p[0] > 2 ? 2 : p[0];
            if (len < 1 + nnotes * 4) nnotes = 0;
            for (int i = 0; i < nnotes; i++) notes[i] = {(int8_t)p[1 + i * 4], p[2 + i * 4], p[3 + i * 4], p[4 + i * 4]};
        } else if (type == RL_STAGE && len >= 1) {
            wantStage = p[0];
        }
    }
}

// ---------------------------------------------------------------- touch
#ifdef CYD_S3
// capacitive (FT6336): the first finger, in screen coordinates
static bool touchXY(int *x, int *y)
{
    cyds3::Touch t = cyds3::read_touch(tft);
    if (!t.n) return false;
    *x = t.x[0], *y = t.y[0];
    return true;
}
#else
// XPT2046 (resistive), the calibration TinyDeck Groove stored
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
    static bool down = false, held = false;
    static uint32_t t0;
    int x, y;
    bool d = touchXY(&x, &y);
    if (d && !down) { t0 = millis(); held = false; }
    if (d && !held && millis() - t0 > 700) { held = true; uint8_t w = 1; send(RL_TAP, &w, 1); }
    if (!d && down && !held) { uint8_t w = 0; send(RL_TAP, &w, 1); }
    down = d;
}

// ---------------------------------------------------------------- the car, from the state
static P3 v3of(const int16_t *v) { return P3(v[0] / 32767.0f, v[1] / 32767.0f, v[2] / 32767.0f); }

// the state moved on to now (velocity, and the rotation by its angular velocity)
static void carview_of(const rl_state_t &s, float dt, CarView *cv)
{
    P3 f = v3of(s.fwd), u = v3of(s.up);
    P3 w(s.angv[0] / 1000.0f, s.angv[1] / 1000.0f, s.angv[2] / 1000.0f);
    if (dt > 0) {
        f = f + pcross(w, f) * dt;
        u = u + pcross(w, u) * dt;
    }
    f = pnorm(f);
    P3 r = pnorm(pcross(u, f));
    u = pcross(f, r);
    cv->pos = P3(s.x + s.vx * dt, s.y + s.vy * dt, s.z + s.vz * dt);
    cv->f = f, cv->u = u, cv->r = r;
    for (int i = 0; i < 4; i++) {
        cv->comp[i] = s.w[i].comp / 1000.0f;
        cv->steer[i] = s.w[i].steer / 100.0f * 0.0174533f;
        cv->spin[i] = s.w[i].spin / 65536.0f * 6.2831853f;
        cv->skid[i] = s.w[i].skid;
        cv->surf[i] = s.w[i].surf;
    }
    cv->brake = s.flags & RS_BRAKE;
    cv->reverse = s.flags & RS_REVERSE;
    cv->damage = s.damage / 255.0f;
}

static void ghostview_of(const rl_state_t &s, CarView *g)
{
    const float d = 0.0174533f / 100;
    float h = s.ghost_hdg * d, p = s.ghost_pitch * d, r = s.ghost_roll * d;
    P3 f(sinf(h) * cosf(p), sinf(p), cosf(h) * cosf(p));
    P3 r0 = pnorm(pcross(P3(0, 1, 0), f));
    P3 u0 = pcross(f, r0);
    g->f = f;
    g->r = r0 * cosf(r) - u0 * sinf(r);
    g->u = pcross(f, g->r);
    g->pos = P3(s.ghost_x, s.ghost_y, s.ghost_z);
    for (int i = 0; i < 4; i++) { g->comp[i] = 0.07f; g->steer[i] = 0; g->spin[i] = 0; g->skid[i] = 0; g->surf[i] = 0; }
    g->brake = g->reverse = false;
    g->damage = 0;
}

// ---------------------------------------------------------------- rendering on both cores
static uint16_t *bufs[2];
static LGFX_Sprite over;
static TaskHandle_t worker, mainTask;
static volatile int jobBY, jobBuf, jobX, jobKind;   // kind 0: a band, 1: part 1 of the frame's setup
static volatile uint32_t jobUs;
constexpr int NBANDS = RH / BANDH;
static int split[NBANDS];   // the column where core 0's part of each band starts
static void balance(int band, uint32_t left, uint32_t right)
{
    int d = (int)right - (int)left;
    int step = (int)(d * 24.0f / (left + right + 1));
    if (step > 8) step = 8;
    if (step < -8) step = -8;
    int v = (split[band] + step * 2) & ~1;
    split[band] = v < 16 ? 16 : v > RW - 16 ? RW - 16 : v;
}

static void workerTask(void *)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        uint32_t t = micros();
        if (jobKind == 1) render_begin_part(1);
        else render_band(bufs[jobBuf], jobBY, jobX, RW);
        jobUs = micros() - t;
        xTaskNotifyGive(mainTask);
    }
}

static const char *grade_word(int g)
{
    static const char *w[] = {"HAIRPIN", "1", "2", "3", "4", "5", "6", ""};
    return w[g < 8 ? g : 7];
}

static void overlays(uint16_t *buf, int by)
{
    over.setBuffer(buf, RW, BANDH, 16);
    auto txt = [&](int x, int y, const char *t, const lgfx::IFont *f, uint16_t c, lgfx::textdatum_t d) {
        over.setFont(f);
        over.setTextDatum(d);
        over.setTextColor(c);
        over.drawString(t, x, y - by);
    };
    auto box = [&](int x, int y, int w, int h, int r, uint16_t c) { if (y < by + BANDH && y + h > by) over.fillRoundRect(x, y - by, w, h, r, c); };
    char b[48];
    // the next pace note, top centre
    if (nnotes > 0 && by < 40 && !(S.flags & RS_MENU)) {
        const NoteShown &n = notes[0];
        uint16_t bg = n.grade <= 2 ? 0xA000 : n.grade <= 4 ? 0x8400 : 0x2945;
        if (n.flags & NF_FINISH) bg = 0x03A0;
        box(110, 4, 100, 30, 6, bg);
        if (n.flags & NF_FINISH) snprintf(b, sizeof b, "FINISH");
        else if (n.dir == 0) snprintf(b, sizeof b, "%s", n.flags & NF_JUMP ? "JUMP" : "CREST");
        else snprintf(b, sizeof b, "%s %s", n.dir < 0 ? "<" : ">", grade_word(n.grade));
        if (n.dir < 0 && n.grade > 0 && n.grade < 7) snprintf(b, sizeof b, "< L%d", n.grade);
        if (n.dir > 0 && n.grade > 0 && n.grade < 7) snprintf(b, sizeof b, "R%d >", n.grade);
        txt(160, 16, b, &F::FreeSansBold12pt7b, 0xFFFF, middle_center);
        b[0] = 0;
        if (n.flags & NF_TIGHTENS) strcat(b, "tightens ");
        if (n.flags & NF_OPENS) strcat(b, "opens ");
        if (n.flags & NF_LONG) strcat(b, "long ");
        if (n.flags & NF_DONTCUT) strcat(b, "don't cut");
        if (b[0]) txt(160, 30, b, &F::Font0, 0xFFE0, middle_center);
    }
    if (bannerText[0] && millis() < bannerUntil) {
        if (bannerKind == 3) {   // the countdown: big
            box(120, 80, 80, 60, 10, 0x0000);
            txt(160, 110, bannerText, &F::FreeSansBold24pt7b, bannerText[0] == 'G' ? 0x07E0 : 0xFFE0, middle_center);
        } else {
            uint16_t c = bannerKind == 1 ? 0x03A0 : bannerKind == 2 ? 0xA000 : 0x2124;
            box(30, 46, RW - 60, 26, 7, c);
            txt(160, 59, bannerText, &F::FreeSansBold9pt7b, 0xFFFF, middle_center);
        }
    }
    if (S.flags & RS_PAUSED) {
        box(110, 108, 100, 24, 6, 0x0000);
        txt(160, 120, "PAUSED", &F::FreeSansBold9pt7b, 0xFFFF, middle_center);
    }
}

static void waiting(const char *line)
{
    tft.fillScreen(0x2104);
    tft.fillRect(0, 150, RW, 90, 0x7A85);
    tft.setTextDatum(middle_center);
    tft.setFont(&F::FreeSansBold12pt7b);
    tft.setTextColor(0xFFFF);
    tft.drawString("microDeck Rally", RW / 2, 90);
    tft.setFont(&F::Font2);
    tft.drawString(line, RW / 2, 120);
}

static void build_stage(int idx)
{
    tft.endWrite();
    char b[48];
    snprintf(b, sizeof b, "building %s...", idx >= 0 && idx < NSTAGES ? STAGES[idx].name : "?");
    waiting(b);
    g_stage.release();
    bool ok = g_stage.build(idx);
    render_stage_changed();
    builtStage = ok ? idx : -1;
    uint8_t m = (uint8_t)idx;
    if (ok) send(RL_READY, &m, 1);
    tft.startWrite();
}

static void frame(const Camera &cam, const CarView *car, const CarView *ghost, float dt, bool overlay)
{
    render_begin_setup(cam, car, ghost, dt);
    jobKind = 1;
    xTaskNotifyGive(worker);
    render_begin_part(0);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    jobKind = 0;
    render_begin_finish();
    for (int bi = 0, k = 0; bi < NBANDS; bi++, k ^= 1) {
        int by = bi * BANDH;
        jobBY = by;
        jobBuf = k;
        jobX = split[bi];
        xTaskNotifyGive(worker);                      // the right part on core 0
        uint32_t t1 = micros();
        render_band(bufs[k], by, 0, split[bi]);       // the left part here, on core 1
        uint32_t t2 = micros();
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        balance(bi, t2 - t1, jobUs);
        if (overlay) overlays(bufs[k], by);
        tft.waitDMA();
        tft.pushImageDMA(0, by, RW, BANDH, (lgfx::swap565_t *)bufs[k]);
        pollLink();
    }
}

#ifdef BENCH
// The benchmark build: a car driven along the first stage's road at 25 m/s, every camera, timings and
// memory printed over USB at 115200. No Cardputer needed.
static void bench()
{
    for (;;) {
        printf("\n=== TinyDeck Rally CYD benchmark ===\n");
        printf("internal free %u; heap free %u, largest block %u, render memory %s\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), render_memory_ok() ? "ok" : "FAILED");
        render_microbench(bufs[0]);
        for (int st : {0, 4}) {
            uint32_t tb = millis();
            g_stage.release();
            bool ok = g_stage.build(st);
            printf("build %s: n %d notes %d grid %dx%d\n", ok ? "OK" : "FAILED", g_stage.n, g_stage.nnotes, g_stage.gw, g_stage.gh);
            render_stage_changed();
            printf("stage %d (%s) built in %u ms; heap free %u largest %u\n", st, STAGES[st].name, (unsigned)(millis() - tb),
                   (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
            for (int cam = 0; cam < CAM_COUNT; cam++) {
                CamState cs;
                float s = 200;
                uint32_t t0 = 0, n = 0, rus[4] = {0, 0, 0, 0};
                for (int f = 0; f < 40; f++) {
                    RoadPt p = g_stage.at(s), q = g_stage.at(s + 2);
                    CarView cv;
                    cv.f = pnorm(P3(q.x - p.x, q.h - p.h, q.z - p.z));
                    cv.r = pnorm(pcross(P3(0, 1, 0), cv.f));
                    cv.u = pcross(cv.f, cv.r);
                    cv.pos = P3(p.x, p.h + 0.72f, p.z);
                    for (int i = 0; i < 4; i++) { cv.comp[i] = 0.07f; cv.steer[i] = 0; cv.spin[i] = f * 0.8f; cv.skid[i] = 120; cv.surf[i] = SF_GRAVEL; }
                    cv.brake = false; cv.reverse = false; cv.damage = 0;
                    Camera c = make_camera(cv, cam, cs, 1 / 30.0f, 0);
                    if (f == 10) { t0 = micros(); n = 0; for (auto &r : rus) r = 0; for (auto &r : g_rband) r = 0; }
                    frame(c, &cv, nullptr, 1 / 30.0f, true);
                    for (int k = 0; k < 4; k++) rus[k] += g_rus[k];
                    n++;
                    s += 25 / 30.0f;
                }
                tft.waitDMA();
                printf("  cam %d: %5.1f ms/frame  (begin: part0 %.1f  part1 %.1f  finish %.1f  - %.1f ms)\n", cam, (micros() - t0) / 1000.0f / n,
                       rus[0] / 1000.0f / n, rus[1] / 1000.0f / n, rus[2] / 1000.0f / n, rus[3] / 1000.0f / n);
                printf("         core 1 (left %d..%d cols): sky %.1f car %.1f road %.1f sprites %.1f terrain %.1f dust %.1f ms\n", 0, split[5], g_rband[0] / 1000.0f / n,
                       g_rband[1] / 1000.0f / n, g_rband[2] / 1000.0f / n, g_rband[3] / 1000.0f / n, g_rband[4] / 1000.0f / n, g_rband[5] / 1000.0f / n);
            }
        }
        delay(2000);
    }
}
#endif

void setup()
{
    setCpuFrequencyMhz(240);
#ifdef CYD_S3
    // the stage's data in internal RAM while it fits (PSRAM is several times slower for the renderer's reads);
    // anything over 256 KB, or once internal RAM runs out, goes to PSRAM
    heap_caps_malloc_extmem_enable(256 * 1024);
    s3link.begin(Serial, cyds3::LINK_BAUD, 4096);
    USBSerial.setTxTimeoutMs(0);   // nobody listening: don't wait
    USBSerial.begin(115200);
    cyds3::begin(tft, 170);   // the maker's panel set-up, this panel's VCOM, the right way up
#else
    Serial.setRxBufferSize(4096);
    Serial.begin(RL_BAUD);
    pinMode(T_CLK, OUTPUT); pinMode(T_MOSI, OUTPUT); pinMode(T_CS, OUTPUT); pinMode(T_MISO, INPUT); pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    prefs.begin("groove", true);   // the touch calibration TinyDeck Groove stored (same CYD), if there is one
    calOk = prefs.getBytes("cal", cal, sizeof cal) == sizeof cal;
    prefs.end();
    tft.init();
    tft.setRotation(3);
    tft.setBrightness(170);
#endif
    pickDisplaySpeed();
    for (auto &b : bufs) b = (uint16_t *)heap_caps_malloc(RW * BANDH * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    stage_noise_init();
    render_init();
    for (int &v : split) v = RW / 2;
    over.setColorDepth(16);
    mainTask = xTaskGetCurrentTaskHandle();
    xTaskCreatePinnedToCore(workerTask, "render2", 8192, nullptr, 5, &worker, 0);
#ifdef BENCH
#ifndef CYD_S3
    Serial.end();
    Serial.begin(115200);
#endif
    delay(300);
    tft.startWrite();
    bench();
#endif
    waiting(render_memory_ok() ? "waiting for Core 1..." : "out of memory!");
    tft.startWrite();
}

void loop()
{
    static uint32_t lastReq = 0, lastFps = 0, frames = 0, lastFrame = millis();
    static CamState cs;
    static int lastCam = -1;
    pollLink();
    if (!haveState) {
#ifdef CYD_S3
        s3link.try_other(Serial, cyds3::LINK_BAUD);   // nothing heard yet: maybe the wires are the other way round
#endif
        if (millis() - lastReq > 500) { lastReq = millis(); send(RL_REQ, nullptr, 0); }
        delay(5);
        return;
    }
    if (wantStage >= 0 && wantStage < NSTAGES && wantStage != builtStage) build_stage(wantStage);
    if (builtStage < 0) { delay(5); return; }
    pollTouch();
    float dt = (millis() - S_at) / 1000.0f;
    if (dt > 0.1f || (S.flags & RS_PAUSED)) dt = dt > 0.1f ? 0.1f : 0;
    CarView cv, gv;
    carview_of(S, dt, &cv);
    bool ghost = S.flags & RS_GHOST;
    if (ghost) ghostview_of(S, &gv);
    float fdt = (millis() - lastFrame) / 1000.0f;
    lastFrame = millis();
    if (S.cam != lastCam) { cs.init = false; lastCam = S.cam; }
    Camera cam = (S.flags & RS_MENU) ? orbit_camera(cv, millis() / 1000.0f)
                                     : make_camera(cv, S.cam % CAM_COUNT, cs, fdt, S.hit / 255.0f + (S.w[0].skid > 200 ? 0.1f : 0));
    frame(cam, &cv, ghost ? &gv : nullptr, (S.flags & RS_PAUSED) ? 0 : fdt, true);
    frames++;
    if (millis() - lastFps > 2000) {
        uint8_t m = (uint8_t)(frames * 1000 / (millis() - lastFps));
        send(RL_FPS, &m, 1);
        lastFps = millis();
        frames = 0;
    }
}
