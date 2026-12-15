// TinyDeck Keeper: a lighthouse on a small island, for the Cardputer ADV + CYD.
//
//   Cardputer core 0   the game (clock, weather, lamp room, ships), the desk, the keyboard, the link
//   Cardputer core 1   the island's sound
//   CYD                the view: island, sea and sky in voxels, both cores (../cyd)
#include "tdk_return.h"
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "audio.h"
#include "game.h"
#include "desk.h"
#include "sound.h"
#include "wire.h"
#include "board.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string>
#include <vector>
#include <functional>

using game::W;

static void input_task(void *)
{
    for (;;) {
        kbd::poll();
        vTaskDelay(pdMS_TO_TICKS(4));
    }
}

// ---------------------------------------------------------------- the menu
namespace {

Surface s_menu(LCD_W, LCD_H, 15);

struct Item {
    std::string label;
    std::function<std::string()> value;
    std::function<void(int)> change;
    std::function<bool()> action;
};

void run_menu(const char *title, std::vector<Item> &items)
{
    int sel = 0, top = 0;
    const int ROWS = 7, RH = 16;
    s_menu.begin(&lcd::dev());
    s_menu.invalidate();
    kbd::flush_events();
    const uint16_t AMBER = rgb(255, 188, 84);
    for (;;) {
        if (sel < top) top = sel;
        if (sel >= top + ROWS) top = sel - ROWS + 1;
        s_menu.render([&](Gfx &g) {
            g.fill(0, 0, LCD_W, LCD_H, rgb(16, 18, 26));
            g.fill(0, 0, LCD_W, 16, rgb(24, 26, 36));
            g.fill(0, 0, 3, 16, AMBER);
            g.text(8, 8, title, &F::Font2, rgb(238, 230, 212), lgfx::middle_left);
            for (int i = 0; i < ROWS && top + i < (int)items.size(); i++) {
                Item &it = items[top + i];
                int y = 18 + i * RH;
                bool on = top + i == sel;
                if (on) g.round(2, y, LCD_W - 4, RH - 1, 4, rgb(44, 46, 60));
                g.text(8, y + RH / 2, it.label.c_str(), &F::Font2, on ? rgb(238, 230, 212) : rgb(150, 144, 130), lgfx::middle_left);
                if (it.value) {
                    char vb[48];
                    snprintf(vb, sizeof vb, on && it.change ? "< %s >" : "%s", it.value().c_str());
                    g.text(LCD_W - 8, y + RH / 2, vb, &F::Font0, on ? AMBER : rgb(96, 94, 92), lgfx::middle_right);
                }
            }
        }, 0, LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); });
        kbd::Event e;
        if (!kbd::next_event(&e, 40)) continue;
        Item &it = items[sel];
        switch (e.nav) {
            case kbd::N_UP: sel = (sel + (int)items.size() - 1) % (int)items.size(); break;
            case kbd::N_DOWN: sel = (sel + 1) % (int)items.size(); break;
            case kbd::N_LEFT: case kbd::N_RIGHT: if (it.change) it.change(e.nav == kbd::N_LEFT ? -1 : 1); break;
            case kbd::N_OK:
                if (it.action) { if (it.action()) goto done; }
                else if (it.change) it.change(1);
                break;
            case kbd::N_BACK: goto done;
            default: break;
        }
    }
done:
    s_menu.end();
    desk::invalidate();
}

bool confirm_new()
{
    std::vector<Item> v;
    bool yes = false;
    v.push_back({"Keep this light", nullptr, nullptr, [] { return true; }});
    v.push_back({"Start afresh (day 1)", nullptr, nullptr, [&] { yes = true; return true; }});
    run_menu("A new keeper?", v);
    return yes;
}

void main_menu()
{
    bool was = W.paused;
    W.paused = 1;
    static const char *const SPEEDS[game::SP_N] = {"Slow: 4 min an hour", "Gentle: 2 min an hour", "Brisk: 1 min an hour", "Quick: 20 s an hour"};
    std::vector<Item> v;
    v.push_back({"Back to the light", nullptr, nullptr, [] { return true; }});
    v.push_back({"Time", [] { return std::string(SPEEDS[W.speed % game::SP_N]); },
                 [](int d) { W.speed = (uint8_t)((W.speed + game::SP_N + d) % game::SP_N); }, nullptr});
    v.push_back({"Volume", [] { return std::to_string(W.volume); },
                 [](int d) { int x = W.volume + d * 10; W.volume = (uint8_t)(x < 0 ? 0 : x > 100 ? 100 : x); }, nullptr});
    v.push_back({"Brightness", [] { return std::to_string(W.bright); },
                 [](int d) { int x = W.bright + d * 10; W.bright = (uint8_t)(x < 10 ? 10 : x > 100 ? 100 : x); lcd::brightness(W.bright); }, nullptr});
    v.push_back({"The keeper's keys", nullptr, nullptr, [] { desk::help(); return false; }});
    v.push_back({"New keeper", nullptr, nullptr, [] { if (confirm_new()) { game::new_game(); return true; } return false; }});
    run_menu("microDeck Keeper", v);
    W.paused = was;
    game::save();
}

void say(const char *r, int kind = 0)
{
    if (!r) return;
    desk::status(kind, r);
    wire::msg(kind, 4, r);
}

void on_key(const kbd::Event &e)
{
    using namespace kbd;
    if (W.rest && e.key != K_Z) { game::set_rest(false); desk::status(0, "You stir. Back to work."); if (!e.repeat) return; }
    if (desk::key(e)) return;
    if (e.key == K_W) { say(game::wind_clock()); return; }   // the crank: every press (and repeat) is a turn
    if (e.repeat) return;
    switch (e.key) {
        case K_L: say(game::toggle_lamp()); break;
        case K_O: say(game::fill_lamp()); break;
        case K_C: say(game::clean_lens()); break;
        case K_F: say(game::toggle_horn()); break;
        case K_K: desk::reading_dialog(); break;
        case K_H: say(game::hail()); break;
        case K_J: desk::letter_view(); break;
        case K_Z:
            game::set_rest(!W.rest);
            desk::status(0, W.rest ? "You rest a while. (any key to stir)" : "You stir.");
            break;
        case K_V: W.view = (uint8_t)((W.view + 1) % KV_COUNT); break;
        case K_TAB: desk::next_page(); break;
        case K_G0: W.paused ^= 1; break;
        case K_GRAVE: main_menu(); break;
        default: break;
    }
}

}  // namespace

extern "C" void app_main(void)
{
    tdk_return_start();   // from TinyDeck Home: hold G0 for 2 s to go back
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    hw::init();
    lcd::init();
    kbd::init();
    game::init();
    lcd::brightness(W.bright);
    audio::init(32000);
    audio::set_volume(10);
    sound::start();
    wire::start();
    desk::init();
    xTaskCreatePinnedToCore(input_task, "input", 4096, nullptr, 15, nullptr, 0);
    ESP_LOGI("keeper", "free RAM %u B, world %u B", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)sizeof(game::World));
    wire::msg(1, 6, "The Keeper. A light to tend, a sea to watch.");
    uint32_t last = hw::millis(), last_draw = 0;
    for (;;) {
        kbd::Event ev;
        while (kbd::next_event(&ev, 0)) on_key(ev);
        int tap, dy, dp;
        while (wire::next_tap(&tap)) if (tap == 0) W.view = (uint8_t)((W.view + 1) % KV_COUNT);
        uint32_t now = hw::millis();
        float dt = (now - last) / 1000.0f;
        last = now;
        if (dt > 0.2f) dt = 0.2f;
        // looking around: the arrows while held, and drags on the CYD
        int v = W.view % KV_COUNT;
        uint64_t h = kbd::held();
        bool looking = false;
        if (desk::page() != desk::PG_STORES || true) {
            float ry = 0, rp = 0;
            if (kbd::is_held(h, kbd::K_COMMA)) ry -= 60;
            if (kbd::is_held(h, kbd::K_SLASH)) ry += 60;
            if (desk::page() != desk::PG_STORES) {
                if (kbd::is_held(h, kbd::K_SEMI)) rp += 30;
                if (kbd::is_held(h, kbd::K_DOT)) rp -= 30;
            }
            looking = ry || rp;
            W.yaw[v] = fmodf(W.yaw[v] + ry * dt + 360, 360);
            W.pitch[v] += rp * dt;
        }
        while (wire::next_look(&dy, &dp)) {
            W.yaw[v] = fmodf(W.yaw[v] + dy * 0.5f + 360, 360);
            W.pitch[v] += dp * 0.5f;
            looking = true;
        }
        float plo = v == KV_ISLAND ? -10 : -35, phi = v == KV_ISLAND ? 12 : 30;
        W.pitch[v] = W.pitch[v] < plo ? plo : W.pitch[v] > phi ? phi : W.pitch[v];
        if (v == KV_ISLAND && !looking && !W.paused) W.yaw[v] = fmodf(W.yaw[v] + 2 * dt, 360);   // drift round the island
        game::tick(dt);
        game::Event ge;
        while (game::next_event(&ge)) { desk::status(ge.kind, ge.text); wire::msg(ge.kind, ge.secs, ge.text); }
        if (now - last_draw >= 66) { last_draw = now; desk::render(); }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
