// TinyDeck Aquarium on the Cardputer:
//   core 0   the life (60 times a second), keys, the link to the CYD (30 snapshots a second), sound
//   core 1   the tank's floor on this screen
//
// Keys: F or Enter feed   L lights (follow the clock / day / evening / night)   I what's in the tank
//       Fn + ; . , /  fit the screens (gap and offset)   - = volume   [ ] brightness   G0 2 s: Home
// The CYD: tap near the surface to feed there, tap anywhere else to knock on the glass.
#include "aqua_app.h"
#include "aqua.h"
#include "aqua_scene.h"
#include "aqua_render.h"
#include "aqua_sim.h"
#include "aqua_sound.h"
#include "art_data.h"     // the pixel font (from UMBRA)
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "audio.h"
#include "board.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "nvs.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <sys/time.h>

namespace aqapp {
namespace {

using namespace kbd;
const uart_port_t PORT = UART_NUM_1;

struct Settings { uint32_t version; int16_t gap, off; uint8_t lights, volume, bright, pad; } SET = {1, AQ_DEF_GAP, AQ_DEF_OFF, 0, 6, 80, 0};

void settings_load()
{
    nvs_handle_t h;
    if (nvs_open("aqua", NVS_READONLY, &h) != ESP_OK) return;
    Settings t;
    size_t n = sizeof t;
    if (nvs_get_blob(h, "set", &t, &n) == ESP_OK && n == sizeof t && t.version == 1) SET = t;
    nvs_close(h);
}
void settings_save()
{
    nvs_handle_t h;
    if (nvs_open("aqua", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "set", &SET, sizeof SET);
    nvs_commit(h);
    nvs_close(h);
}

// TinyDeck Home's time zone (its "tdhome"/"prefs" blob: minutes east of UTC at byte 12, DST at 14)
int tz_minutes()
{
    nvs_handle_t h;
    int tz = 0;
    if (nvs_open("tdhome", NVS_READONLY, &h) != ESP_OK) return 0;
    uint8_t b[20];
    size_t n = sizeof b;
    if (nvs_get_blob(h, "prefs", b, &n) == ESP_OK && n == 20) tz = (int16_t)(b[12] | b[13] << 8) + (b[14] ? 60 : 0);
    nvs_close(h);
    return tz;
}

// ---------------------------------------------------------------- shared state
Scene SC;
SemaphoreHandle_t s_scene_mux;
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
aq_state_t s_state;
TaskHandle_t s_render;
volatile bool s_scene_dirty;
char s_toast[48];
volatile uint32_t s_toast_until;
volatile bool s_info;
volatile int s_cyd_fps, s_own_fps, s_own_ms;
volatile uint32_t s_cyd_heard;

void toast(const char *t, int ms = 1800)
{
    snprintf(s_toast, sizeof s_toast, "%s", t);
    s_toast_until = hw::millis() + ms;
}

// ---------------------------------------------------------------- the link
SemaphoreHandle_t s_tx;
void send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[AQ_MAXPAY + 8];
    xSemaphoreTake(s_tx, portMAX_DELAY);
    int len = aq_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}

struct TouchEv { bool down; int x, y; };
QueueHandle_t s_touch;

void rx_task(void *)
{
    aq_parser_t ps = {};
    uint8_t rx[64];
    for (;;) {
        int n = uart_read_bytes(PORT, rx, 1, pdMS_TO_TICKS(30));
        if (n > 0) {
            size_t more = 0;
            uart_get_buffered_data_len(PORT, &more);
            if (more) n += uart_read_bytes(PORT, rx + 1, more < sizeof rx - 1 ? more : sizeof rx - 1, 0);
        }
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!aq_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_cyd_heard = hw::millis();
            if (type == AQ_TOUCH && len >= 5) {
                TouchEv e = {p[0] != 0, p[1] | p[2] << 8, p[3] | p[4] << 8};
                xQueueSend(s_touch, &e, 0);
            } else if (type == AQ_FPS && len >= 1) s_cyd_fps = p[0];
            else if (type == AQ_REQ) { uint8_t b = (uint8_t)(SET.bright * 255 / 100); send(AQ_BRIGHT, &b, 1); }
        }
    }
}

void link_start()
{
    s_tx = xSemaphoreCreateMutex();
    s_touch = xQueueCreate(8, sizeof(TouchEv));
    uart_config_t cfg = {};
    cfg.baud_rate = AQ_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(PORT, 1024, 4096, 0, nullptr, 0);
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    xTaskCreatePinnedToCore(rx_task, "aqrx", 4096, nullptr, 11, nullptr, 0);
}

// ---------------------------------------------------------------- the day
// 0..1 of 24 h, and how bright the tank lights are (on 9:00 - 21:00, 45 min sunrise and sunset)
float s_accel_t;
void daylight(float *day, float *lit)
{
    float d;
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    if (SET.lights == 1) d = 13 / 24.0f;
    else if (SET.lights == 2) d = 20.6f / 24.0f;
    else if (SET.lights == 3) d = 0.5f / 24.0f;
    else if (tv.tv_sec > 1700000000) {
        static int tz = tz_minutes();
        long local = (long)(tv.tv_sec + tz * 60) % 86400;
        d = local / 86400.0f;
    } else d = fmodf(9 / 24.0f + s_accel_t / 1440.0f, 1.0f);   // no clock: a day every 24 minutes
    float h = d * 24;
    float l;
    if (h < 8.25f || h > 21.75f) l = 0;
    else if (h < 9) l = (h - 8.25f) / 0.75f;
    else if (h < 21) l = 1;
    else l = 1 - (h - 21) / 0.75f;
    *day = d;
    *lit = l;
}

// ---------------------------------------------------------------- text on this screen
void text(uint16_t *fb, int W, int H, int x, int y, const char *s, uint16_t col)
{
    for (; *s; s++) {
        int ch = (uint8_t)*s;
        if (ch < FONT_FIRST || ch > FONT_LAST) ch = '?';
        int gw = FONT_W[ch - FONT_FIRST], off = FONT_OFF[ch - FONT_FIRST];
        for (int i = 0; i < gw; i++) {
            uint16_t bits = FONT_COL[off + i];
            for (int j = 0; j < 9; j++) {
                if (!(bits >> j & 1)) continue;
                int px = x + i, py = y + j;
                if ((unsigned)(px + 1) < (unsigned)W && (unsigned)(py + 1) < (unsigned)H) fb[(py + 1) * W + px + 1] = 0;
                if ((unsigned)px < (unsigned)W && (unsigned)py < (unsigned)H) fb[py * W + px] = col;
            }
        }
        x += gw + 1;
    }
}
int text_w(const char *s)
{
    int w = 0;
    for (; *s; s++) { int ch = (uint8_t)*s; if (ch < FONT_FIRST || ch > FONT_LAST) ch = '?'; w += FONT_W[ch - FONT_FIRST] + 1; }
    return w;
}

// ---------------------------------------------------------------- the floor, on this screen
void render_task(void *)
{
    const int W = 240, H = 135;
    uint16_t *panel = (uint16_t *)heap_caps_malloc(W * H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    static AqCache cache;
    static AqFrame fr;
    static aq_state_t st;
    LGFX_Device &d = lcd::dev();
    uint32_t built_for = 0xFFFFFFFF;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        int64_t t_start = esp_timer_get_time();
        portENTER_CRITICAL(&s_mux);
        memcpy(&st, &s_state, sizeof st);
        portEXIT_CRITICAL(&s_mux);
        xSemaphoreTake(s_scene_mux, portMAX_DELAY);
        uint32_t key = (uint32_t)SC.gap << 16 | (uint16_t)SC.off;
        if (key != built_for) {
            AqView v = {W, H, (float)SC.bot_x, (float)SC.bot_y, (float)W / AQ_BOT_W, false};
            aq_cache_build(cache, SC, v);
            built_for = key;
        }
        aq_prepare(fr, cache, SC, st, st.t_ms / 1000.0f);
        for (int y = 0; y < H; y += 27) aq_band(fr, cache, panel + y * W, y, y + 27 > H ? H : y + 27, false);
        xSemaphoreGive(s_scene_mux);
        // words over the water
        char b[64];
        if (st.flags & AF_FIT) {
            snprintf(b, sizeof b, "gap %d.%d mm  offset %d.%d mm", SC.gap / 10, SC.gap % 10, SC.off / 10, SC.off % 10);
            text(panel, W, H, (W - text_w(b)) / 2, 4, b, 0xFFE0);
            text(panel, W, H, 6, 16, "Fn ; . gap   Fn , / offset", 0xC618);
        }
        if (s_info) {
            int hh = (int)(st.daytime / 65536.0f * 24), mm = (int)(st.daytime / 65536.0f * 1440) % 60;
            static const char *const MODE[4] = {"clock", "day", "evening", "night"};
            snprintf(b, sizeof b, "%02d:%02d  lights: %s  food %d", hh, mm, MODE[SET.lights & 3], st.nfood);
            text(panel, W, H, 4, 4, b, 0xFFFF);
            snprintf(b, sizeof b, "CYD %s %d fps   here %d fps %d ms", hw::millis() - s_cyd_heard < 3000 ? "ok" : "not heard,", s_cyd_fps, s_own_fps, s_own_ms);
            text(panel, W, H, 4, 15, b, 0xBDF7);
            text(panel, W, H, 4, 112, "F feed  L lights  Fn+arrows fit", 0xBDF7);
            text(panel, W, H, 4, 123, "tap the CYD: feed / knock", 0xBDF7);
        }
        if (s_toast[0] && (int32_t)(s_toast_until - hw::millis()) > 0) text(panel, W, H, (W - text_w(s_toast)) / 2, 60, s_toast, 0xFFFF);
        for (int i = 0; i < W * H; i++) { uint16_t c = panel[i]; panel[i] = (uint16_t)(c << 8 | c >> 8); }
        d.waitDMA();
        d.pushImageDMA(0, 0, W, H, (const lgfx::swap565_t *)panel);
        static int frames, fcount;
        static uint32_t fat, busy_us;
        if (++frames == 3) esp_ota_mark_app_valid_cancel_rollback();
        fcount++;
        if (hw::millis() - fat >= 2000) {
            s_own_fps = fcount * 1000 / (int)(hw::millis() - fat);
            s_own_ms = fcount ? (int)(busy_us / fcount / 1000) : 0;
            ESP_LOGI("aqua", "Cardputer %d fps (%d ms a frame), CYD %d fps", s_own_fps, s_own_ms, s_cyd_fps);
            fat = hw::millis(); fcount = 0; busy_us = 0;
        }
        busy_us += (uint32_t)(esp_timer_get_time() - t_start);
    }
}

// ---------------------------------------------------------------- the life
void sim_task(void *)
{
    xSemaphoreTake(s_scene_mux, portMAX_DELAY);
    aq_scene_build(SC, 0xA0A7, SET.gap, SET.off);
    aqsim::init(SC);
    xSemaphoreGive(s_scene_mux);
    uint64_t prev = 0;
    int64_t next = esp_timer_get_time();
    const int64_t period = 16667;
    float t = 0;
    uint32_t fit_until = 0;
    int tick = 0;
    float last_bubble_t = 0;
    static aq_state_t st;
    for (;;) {
        next += period;
        int64_t now = esp_timer_get_time();
        if (next - now > 1000) vTaskDelay(pdMS_TO_TICKS((next - now) / 1000));
        if (esp_timer_get_time() - next > 100000) next = esp_timer_get_time();
        const float dt = 1 / 60.0f;
        t += dt;
        s_accel_t += dt;
        tick++;

        kbd::poll();
        uint64_t h = kbd::held();
        uint64_t pr = h & ~prev;
        prev = h;
        auto P = [&](int k) { return (bool)((pr >> k) & 1); };
        bool fn = is_held(h, K_FN);
        if ((P(K_F) || P(K_ENTER) || P(K_SPACE)) && !fn) {
            aqsim::feed(80 + (esp_random() % 420));
            aqsnd::play(aqsnd::PLOP, 0.7f, 0.3f);
            toast("feeding time", 1200);
        }
        if (P(K_L)) {
            SET.lights = (SET.lights + 1) & 3;
            static const char *const M[4] = {"lights follow the clock", "lights: day", "lights: evening", "lights: night"};
            toast(M[SET.lights]);
            aqsnd::play(aqsnd::CLICK);
            settings_save();
        }
        if (P(K_I)) s_info = !s_info;
        if (P(K_MINUS) || P(K_EQUAL)) {
            int v = SET.volume + (P(K_EQUAL) ? 1 : -1);
            SET.volume = (uint8_t)(v < 0 ? 0 : v > 10 ? 10 : v);
            audio::set_volume(SET.volume);
            aqsnd::play(aqsnd::CLICK);
            char b[24];
            snprintf(b, sizeof b, "volume %d", SET.volume);
            toast(b, 900);
            settings_save();
        }
        if (P(K_LBRACKET) || P(K_RBRACKET)) {
            int v = SET.bright + (P(K_RBRACKET) ? 10 : -10);
            SET.bright = (uint8_t)(v < 10 ? 10 : v > 100 ? 100 : v);
            lcd::brightness(SET.bright);
            uint8_t b = (uint8_t)(SET.bright * 255 / 100);
            send(AQ_BRIGHT, &b, 1);
            settings_save();
        }
        if (fn && (P(K_SEMI) || P(K_DOT) || P(K_COMMA) || P(K_SLASH))) {
            if (P(K_SEMI)) SET.gap -= 5;
            if (P(K_DOT)) SET.gap += 5;
            if (P(K_COMMA)) SET.off += 5;
            if (P(K_SLASH)) SET.off -= 5;
            if (SET.gap < 0) SET.gap = 0;
            if (SET.gap > 600) SET.gap = 600;
            if (SET.off < -200) SET.off = -200;
            if (SET.off > 300) SET.off = 300;
            xSemaphoreTake(s_scene_mux, portMAX_DELAY);
            aq_scene_build(SC, 0xA0A7, SET.gap, SET.off);   // the sim keeps pointing at SC
            xSemaphoreGive(s_scene_mux);
            fit_until = hw::millis() + 5000;
            settings_save();
        }
        // the CYD's touch: near the surface feeds there, anywhere else knocks on the glass
        TouchEv e;
        while (xQueueReceive(s_touch, &e, 0) == pdTRUE) {
            if (!e.down) continue;
            float wx = e.x * (float)AQ_TOP_W / 320, wy = e.y * (float)AQ_TOP_H / 240;
            if (wy < 100) { aqsim::feed(wx); aqsnd::play(aqsnd::PLOP, 0.7f, 0.5f); }
            else {
                aqsim::tap(wx, wy);
                aqsnd::play(aqsnd::KNOCK, 0.8f);
                st.ripple = 255; st.tap_x = (int16_t)wx; st.tap_y = (int16_t)wy;
            }
        }
        float day, lit;
        daylight(&day, &lit);
        xSemaphoreTake(s_scene_mux, portMAX_DELAY);
        aqsim::step(dt, lit);
        xSemaphoreGive(s_scene_mux);
        uint32_t ev = aqsim::take_events();
        if (ev & 2) aqsnd::play(aqsnd::GULP, 0.5f);
        if (ev & 1) aqsnd::play(aqsnd::POP, 0.3f);
        // bubbles leaving the stone that the Cardputer shows, in time with the picture
        {
            const float every = 0.17f;
            long a = (long)floorf(last_bubble_t / every), b2 = (long)floorf(t / every);
            for (long k = a + 1; k <= b2 && k <= a + 3; k++) {
                uint32_t hh = aq_hash((uint32_t)k, 77);
                if ((hh & 3) == 0) aqsnd::play(aqsnd::BUBBLE, 0.18f + (hh >> 8 & 15) * 0.01f, (hh >> 12 & 255) / 255.0f);
            }
            last_bubble_t = t;
        }
        aqsnd::level(0.45f + 0.55f * lit);

        // the snapshot
        uint8_t ripple = st.ripple > 6 ? st.ripple - 6 : 0;
        int16_t tx = st.tap_x, ty = st.tap_y;
        memset(&st, 0, AQ_HDR);
        st.t_ms = (uint32_t)(t * 1000);
        st.seed = SC.seed; st.gap = SC.gap; st.off = SC.off;
        st.daytime = (uint16_t)(day * 65535);
        st.light = (uint8_t)(lit * 255);
        st.flags = (hw::millis() < fit_until ? AF_FIT : 0) | (s_info ? AF_INFO : 0);
        st.ripple = ripple; st.tap_x = tx; st.tap_y = ty;
        aqsim::snapshot(st);
        if (tick & 1) {
            static uint8_t pk[AQ_MAXPAY];
            int n = aq_pack(&st, pk);
            send(AQ_STATE, pk, n);
        }
        portENTER_CRITICAL(&s_mux);
        memcpy(&s_state, &st, sizeof st);
        portEXIT_CRITICAL(&s_mux);
        xTaskNotifyGive(s_render);
    }
}

}  // namespace

void run()
{
    ESP_LOGI("aqua", "TinyDeck Aquarium");
    settings_load();
    lcd::brightness(SET.bright);
    audio::set_volume(SET.volume);
    aq_render_init();
    aqsnd::start();
    link_start();
    {
        uint8_t b = (uint8_t)(SET.bright * 255 / 100);
        send(AQ_BRIGHT, &b, 1);
    }
    s_scene_mux = xSemaphoreCreateMutex();
    lcd::dev().startWrite();
    toast("TinyDeck Aquarium", 2500);
    xTaskCreatePinnedToCore(render_task, "aqdraw", 8192, nullptr, 5, &s_render, 1);
    xTaskCreatePinnedToCore(sim_task, "aqlife", 8192, nullptr, 10, nullptr, 0);
}

}  // namespace aqapp
