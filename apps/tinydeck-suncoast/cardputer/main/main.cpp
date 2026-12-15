// SUNCOAST, the Cardputer: an open city across both screens.
//
//   core 0   the game (60 Hz: you, the car's physics at 500 Hz, the traffic, the people, the camera),
//            the keys, the link to the CYD (the state 60 times a second), the map on this screen
//   core 1   the car's sound (TinyDeck Rally's engine)
//   the CYD  draws the city in 3D (../cyd)
//
// Keys: W/A/S/D or ; , . /  move and steer   Space  run / handbrake   F or Enter  get in, get out
//       C  camera   H  horn   G0 held 2 s  back to TinyDeck Home
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "audio.h"
#include "sound.h"
#include "board.h"
#include "tdk_return.h"
#include "game.h"
#include "sim.h"
#include "hud.h"
#include "sc.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <math.h>

namespace game {
Settings S = {70};
volatile bool paused = false;
volatile int phase = PH_PLAY;
}

// ---------------------------------------------------------------- the link to the CYD
static constexpr uart_port_t PORT = UART_NUM_1;
static volatile int s_cyd_fps = -1;
static volatile uint32_t s_heard;
static bool s_up;
static volatile uint8_t s_pad_held, s_pad_pressed;   // the CYD-S3's touch controls
static volatile uint32_t s_pad_at;
static void link_start()
{
    uart_config_t cfg = {};
    uint8_t kind = 0;   // the CYD TinyDeck Home saw up there: a CYD-S3 (2) takes the link at 5 Mbaud
    nvs_handle_t h;
    if (nvs_open("tdk", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "cydkind", &kind); nvs_close(h); }
    cfg.baud_rate = kind == 2 ? SC_BAUD_S3 : SC_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(PORT, 1024, 4096, 0, nullptr, 0) != ESP_OK) return;
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    s_up = true;
}
static void link_send(uint8_t type, const void *p, int n)
{
    if (!s_up) return;
    static uint8_t buf[SC_MAXPAY + 8];
    int len = sc_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
}
static void link_text(int kind, float secs, const char *t)
{
    uint8_t b[66];
    int n = (int)strlen(t);
    if (n > 62) n = 62;
    b[0] = (uint8_t)kind;
    b[1] = (uint8_t)fminf(255, secs * 10);
    memcpy(b + 2, t, n);
    link_send(SC_TEXT, b, n + 2);
}
static void link_poll()
{
    static ScParser ps;
    uint8_t rx[64];
    int n;
    while ((n = uart_read_bytes(PORT, rx, sizeof rx, 0)) > 0)
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!sc_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_heard = hw::millis();
            if (type == SC_FPS && len >= 1) {
                s_cyd_fps = p[0];
                if (len >= 7) { hud::g_cyd_build = p[4]; hud::g_cyd_frame = p[5]; hud::g_cyd_detail = p[6]; hud::g_cyd_tris = p[1] * 32; }
            }
            else if (type == SC_REQ) link_send(SC_HELLO, nullptr, 0);
            else if (type == SC_PAD && len >= 2) { s_pad_held = p[0]; s_pad_pressed = s_pad_pressed | p[1]; s_pad_at = hw::millis(); }
        }
}

// ---------------------------------------------------------------- the keys
static void input_task(void *)
{
    for (;;) {
        kbd::poll();
        vTaskDelay(pdMS_TO_TICKS(4));
    }
}

static uint16_t s_fb[hud::W * hud::H];

static void game_task(void *)
{
    sim::init();
    hud::init();
    TickType_t last = xTaskGetTickCount();
    int64_t prev = esp_timer_get_time();
    int tick = 0;
    const char *last_district = nullptr;
    char last_hint[40] = "";
    static uint8_t pkt[SC_MAXPAY];
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(16));
        int64_t now = esp_timer_get_time();
        float dt = (now - prev) / 1e6f;
        prev = now;
        if (dt > 0.05f) dt = 0.05f;
        // the keys: held ones steer and move, presses do things once
        using namespace kbd;
        sim::Keys k = {};
        Event e;
        while (next_event(&e, 0)) {
            if (e.repeat) continue;
            switch (e.key) {
                case K_F: case K_ENTER: case K_E: k.action = true; break;
                case K_C: k.cam = true; break;
                case K_H: k.horn = true; sound::beep(392, 0.25f, 0.5f); break;
                default: break;
            }
        }
        uint64_t h = held();
        k.fwd = is_held(h, K_W) || is_held(h, K_SEMI);
        k.back = is_held(h, K_S) || is_held(h, K_DOT);
        k.left = is_held(h, K_A) || is_held(h, K_COMMA);
        k.right = is_held(h, K_D) || is_held(h, K_SLASH);
        k.sprint = is_held(h, K_SPACE);
        // and the touch controls on the CYD-S3 (held ones go quiet if the CYD does)
        link_poll();
        if (s_pad_at && hw::millis() - s_pad_at < 150) {
            uint8_t ph = s_pad_held;
            k.fwd |= (ph & PAD_FWD) != 0; k.back |= (ph & PAD_BACK) != 0;
            k.left |= (ph & PAD_LEFT) != 0; k.right |= (ph & PAD_RIGHT) != 0;
            k.sprint |= (ph & PAD_SPRINT) != 0;
        }
        if (uint8_t pp = s_pad_pressed) {
            s_pad_pressed = 0;
            if (pp & PADP_ACTION) k.action = true;
            if (pp & PADP_CAM) k.cam = true;
            if (pp & PADP_HORN) { k.horn = true; sound::beep(392, 0.25f, 0.5f); }
        }
        sim::step(dt, k);
        // to the CYD: the state, and words when they change
        int n = sim::pack(pkt, sizeof pkt);
        link_send(SC_STATE, pkt, n);
        if (sim::W.district != last_district) {
            last_district = sim::W.district;
            if (tick > 30) link_text(0, 3.0f, last_district);
        }
        const char *hint = sim::W.p.in_car ? "" : sim::W.hint;
        if (strcmp(hint, last_hint)) { strncpy(last_hint, hint, sizeof last_hint - 1); link_text(1, 0, hint); }
        if (tick % 120 == 60) link_text(1, 0, last_hint);   // in case the CYD missed it
        // this screen, 20 times a second
        if (tick % 3 == 0) {
            bool linked = s_heard && hw::millis() - s_heard < 3000;
            hud::draw(s_fb, linked ? s_cyd_fps : -1);
            lcd::lock();
            lcd::dev().pushImage(0, 0, hud::W, hud::H, (const lgfx::swap565_t *)s_fb);
            lcd::unlock();
        }
        tick++;
    }
}

extern "C" void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    hw::init();
    lcd::init();
    lcd::brightness(80);
    kbd::init();
    audio::init(32000);
    audio::set_volume(10);
    link_start();
    link_send(SC_HELLO, nullptr, 0);
    tdk_return_start();   // hold G0 for 2 s: back to TinyDeck Home
    sound::start();
    xTaskCreatePinnedToCore(input_task, "input", 4096, nullptr, 15, nullptr, 0);
    xTaskCreatePinnedToCore(game_task, "game", 16384, nullptr, 10, nullptr, 0);
    ESP_LOGI("suncoast", "free RAM %u B", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
}
