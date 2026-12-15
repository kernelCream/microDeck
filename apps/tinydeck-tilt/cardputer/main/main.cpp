// TILT WORLDS, the Cardputer: the accelerometer, the marble's physics, the sound, the menus and the
// lower board. The CYD draws the upper board from what this side sends.
//
//   core 1  the game, 120 times a second: tilt -> physics -> state for the CYD, sound
//   core 0  this screen (the lower board, menus), the link's receiver, the synthesizer
//
// Keys: ; .  up/down in menus   Enter  choose / pause   ` (Esc)  back   R  restart   C  "level is here"
#include "board.h"
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "imu.h"
#include "sound.h"
#include "tilt.h"
#include "world.h"
#include "phys.h"
#include "render.h"
#include "levels.h"
#include "art.h"
#include "tdk_return.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>

using namespace kbd;
static const char *TAG = "tilt";
static const uart_port_t PORT = UART_NUM_1;
static inline uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

// ================================================================ what is kept
static struct Save {
    uint32_t magic;
    uint16_t best[32];        // tenths of a second (0: not yet)
    uint8_t stars[32];
    uint8_t sens10, vol, bright;
    int8_t xa, xs, ya, ys;    // which accelerometer axis is "right" and "down" on the screen, and its sign
    uint8_t calibrated;
} SAVE;
static const uint32_t MAGIC = 0x544C5702;   // 02: up/down was learned backwards by 01's setup
static void save_load()
{
    memset(&SAVE, 0, sizeof SAVE);
    nvs_handle_t h;
    if (nvs_open("tiltw", NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof SAVE;
        bool ok = nvs_get_blob(h, "save", &SAVE, &n) == ESP_OK && n == sizeof SAVE;
        if (ok && SAVE.magic == 0x544C5701) {   // keep the progress; turn up/down the right way; a bit more response
            SAVE.ys = (int8_t)-SAVE.ys;
            if (SAVE.sens10 == 10) SAVE.sens10 = 12;
            SAVE.magic = MAGIC;
        }
        if (!ok || SAVE.magic != MAGIC) memset(&SAVE, 0, sizeof SAVE);
        nvs_close(h);
    }
    if (SAVE.magic != MAGIC) {
        SAVE.magic = MAGIC;
        SAVE.sens10 = 12; SAVE.vol = 6; SAVE.bright = 80;
        SAVE.xa = 0; SAVE.xs = -1; SAVE.ya = 1; SAVE.ys = 1;
    }
}
static void save_store()
{
    nvs_handle_t h;
    if (nvs_open("tiltw", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "save", &SAVE, sizeof SAVE);
    nvs_commit(h);
    nvs_close(h);
}
static bool unlocked(int i) { return i == 0 || SAVE.stars[i - 1] > 0 || SAVE.stars[i] > 0; }

// ================================================================ the link
static SemaphoreHandle_t s_tx;
static void send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[TL_MAXPAY + 8];
    xSemaphoreTake(s_tx, portMAX_DELAY);
    int len = tl_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}
static volatile bool s_hello;
static volatile uint32_t s_cyd_heard;
static void rx_task(void *)
{
    static tl_parser_t ps;
    uint8_t rx[64];
    for (;;) {
        int n = uart_read_bytes(PORT, rx, sizeof rx, pdMS_TO_TICKS(50));
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!tl_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_cyd_heard = ms();
            if (type == TL_HELLO) s_hello = true;
        }
    }
}
static void link_start()
{
    s_tx = xSemaphoreCreateMutex();
    uart_config_t cfg = {};
    cfg.baud_rate = TL_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(PORT, 1024, 2048, 0, nullptr, 0);
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    xTaskCreatePinnedToCore(rx_task, "tlrx", 3072, nullptr, 11, nullptr, 0);
}

// ================================================================ the game
static World W;
static Phys P;
static Scene SC;                     // this screen's view (the lower board): particles live here
static SemaphoreHandle_t s_mux;      // the game state, between the game and the screen
enum Ui : uint8_t { UI_GAME, UI_SETTINGS, UI_WIZARD };
static uint8_t s_mode = MODE_TITLE, s_ui = UI_GAME;
static int s_level = 0, s_menu = 0, s_sel = 0;
static float s_ready_t;
static int s_wizard_step;
static float s_wiz_n[3], s_wiz_hold;
static bool s_new_best;
static float s_gx, s_gy;             // the tilt, for the bubble

// ---- the tilt: the accelerometer against the way it was held when the level began
static float s_n[3] = {0, 0, 1};     // "level" (unit)
static float s_acc[3];
static void neutral_now() { float l = sqrtf(s_acc[0] * s_acc[0] + s_acc[1] * s_acc[1] + s_acc[2] * s_acc[2]); if (l > 0.3f) for (int k = 0; k < 3; k++) s_n[k] = s_acc[k] / l; }
static float along(int axis)
{
    // the accelerometer's component along one of its axes, made square to "level"
    float e[3] = {0, 0, 0};
    e[axis] = 1;
    float d = e[0] * s_n[0] + e[1] * s_n[1] + e[2] * s_n[2];
    for (int k = 0; k < 3; k++) e[k] -= d * s_n[k];
    float l = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
    if (l < 1e-3f) return 0;
    return (s_acc[0] * e[0] + s_acc[1] * e[1] + s_acc[2] * e[2]) / l;
}
static void tilt(float *gx, float *gy)
{
    float x = SAVE.xs * along(SAVE.xa), y = SAVE.ys * along(SAVE.ya);
    float k = SAVE.sens10 / 10.0f;
    // a gentle lean already rolls it: small tilts count for more (a curve), only the tiniest are ignored
    auto shape = [&](float v) {
        float a = fabsf(v);
        if (a < 0.006f) return 0.0f;
        a = powf(a - 0.006f, 0.72f) * 0.82f * k;
        if (a > 0.8f) a = 0.8f;
        return v > 0 ? a : -a;
    };
    *gx = shape(x);
    *gy = shape(y);
}

// ---- what happens, heard and seen
static void on_event(int kind, int board, float x, float y, int s)
{
    switch (kind) {
        case EV_HIT: sound::hit(s); break;
        case EV_GEM: sound::gem(); break;
        case EV_FALL: sound::fall(); break;
        case EV_GOAL: sound::win(P.stars()); break;
        case EV_PORTAL: sound::portal(); break;
        case EV_BUMP: sound::bump(); break;
        case EV_SWITCH: sound::gate(); break;
        case EV_GOAL_OPEN: sound::goal_open(); break;
    }
    uint8_t m[7] = {(uint8_t)kind, (uint8_t)board, (uint8_t)(int16_t)x, (uint8_t)((int16_t)x >> 8), (uint8_t)(int16_t)y, (uint8_t)((int16_t)y >> 8), (uint8_t)s};
    send(TL_EVENT, m, 7);
    if (board == 1) SC.spawn(kind, board, x, y, s);
}

static void start_level(int i)
{
    s_level = i;
    W.load(i);
    P.reset(&W);
    P.event = on_event;
    s_mode = MODE_READY;
    s_ready_t = 0;
    s_new_best = false;
    SC.npart = 0;
}
static void to_title()
{
    s_mode = MODE_TITLE;
    s_ui = UI_GAME;
    W.load(0);
    P.reset(&W);
    P.event = on_event;
    neutral_now();
}

// ---- keys
static const char *const TITLE_MENU[] = {"Play", "Levels", "Tilt setup", "Settings"};
static void key(const Event &e)
{
    bool esc = e.key == K_GRAVE && !e.fn;
    bool up = e.nav == N_UP, down = e.nav == N_DOWN;
    if (s_ui == UI_WIZARD) {
        if (esc) { s_ui = UI_GAME; return; }
        if (s_wizard_step == 0 && e.key == K_ENTER) { neutral_now(); for (int k = 0; k < 3; k++) s_wiz_n[k] = s_acc[k]; s_wizard_step = 1; s_wiz_hold = 0; sound::click(); }
        return;
    }
    if (s_ui == UI_SETTINGS) {
        if (esc || (e.key == K_ENTER && s_menu == 4)) { s_ui = UI_GAME; save_store(); return; }
        if (up) s_menu = (s_menu + 4) % 5;
        if (down) s_menu = (s_menu + 1) % 5;
        int d = (e.nav == N_RIGHT || e.key == K_ENTER) ? 1 : e.nav == N_LEFT ? -1 : 0;
        if (d) {
            if (s_menu == 0) SAVE.sens10 = (uint8_t)std::max(5, std::min(20, SAVE.sens10 + d));
            if (s_menu == 1) { SAVE.vol = (uint8_t)std::max(0, std::min(10, SAVE.vol + d)); sound::volume(SAVE.vol); }
            if (s_menu == 2) { SAVE.bright = (uint8_t)std::max(10, std::min(100, SAVE.bright + d * 10)); lcd::brightness(SAVE.bright); uint8_t b = (uint8_t)(SAVE.bright * 255 / 100); send(TL_BRIGHT, &b, 1); }
            if (s_menu == 3) { SAVE.xs = -SAVE.xs; SAVE.ys = -SAVE.ys; }   // everything the other way
            sound::click();
        }
        return;
    }
    switch (s_mode) {
        case MODE_TITLE:
            if (up) { s_menu = (s_menu + 3) % 4; sound::click(); }
            if (down) { s_menu = (s_menu + 1) % 4; sound::click(); }
            if (e.key == K_ENTER) {
                sound::click();
                if (s_menu == 0) { int i = 0; while (i + 1 < NLEVELS && SAVE.stars[i]) i++; start_level(i); }
                else if (s_menu == 1) { s_mode = MODE_SELECT; s_sel = 0; while (s_sel + 1 < NLEVELS && SAVE.stars[s_sel]) s_sel++; W.load(s_sel); }
                else if (s_menu == 2) { s_ui = UI_WIZARD; s_wizard_step = 0; }
                else { s_ui = UI_SETTINGS; s_menu = 0; }
            }
            break;
        case MODE_SELECT:
            if (esc) { to_title(); return; }
            if (up || down || e.nav == N_LEFT || e.nav == N_RIGHT) {
                int d = (down || e.nav == N_RIGHT) ? 1 : -1;
                s_sel = (s_sel + d + NLEVELS) % NLEVELS;
                W.load(s_sel);
                sound::click();
            }
            if (e.key == K_ENTER) { if (unlocked(s_sel)) start_level(s_sel); else sound::hit(40); }
            break;
        case MODE_READY:
            if (esc) to_title();
            break;
        case MODE_PLAY:
            if (esc || e.key == K_ENTER) { s_mode = MODE_PAUSE; s_menu = 0; sound::click(); }
            else if (e.key == K_R) start_level(s_level);
            else if (e.key == K_C) neutral_now();
            break;
        case MODE_PAUSE:
            if (e.key == K_ENTER) s_mode = MODE_PLAY;
            if (e.key == K_R) start_level(s_level);
            if (e.key == K_C) { neutral_now(); s_mode = MODE_PLAY; }
            if (esc) to_title();
            break;
        case MODE_WON:
            if (e.key == K_ENTER) start_level(s_level + 1 < NLEVELS ? s_level + 1 : 0);
            if (e.key == K_R) start_level(s_level);
            if (esc) { s_mode = MODE_SELECT; s_sel = s_level; }
            break;
    }
}

// ---- the tilt setup: 0 hold level + Enter, 1 tilt right, 2 back to level, 3 tilt toward you, 4 done
static void wizard_tick(float dt)
{
    float d[3] = {s_acc[0] - s_wiz_n[0], s_acc[1] - s_wiz_n[1], s_acc[2] - s_wiz_n[2]};
    switch (s_wizard_step) {
        case 1: case 3: {
            int a = s_wizard_step == 1 ? (fabsf(d[0]) > fabsf(d[1]) ? 0 : 1) : 1 - SAVE.xa;
            if (fabsf(d[a]) > 0.3f) s_wiz_hold += dt;
            else s_wiz_hold = 0;
            if (s_wiz_hold > 0.25f) {
                if (s_wizard_step == 1) { SAVE.xa = (int8_t)a; SAVE.xs = d[a] > 0 ? 1 : -1; }
                else { SAVE.ya = (int8_t)a; SAVE.ys = d[a] > 0 ? 1 : -1; SAVE.calibrated = 1; save_store(); }
                sound::gem();
                s_wizard_step++;
                s_wiz_hold = 0;
            }
            break;
        }
        case 2:
            if (fabsf(d[0]) + fabsf(d[1]) < 0.12f) s_wiz_hold += dt;
            else s_wiz_hold = 0;
            if (s_wiz_hold > 0.3f) { s_wizard_step = 3; s_wiz_hold = 0; sound::click(); }
            break;
        case 4:
            s_wiz_hold += dt;
            if (s_wiz_hold > 1.5f) { s_ui = UI_GAME; neutral_now(); }
            break;
    }
}

// the game, 120 times a second
static void game_task(void *)
{
    TickType_t last = xTaskGetTickCount();
    uint32_t frame = 0;
    uint8_t seq = 0;
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(8));
        float dt = 1 / 125.0f;
        float a[3];
        if (imu::read(&a[0], &a[1], &a[2])) { s_acc[0] = a[0]; s_acc[1] = a[1]; s_acc[2] = a[2]; }
        xSemaphoreTake(s_mux, portMAX_DELAY);
        Event e;
        while (kbd::next_event(&e, 0)) if (e.key != K_G0) key(e);
        float gx, gy;
        tilt(&gx, &gy);
        s_gx = gx; s_gy = gy;
        if (s_ui == UI_WIZARD) wizard_tick(dt);
        switch (s_mode) {
            case MODE_TITLE:
                if (s_ui == UI_GAME) P.step(dt, gx, gy);
                if (P.st == P_FALL || P.st == P_DONE) {}
                break;
            case MODE_READY: {
                float before = s_ready_t;
                s_ready_t += dt;
                // "level" is how it is held during the countdown
                if (s_ready_t > 0.4f) neutral_now();
                for (int k = 1; k <= 3; k++) if (before < k * 0.6f && s_ready_t >= k * 0.6f) sound::tick(k == 3);
                if (s_ready_t >= 1.8f) s_mode = MODE_PLAY;
                break;
            }
            case MODE_PLAY:
                P.step(dt, gx, gy);
                if (P.st == P_DONE) {
                    s_mode = MODE_WON;
                    int st = P.stars();
                    uint16_t tenths = (uint16_t)std::min(65000.0f, P.t * 10);
                    if (!SAVE.best[s_level] || tenths < SAVE.best[s_level]) { SAVE.best[s_level] = tenths; s_new_best = true; }
                    if (st > SAVE.stars[s_level]) SAVE.stars[s_level] = (uint8_t)st;
                    save_store();
                }
                break;
            default: break;
        }
        sound::roll(P.roll_speed, (int)P.surface, (s_mode == MODE_PLAY || s_mode == MODE_TITLE) && P.st == P_ROLL);
        // the CYD's picture, 60 times a second
        if (++frame % 2 == 0 || s_hello) {
            if (s_hello) { s_hello = false; uint8_t b = (uint8_t)(SAVE.bright * 255 / 100); send(TL_BRIGHT, &b, 1); }
            TlState s = {};
            s.mode = s_mode == MODE_SELECT ? MODE_SELECT : s_mode;
            s.level = (uint8_t)(s_mode == MODE_SELECT ? s_sel : W.idx);
            s.screen = (uint8_t)(P.st == P_TRANSIT ? 2 : P.board);
            s.flags = (uint8_t)((P.goal_open ? 1 : 0) | (P.gates ? 2 : 0) | (P.st != P_TRANSIT && s_mode != MODE_SELECT ? 4 : 0));
            s.x = (int16_t)(P.x * 16); s.y = (int16_t)(P.y * 16);
            s.tx = (int8_t)std::max(-100.0f, std::min(100.0f, gx / 0.35f * 100));
            s.ty = (int8_t)std::max(-100.0f, std::min(100.0f, gy / 0.35f * 100));
            s.fall = (uint8_t)(P.st == P_FALL || P.st == P_GOAL ? std::min(255.0f, P.anim * 255) : P.st == P_DONE ? 255 : 0);
            s.stars = (uint8_t)P.stars();
            s.gems = P.gems;
            s.t_ms = (uint32_t)(P.t * 1000);
            for (int k = 0; k < 4; k++) s.q[k] = (int16_t)(P.q[k] * 16384);
            s.ready_count = (uint8_t)(s_mode == MODE_READY ? std::max(0, 3 - (int)(s_ready_t / 0.6f)) : 0);
            s.seq = seq++;
            SC.s = s;
            send(TL_STATE, &s, sizeof s);
        }
        xSemaphoreGive(s_mux);
        if (frame == 60) esp_ota_mark_app_valid_cancel_rollback();
    }
}

// ================================================================ this screen
static uint16_t *s_fb, *s_out;
static void push()
{
    for (int st = 0; st < 5; st++) {
        const uint16_t *src = s_fb + st * 27 * 240;
        for (int i = 0; i < 27 * 240; i++) s_out[i] = (uint16_t)(src[i] << 8 | src[i] >> 8);
        lcd::push(s_out, st * 27, 27);
    }
}
static void fmt(char *o, int n, uint16_t tenths) { if (!tenths) snprintf(o, n, "--"); else snprintf(o, n, "%d:%02d.%d", tenths / 600, tenths / 10 % 60, tenths % 10); }

static void draw_menu_panel(const char *const *items, int n, int sel, int x, int y, int w)
{
    const int RH = 17;
    ui_dim(s_fb, 240, 135, x, y, w, n * RH + 6, 70);
    for (int i = 0; i < n; i++) {
        int yy = y + 3 + i * RH;
        if (i == sel) ui_fill(s_fb, 240, 135, x + 3, yy, w - 6, RH - 1, THEMES[W.L->theme].c.accent);
        ui_text(s_fb, 240, 135, x + 10, yy + 12, items[i], i == sel ? 0x101010 : 0xF0F0F0, 2);
    }
}

static void display_task(void *)
{
    int64_t prev = esp_timer_get_time();
    for (;;) {
        int64_t now = esp_timer_get_time();
        float dt = (now - prev) / 1e6f;
        prev = now;
        xSemaphoreTake(s_mux, portMAX_DELAY);
        SC.w = &W;
        SC.t += dt;
        SC.step(dt);
        render_board(SC, 1, s_fb, 240, 0, 135, BOT_Y0, false);
        char t[64];
        const ThemeCol &tc = THEMES[W.L->theme].c;
        if (s_ui == UI_WIZARD) {
            ui_dim(s_fb, 240, 135, 0, 0, 240, 135, 50);
            ui_text(s_fb, 240, 135, 10, 20, "Tilt setup", tc.accent, 2, 1);
            static const char *const Q[5] = {"Hold it level, as you'd play. Enter.", "Now tilt it to the RIGHT", "Good. Back to level...", "Now tip the top edge TOWARD you", "Done: tilt is ready"};
            ui_text(s_fb, 240, 135, 10, 44, Q[std::min(s_wizard_step, 4)], 0xFFFFFF, 2);
            if (s_wizard_step == 3) ui_text(s_fb, 240, 135, 10, 62, "(the way you'd pull the marble toward you)", 0xB0B0B0, 0);
            // the accelerometer, live
            snprintf(t, sizeof t, "x %+.2f  y %+.2f  z %+.2f", s_acc[0], s_acc[1], s_acc[2]);
            ui_text(s_fb, 240, 135, 10, 125, t, 0x909090, 0);
        } else if (s_ui == UI_SETTINGS) {
            ui_dim(s_fb, 240, 135, 0, 0, 240, 135, 60);
            ui_text(s_fb, 240, 135, 10, 16, "Settings", tc.accent, 2);
            const char *names[5] = {"Tilt strength", "Volume", "Brightness", "Directions", "Done"};
            for (int i = 0; i < 5; i++) {
                int y = 24 + i * 21;
                if (i == s_menu) ui_fill(s_fb, 240, 135, 6, y, 228, 19, tc.accent);
                uint32_t c = i == s_menu ? 0x101010 : 0xF0F0F0;
                ui_text(s_fb, 240, 135, 12, y + 14, names[i], c, 2);
                if (i == 0) snprintf(t, sizeof t, "%d%%", SAVE.sens10 * 10);
                else if (i == 1) snprintf(t, sizeof t, "%d", SAVE.vol);
                else if (i == 2) snprintf(t, sizeof t, "%d%%", SAVE.bright);
                else if (i == 3) snprintf(t, sizeof t, "%s", SAVE.xs > 0 ? "A" : "B");
                else t[0] = 0;
                ui_text(s_fb, 240, 135, 226 - ui_width(t, 2), y + 14, t, c, 2);
            }
        } else switch (s_mode) {
            case MODE_TITLE:
                ui_text(s_fb, 240, 135, 8, 18, "TILT WORLDS", tc.accent, 2, 2, true);
                draw_menu_panel(TITLE_MENU, 4, s_menu, 130, 28, 104);
                ui_text(s_fb, 240, 135, 8, 128, ms() - s_cyd_heard > 3000 ? "Core 2? (the main board is there)" : "roll it around: it's live", 0xD0D0D0, 0, 1, true);
                break;
            case MODE_SELECT: {
                ui_dim(s_fb, 240, 135, 0, 0, 240, 135, 80);
                int top = std::max(0, std::min(NLEVELS - 6, s_sel - 2));
                for (int r = 0; r < 6 && top + r < NLEVELS; r++) {
                    int i = top + r, y = 4 + r * 21;
                    bool lk = unlocked(i);
                    const ThemeCol &c = THEMES[LEVELS[i].theme].c;
                    if (i == s_sel) ui_fill(s_fb, 240, 135, 2, y, 236, 20, c.accent);
                    uint32_t col = i == s_sel ? 0x101010 : lk ? 0xF0F0F0 : 0x707070;
                    snprintf(t, sizeof t, "%d-%d", i / 4 + 1, i % 4 + 1);
                    ui_text(s_fb, 240, 135, 6, y + 14, t, col, 2);
                    ui_text(s_fb, 240, 135, 34, y + 14, lk ? LEVELS[i].name : "locked", col, 2);
                    for (int k = 0; k < 3; k++) ui_star(s_fb, 240, 135, 160 + k * 12, y + 10, 5, k < SAVE.stars[i]);
                    fmt(t, sizeof t, SAVE.best[i]);
                    ui_text(s_fb, 240, 135, 234 - ui_width(t, 0), y + 14, t, col, 0);
                }
                break;
            }
            case MODE_READY:
                ui_text(s_fb, 240, 135, 8, 16, LEVELS[s_level].name, 0xFFFFFF, 2, 1, true);
                snprintf(t, sizeof t, "3 stars: %ds   2 stars: %ds", LEVELS[s_level].par3, LEVELS[s_level].par2);
                ui_text(s_fb, 240, 135, 8, 128, t, 0xE0E0E0, 0, 1, true);
                break;
            case MODE_PLAY:
                if (P.board == 0 && P.st != P_TRANSIT) {
                    // the marble is up there: a little bubble level here, and the gems
                    int got = 0;
                    for (int i = 0; i < W.ngems; i++) got += (P.gems >> i) & 1;
                    snprintf(t, sizeof t, "%d/%d", got, W.ngems);
                    ui_text(s_fb, 240, 135, 6, 130, t, got == W.ngems ? 0x80FF90 : 0xFFFFFF, 2, 1, true);
                }
                break;
            case MODE_PAUSE: {
                static const char *const PM[] = {"Enter  carry on", "R  start again", "C  level is here", "Esc  menu"};
                ui_dim(s_fb, 240, 135, 0, 0, 240, 135, 90);
                ui_text(s_fb, 240, 135, 10, 20, "PAUSED", 0xFFFFFF, 2, 2, true);
                for (int i = 0; i < 4; i++) ui_text(s_fb, 240, 135, 14, 50 + i * 20, PM[i], 0xE0E0E0, 2);
                break;
            }
            case MODE_WON: {
                ui_dim(s_fb, 240, 135, 0, 0, 240, 135, 90);
                ui_text(s_fb, 240, 135, 10, 26, "CLEAR!", tc.accent, 2, 2, true);
                for (int k = 0; k < 3; k++) ui_star(s_fb, 240, 135, 140 + k * 30, 20, 12, k < P.stars());
                fmt(t, sizeof t, (uint16_t)(P.t * 10));
                ui_text(s_fb, 240, 135, 12, 62, t, 0xFFFFFF, 1, 2);
                if (s_new_best) ui_text(s_fb, 240, 135, 120, 62, "new best!", 0x80FF90, 2);
                if (P.falls) { snprintf(t, sizeof t, "%d fall%s (+%ds)", P.falls, P.falls > 1 ? "s" : "", P.falls * 2); ui_text(s_fb, 240, 135, 12, 84, t, 0xC0C0C0, 0); }
                ui_text(s_fb, 240, 135, 12, 124, "Enter next    R again    Esc levels", 0xE0E0E0, 0);
                break;
            }
        }
        xSemaphoreGive(s_mux);
        push();
        vTaskDelay(pdMS_TO_TICKS(8));
    }
}

static void input_task(void *) { for (;;) { kbd::poll(); vTaskDelay(pdMS_TO_TICKS(5)); } }

extern "C" void app_main()
{
    tdk_return_start();
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    save_load();
    hw::init();
    lcd::init();
    lcd::brightness(SAVE.bright);
    kbd::init();
    imu::init();
    sound::start();
    sound::volume(SAVE.vol);
    link_start();
    s_mux = xSemaphoreCreateMutex();
    s_fb = (uint16_t *)heap_caps_malloc(240 * 135 * 2, MALLOC_CAP_INTERNAL);
    s_out = (uint16_t *)heap_caps_malloc(240 * 27 * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    SC.w = &W;
    to_title();
    if (!SAVE.calibrated && imu::ok()) { s_ui = UI_WIZARD; s_wizard_step = 0; }
    { uint8_t b = (uint8_t)(SAVE.bright * 255 / 100); send(TL_BRIGHT, &b, 1); }
    ESP_LOGI(TAG, "TILT WORLDS: imu %s", imu::ok() ? "ok" : "missing");
    xTaskCreatePinnedToCore(input_task, "input", 3072, nullptr, 9, nullptr, 1);
    xTaskCreatePinnedToCore(game_task, "game", 8192, nullptr, 8, nullptr, 1);
    xTaskCreatePinnedToCore(display_task, "disp", 8192, nullptr, 4, nullptr, 0);
}
