// CLUMP, the Cardputer: the keys, the clump's physics, the sound and music, the menus, and this
// screen (a radar of what's around, the size, the clock, what you just rolled up). The CYD draws the
// world in 3D from what this side sends it 60 times a second.
//
//   core 1  the game, 120 times a second: keys -> physics (two 1/240 s steps) -> the CYD's frame
//   core 0  this screen, the link's receiver, the synthesizer
//
// Keys: W/S or ;/.  push, pull     A/D or ,//  turn     Q/E  roll sideways     X  quick turn
//       Space (hold) wind up a dash, let go to fly       Enter  pause         ` (Esc)  back
#include "board.h"
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "sound.h"
#include "clump.h"
#include "world.h"
#include "sim.h"
#include "ui.h"
#ifndef HOST_PREVIEW
#include "tdk_return.h"
#endif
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
static const char *TAG = "clump";
static const uart_port_t PORT = UART_NUM_1;
static inline uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

// ================================================================ what is kept
static struct Save {
    uint32_t magic;
    float best[NLEVELS];
    uint8_t stars[NLEVELS];
    uint16_t album[N_TYPES];
    uint8_t vol, mus, bright, stats, seen_help;
} SAVE;
static const uint32_t MAGIC = 0x434C4D01;
static void save_load()
{
    memset(&SAVE, 0, sizeof SAVE);
    nvs_handle_t h;
    if (nvs_open("clump", NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof SAVE;
        if (nvs_get_blob(h, "save", &SAVE, &n) != ESP_OK || n != sizeof SAVE || SAVE.magic != MAGIC) memset(&SAVE, 0, sizeof SAVE);
        nvs_close(h);
    }
    if (SAVE.magic != MAGIC) { SAVE.magic = MAGIC; SAVE.vol = 6; SAVE.mus = 6; SAVE.bright = 80; }
}
static void save_store()
{
    nvs_handle_t h;
    if (nvs_open("clump", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "save", &SAVE, sizeof SAVE);
    nvs_commit(h);
    nvs_close(h);
}
static bool unlocked(int i) { return i == 0 || SAVE.stars[i - 1] > 0; }
static int kinds_found() { int n = 0; for (int t = 0; t < N_TYPES; t++) n += SAVE.album[t] ? 1 : 0; return n; }

// ================================================================ the link
static SemaphoreHandle_t s_tx;
static void send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[CL_MAXPAY + 8];
    xSemaphoreTake(s_tx, portMAX_DELAY);
    int len = cl_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}
static volatile bool s_hello;
static volatile uint32_t s_cyd_heard;
static volatile uint8_t s_cyd_fps, s_cyd_tris;
static volatile uint16_t s_cyd_heap;
static volatile uint8_t s_cyd_dbg[10];
static volatile bool s_cyd_dbg_got;
static void rx_task(void *)
{
    static cl_parser_t ps;
    uint8_t rx[64];
    for (;;) {
        int n = uart_read_bytes(PORT, rx, sizeof rx, pdMS_TO_TICKS(50));
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!cl_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_cyd_heard = ms();
            if (type == CL_HELLO) s_hello = true;
            if (type == CL_FPS && len >= 4) { s_cyd_fps = p[0]; s_cyd_tris = p[1]; s_cyd_heap = (uint16_t)(p[2] | p[3] << 8); }
            if (type == CL_DEBUG && len >= 10) { for (int k = 0; k < 10; k++) s_cyd_dbg[k] = p[k]; s_cyd_dbg_got = true; }
        }
    }
}
static void link_start()
{
    s_tx = xSemaphoreCreateMutex();
    uart_config_t cfg = {};
    cfg.baud_rate = CL_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(PORT, 1024, 4096, 0, nullptr, 0);
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    xTaskCreatePinnedToCore(rx_task, "clrx", 3072, nullptr, 11, nullptr, 0);
}

// ================================================================ the game
static World W;
static Sim S;
static SemaphoreHandle_t s_mux;
enum Screen : uint8_t { SC_TITLE, SC_SELECT, SC_INTRO, SC_PLAY, SC_PAUSE, SC_RESULT, SC_ALBUM, SC_SETTINGS, SC_HELP };
static uint8_t s_scr = SC_TITLE;
static int s_level = 0, s_menu = 0, s_sel = 0, s_album = 0, s_help = 0;
static uint8_t s_run = 1;
static float s_intro, s_end_t;
static bool s_new_best, s_timeup;
static int s_result_stars, s_new_kinds;
static char s_last[40];
static bool s_last_new;
static float s_last_t;
static int s_lost_t;
static int s_hurry_sec = 99;

// what happened in the world: sound, and a word on this screen
static void on_event(const ClEvent &e, void *)
{
    switch (e.kind) {
        case EV_PICK: {
            int type = W.obj[e.id].type;
            snprintf(s_last, sizeof s_last, "%s", TYPES[type].name);
            s_last_new = false;
            s_last_t = 2.5f;
            static uint32_t last_ms;
            static int combo;
            uint32_t now = ms();
            combo = now - last_ms < 600 ? std::min(combo + 1, 12) : 0;
            last_ms = now;
            sound::pick(e.k * (1 - combo * 0.06f), false);
            if (SAVE.album[type] < 65535) SAVE.album[type]++;
            break;
        }
        case EV_NEWKIND: s_last_new = true; s_new_kinds++; sound::pick(0.2f, true); break;
        case EV_BUMP: sound::bump(e.k); break;
        case EV_CRASH: sound::crash((int)e.k); s_lost_t = 60; break;
        case EV_GOAL: sound::goal(); break;
        case EV_GROW: sound::grow(); break;
        case EV_DASH: sound::dash(); break;
    }
}

static void to_title()
{
    s_scr = SC_TITLE;
    s_menu = 0;
    sound::music(4);
}
static void start_level(int i)
{
    s_level = i;
    S.on_event = on_event;
    S.load(&W, i);
    s_run = (uint8_t)(s_run + 1 ? s_run + 1 : 1);
    s_scr = SC_INTRO;
    s_intro = 0;
    s_new_best = s_timeup = false;
    s_new_kinds = 0;
    s_last[0] = 0;
    s_last_t = 0;
    s_hurry_sec = 99;
    sound::music(-1);
}
static void finish()
{
    s_scr = SC_RESULT;
    s_result_stars = S.stars();
    s_new_best = S.D() > SAVE.best[s_level];
    if (s_new_best) SAVE.best[s_level] = S.D();
    if (s_result_stars > SAVE.stars[s_level]) SAVE.stars[s_level] = (uint8_t)s_result_stars;
    save_store();
    sound::music(-1);
    sound::fanfare(s_result_stars);
}

// ---- keys (menus); the clump itself reads the held keys
static const char *const TITLE_MENU[] = {"Play", "Places", "Album", "How to play", "Settings"};
static const char *const PAUSE_MENU[] = {"Carry on", "Start again", "Give up"};
static void key(const Event &e)
{
    bool esc = e.key == K_GRAVE && !e.fn;
    bool up = e.nav == N_UP, down = e.nav == N_DOWN;
    bool ok = e.key == K_ENTER;
    switch (s_scr) {
        case SC_TITLE:
            if (up) { s_menu = (s_menu + 4) % 5; sound::click(); }
            if (down) { s_menu = (s_menu + 1) % 5; sound::click(); }
            if (ok) {
                sound::click();
                if (s_menu == 0) {
                    if (!SAVE.seen_help) { s_scr = SC_HELP; s_help = 0; break; }
                    int i = 0;
                    while (i + 1 < NLEVELS && SAVE.stars[i]) i++;
                    start_level(i);
                } else if (s_menu == 1) { s_scr = SC_SELECT; s_sel = 0; while (s_sel + 1 < NLEVELS && SAVE.stars[s_sel]) s_sel++; }
                else if (s_menu == 2) { s_scr = SC_ALBUM; }
                else if (s_menu == 3) { s_scr = SC_HELP; s_help = 0; }
                else { s_scr = SC_SETTINGS; s_menu = 0; }
            }
            break;
        case SC_SELECT:
            if (esc) { to_title(); s_menu = 1; break; }
            if (up || e.nav == N_LEFT) { s_sel = (s_sel + NLEVELS - 1) % NLEVELS; sound::click(); }
            if (down || e.nav == N_RIGHT) { s_sel = (s_sel + 1) % NLEVELS; sound::click(); }
            if (ok) { if (unlocked(s_sel)) start_level(s_sel); else sound::nope(); }
            break;
        case SC_INTRO:
            if (esc) to_title();
            break;
        case SC_PLAY:
            if (ok || esc) { s_scr = SC_PAUSE; s_menu = 0; sound::click(); sound::roll(0, 1, false); sound::charge(0); }
            break;
        case SC_PAUSE:
            if (up) { s_menu = (s_menu + 2) % 3; sound::click(); }
            if (down) { s_menu = (s_menu + 1) % 3; sound::click(); }
            if (esc) { s_scr = SC_PLAY; break; }
            if (ok) {
                sound::click();
                if (s_menu == 0) s_scr = SC_PLAY;
                else if (s_menu == 1) start_level(s_level);
                else { save_store(); s_scr = SC_SELECT; s_sel = s_level; sound::music(4); }
            }
            break;
        case SC_RESULT:
            if (s_end_t < 1.2f) break;
            if (ok) {
                sound::click();
                if (s_result_stars > 0 && s_level + 1 < NLEVELS) start_level(s_level + 1);
                else start_level(s_level);
            }
            if (e.key == K_R) start_level(s_level);
            if (esc) { s_scr = SC_SELECT; s_sel = s_level; sound::music(4); }
            break;
        case SC_ALBUM:
            if (esc) { to_title(); s_menu = 2; break; }
            if (up) s_album = (s_album + N_TYPES - 1) % N_TYPES;
            if (down) s_album = (s_album + 1) % N_TYPES;
            if (e.nav == N_LEFT) s_album = std::max(0, s_album - 6);
            if (e.nav == N_RIGHT) s_album = std::min(N_TYPES - 1, s_album + 6);
            if (up || down || e.nav == N_LEFT || e.nav == N_RIGHT) sound::click();
            break;
        case SC_HELP:
            if (esc) { to_title(); s_menu = 3; break; }
            if (ok || e.nav == N_RIGHT || down) {
                sound::click();
                if (++s_help >= 4) {
                    bool first = !SAVE.seen_help;
                    SAVE.seen_help = 1;
                    save_store();
                    if (first) start_level(0);
                    else { to_title(); s_menu = 3; }
                }
            }
            if ((e.nav == N_LEFT || up) && s_help > 0) { s_help--; sound::click(); }
            break;
        case SC_SETTINGS: {
            if (esc || (ok && s_menu == 4)) { save_store(); to_title(); s_menu = 4; break; }
            if (up) s_menu = (s_menu + 4) % 5;
            if (down) s_menu = (s_menu + 1) % 5;
            int d = (e.nav == N_RIGHT || ok) ? 1 : e.nav == N_LEFT ? -1 : 0;
            if (d) {
                if (s_menu == 0) { SAVE.vol = (uint8_t)std::max(0, std::min(10, SAVE.vol + d)); sound::volume(SAVE.vol); }
                if (s_menu == 1) { SAVE.mus = (uint8_t)std::max(0, std::min(10, SAVE.mus + d)); sound::music_level(SAVE.mus); }
                if (s_menu == 2) { SAVE.bright = (uint8_t)std::max(10, std::min(100, SAVE.bright + d * 10)); lcd::brightness(SAVE.bright); uint8_t b = (uint8_t)(SAVE.bright * 255 / 100); send(CL_BRIGHT, &b, 1); }
                if (s_menu == 3) SAVE.stats ^= 1;
                sound::click();
            }
            break;
        }
    }
}

// the game, 120 times a second
static void game_task(void *)
{
    TickType_t last = xTaskGetTickCount();
    uint32_t frame = 0;
    static uint8_t buf[CL_MAXPAY];
    bool x_was = false;
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(8));
        const float dt = 1 / 120.0f;
        xSemaphoreTake(s_mux, portMAX_DELAY);
        Event e;
        while (kbd::next_event(&e, 0)) if (e.key != K_G0) key(e);
        uint64_t h = kbd::held();
        auto down = [&](int k) { return is_held(h, k); };
        Input in{};
        in.fwd = (float)((down(K_W) || down(K_SEMI) ? 1 : 0) - (down(K_S) || down(K_DOT) ? 1 : 0));
        in.turn = (float)((down(K_A) || down(K_COMMA) ? 1 : 0) - (down(K_D) || down(K_SLASH) ? 1 : 0));
        in.side = (float)((down(K_E) ? 1 : 0) - (down(K_Q) ? 1 : 0));
        in.dash = down(K_SPACE);
        bool x = down(K_X);
        in.quick = x && !x_was;
        x_was = x;
        if (s_last_t > 0) s_last_t -= dt;
        if (s_lost_t > 0) s_lost_t--;
        switch (s_scr) {
            case SC_INTRO: {
                float before = s_intro;
                s_intro += dt;
                for (int k = 0; k < 3; k++) if (before < k * 0.8f + 0.3f && s_intro >= k * 0.8f + 0.3f) sound::tick(false);
                if (before < 2.7f && s_intro >= 2.7f) { sound::tick(true); s_scr = SC_PLAY; sound::music(s_level); }
                S.in = Input{};
                break;
            }
            case SC_PLAY: {
                S.in = in;
                S.step(dt * 0.5f);
                S.in.quick = false;
                S.step(dt * 0.5f);
                S.left -= dt;
                int secs = (int)ceilf(S.left);
                if (secs <= 10 && secs >= 1 && secs < s_hurry_sec) { s_hurry_sec = secs; sound::hurry(); }
                if (S.left <= 0 && !s_timeup) {
                    s_timeup = true;
                    S.left = 0;
                    S.note(EV_TIME, 0);
                    sound::time_up();
                    sound::music(-1);
                    s_end_t = 0;
                }
                if (s_timeup) {
                    s_end_t += dt;
                    if (s_end_t > 2.2f) { finish(); s_end_t = 0; }
                }
                float vmax = S.top_speed();
                sound::roll(sqrtf(S.v.x * S.v.x + S.v.z * S.v.z) / vmax, S.D(), S.grounded);
                sound::charge(S.in.dash ? S.charge : 0);
                break;
            }
            case SC_RESULT: s_end_t += dt; sound::roll(0, 1, false); break;
            default: sound::roll(0, 1, false); sound::charge(0); break;
        }
        // the CYD's picture, 60 times a second
        if (++frame % 2 == 0 || s_hello) {
            if (s_hello) { s_hello = false; uint8_t b = (uint8_t)(SAVE.bright * 255 / 100); send(CL_BRIGHT, &b, 1); }
            int n;
            bool game = s_scr == SC_INTRO || s_scr == SC_PLAY || s_scr == SC_PAUSE || s_scr == SC_RESULT;
            if (game) {
                uint8_t mode = s_scr == SC_INTRO ? M_INTRO : s_scr == SC_PLAY ? M_PLAY : s_scr == SC_PAUSE ? M_PAUSE : M_RESULT;
                n = S.pack(buf, CL_MAXPAY, mode, (uint8_t)s_level, s_run);
                ClState *cs = (ClState *)buf;
                cs->intro = (uint8_t)(s_intro < 0.3f ? 3 : s_intro < 1.1f ? 3 : s_intro < 1.9f ? 2 : s_intro < 2.7f ? 1 : 0);
                cs->result_new = s_new_best;
                cs->stars = (uint8_t)(s_scr == SC_RESULT ? s_result_stars : S.stars());
            } else {
                ClState cs;
                memset(&cs, 0, sizeof cs);
                cs.mode = s_scr == SC_SELECT ? M_SELECT : s_scr == SC_ALBUM ? M_ALBUM : M_TITLE;
                cs.level = (uint8_t)(s_scr == SC_SELECT ? s_sel : 0);
                cs.run = 0;
                if (s_scr == SC_ALBUM) cs.last_pick = (uint16_t)(SAVE.album[s_album] ? s_album + 1 : 0);
                memcpy(buf, &cs, sizeof cs);
                n = sizeof cs;
            }
            send(CL_STATE, buf, n);
        }
        xSemaphoreGive(s_mux);
        if (frame == 120) esp_ota_mark_app_valid_cancel_rollback();
    }
}

// ================================================================ this screen
static uint16_t *s_fb;   // 240 x 135, big-endian
static const int LW = 240, LH = 135;
static void push() { for (int y = 0; y < LH; y += 27) lcd::push(s_fb + y * LW, y, 27); }
static Surf surf() { return Surf{s_fb, LW, 0, LH, true}; }

static void backdrop(uint32_t top, uint32_t bottom)
{
    for (int y = 0; y < LH; y++) {
        int k = y * 256 / LH;
        uint32_t r = (((top >> 16) & 255) * (256 - k) + ((bottom >> 16) & 255) * k) >> 8;
        uint32_t g = (((top >> 8) & 255) * (256 - k) + ((bottom >> 8) & 255) * k) >> 8;
        uint32_t b = ((top & 255) * (256 - k) + (bottom & 255) * k) >> 8;
        uint16_t c = ui::c565(r << 16 | g << 8 | b);
        c = (uint16_t)(c << 8 | c >> 8);
        for (int x = 0; x < LW; x++) s_fb[y * LW + x] = c;
    }
}
static void logo(int cx, int y, int sc, float t)
{
    Surf sf = surf();
    static const uint32_t C[5] = {0xFF6A5A, 0xFFC040, 0x50D890, 0x50B0FF, 0xC070FF};
    static const char *const L[5] = {"C", "L", "U", "M", "P"};
    int x = cx - ui::text_w("CLUMP", 2, sc) / 2;
    for (int k = 0; k < 5; k++) x = ui::text(sf, x, y + (int)(sinf(t * 3 + k * 0.8f) * 2), L[k], C[k], 2, sc, true);
}
static void menu(const char *const *items, int n, int sel, int x, int y, int w, int rh)
{
    Surf sf = surf();
    for (int i = 0; i < n; i++) {
        int yy = y + i * rh;
        if (i == sel) ui::rrect(sf, x, yy, w, rh - 2, 6, 0xFFD040);
        ui::text(sf, x + 10, yy + rh - 6, items[i], i == sel ? 0x1A1420 : 0xF0F0F0, 1);
    }
}

struct Dot { int16_t x, y; uint16_t c; uint8_t r, kind; };
static Dot s_dots[420];
static int s_ndots;

static void draw_play(float t)
{
    Surf sf = surf();
    backdrop(0x16202C, 0x0C1018);
    // ---- the radar: what is around, forward is up; green-ish = can roll up, grey = too big
    const int cx = 67, cy = 67, rad = 63;
    ui::disc(sf, cx, cy, rad, 0x22343E);
    ui::disc(sf, cx, cy, rad - 2, 0x1A2A30);
    for (int r = rad / 3; r < rad; r += rad / 3) {
        for (int a = 0; a < 64; a++) {
            float an = a * 6.2831853f / 64;
            int x = cx + (int)(cosf(an) * r), y = cy + (int)(sinf(an) * r);
            if (sf.in(x, y)) sf.px(x, y) = (uint16_t)(ui::c565(0x2E4650) << 8 | ui::c565(0x2E4650) >> 8);
        }
    }
    float R, yaw, view;
    V3 p;
    {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        R = S.R; yaw = S.yaw; view = S.view; p = S.p;
        float range = view * 7;
        float k = rad / range;
        V3 f(sinf(yaw), 0, cosf(yaw)), rt(-cosf(yaw), 0, sinf(yaw));
        s_ndots = 0;
        for (int i = 0; i < W.n && s_ndots < 420; i++) {
            V3 pos;
            if (!S.where(i, pos)) continue;
            V3 d = pos - p;
            if (fabsf(d.x) > range || fabsf(d.z) > range) continue;
            float sx = dot(d, rt) * k, sy = -dot(d, f) * k;
            if (sx * sx + sy * sy > (rad - 3) * (rad - 3)) continue;
            int type = W.obj[i].type;
            bool can = S.pickable(type);
            Dot &o = s_dots[s_ndots++];
            o.x = (int16_t)(cx + sx); o.y = (int16_t)(cy + sy);
            o.r = (uint8_t)std::max(1, std::min(7, (int)(type_radius(type) * k)));
            o.c = ui::c565(can ? type_color(type) : 0x5A646C);
            o.kind = (uint8_t)((can ? 1 : 0) | (W.obj[i].path && S.st[i] == S_HOME ? 2 : 0));
        }
        xSemaphoreGive(s_mux);
    }
    for (int k = 0; k < s_ndots; k++) {
        const Dot &o = s_dots[k];
        uint16_t c = (uint16_t)(o.c << 8 | o.c >> 8);
        if (o.kind & 1) {
            for (int j = -o.r + 1; j < o.r; j++)
                for (int i = -o.r + 1; i < o.r; i++) if (sf.in(o.x + i, o.y + j) && i * i + j * j < o.r * o.r) sf.px(o.x + i, o.y + j) = c;
            if ((o.kind & 2) && sf.in(o.x, o.y - o.r - 1)) sf.px(o.x, o.y - o.r - 1) = 0xFFFF;
        } else {
            for (int j = -o.r + 1; j < o.r; j++)
                for (int i = -o.r + 1; i < o.r; i++) {
                    if (!sf.in(o.x + i, o.y + j)) continue;
                    bool edge = j == -o.r + 1 || j == o.r - 1 || i == -o.r + 1 || i == o.r - 1;
                    if (edge || o.r < 3) sf.px(o.x + i, o.y + j) = c;
                }
        }
    }
    // the clump, in the middle, with the way it's facing
    int cr = std::max(3, (int)(R * rad / (view * 7)));
    ui::disc(sf, cx, cy, cr, W.L->core_a);
    ui::disc(sf, cx - cr / 3, cy - cr / 3, std::max(1, cr / 3), 0xFFFFFF, 12);
    for (int k = 0; k < 6; k++) { int y = cy - cr - 3 - k; if (sf.in(cx, y)) sf.px(cx, y) = 0xFFFF; }
    // ---- the size and the goal
    char b[40];
    int x0 = 138;
    ui::text(sf, x0, 11, "SIZE", 0x8CA0B0, 0);
    {
        // the big part big ("15 cm"), the rest small ("2 mm")
        fmt_size(b, sizeof b, S.D());
        char *sp2 = strchr(b, ' ');
        if (sp2) sp2 = strchr(sp2 + 1, ' ');
        char rest[16] = "";
        if (sp2) { snprintf(rest, sizeof rest, "%s", sp2 + 1); *sp2 = 0; }
        int sc = ui::text_w(b, 2, 2) <= 100 ? 2 : 1;
        int x = ui::text(sf, x0, 31, b, 0xFFFFFF, 2, sc);
        if (rest[0]) ui::text(sf, x + 3, 31, rest, 0xC8D8E8, 0);
    }
    float frac = std::min(1.0f, S.D() / W.L->goal_d);
    ui::rrect(sf, x0, 37, 96, 8, 4, 0x2A3640);
    ui::rrect(sf, x0, 37, std::max(8, (int)(96 * frac)), 8, 4, S.goal_hit ? 0xFFD040 : 0x50C8FF);
    char g[24];
    fmt_size(g, sizeof g, W.L->goal_d);
    snprintf(b, sizeof b, "goal %s", g);
    ui::text(sf, x0, 56, b, S.goal_hit ? 0xFFD040 : 0xB0C0CC, 0);
    // ---- the clock
    int secs = (int)ceilf(std::max(0.0f, S.left));
    snprintf(b, sizeof b, "%d:%02d", secs / 60, secs % 60);
    bool hurry = secs <= 10;
    ui::text(sf, x0, 90, b, hurry ? ((int)(t * 4) & 1 ? 0xFF5040 : 0xFFFFFF) : 0xFFFFFF, 2, 2);
    snprintf(b, sizeof b, "%d things", S.items);
    ui::text(sf, 236 - ui::text_w(b, 0), 70, b, 0x8CA0B0, 0);
    // ---- what just stuck on
    if (s_last_t > 0 && s_last[0]) {
        int a = s_last_t > 0.4f ? 32 : (int)(s_last_t / 0.4f * 32);
        ui::text(sf, x0, 108, s_last, 0xFFFFFF, 1, 1, false, a);
        if (s_last_new) { ui::rrect(sf, x0, 110, 30, 12, 5, 0xFF4A8A); ui::text(sf, x0 + 4, 120, "NEW", 0xFFFFFF, 0); }
    }
    if (s_lost_t > 0) ui::text(sf, x0 + 36, 120, "ouch!", 0xFF7060, 0);
    if (S.in.dash) {
        ui::rrect(sf, x0, 124, 96, 8, 4, 0x2A3640);
        ui::rrect(sf, x0, 124, std::max(6, (int)(96 * S.charge)), 8, 4, S.charge > 0.9f ? 0xFFE040 : 0xFF9040);
    }
    if (SAVE.stats) { snprintf(b, sizeof b, "%dfps %dt %dK", s_cyd_fps, s_cyd_tris * 32, s_cyd_heap); ui::text(sf, 2, 133, b, 0x70FF70, 0); }
    if (ms() - s_cyd_heard > 3000) ui::text(sf, 2, 133, "Core 2? (the 3D view is there)", 0xFF9080, 0);
}

static void draw_screen(float t)
{
    {
        Surf sf = surf();
        char b[64];
        switch (s_scr) {
            case SC_TITLE: {
                backdrop(0x2A1E4A, 0x10243A);
                logo(70, 40, 2, t);
                ui::text_c(sf, 70, 58, "roll it all up", 0xE0E8FF, 0);
                snprintf(b, sizeof b, "album %d/%d", kinds_found(), N_TYPES);
                ui::text_c(sf, 70, 98, b, 0xA0B4D0, 0);
                for (int k = 0; k < NLEVELS; k++) for (int s = 0; s < 3; s++) ui::star(sf, 24 + k * 30 + s * 8, 112, 3, s < SAVE.stars[k] ? 0xFFD040 : 0x404858);
                menu(TITLE_MENU, 5, s_menu, 134, 8, 102, 24);
                if (ms() - s_cyd_heard > 3000) ui::text(sf, 4, 132, "waiting for Core 2...", 0xFF9080, 0);
                else if (s_cyd_dbg_got) {
                    // the CYD's own report: how its last start ended (reset reason / last step), boots, memory
                    static const char *const RR[] = {"?", "power", "ext", "sw", "PANIC", "INT WDT", "TASK WDT", "WDT", "sleep", "BROWNOUT", "sdio", "usb", "jtag", "efuse", "pwr glitch", "cpu lock"};
                    int rr = s_cyd_dbg[0] < 16 ? s_cyd_dbg[0] : 0;
                    snprintf(b, sizeof b, "Core 2: %s@%u  boot %u  %uK free  t%u p%u", RR[rr], s_cyd_dbg[1], (unsigned)(s_cyd_dbg[2] | s_cyd_dbg[3] << 8),
                             (unsigned)(s_cyd_dbg[4] | s_cyd_dbg[5] << 8), (unsigned)(s_cyd_dbg[6] | s_cyd_dbg[7] << 8), (unsigned)(s_cyd_dbg[8] | s_cyd_dbg[9] << 8));
                    ui::text(sf, 4, 132, b, rr == 4 || rr == 5 || rr == 6 || rr == 7 || rr == 9 ? 0xFF7060 : 0x90E0A0, 0);
                }
                break;
            }
            case SC_SELECT: {
                backdrop(0x1C2640, 0x0E1420);
                ui::text(sf, 8, 16, "Places", 0xFFD040, 2);
                for (int i = 0; i < NLEVELS; i++) {
                    int y = 24 + i * 27;
                    bool lk = unlocked(i);
                    if (i == s_sel) ui::rrect(sf, 4, y, 232, 25, 7, 0x34476A);
                    ui::text(sf, 12, y + 15, lk ? LEVELS[i].name : "? ? ?", lk ? 0xFFFFFF : 0x707888, 1);
                    char g[24];
                    if (lk) {
                        fmt_size(g, sizeof g, LEVELS[i].goal_d);
                        snprintf(b, sizeof b, "goal %s  %d:%02d", g, LEVELS[i].time_s / 60, LEVELS[i].time_s % 60);
                        ui::text(sf, 12, y + 24, b, 0x90A0B8, 0);
                        for (int s = 0; s < 3; s++) ui::star(sf, 178 + s * 13, y + 10, 5, s < SAVE.stars[i] ? 0xFFD040 : 0x404858);
                        if (SAVE.best[i] > 0) { fmt_size(g, sizeof g, SAVE.best[i]); ui::text(sf, 232 - ui::text_w(g, 0), y + 24, g, 0xC0D0E0, 0); }
                    } else ui::text(sf, 12, y + 24, "reach the goal before it to open", 0x707888, 0);
                }
                break;
            }
            case SC_INTRO: case SC_PLAY:
                draw_play(t);
                break;
            case SC_PAUSE:
                draw_play(t);
                ui::dim(sf, 0, 0, LW, LH, 90);
                ui::text_c(sf, 120, 30, "PAUSED", 0xFFFFFF, 2, 1, true);
                menu(PAUSE_MENU, 3, s_menu, 60, 42, 120, 24);
                ui::text_c(sf, 120, 128, "W/S push  A/D turn  Space dash  X turn round", 0xA0B0C0, 0);
                break;
            case SC_RESULT: {
                backdrop(0x2A1E4A, 0x10243A);
                ui::text_c(sf, 120, 22, s_result_stars ? "Well rolled!" : "Not quite big enough", s_result_stars ? 0xFFD040 : 0xFF9080, 2);
                for (int s = 0; s < 3; s++) ui::star(sf, 92 + s * 28, 42, 11, s < s_result_stars ? 0xFFD040 : 0x404858);
                char g[24];
                fmt_size(g, sizeof g, S.D());
                ui::text_c(sf, 120, 78, g, 0xFFFFFF, 2, 2, true);
                snprintf(b, sizeof b, "%d things, %d new to the album%s", S.items, s_new_kinds, s_new_best ? ", best ever!" : "");
                ui::text_c(sf, 120, 98, b, 0xC8D8F0, 0);
                if (s_end_t > 1.2f) {
                    bool next = s_result_stars > 0 && s_level + 1 < NLEVELS;
                    ui::text_c(sf, 120, 124, next ? "Enter: next place   R: again   Esc: places" : "Enter: again   Esc: places", 0xFFFFFF, 0);
                }
                break;
            }
            case SC_ALBUM: {
                backdrop(0x1C2640, 0x0E1420);
                snprintf(b, sizeof b, "Album  %d/%d", kinds_found(), N_TYPES);
                ui::text(sf, 8, 16, b, 0xFFD040, 2);
                int top = std::max(0, std::min(N_TYPES - 7, s_album - 3));
                for (int r = 0; r < 7 && top + r < N_TYPES; r++) {
                    int i = top + r, y = 22 + r * 16;
                    bool got = SAVE.album[i] > 0;
                    if (i == s_album) ui::rrect(sf, 4, y, 232, 15, 5, 0x34476A);
                    ui::disc(sf, 14, y + 7, 4, got ? type_color(i) : 0x404858);
                    ui::text(sf, 24, y + 12, got ? TYPES[i].name : "? ? ?", got ? 0xFFFFFF : 0x6A7488, 1);
                    if (got) { snprintf(b, sizeof b, "x%u", SAVE.album[i]); ui::text(sf, 232 - ui::text_w(b, 0), y + 11, b, 0xA0B0C8, 0); }
                }
                break;
            }
            case SC_HELP: {
                backdrop(0x1C2640, 0x0E1420);
                static const char *const P[4][6] = {
                    {"Roll it all up", "Roll the clump over anything", "smaller than it: it sticks,", "and the clump grows.", "Bigger clump, bigger things.", ""},
                    {"Mind the big stuff", "Things too big to pick up are", "solid. Hit them fast and bits", "fly off your clump: it shrinks.", "Long things stick out, and", "the clump rolls lumpy."},
                    {"Keys", "W/S or ; .   push / pull", "A/D or , /   turn round it", "Q/E  sideways    X  turn about", "Space (hold, let go)  dash!", "Enter  pause"},
                    {"Up you go", "Rulers, toy tracks and planks", "lead up onto books, chairs, the", "table and the counter: the best", "stuff is up there. Reach the goal", "size before the clock runs out."},
                };
                ui::text(sf, 8, 18, P[s_help][0], 0xFFD040, 2);
                for (int l = 1; l < 6; l++) ui::text(sf, 10, 22 + l * 17, P[s_help][l], 0xFFFFFF, 1);
                snprintf(b, sizeof b, "%d/4   Enter: next", s_help + 1);
                ui::text(sf, 232 - ui::text_w(b, 0), 130, b, 0xA0B0C8, 0);
                break;
            }
            case SC_SETTINGS: {
                backdrop(0x1C2640, 0x0E1420);
                ui::text(sf, 8, 16, "Settings", 0xFFD040, 2);
                const char *names[5] = {"Volume", "Music", "Brightness", "Core 2 stats", "Done"};
                for (int i = 0; i < 5; i++) {
                    int y = 22 + i * 21;
                    if (i == s_menu) ui::rrect(sf, 4, y, 232, 19, 6, 0xFFD040);
                    uint32_t c = i == s_menu ? 0x1A1420 : 0xF0F0F0;
                    ui::text(sf, 12, y + 14, names[i], c, 1);
                    if (i == 0) snprintf(b, sizeof b, "%d", SAVE.vol);
                    else if (i == 1) snprintf(b, sizeof b, "%d", SAVE.mus);
                    else if (i == 2) snprintf(b, sizeof b, "%d%%", SAVE.bright);
                    else if (i == 3) snprintf(b, sizeof b, "%s", SAVE.stats ? "on" : "off");
                    else b[0] = 0;
                    ui::text(sf, 226 - ui::text_w(b, 1), y + 14, b, c, 1);
                }
                break;
            }
        }
    }
}
static void display_task(void *)
{
    int64_t t0 = esp_timer_get_time();
    for (;;) {
        draw_screen((esp_timer_get_time() - t0) / 1e6f);
        push();
        vTaskDelay(pdMS_TO_TICKS(20));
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
    sound::start();
    sound::volume(SAVE.vol);
    sound::music_level(SAVE.mus);
    link_start();
    s_mux = xSemaphoreCreateMutex();
    s_fb = (uint16_t *)heap_caps_malloc(LW * LH * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    W.build(0);
    S.on_event = on_event;
    S.load(&W, 0);
    to_title();
    { uint8_t b = (uint8_t)(SAVE.bright * 255 / 100); send(CL_BRIGHT, &b, 1); }
    ESP_LOGI(TAG, "CLUMP: %d objects, heap %u", W.n, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    xTaskCreatePinnedToCore(input_task, "input", 3072, nullptr, 9, nullptr, 1);
    xTaskCreatePinnedToCore(game_task, "game", 12288, nullptr, 8, nullptr, 1);
    xTaskCreatePinnedToCore(display_task, "disp", 8192, nullptr, 4, nullptr, 0);
}
