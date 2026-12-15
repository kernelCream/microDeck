// TinyDeck Keeper, the CYD side (ESP32-2432S028): the view. The Cardputer runs the game and sends the
// view's state 20 times a second over P1 (2 Mbaud); until one is heard from, a demo runs: the day
// passes, the lamp lights at dusk, the weather turns. Tap the screen: the next view; drag: look around.
// -DCYD_S3, the CYD-S3: the state 40 times a second at 5 Mbaud (the link on IO43/44 either way round),
// capacitive touch, and each frame drawn whole into PSRAM and sent turned, in step with the panel's
// refresh, while the next is drawn (no seam as the view turns).
#include "tdk_return_cyd.h"
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include "keeper.h"
#include "render.h"
#include "camera.h"
extern uint32_t g_skyus;
#ifndef DISPLAY_HZ
#define DISPLAY_HZ 80000000   // tried at start-up and checked by reading back; 40 MHz if it fails
#endif

#ifdef CYD_S3
#include "cyd_s3_board.h"
class LGFX : public cyds3::Device {
public:
    LGFX() : cyds3::Device(DISPLAY_HZ) {}
};
static cyds3::Link s3link;      // the link's two pins, whichever way round they are
static cyds3::Pusher pusher;    // the frames, sent turned and in step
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
static float cal[6];
static bool calOk;
constexpr int T_CLK = 25, T_MOSI = 32, T_MISO = 39, T_CS = 33, T_IRQ = 36;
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
#ifdef CYD_S3
    cyds3::Touch t = cyds3::read_touch(tft);
    if (!t.n) return false;
    *x = t.x[0], *y = t.y[0];
    return true;
#endif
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
    if (!lastDown || millis() - lastDown > 50) return false;
    if (!calOk) { *x = RW / 2; *y = RH / 2; return true; }   // no calibration: still a tap
    *x = constrain((int)(cal[0] * px + cal[1] * py + cal[2]), 0, RW - 1);
    *y = constrain((int)(cal[3] * px + cal[4] * py + cal[5]), 0, RH - 1);
    return true;
}

// ---------------------------------------------------------------- the demo: a day at the lighthouse
static kp_state_t S;
static void demoTick(float dt)
{
    S.t_ms += (uint32_t)(dt * 1000);
    S.hour += dt / 30.0f;   // an hour every 30 seconds
    if (S.hour >= 24) { S.hour -= 24; S.day++; }
    S.lamp = (S.hour > 18.2f || S.hour < 6.3f);
    S.beam = 255;
    S.lens_deg = fmodf(S.lens_deg + dt * 36, 360);   // a turn every 10 s
    // the weather: a slow cycle through fair, cloudy, fog at dawn, the odd shower
    float w = S.t_ms / 1000.0f / 240.0f;   // a phase every 4 minutes
    float c = 0.5f + 0.5f * sinf(w * 1.3f);
    S.cloud = 0.15f + c * 0.6f;
    S.fog = (S.hour > 5 && S.hour < 8.5f) ? (0.6f * (1 - fabsf(S.hour - 6.6f) / 1.9f)) * (0.5f + 0.5f * sinf(w * 0.7f)) : 0;
    if (S.fog < 0) S.fog = 0;
    S.rain = c > 0.9f ? (c - 0.9f) * 6 : 0;
    S.swell = 0.15f + c * 0.4f;
    S.wind_kt = 6 + c * 18;
    // a steamer on the western lane, the day and night through
    S.nships = 1;
    kp_ship_t &sh = S.ships[0];
    sh.kind = KS_STEAMER; sh.speed = 22; sh.lights = 1; sh.hdg = 0;
    sh.x = -1300; sh.z = fmodf(S.t_ms * 0.022f, 14000) - 7000;
}

// ---------------------------------------------------------------- the link
static kp_state_t L;          // the last state from the Cardputer
static uint32_t L_at;         // millis() when it came
static bool linked;
static char msgText[80];
static int msgKind;
static uint32_t msgUntil, msgFrom;

static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[32];
    int len = kp_frame(buf, type, p, n);
    Serial.write(buf, len);
}

static void pollLink()
{
    static kp_parser_t ps;
    while (Serial.available()) {
        uint8_t type;
        const uint8_t *p;
        int len;
        uint8_t c = (uint8_t)Serial.read();
        tdk_home_feed(c);
        if (!kp_feed(&ps, c, &type, &p, &len)) continue;
#ifdef CYD_S3
        s3link.heard();
#endif
        if (type == KP_STATE && len >= (int)sizeof(kp_state_t)) {
            memcpy(&L, p, sizeof L);
            L_at = millis();
            linked = true;
        } else if (type == KP_MSG && len >= 2) {
            msgKind = p[0];
            int n = len - 2 < 79 ? len - 2 : 79;
            memcpy(msgText, p + 2, n);
            msgText[n] = 0;
            msgFrom = millis();
            msgUntil = millis() + p[1] * 1000;
        }
    }
}

// the state for this frame: the last packet moved on to now (clock, lens, ships)
static kp_state_t linkedState()
{
    kp_state_t s = L;
    float dt = (millis() - L_at) / 1000.0f;
    if (dt > 0.25f) dt = 0.25f;
    if (s.flags & KF_PAUSED) return s;
    s.t_ms += (uint32_t)(dt * 1000);
    s.hour = fmodf(s.hour + s.hour_rate * dt, 24);
    s.lens_deg = fmodf(s.lens_deg + s.lens_rate * dt, 360);
    for (int i = 0; i < s.nships && i < KP_MAXSHIPS; i++) {
        float h = s.ships[i].hdg * 0.0174533f;
        s.ships[i].x += sinf(h) * s.ships[i].speed * dt;
        s.ships[i].z += cosf(h) * s.ships[i].speed * dt;
    }
    return s;
}

// ---------------------------------------------------------------- words over the view
constexpr int BANDW = 32;   // the screen goes out in bands of 32 columns
static LGFX_Sprite over;
static void overlays(uint16_t *buf, int bx, const kp_state_t &s)
{
    uint32_t now = millis();
    bool msg = msgText[0] && now < msgUntil;
    bool rest = s.flags & KF_REST, paused = s.flags & KF_PAUSED;
    if (!msg && !rest && !paused) return;
    over.setBuffer(buf, BANDW, RH, 16);
    auto dim = [&](int x, int y, int w, int h, int k) {   // darken a box (k/32), the words go on that
        int a = x - bx, b = a + w;
        if (a < 0) a = 0;
        if (b > BANDW) b = BANDW;
        for (int yy = y; yy < y + h; yy++)
            for (int xx = a; xx < b; xx++) {
                uint16_t v = buf[yy * BANDW + xx];
                v = (uint16_t)(v >> 8 | v << 8);
                int r = (v >> 11) * k >> 5, g = ((v >> 5) & 63) * k >> 5, bb = (v & 31) * k >> 5;
                v = (uint16_t)(r << 11 | g << 5 | bb);
                buf[yy * BANDW + xx] = (uint16_t)(v >> 8 | v << 8);
            }
    };
    if (msg) {
        // a line at the foot of the view, fading in and out
        uint32_t age = now - msgFrom, left = msgUntil - now;
        int k = age < 400 ? (int)age * 14 / 400 : left < 600 ? (int)left * 14 / 600 : 14;
        dim(0, RH - 26, RW, 26, 32 - k);
        over.setFont(&fonts::FreeSerifItalic9pt7b);
        over.setTextDatum(middle_center);
        uint16_t c = msgKind == 1 ? 0xFF9A : msgKind == 2 ? 0xFD08 : 0xEF7D;
        over.setTextColor(c);
        over.drawString(msgText, RW / 2 - bx, RH - 13);
    }
    if (rest || paused) {
        over.setFont(&fonts::Font2);
        over.setTextDatum(top_right);
        over.setTextColor(0xEF7D);
        over.drawString(paused ? "paused" : "resting...", RW - 6 - bx, 5);
    }
}

// ---------------------------------------------------------------- rendering on both cores
static uint16_t *bufs[2];
static TaskHandle_t worker, mainTask;
static volatile int jobBX, jobBuf, jobX;
static volatile uint32_t jobUs;
static int split[RW / BANDW];
static void balance(int band, uint32_t left, uint32_t right)
{
    int d = (int)right - (int)left;
    int step = (int)(d * 4.0f / (left + right + 1));
    if (step > 2) step = 2;
    if (step < -2) step = -2;
    int v = (split[band] + step * 2) & ~1;
    split[band] = v < 4 ? 4 : v > BANDW - 4 ? BANDW - 4 : v;
}
static void workerTask(void *)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        uint32_t t = micros();
        render_band(bufs[jobBuf], jobBX, BANDW, jobX, jobBX + BANDW);
        jobUs = micros() - t;
        xTaskNotifyGive(mainTask);
    }
}

void setup()
{
    setCpuFrequencyMhz(240);
#ifdef CYD_S3
    s3link.begin(Serial, cyds3::LINK_BAUD, 4096);
    cyds3::begin(tft, 170);   // the maker's panel set-up, this panel's VCOM, the right way up
    pickDisplaySpeed();
    cyds3::landscape(tft);
#else
    Serial.setRxBufferSize(2048);
    Serial.begin(KP_BAUD);
    pinMode(T_CLK, OUTPUT); pinMode(T_MOSI, OUTPUT); pinMode(T_CS, OUTPUT); pinMode(T_MISO, INPUT); pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    prefs.begin("groove", true);   // the touch calibration TinyDeck Groove stored (same CYD), if any
    calOk = prefs.getBytes("cal", cal, sizeof cal) == sizeof cal;
    prefs.end();
    tft.init();
    tft.setRotation(3);
    tft.setBrightness(170);
    pickDisplaySpeed();
#endif
    tft.fillScreen(0x0000);
    tft.setTextDatum(middle_center);
    tft.setFont(&fonts::FreeSerifItalic12pt7b);
    tft.setTextColor(0xFE60);
    tft.drawString("The Keeper", RW / 2, RH / 2 - 10);
    tft.setFont(&fonts::Font2);
    tft.setTextColor(0x8C71);
    tft.drawString("lighting the lamp...", RW / 2, RH / 2 + 18);
    for (auto &b : bufs) b = (uint16_t *)heap_caps_malloc(BANDW * RH * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    for (int &v : split) v = BANDW / 2;
    over.setColorDepth(16);
    S.hour = 16.5f; S.view = KV_ISLAND; S.cam_yaw = 300; S.lamp = 0; S.t_ms = 1000;
    demoTick(0);
    Camera cam = kp_camera(S);
    render_rebuild_now();
    render_begin(cam, S);   // the maps, built once
    mainTask = xTaskGetCurrentTaskHandle();
    xTaskCreatePinnedToCore(workerTask, "render2", 10240, nullptr, 5, &worker, 0);
#ifdef CYD_S3
    cyds3::measure_refresh(tft);
    pusher.begin(tft, 0);   // (the bus is the pusher's from here: no startWrite held)
#else
    tft.startWrite();   // held for good (the touch controller has its own pins)
#endif
    Serial.printf("heap free %u, largest %u, maps %d/31\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), render_memory_ok());
}

// touch: a tap is the next view, a drag looks around (the demo moves its own camera; linked, the
// Cardputer is told and moves it)
static void pollTouch(uint32_t now)
{
    static bool down;
    static int downX, lastX, lastY, accX, accY;
    static uint32_t downAt, lastSend;
    int tx, ty;
    if (touchXY(&tx, &ty)) {
        if (!down) { down = true; downX = lastX = tx; lastY = ty; downAt = now; accX = accY = 0; }
        else {
            int dx = tx - lastX, dy = ty - lastY;
            lastX = tx; lastY = ty;
            if (!linked) { S.cam_yaw += dx * 0.4f; S.cam_pitch = constrain(S.cam_pitch - dy * 0.2f, -30.0f, 30.0f); }
            else {
                accX += dx; accY += dy;
                if (now - lastSend > 40 && (accX || accY)) {   // in half degrees
                    lastSend = now;
                    int8_t m[2] = {(int8_t)constrain(accX * 0.8f, -127.0f, 127.0f), (int8_t)constrain(-accY * 0.4f, -127.0f, 127.0f)};
                    send(KP_LOOK, m, 2);
                    accX = accY = 0;
                }
            }
        }
    } else if (down) {
        down = false;
        if (now - downAt < 300 && abs(lastX - downX) < 8) {
            if (linked) { uint8_t w = 0; send(KP_TAP, &w, 1); }
            else {
                S.view = (S.view + 1) % KV_COUNT;
                S.cam_yaw = S.view == KV_GALLERY ? 250 : S.view == KV_SHORE ? 275 : 300;
                S.cam_pitch = S.view == KV_GALLERY ? -8 : S.view == KV_SHORE ? 4 : 0;
            }
        }
    }
}

void loop()
{
    static uint32_t last = millis(), lastFps = millis(), frames = 0, us_begin = 0, us_render = 0, lastReq = 0;
    uint32_t now = millis();
    float dt = (now - last) / 1000.0f;
    last = now;
    if (dt > 0.2f) dt = 0.2f;
    pollLink();
    if (!linked) {
        demoTick(dt);
        if (S.view == KV_ISLAND) S.cam_yaw += dt * 2;   // drift slowly round the island
        if (now - lastReq > 1000) { lastReq = now; send(KP_REQ, nullptr, 0); }
    }
    pollTouch(now);
    if (linked && now - L_at > 3000) { S = linkedState(); S.flags = 0; linked = false; }   // the Cardputer has gone: the demo carries on from here
    kp_state_t s = linked ? linkedState() : S;
    Camera cam = kp_camera(s);
    uint32_t t0 = micros();
    render_begin(cam, s);
    us_begin += micros() - t0;
    for (int bx = 0, k = 0; bx < RW; bx += BANDW, k ^= 1) {
        int bi = bx / BANDW;
        jobBX = bx; jobBuf = k; jobX = bx + split[bi];
        xTaskNotifyGive(worker);
        uint32_t t1 = micros();
        render_band(bufs[k], bx, BANDW, bx, bx + split[bi]);
        uint32_t t2 = micros();
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        balance(bi, t2 - t1, jobUs);
        us_render += t2 - t1;
        overlays(bufs[k], bx, s);
#ifdef CYD_S3
        {   // into the frame being built (PSRAM); it goes whole, below
            uint16_t *f = pusher.back();
            for (int y = 0; y < RH; y++) memcpy(f + y * RW + bx, bufs[k] + y * BANDW, BANDW * 2);
        }
#else
        tft.waitDMA();
        tft.pushImageDMA(bx, 0, BANDW, RH, (lgfx::swap565_t *)bufs[k]);
#endif
        pollLink();
    }
#ifdef CYD_S3
    pusher.submit(0, RH);   // sent turned, in step with the refresh, while the next frame is drawn
    if (!linked) s3link.try_other(Serial, cyds3::LINK_BAUD);
#endif
    frames++;
    if (now - lastFps > 3000) {
        uint8_t m[5];
        m[0] = (uint8_t)(frames * 1000 / (now - lastFps));
        uint16_t a = (uint16_t)(us_begin / frames / 100), b = (uint16_t)(us_render / frames / 100);
        memcpy(m + 1, &a, 2); memcpy(m + 3, &b, 2);
        send(KP_FPS, m, sizeof m);
        if (!linked)
            Serial.printf("\n%.1f fps | setup %.1f ms render %.1f ms (land+sky %.1f [sky %.1f], objects %.1f, effects %.1f) | hour %.1f view %d\n", frames * 1000.0f / (now - lastFps),
                          us_begin / 1000.0f / frames, us_render / 1000.0f / frames, g_rstat[0] / 1000.0f / frames, g_skyus / 1000.0f / frames, g_rstat[1] / 1000.0f / frames,
                          g_rstat[2] / 1000.0f / frames, s.hour, s.view);
        g_rstat[0] = g_rstat[1] = g_rstat[2] = 0;
        g_skyus = 0;
        lastFps = now; frames = 0; us_begin = us_render = 0;
    }
}
