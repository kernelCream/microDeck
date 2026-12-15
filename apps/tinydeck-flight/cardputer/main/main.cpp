// TinyDeck Flight: a Cessna 172 for the Cardputer ADV + CYD.
//
//   Cardputer core 0   flight model (250 Hz), keyboard and tilt, instrument panel, link, missions
//   Cardputer core 1   engine, wind and warning sounds
//   CYD                the 3D view out of the windshield, rendered on both of its cores (../cyd)
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "audio.h"
#include "sdcard.h"
#include "sim.h"
#include "input.h"
#include "imu.h"
#include "sound.h"
#include "panel.h"
#include "wire.h"
#include "tdk_return.h"
#include "mission.h"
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

static void input_task(void *)
{
    for (;;) {
        kbd::poll();
        input::update(0.004f);
        vTaskDelay(pdMS_TO_TICKS(4));
    }
}

// ---------------------------------------------------------------- menu
namespace {

Surface s_menu(LCD_W, LCD_H, 15);
int s_start = sim::START_KTDK27, s_lesson = 0;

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
    for (;;) {
        if (sel < top) top = sel;
        if (sel >= top + ROWS) top = sel - ROWS + 1;
        s_menu.render([&](Gfx &g) {
            g.fill(0, 0, LCD_W, 16, 0x18E3);
            g.fill(0, 0, 3, 16, 0x2D7F);
            g.text(8, 8, title, &F::Font2, col::TEXT, lgfx::middle_left);
            for (int i = 0; i < ROWS && top + i < (int)items.size(); i++) {
                Item &it = items[top + i];
                int y = 18 + i * RH;
                bool on = top + i == sel;
                if (on) g.round(2, y, LCD_W - 4, RH - 1, 4, col::CARD2);
                g.text(8, y + RH / 2, it.label.c_str(), &F::Font2, on ? col::TEXT : col::DIM, lgfx::middle_left);
                if (it.value) {
                    char vb[48];
                    snprintf(vb, sizeof vb, on && it.change ? "< %s >" : "%s", it.value().c_str());
                    g.text(LCD_W - 8, y + RH / 2, vb, &F::Font0, on ? 0x2D7F : col::FAINT, lgfx::middle_right);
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
    panel::invalidate();
}

void help()
{
    s_menu.begin(&lcd::dev());
    s_menu.render([](Gfx &g) {
        g.fill(0, 0, LCD_W, 14, 0x18E3);
        g.text(6, 7, "Controls", &F::Font2, col::TEXT, lgfx::middle_left);
        static const char *const L[][2] = {
            {"Yoke", "; . , /  or  E S A D  (Shift fine)"}, {"Throttle", "1 idle ... 0 full,  - = steps"},
            {"Flaps", "F down, R up (0 10 20 30)"}, {"Trim / rudder", "[ ]  /  Z X"},
            {"Brakes / park", "Space or B  /  P"}, {"View / look", "V  /  Fn + arrows, Fn - = zoom"},
            {"Panel pages", "Tab (map: Fn - = zoom)"}, {"Tilt to fly", "T on/off, C center"},
            {"Pause / menu", "G0 or P... / `   Enter: restart"},
        };
        for (int i = 0; i < 9; i++) {
            g.text(4, 17 + i * 13, L[i][0], &F::Font0, 0x2D7F);
            g.text(84, 17 + i * 13, L[i][1], &F::Font0, col::TEXT);
        }
    }, 0, LCD_H, true, [] { lcd::lock(); }, [] { lcd::unlock(); });
    kbd::flush_events();
    kbd::Event e;
    while (!kbd::next_event(&e, 100)) {}
    s_menu.end();
    panel::invalidate();
}

void main_menu()
{
    bool was = sim::paused;
    sim::paused = true;
    static const char *const VIEWS[VIEW_COUNT] = {"Cockpit", "Chase", "Tower"};
    std::vector<Item> v;
    v.push_back({"Resume", nullptr, nullptr, [] { return true; }});
    v.push_back({"Free flight", [] { return std::string(sim::start_name(s_start)); },
                 [](int d) { s_start = (s_start + sim::START_COUNT + d) % sim::START_COUNT; },
                 [] { mission::begin(mission::M_FREE, s_start); return true; }});
    v.push_back({"Landing challenge", [] { char b[16]; snprintf(b, sizeof b, "best %.0f", sim::S.best_landing); return std::string(b); },
                 nullptr, [] { mission::begin(mission::M_CHALLENGE); return true; }});
    v.push_back({"Flight school", [] { return std::to_string(s_lesson + 1) + " " + mission::lesson_title(s_lesson); },
                 [](int d) { s_lesson = (s_lesson + mission::M_LESSONS + d) % mission::M_LESSONS; },
                 [] { mission::begin(mission::M_LESSON, s_lesson); return true; }});
    v.push_back({"View", [] { return std::string(VIEWS[sim::S.view % VIEW_COUNT]); },
                 [](int d) { sim::S.view = (uint8_t)((sim::S.view + VIEW_COUNT + d) % VIEW_COUNT); }, nullptr});
    v.push_back({"Time of day", [] { return std::string(sim::S.tod ? "Sunset" : "Day"); }, [](int) { sim::S.tod ^= 1; }, nullptr});
    v.push_back({"Weather", [] { static const char *const W[4] = {"Clear", "Scattered", "Broken", "Overcast"}; return std::string(W[sim::S.weather & 3]); },
                 [](int d) { sim::S.weather = (uint8_t)((sim::S.weather + 4 + d) % 4); }, nullptr});
    v.push_back({"Detail", [] { static const char *const D[3] = {"Fast", "Balanced", "Sharp"}; return std::string(D[sim::S.detail % 3]); },
                 [](int d) { sim::S.detail = (uint8_t)((sim::S.detail + 3 + d) % 3); }, nullptr});
    v.push_back({"Auto-rudder", [] { return std::string(sim::S.auto_rudder ? "On" : "Off"); }, [](int) { sim::S.auto_rudder ^= 1; }, nullptr});
    v.push_back({"Tilt to fly", [] { return std::string(!imu::ok() ? "no sensor" : sim::S.tilt ? "On" : "Off"); },
                 [](int) { if (imu::ok()) { sim::S.tilt ^= 1; input::center_tilt(); } }, nullptr});
    v.push_back({"Tilt pitch", [] { return std::string(sim::S.tilt_inv_pitch ? "Inverted" : "Normal"); }, [](int) { sim::S.tilt_inv_pitch ^= 1; }, nullptr});
    v.push_back({"Tilt roll", [] { return std::string(sim::S.tilt_inv_roll ? "Inverted" : "Normal"); }, [](int) { sim::S.tilt_inv_roll ^= 1; }, nullptr});
    v.push_back({"HUD on big screen", [] { return std::string(sim::S.hud ? "On" : "Off"); }, [](int) { sim::S.hud ^= 1; }, nullptr});
    v.push_back({"Volume", [] { return std::to_string(sim::S.volume); },
                 [](int d) { int x = sim::S.volume + d * 10; sim::S.volume = (uint8_t)(x < 0 ? 0 : x > 100 ? 100 : x); }, nullptr});
    v.push_back({"Controls help", nullptr, nullptr, [] { help(); return false; }});
    run_menu("microDeck Flight", v);
    sim::save_settings();
    sim::paused = was && sim::F.crashed ? true : false;
}

void on_key(const kbd::Event &e)
{
    using namespace kbd;
    Controls &C = sim::C;
    if (e.fn) {
        if (e.key == K_MINUS || e.key == K_EQUAL) {
            int d = e.key == K_EQUAL ? 1 : -1;
            if (panel::page() == 2) panel::map_zoom(d);
            else { sim::S.zoom *= d > 0 ? 1.25f : 0.8f; if (sim::S.zoom < 1) sim::S.zoom = 1; if (sim::S.zoom > 4) sim::S.zoom = 4; }
        }
        return;
    }
    if (e.key >= K_1 && e.key <= K_0 && !e.repeat) {
        static const float T[10] = {0, 0.15f, 0.3f, 0.45f, 0.6f, 0.7f, 0.8f, 0.9f, 0.95f, 1.0f};
        C.throttle = T[e.key - K_1];
        return;
    }
    if (e.key == K_MINUS || e.key == K_EQUAL) {
        float t = C.throttle + (e.key == K_EQUAL ? 0.05f : -0.05f);
        C.throttle = t < 0 ? 0 : t > 1 ? 1 : t;
        return;
    }
    if (e.repeat) return;
    switch (e.key) {
        case K_F: if (C.flaps < 3) C.flaps++; wire::msg(0, 2, C.flaps == 1 ? "Flaps 10" : C.flaps == 2 ? "Flaps 20" : "Flaps 30"); break;
        case K_R: if (C.flaps > 0) C.flaps--; wire::msg(0, 2, C.flaps == 0 ? "Flaps up" : C.flaps == 1 ? "Flaps 10" : "Flaps 20"); break;
        case K_P: C.park = !C.park; wire::msg(0, 2, C.park ? "Parking brake on" : "Parking brake off"); break;
        case K_G0: sim::paused = !sim::paused; break;
        case K_V: sim::S.view = (uint8_t)((sim::S.view + 1) % VIEW_COUNT); break;
        case K_H: sim::S.hud ^= 1; break;
        case K_T:
            if (imu::ok()) { sim::S.tilt ^= 1; input::center_tilt(); wire::msg(0, 3, sim::S.tilt ? "Tilt to fly: on (hold level now)" : "Tilt to fly: off"); }
            else wire::msg(2, 3, "No motion sensor found");
            break;
        case K_C: input::center_tilt(); wire::msg(0, 2, "Tilt centered"); break;
        case K_TAB: panel::next_page(); break;
        case K_ENTER:   // after a crash (or to retry a lesson / the challenge): start this flight again
            if (sim::F.crashed || mission::mode() != mission::M_FREE) {
                sim::paused = false;
                mission::restart_same();
                wire::msg(0, 3, "Restarting...");
            }
            break;
        case K_GRAVE: main_menu(); break;
        default: break;
    }
}

}  // namespace

extern "C" void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    hw::init();
    lcd::init();
    lcd::brightness(80);
    kbd::init();
    sim::load_settings();
    imu::init();
    audio::init(32000);
    audio::set_volume(10);
    sim::start();
    sound::start();
    wire::start();
    tdk_return_start();   // hold G0 for 2 s: back to TinyDeck Home
    panel::init();
    xTaskCreatePinnedToCore(input_task, "input", 4096, nullptr, 15, nullptr, 0);
    ESP_LOGI("flight", "free RAM %u B", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    wire::msg(1, 6, "microDeck Flight: Cessna 172. ` for the menu");
    uint32_t last_draw = 0, last_mission = 0;
    for (;;) {
        kbd::Event ev;
        while (kbd::next_event(&ev, 0)) on_key(ev);
        int tap;
        while (wire::next_tap(&tap)) {
            if (tap == 0) sim::S.view = (uint8_t)((sim::S.view + 1) % VIEW_COUNT);
            else main_menu();
        }
        // look around: Fn + arrows while held, back to straight ahead when let go
        uint64_t h = kbd::held();
        bool fn = kbd::is_held(h, kbd::K_FN);
        float ty = 0, tp = 0;
        if (fn && kbd::is_held(h, kbd::K_COMMA)) ty = -90;
        if (fn && kbd::is_held(h, kbd::K_SLASH)) ty = 90;
        if (fn && kbd::is_held(h, kbd::K_SEMI)) tp = 30;
        if (fn && kbd::is_held(h, kbd::K_DOT)) tp = -30;
        ty += wire::touch_look_yaw;
        tp += wire::touch_look_pitch;
        sim::look_yaw += (ty - sim::look_yaw) * 0.12f;
        sim::look_pitch += (tp - sim::look_pitch) * 0.12f;
        uint32_t now = hw::millis();
        if (now - last_mission >= 50) { last_mission = now; mission::tick(); }
        if (now - last_draw >= 33) { last_draw = now; panel::render(); }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
