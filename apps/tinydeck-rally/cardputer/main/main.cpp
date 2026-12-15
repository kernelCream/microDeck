// TinyDeck Rally: a rally game for the Cardputer ADV + CYD.
//
//   Cardputer core 0   car physics (500 Hz), keyboard and tilt, the link, the driving screen, menus
//   Cardputer core 1   engine, turbo, gravel and tyre sounds
//   CYD                the stage in 3D around the car, on both of its cores (../cyd)
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "audio.h"
#include "imu.h"
#include "board.h"
#include "game.h"
#include "input.h"
#include "sound.h"
#include "wire.h"
#include "tdk_return.h"
#include "ui.h"
#include "gfx.h"
#include "rally.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <math.h>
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

namespace {

Screen s_menu(LCD_W, LCD_H, 15);

struct Item {
    std::string label;
    std::function<std::string()> value;
    std::function<void(int)> change;
    std::function<bool()> action;
    std::function<uint16_t()> colour;   // the value's colour (medals)
};

void fmt_time(char *b, int n, float t)
{
    int m = (int)(t / 60);
    snprintf(b, n, "%d:%05.2f", m, t - m * 60);
}

// a list of items: up/down to choose, left/right to change, Enter to do, ` or Esc to go back
// returns false when backed out of
bool run_menu(const char *title, std::vector<Item> &items, int *selp = nullptr, std::function<void(Gfx &, int)> extra = nullptr)
{
    int sel = selp ? *selp : 0, top = 0;
    const int ROWS = 7, RHT = 16;
    bool result = false;
    s_menu.begin(&lcd::dev());
    s_menu.invalidate();
    kbd::flush_events();
    for (;;) {
        if (sel < top) top = sel;
        if (sel >= top + ROWS) top = sel - ROWS + 1;
        s_menu.render([&](Gfx &g) {
            g.fill(0, 0, LCD_W, 16, 0x18E3);
            g.fill(0, 0, 3, 16, col::ORA);
            g.text(8, 8, title, &F::Font2, col::TEXT, lgfx::middle_left);
            if (!wire::connected()) g.text(LCD_W - 4, 8, "Core 2 not connected", &F::Font0, col::RED, lgfx::middle_right);
            for (int i = 0; i < ROWS && top + i < (int)items.size(); i++) {
                Item &it = items[top + i];
                int y = 18 + i * RHT;
                bool on = top + i == sel;
                if (on) g.round(2, y, LCD_W - 4, RHT - 1, 4, col::CARD2);
                g.text(8, y + RHT / 2, it.label.c_str(), &F::Font2, on ? col::TEXT : col::DIM, lgfx::middle_left);
                if (it.value) {
                    char vb[48];
                    snprintf(vb, sizeof vb, on && it.change ? "< %s >" : "%s", it.value().c_str());
                    uint16_t c = it.colour ? it.colour() : on ? col::ORA : col::FAINT;
                    g.text(LCD_W - 8, y + RHT / 2, vb, &F::Font0, c, lgfx::middle_right);
                }
            }
            if (extra) extra(g, sel);
        }, 0, LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); });
        kbd::Event e;
        if (!kbd::next_event(&e, 40)) continue;
        Item &it = items[sel];
        if (e.key == kbd::K_GRAVE || e.key == kbd::K_G0) e.nav = kbd::N_BACK;
        switch (e.nav) {
            case kbd::N_UP: sel = (sel + (int)items.size() - 1) % (int)items.size(); break;
            case kbd::N_DOWN: sel = (sel + 1) % (int)items.size(); break;
            case kbd::N_LEFT: case kbd::N_RIGHT: if (it.change) it.change(e.nav == kbd::N_LEFT ? -1 : 1); break;
            case kbd::N_OK:
                if (it.action) { if (it.action()) { result = true; goto done; } }
                else if (it.change) it.change(1);
                break;
            case kbd::N_BACK: goto done;
            default: break;
        }
    }
done:
    if (selp) *selp = sel;
    s_menu.end();
    ui::invalidate();
    return result;
}

void help()
{
    s_menu.begin(&lcd::dev());
    s_menu.render([](Gfx &g) {
        g.fill(0, 0, LCD_W, 14, 0x18E3);
        g.text(6, 7, "Controls", &F::Font2, col::TEXT, lgfx::middle_left);
        static const char *const L[][2] = {
            {"Steer", ",  /  (arrows)   or  A  D"},  {"Throttle", ";  (up)  or  W"},
            {"Brake / reverse", ".  (down)  or  S"}, {"Handbrake", "Space  (or Alt / Opt)"},
            {"Gears (manual)", "E up,  Q down,  M auto/manual"}, {"Camera", "C,  or tap the big screen"},
            {"Back on the road", "R  (+5 s)"},       {"Tilt steering", "T on/off (hold level)"},
            {"Pause / menu", "G0 or `      Restart: Enter"},
        };
        for (int i = 0; i < 9; i++) {
            g.text(4, 17 + i * 13, L[i][0], &F::Font0, col::ORA);
            g.text(96, 17 + i * 13, L[i][1], &F::Font0, col::TEXT);
        }
    }, 0, LCD_H, true, [] { lcd::lock(); }, [] { lcd::unlock(); });
    kbd::flush_events();
    kbd::Event e;
    while (!kbd::next_event(&e, 100)) {}
    s_menu.end();
    ui::invalidate();
}

void settings_menu()
{
    using namespace game;
    static const char *const CAMS[CAM_COUNT] = {"Chase", "Near chase", "Bonnet", "Bumper", "Helicopter"};
    static const char *const AS[3] = {"Full (ABS, TC, help)", "Some (ABS)", "Off (pro)"};
    std::vector<Item> v;
    v.push_back({"Assists", [] { return std::string(AS[S.assists % 3]); }, [](int d) { S.assists = (uint8_t)((S.assists + 3 + d) % 3); }, nullptr, nullptr});
    v.push_back({"Gearbox", [] { return std::string(S.manual ? "Manual (E/Q)" : "Automatic"); }, [](int) { S.manual ^= 1; }, nullptr, nullptr});
    v.push_back({"Camera", [] { return std::string(CAMS[S.cam % CAM_COUNT]); }, [](int d) { S.cam = (uint8_t)((S.cam + CAM_COUNT + d) % CAM_COUNT); }, nullptr, nullptr});
    v.push_back({"Ghost of best run", [] { return std::string(S.ghost ? "On" : "Off"); }, [](int) { S.ghost ^= 1; }, nullptr, nullptr});
    v.push_back({"Tilt steering", [] { return std::string(!imu::ok() ? "no sensor" : S.tilt ? "On" : "Off"); },
                 [](int) { if (imu::ok()) { S.tilt ^= 1; input::center_tilt(); } }, nullptr, nullptr});
    v.push_back({"Tilt direction", [] { return std::string(S.tilt_inv ? "Inverted" : "Normal"); }, [](int) { S.tilt_inv ^= 1; }, nullptr, nullptr});
    v.push_back({"Volume", [] { return std::to_string(S.volume); },
                 [](int d) { int x = S.volume + d * 10; S.volume = (uint8_t)(x < 0 ? 0 : x > 100 ? 100 : x); }, nullptr, nullptr});
    v.push_back({"Controls help", nullptr, nullptr, [] { help(); return false; }, nullptr});
    run_menu("Settings", v);
    save_settings();
}

// load the stage on both chips; the CYD says when it's ready
void prepare_stage(int idx)
{
    if (idx != game::stage_idx || !g_stage.pt) {
        game::load_stage(idx);
        ui::stage_changed();
    }
    wire::stage(idx);
    if (!wire::connected()) return;
    uint32_t t0 = hw::millis();
    s_menu.begin(&lcd::dev());
    while (game::cyd_ready != idx && hw::millis() - t0 < 8000) {
        s_menu.render([&](Gfx &g) {
            g.fill(0, 0, LCD_W, LCD_H, col::BG);
            g.text(LCD_W / 2, 56, STAGES[idx].name, &F::FreeSansBold12pt7b, col::TEXT, lgfx::middle_center);
            g.text(LCD_W / 2, 80, "the big screen is building the stage...", &F::Font0, col::DIM, lgfx::middle_center);
        }, 0, LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); });
        if ((hw::millis() - t0) % 1000 < 40) wire::stage(idx);
        vTaskDelay(pdMS_TO_TICKS(40));
    }
    s_menu.end();
    ui::invalidate();
}

// returns true when a stage was chosen (and the countdown started)
bool stage_menu()
{
    using namespace game;
    static int sel = 0;
    sel = stage_idx;
    std::vector<Item> v;
    for (int i = 0; i < NSTAGES; i++) {
        char b[48];
        snprintf(b, sizeof b, "%d  %s", i + 1, STAGES[i].name);
        v.push_back({b,
                     [i] {
                         if (!unlocked(i)) return std::string("locked");
                         float t = S.best[i];
                         if (t <= 0) return std::string("new");
                         char tb[24];
                         fmt_time(tb, sizeof tb, t);
                         return std::string(tb) + " " + medal_name(medal_for(i, t));
                     },
                     nullptr,
                     [i] {
                         if (!unlocked(i)) return false;
                         prepare_stage(i);
                         go_countdown();
                         return true;
                     },
                     [i] { return unlocked(i) ? medal_colour(medal_for(i, S.best[i])) : (uint16_t)0x4208; }});
    }
    // the stage's facts and what the medals need, along the bottom
    auto extra = [](Gfx &g, int s) {
        const StageDef &d = STAGES[s];
        char b[64];
        g.fill(0, LCD_H - 18, LCD_W, 18, 0x18E3);
        static const char *const TW[4] = {"flowing", "twisty", "technical", "very technical"};
        snprintf(b, sizeof b, "%s, %s  %.1f km  %s", d.country, theme_name(d.theme), d.length / 1000, TW[d.twist & 3]);
        g.text(4, LCD_H - 13, b, &F::Font0, col::DIM, lgfx::middle_left);
        char m0[12], m1[12], m2[12], m3[12];
        fmt_time(m0, sizeof m0, d.medal[0]); fmt_time(m1, sizeof m1, d.medal[1]); fmt_time(m2, sizeof m2, d.medal[2]); fmt_time(m3, sizeof m3, d.medal[3]);
        int x = 4;
        const char *ms[4] = {m0, m1, m2, m3};
        for (int k = 0; k < 4; k++) {
            g.circle(x + 3, LCD_H - 4, 3, medal_colour(k + 1));
            g.text(x + 9, LCD_H - 4, ms[k], &F::Font0, col::TEXT, lgfx::middle_left);
            x += 59;
        }
    };
    std::vector<Item> *pv = &v;
    (void)pv;
    return run_menu("Choose a stage", v, &sel, extra);
}

void main_menu()
{
    using namespace game;
    bool racing = phase == PH_RACE || phase == PH_COUNTDOWN || phase == PH_FINISHED;
    paused = racing;
    std::vector<Item> v;
    bool chose = false;
    if (racing) {
        v.push_back({"Resume", nullptr, nullptr, [] { return true; }, nullptr});
        v.push_back({"Restart stage", nullptr, nullptr, [&chose] { go_countdown(); chose = true; return true; }, nullptr});
    }
    v.push_back({"Stages", nullptr, nullptr, [&chose] { if (stage_menu()) { chose = true; return true; } return false; }, nullptr});
    v.push_back({"Settings", nullptr, nullptr, [] { settings_menu(); return false; }, nullptr});
    v.push_back({"Controls", nullptr, nullptr, [] { help(); return false; }, nullptr});
    bool r = run_menu("microDeck Rally", v);
    if (!racing && !chose && !r) return;
    paused = false;
    (void)chose;
}

void on_key(const kbd::Event &e)
{
    using namespace kbd;
    using namespace game;
    if (e.repeat) return;
    switch (e.key) {
        case K_C: case K_V: S.cam = (uint8_t)((S.cam + 1) % CAM_COUNT); break;
        case K_E: if (S.manual) in.shift = 1; break;
        case K_Q: if (S.manual) in.shift = -1; break;
        case K_M: S.manual ^= 1; wire::banner(0, 1.5f, S.manual ? "Manual gearbox" : "Automatic gearbox"); break;
        case K_R: if (phase == PH_RACE) { reset_to_road(true); wire::banner(2, 1.5f, "Back on the road: +5 s"); } break;
        case K_T:
            if (imu::ok()) { S.tilt ^= 1; input::center_tilt(); wire::banner(0, 2, S.tilt ? "Tilt steering on" : "Tilt steering off"); }
            break;
        case K_ENTER: if (phase == PH_FINISHED || phase == PH_RACE) go_countdown(); break;
        case K_G0: if (phase == PH_RACE || phase == PH_COUNTDOWN) { paused = !paused; break; } main_menu(); break;
        case K_GRAVE: main_menu(); break;
        default: break;
    }
}

// beeps and big-screen banners for what happens on the stage
void announce()
{
    using namespace game;
    static int last_cd = -1, last_phase = -1;
    static float last_split[2];
    static const PaceNote *last_note;
    char b[64];
    if (phase == PH_COUNTDOWN) {
        int sec = (int)ceilf(countdown - 0.5f);
        if (sec != last_cd && sec <= 3) {
            last_cd = sec;
            if (sec > 0) { snprintf(b, sizeof b, "%d", sec); wire::banner(3, 0.9f, b); sound::beep(800, 0.15f); }
        }
    } else last_cd = -1;
    if (phase == PH_RACE && last_phase == PH_COUNTDOWN) { wire::banner(3, 0.8f, "GO"); sound::beep(1600, 0.4f); }
    for (int k = 0; k < 2; k++) {
        if (split_t[k] > 0 && last_split[k] == 0) {
            float best = S.best_split[stage_idx][k];
            char tb[16];
            fmt_time(tb, sizeof tb, split_t[k]);
            if (best > 0) snprintf(b, sizeof b, "Split %d  %s  %+.2f", k + 1, tb, split_t[k] - best);
            else snprintf(b, sizeof b, "Split %d  %s", k + 1, tb);
            wire::banner(best > 0 && split_t[k] < best ? 1 : best > 0 ? 2 : 0, 3, b);
            sound::beep(1200, 0.12f);
        }
        last_split[k] = split_t[k];
    }
    if (phase == PH_FINISHED && last_phase == PH_RACE) {
        char tb[16];
        fmt_time(tb, sizeof tb, finish_t);
        int m = medal_for(stage_idx, finish_t);
        snprintf(b, sizeof b, "FINISH  %s  %s", tb, m ? medal_name(m) : "");
        wire::banner(1, 6, b);
        sound::beep(1000, 0.6f);
    }
    // a soft tick when a new pace note comes up (higher for tighter corners)
    if (phase == PH_RACE) {
        const PaceNote *n[1];
        float d[1];
        if (upcoming_notes(n, d, 1) && n[0] != last_note && d[0] < fmaxf(70.0f, fabsf(car.speed) * 4.5f)) {
            last_note = n[0];
            if (n[0]->dir != 0 || (n[0]->flags & (NF_JUMP | NF_CREST))) sound::beep(n[0]->grade <= 2 ? 1500 : n[0]->grade <= 4 ? 1100 : 800, 0.05f, 0.3f);
        }
    }
    last_phase = phase;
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
    stage_noise_init();
    game::load_settings();
    imu::init();
    audio::init(32000);
    audio::set_volume(10);
    game::start();
    sound::start();
    wire::start();
    tdk_return_start();   // hold G0 for 2 s: back to TinyDeck Home
    ui::init();
    xTaskCreatePinnedToCore(input_task, "input", 4096, nullptr, 15, nullptr, 0);
    game::load_stage(0);
    ui::stage_changed();
    wire::stage(0);
    ESP_LOGI("rally", "free RAM %u B", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    main_menu();
    uint32_t last_draw = 0;
    for (;;) {
        kbd::Event ev;
        while (kbd::next_event(&ev, 0)) on_key(ev);
        int tap;
        while (wire::next_tap(&tap)) {
            if (tap == 0) game::S.cam = (uint8_t)((game::S.cam + 1) % CAM_COUNT);
            else if (game::phase == game::PH_RACE) game::paused = !game::paused;
        }
        if (game::phase == game::PH_MENU) main_menu();
        announce();
        uint32_t now = hw::millis();
        if (now - last_draw >= 33) { last_draw = now; ui::render(); }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
