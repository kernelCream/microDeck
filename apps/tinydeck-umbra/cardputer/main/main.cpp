// UMBRA - two worlds, one soul. The Cardputer side:
//
//   core 0   the game, 60 times a second (keys, physics, creatures, beams); the link; the synth
//   core 1   the Shadow world on this screen (from the same snapshot the CYD gets)
//   CYD      the Light world (../cyd)
//
// Keys: A D (or , /) run   W (;) aim up / use a lever   S (.) aim down / drop   L or Space jump
//       K shoot   J phase   Enter / ` pause   - = volume   [ ] brightness   G0 held 2 s: TinyDeck Home
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "audio.h"
#include "board.h"
#include "game.h"
#include "render.h"
#include "sound.h"
#include "wire.h"
#include "tdk_return.h"
#include "nvs_flash.h"
#include "esp_ota_ops.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <initializer_list>

static const char *TAG = "umbra";
using namespace kbd;

// ---------------------------------------------------------------- saved progress
struct Best { uint16_t time; uint8_t souls, flags; };
static struct Save {
    uint8_t unlocked = 1;
    uint8_t volume = 6;
    uint8_t bright = 80;
    uint8_t cyd_bright = 75;
    Best best[16];
} SV;

static void save_load()
{
    nvs_handle_t h;
    if (nvs_open("umbra", NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof SV;
    Save tmp;
    if (nvs_get_blob(h, "save", &tmp, &n) == ESP_OK && n == sizeof SV) SV = tmp;
    nvs_close(h);
    if (SV.unlocked < 1) SV.unlocked = 1;
    if (SV.unlocked > NLEVELS) SV.unlocked = NLEVELS;
}
static void save_store()
{
    nvs_handle_t h;
    if (nvs_open("umbra", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "save", &SV, sizeof SV);
    nvs_commit(h);
    nvs_close(h);
}

// ---------------------------------------------------------------- shared between the cores
static SemaphoreHandle_t s_level_mux;   // held while the level is drawn or replaced
static portMUX_TYPE s_snap_mux = portMUX_INITIALIZER_UNLOCKED;
static um_state_t s_snap;
static volatile uint32_t s_snap_n;
static TaskHandle_t s_render_task;
static volatile int s_level_loaded = -1;
static volatile bool s_overlay;
static volatile uint32_t s_render_us, s_game_us;

// ---------------------------------------------------------------- the game's state machine
static Mode s_mode = M_TITLE;
static int s_sel = 0, s_pause_sel = 0;
static float s_clear_t = 0, s_mode_t = 0;

static bool s_sfx_on = true;
static void on_sfx(int id, float vol, float pitch) { if (s_sfx_on) sound::play(id, vol, pitch); }

static void load_level(int i)
{
    xSemaphoreTake(s_level_mux, portMAX_DELAY);
    game::load(i);
    s_level_loaded = i;
    xSemaphoreGive(s_level_mux);
}

static bool any_held(uint64_t h, std::initializer_list<int> keys)
{
    for (int k : keys) if (is_held(h, k)) return true;
    return false;
}

static void game_task(void *)
{
    uint64_t prev = 0;
    int64_t next = esp_timer_get_time();
    const int64_t period = 16667;
    um_state_t snap;
    game::Input in = {};
    bool touch_was = false;
    load_level(0);
    sound::set_song(5);
    for (;;) {
        // 60 Hz, steady
        next += period;
        int64_t now = esp_timer_get_time();
        if (next - now > 0) vTaskDelay(pdMS_TO_TICKS((next - now) / 1000 > 0 ? (next - now) / 1000 : 0));
        while (esp_timer_get_time() < next) {}
        if (esp_timer_get_time() - next > 100000) next = esp_timer_get_time();
        int64_t t0 = esp_timer_get_time();

        kbd::poll();
        uint64_t h = kbd::held();
        uint64_t pressed = h & ~prev;
        prev = h;
        auto P = [&](int k) { return (bool)((pressed >> k) & 1); };
        bool fn = is_held(h, K_FN);

        // settings, any time
        if (P(K_MINUS) || P(K_EQUAL)) {
            int v = SV.volume + (P(K_EQUAL) ? 1 : -1);
            SV.volume = (uint8_t)(v < 0 ? 0 : v > 10 ? 10 : v);
            audio::set_volume(SV.volume);
            sound::play(game::SFX_MENU, 1, 1 + SV.volume * 0.05f);
            save_store();
        }
        if (P(K_LBRACKET) || P(K_RBRACKET)) {
            int v = SV.bright + (P(K_RBRACKET) ? 10 : -10);
            SV.bright = (uint8_t)(v < 10 ? 10 : v > 100 ? 100 : v);
            SV.cyd_bright = SV.bright;
            lcd::brightness(SV.bright);
            uint8_t b = (uint8_t)(SV.cyd_bright * 255 / 100);
            wire::send(UM_BRIGHT, &b, 1);
            save_store();
        }
        if (fn && P(K_D)) s_overlay = !s_overlay;
        if (wire::take_req()) {
            uint8_t b = (uint8_t)(SV.cyd_bright * 255 / 100);
            wire::send(UM_BRIGHT, &b, 1);
        }

        bool ok = P(K_ENTER) || (s_mode != M_PLAY && P(K_SPACE));
        bool back = P(K_GRAVE) || P(K_BS);
        bool left = P(K_COMMA) || P(K_A), right = P(K_SLASH) || P(K_D);
        bool up = P(K_SEMI) || P(K_W), down = P(K_DOT) || P(K_S);
        s_mode_t += 1 / 60.0f;
        game::Input none = {};
        switch (s_mode) {
            case M_TITLE:
                s_sfx_on = false;
                sound::set_duck(0.9f);
                sound::set_world(((int)(s_mode_t / 6)) % 2);   // the title song drifts between the worlds
                game::step(none, 1 / 60.0f);
                if (ok) {
                    s_mode = M_SELECT;
                    s_sel = SV.unlocked - 1;
                    load_level(s_sel);
                    sound::play(game::SFX_SELECT);
                    s_mode_t = 0;
                }
                break;
            case M_SELECT:
                s_sfx_on = false;
                sound::set_world(0);
                game::step(none, 1 / 60.0f);
                if (left || right) {
                    int n = s_sel + (right ? 1 : -1);
                    if (n >= 0 && n < NLEVELS) { s_sel = n; load_level(s_sel); sound::play(game::SFX_MENU); }
                }
                if (back) { s_mode = M_TITLE; load_level(0); sound::play(game::SFX_MENU, 1, 0.8f); s_mode_t = 0; }
                else if (ok) {
                    if (s_sel < SV.unlocked) {
                        load_level(s_sel);
                        s_mode = M_PLAY;
                        s_sfx_on = true;
                        sound::set_song(LEVELS[s_sel].theme);
                        sound::set_duck(1);
                        sound::play(game::SFX_SELECT);
                    } else sound::play(game::SFX_PHASE_FAIL);
                }
                break;
            case M_PLAY: {
                s_sfx_on = true;
                if (back || P(K_ENTER) || P(K_P)) {
                    s_mode = M_PAUSE;
                    s_pause_sel = 0;
                    sound::set_duck(0.35f);
                    sound::play(game::SFX_MENU);
                    break;
                }
                in.left = any_held(h, {K_A, K_COMMA});
                in.right = any_held(h, {K_D, K_SLASH});
                in.up = any_held(h, {K_W, K_SEMI});
                in.down = any_held(h, {K_S, K_DOT});
                bool jump = any_held(h, {K_L, K_SPACE});
                in.jump_pressed = jump && !in.jump;
                in.jump = jump;
                bool shoot = any_held(h, {K_K});
                in.shoot_pressed = shoot && !in.shoot;
                in.shoot = shoot;
                in.phase_pressed = P(K_J) || P(K_TAB);
                wire::Touch t = wire::touch();
                in.touch_pressed = t.down && !touch_was;
                in.touch = t.down;
                in.tx = t.x; in.ty = t.y;
                in.tap2 = wire::take_tap(&in.t2x, &in.t2y);
                touch_was = t.down;
                game::step(in, 1 / 60.0f);
                sound::set_world(game::player_world());
                sound::set_hum(game::beam_near());
                if (game::cleared) {
                    s_clear_t += 1 / 60.0f;
                    if (s_clear_t > 1.4f) {
                        s_clear_t = 0;
                        s_mode = M_CLEAR;
                        sound::set_duck(0.5f);
                        int li = game::lv.idx;
                        Best &b = SV.best[li];
                        uint16_t tm = (uint16_t)game::level_time;
                        if (!(b.flags & 1) || tm < b.time) b.time = tm;
                        if (game::souls > b.souls) b.souls = (uint8_t)game::souls;
                        b.flags |= 1;
                        if (SV.unlocked < li + 2 && li + 1 < NLEVELS) SV.unlocked = (uint8_t)(li + 2);
                        save_store();
                    }
                } else s_clear_t = 0;
                break;
            }
            case M_PAUSE:
                if (up || down) { s_pause_sel = (s_pause_sel + (down ? 1 : 2)) % 3; sound::play(game::SFX_MENU); }
                if (back) { s_mode = M_PLAY; sound::set_duck(1); }
                else if (P(K_ENTER) || P(K_SPACE)) {
                    sound::play(game::SFX_SELECT);
                    sound::set_duck(1);
                    if (s_pause_sel == 0) s_mode = M_PLAY;
                    else if (s_pause_sel == 1) { s_mode = M_PLAY; game::restart_from_checkpoint(); }
                    else { s_mode = M_SELECT; s_sel = game::lv.idx; sound::set_song(5); s_sfx_on = false; }
                }
                break;
            case M_CLEAR:
                game::step(none, 1 / 60.0f);
                if (ok) {
                    int next_l = game::lv.idx + 1;
                    if (next_l < NLEVELS) {
                        load_level(next_l);
                        s_sel = next_l;
                        s_mode = M_PLAY;
                        sound::set_song(LEVELS[next_l].theme);
                        sound::set_duck(1);
                    } else {
                        s_mode = M_SELECT;
                        s_sel = 0;
                        load_level(0);
                        sound::set_song(5);
                    }
                    sound::play(game::SFX_SELECT);
                }
                break;
            default: s_mode = M_TITLE; break;
        }

        game::snapshot(snap, s_mode);
        snap.sel = (uint8_t)(s_mode == M_PAUSE ? s_pause_sel : s_sel);
        snap.unlocked = SV.unlocked;
        if (s_mode != M_PLAY && s_mode != M_PAUSE && s_mode != M_CLEAR) { snap.hint = 0; snap.flags &= ~SF_DEAD; }
        wire::send_state(snap);
        portENTER_CRITICAL(&s_snap_mux);
        s_snap = snap;
        s_snap_n++;
        portEXIT_CRITICAL(&s_snap_mux);
        xTaskNotifyGive(s_render_task);
        s_game_us = (uint32_t)(esp_timer_get_time() - t0);
    }
}

// ---------------------------------------------------------------- the Shadow world, on this screen
static void render_task(void *)
{
    static uint16_t fb[120 * 68];
    uint16_t *panel = (uint16_t *)heap_caps_malloc(240 * 135 * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!panel) { ESP_LOGE(TAG, "no memory for the panel"); vTaskDelete(nullptr); }
    static Render R;
    render_init(R, 120, 68, W_SHADOW, fb);
    LGFX_Device &d = lcd::dev();
    int built = -1;
    int64_t last = esp_timer_get_time();
    um_state_t s;
    uint32_t frames = 0, fps = 0;
    int64_t fps_t = last;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        portENTER_CRITICAL(&s_snap_mux);
        s = s_snap;
        portEXIT_CRITICAL(&s_snap_mux);
        int64_t now = esp_timer_get_time();
        float dt = (now - last) / 1e6f;
        if (dt > 0.1f) dt = 0.1f;
        last = now;
        xSemaphoreTake(s_level_mux, portMAX_DELAY);
        if (built != s_level_loaded) { render_level(R, &game::lv); built = s_level_loaded; }
        render_frame(R, s, dt, nullptr);
        xSemaphoreGive(s_level_mux);
        if (s.mode == M_TITLE && !wire::connected()) draw_text(R, 2, 59, "Core 2 not connected", 0xF9A6);
        if (s.mode == M_TITLE && wire::cyd_diag[3] == 0 && wire::cyd_diag[0]) {   // the CYD hears us but takes nothing
            char b[48];
            snprintf(b, sizeof b, "cyd rx %u ok %u st %u", wire::cyd_diag[0], wire::cyd_diag[2], wire::cyd_diag[3]);
            draw_text(R, 2, 50, b, 0xFFE0);
        }
        if (s_overlay) {
            char b[64];
            snprintf(b, sizeof b, "%d fps  r%d g%d snd%d%%", (int)fps, (int)(s_render_us / 1000), (int)(s_game_us / 100), (int)(sound::load() * 100));
            draw_text(R, 1, 12, b, 0xFFE0);
            snprintf(b, sizeof b, "cyd %d fps r%d o%d %dMHz", wire::cyd_fps, wire::cyd_render_ms, wire::cyd_out_ms, wire::cyd_mhz);
            draw_text(R, 1, 22, b, 0x07FF);
        }
        render_scale(R, panel, 0, 135, 240, true);
        d.waitDMA();
        d.pushImageDMA(0, 0, 240, 135, (const lgfx::swap565_t *)panel);
        s_render_us = (uint32_t)(esp_timer_get_time() - now);
        frames++;
        if (frames == 2) esp_ota_mark_app_valid_cancel_rollback();   // in case the bootloader can roll back
        if (now - fps_t > 1000000) { fps = frames; frames = 0; fps_t = now; }
    }
}

extern "C" void app_main()
{
    tdk_return_start();
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    save_load();
    hw::init();
    lcd::init();
    lcd::brightness(SV.bright);
    kbd::init();
    audio::set_volume(SV.volume);
    sound::start();
    wire::start();
    {
        uint8_t b = (uint8_t)(SV.cyd_bright * 255 / 100);
        wire::send(UM_BRIGHT, &b, 1);
    }
    game::on_sfx = on_sfx;
    s_level_mux = xSemaphoreCreateMutex();
    lcd::dev().startWrite();
    xTaskCreatePinnedToCore(render_task, "render", 6144, nullptr, 5, &s_render_task, 1);
    xTaskCreatePinnedToCore(game_task, "game", 8192, nullptr, 10, nullptr, 0);
}
