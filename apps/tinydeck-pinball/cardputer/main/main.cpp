// TinyDeck Pinball: "Nebula", a pinball table across both screens of the TinyDeck.
//
//   Cardputer core 0   physics (2000 steps a second), flippers and keys, the rules, the link to the CYD
//   Cardputer core 1   the lower screen (flippers), the sound
//   CYD                the upper playfield, lamps and score display, drawn on both its cores (../cyd)
#include "tdk_return.h"
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "audio.h"
#include "imu.h"
#include "phys.h"
#include "game.h"
#include "lower.h"
#include "sound.h"
#include "wire.h"
#include "board.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include <functional>

using game::S;
static phys::Table T;
static portMUX_TYPE s_view_mux = portMUX_INITIALIZER_UNLOCKED;
static lower::View s_view;
static volatile bool s_menu;          // a menu has the Cardputer's screen and keys
static volatile bool s_cal;           // the screen-fitting pattern is up
volatile uint32_t g_lower_frames, g_lower_us, g_lower_px;

// ---------------------------------------------------------------- keys
static const uint8_t LEFT_KEYS[] = {kbd::K_FN, kbd::K_SHIFT, kbd::K_CTRL, kbd::K_OPT, kbd::K_ALT, kbd::K_TAB, kbd::K_Q, kbd::K_A, kbd::K_Z, kbd::K_1};
static const uint8_t RIGHT_KEYS[] = {kbd::K_ENTER, kbd::K_BS, kbd::K_BSLASH, kbd::K_QUOTE, kbd::K_SLASH, kbd::K_RBRACKET, kbd::K_LBRACKET,
                                     kbd::K_EQUAL, kbd::K_MINUS, kbd::K_SEMI, kbd::K_DOT, kbd::K_P, kbd::K_L, kbd::K_0};
static float physics_gap()   // the ball crosses a shortened gap unless asked for the real one
{
    if (S.pad[0] == 1) return S.gap_mm;
    float g = S.gap_mm * 0.4f;
    return g < 6 ? (S.gap_mm < 6 ? S.gap_mm : 6) : g;
}
static bool any(uint64_t h, const uint8_t *k, int n)
{
    for (int i = 0; i < n; i++) if (kbd::is_held(h, k[i])) return true;
    return false;
}

// ---------------------------------------------------------------- the physics task: 1000 times a second
static void physics_task(void *)
{
    TickType_t last = xTaskGetTickCount();
    uint32_t n = 0;
    bool space_was = false;
    float ax0 = 0, ay0 = 0, az0 = 0;
    bool imu_init = false;
    float shake_cool = 0;
    uint32_t over = 0, maxus = 0, held_ms[2] = {0, 0}, presses[2] = {0, 0};
    bool was[2] = {false, false};
    int64_t tprev = esp_timer_get_time();
    for (;;) {
        vTaskDelayUntil(&last, 1);
        n++;
        int64_t tnow = esp_timer_get_time();
        uint32_t gap = (uint32_t)(tnow - tprev);
        tprev = tnow;
        if (gap > 1500) over++;
        if (gap > maxus) maxus = gap;
        kbd::poll();
        wire::poll();
        uint64_t h = kbd::held();
        bool play = !s_menu && !s_cal && !game::paused();
        bool L = play && any(h, LEFT_KEYS, sizeof LEFT_KEYS);
        bool R = play && any(h, RIGHT_KEYS, sizeof RIGHT_KEYS);
        T.flip(0, L);
        T.flip(1, R);
        bool cur[2] = {L, R};
        for (int k = 0; k < 2; k++) {
            if (cur[k] && !was[k]) presses[k]++;
            held_ms[k] = cur[k] ? held_ms[k] + 1 : 0;
            if (held_ms[k] == 4000) kbd::dump(k ? "right flipper held 4 s" : "left flipper held 4 s");
            was[k] = cur[k];
        }
        if (n % 5000 == 0) {
            uint32_t lf = g_lower_frames ? g_lower_frames : 1;
            ESP_LOGI("pb", "lower draws %u a second, %u us and %u px each | physics late %u/5000, worst %u us | sound %u%% of a core | flips L%u R%u | mode %d tilt %d",
                     (unsigned)(g_lower_frames / 5), (unsigned)(g_lower_us / lf), (unsigned)(g_lower_px / lf), (unsigned)over, (unsigned)maxus, (unsigned)(sound::busy_us() / 50000), (unsigned)presses[0], (unsigned)presses[1], (int)game::mode(), (int)T.tilted);
            g_lower_frames = 0; g_lower_us = 0; g_lower_px = 0; over = 0; maxus = 0; presses[0] = presses[1] = 0;
        }
        // the plunger: hold Space to draw it back, let go to fire. (In play, Space shoves the table.)
        bool space = play && kbd::is_held(h, kbd::K_SPACE) && game::mode() == game::M_PLAY;
        if (space && !space_was) {
            if (T.ball_on_plunger()) { T.pulling = true; sound::play(sound::S_PULL, 0.5f); }
            else { T.nudge(0, -110); game::nudge(1.0f); sound::play(sound::S_HIT_RUBBER, 0.6f); }
        }
        if (!space && space_was) T.release_plunger();
        space_was = space;
        // shake the deck to nudge (the motion sensor)
        if (shake_cool > 0) shake_cool -= 0.001f;
        if (n % 10 == 0 && imu::ok() && play && S.shake) {
            float ax, ay, az;
            if (imu::read(&ax, &ay, &az)) {
                if (!imu_init) { ax0 = ax; ay0 = ay; az0 = az; imu_init = true; }
                float hx = ax - ax0, hy = ay - ay0, hz = az - az0;
                ax0 += hx * 0.05f; ay0 += hy * 0.05f; az0 += hz * 0.05f;
                float m = sqrtf(hx * hx + hy * hy + hz * hz);
                if (m > 1.1f && shake_cool <= 0 && game::mode() == game::M_PLAY) {
                    float k = fminf(m, 1.5f);
                    T.nudge(-hx / m * 90 * k, (hy / m * 60 - 40) * k);
                    game::nudge(0.8f * k);
                    shake_cool = 0.25f;
                }
            }
        }
        // the table
        if (play) {
            T.step(0.0005f);
            T.step(0.0005f);
            phys::Event e;
            while (T.next_event(&e)) game::on_event(e);
        }
        game::tick(0.001f);
        // the rolling sound: the fastest ball
        float fast = 0;
        for (const phys::Ball &b : T.ball)
            if (b.mode == phys::BM_FREE) fast = fmaxf(fast, sqrtf(b.vx * b.vx + b.vy * b.vy));
        sound::roll(play ? fast : 0, 0);
        // to the CYD: the balls 500 times a second, the lamps 60, the display when it changes
        if (n % 2 == 0) {
            pb_balls_t m = {};
            m.t_us = (uint32_t)esp_timer_get_time();
            for (int i = 0; i < PB_MAXBALLS; i++) {
                const phys::Ball &b = T.ball[i];
                if (b.mode == phys::BM_OFF || b.y > PB_TOP_H + 40) continue;
                pb_ball_t &o = m.b[m.n++];
                o.x = (int16_t)(b.x * 8); o.y = (int16_t)(b.y * 8);
                bool moving = b.mode == phys::BM_FREE && play;
                o.vx = (int16_t)(moving ? b.vx : 0); o.vy = (int16_t)(moving ? b.vy : 0);
            }
            m.flags = (T.tilted ? PBF_TILT : 0) | (game::mode() == game::M_ATTRACT ? PBF_ATTRACT : 0);
            m.plunger = (uint16_t)(T.pull * 1000);
            m.spinner = (uint16_t)(fmodf(game::spinner, 1.f) * 65535);
            wire::send(PB_BALLS, &m, sizeof m);
        }
        bool all = wire::wants_all();
        if (n % 16 == 0 || all) {
            pb_lamps_t l;
            memcpy(l.level, game::lamp, sizeof l.level);
            l.gi = game::gi;
            wire::send(PB_LAMPS, &l, sizeof l);
        }
        if (game::dmd_changed() || n % 500 == 0 || all) wire::send(PB_DMD, &game::dmd(), sizeof(pb_dmd_t));
        pb_pop_t pp;
        while (game::next_pop(&pp)) wire::send(PB_POP, &pp, sizeof pp);
        if ((n % 50 == 0) || all) {
            pb_cal_t c = {S.gap_mm, S.off_mm, (uint8_t)(s_cal ? 1 : 0), {0, 0, 0}};
            wire::send(PB_CAL, &c, sizeof c);
        }
        // what the lower screen should show
        lower::View v;
        for (int i = 0; i < PB_MAXBALLS; i++) {
            v.bx[i] = T.ball[i].x; v.by[i] = T.ball[i].y;
            bool mv = T.ball[i].mode == phys::BM_FREE && play;
            v.bvx[i] = mv ? T.ball[i].vx : 0; v.bvy[i] = mv ? T.ball[i].vy : 0;
            v.bon[i] = T.ball[i].mode != phys::BM_OFF && T.ball[i].y > T.oy - 20;
        }
        v.fa[0] = T.fl[0].a; v.fa[1] = T.fl[1].a;
        memcpy(v.lamp, game::lamp, sizeof v.lamp);
        v.gi = game::gi;
        v.ox = T.ox; v.oy = T.oy;
        v.cal = s_cal;
        portENTER_CRITICAL(&s_view_mux);
        s_view = v;
        portEXIT_CRITICAL(&s_view_mux);
    }
}

// ---------------------------------------------------------------- the lower screen, as fast as it goes
static void render_task(void *)
{
    for (;;) {
        if (s_menu) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        lower::View v;
        portENTER_CRITICAL(&s_view_mux);
        v = s_view;
        portEXIT_CRITICAL(&s_view_mux);
        int64_t t0 = esp_timer_get_time();
        int px = lower::frame(v);
        if (px) { g_lower_frames = g_lower_frames + 1; g_lower_us = g_lower_us + (uint32_t)(esp_timer_get_time() - t0); g_lower_px = g_lower_px + px; }
        vTaskDelay(1);
    }
}

// ---------------------------------------------------------------- menus
namespace {

Surface s_surf(LCD_W, LCD_H, 15);
const uint16_t BG = 0x0843, ACC = 0xC45F, TXT = 0xEF7D, DIMC = 0x8C71;

struct Item {
    std::string label;
    std::function<std::string()> value;
    std::function<void(int)> change;
    std::function<bool()> action;
};

void enter_menu()
{
    s_menu = true;
    vTaskDelay(pdMS_TO_TICKS(30));   // the render task lets go of the screen
    s_surf.begin(&lcd::dev());
    s_surf.invalidate();
    kbd::flush_events();
}
void leave_menu()
{
    s_surf.end();
    lower::redraw();
    kbd::flush_events();
    s_menu = false;
}

void run_menu(const char *title, std::vector<Item> &items)
{
    int sel = 0, top = 0;
    const int ROWS = 7, RH = 16;
    for (;;) {
        if (sel < top) top = sel;
        if (sel >= top + ROWS) top = sel - ROWS + 1;
        s_surf.render([&](Gfx &g) {
            g.fill(0, 0, LCD_W, LCD_H, BG);
            g.fill(0, 0, LCD_W, 16, 0x10A6);
            g.fill(0, 0, 3, 16, ACC);
            g.text(8, 8, title, &F::Font2, TXT, lgfx::middle_left);
            for (int i = 0; i < ROWS && top + i < (int)items.size(); i++) {
                Item &it = items[top + i];
                int y = 18 + i * RH;
                bool on = top + i == sel;
                if (on) g.round(2, y, LCD_W - 4, RH - 1, 4, 0x2128);
                g.text(8, y + RH / 2, it.label.c_str(), &F::Font2, on ? TXT : DIMC, lgfx::middle_left);
                if (it.value) {
                    char vb[48];
                    snprintf(vb, sizeof vb, on && it.change ? "< %s >" : "%s", it.value().c_str());
                    g.text(LCD_W - 8, y + RH / 2, vb, &F::Font0, on ? ACC : 0x6B4D, lgfx::middle_right);
                }
            }
        }, 0, LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); });
        kbd::Event e;
        if (!kbd::next_event(&e, 40)) continue;
        Item &it = items[sel];
        switch (e.nav) {
            case kbd::N_UP: sel = (sel + (int)items.size() - 1) % (int)items.size(); sound::play(sound::S_CLICK); break;
            case kbd::N_DOWN: sel = (sel + 1) % (int)items.size(); sound::play(sound::S_CLICK); break;
            case kbd::N_LEFT: case kbd::N_RIGHT: if (it.change) { it.change(e.nav == kbd::N_LEFT ? -1 : 1); sound::play(sound::S_BONUS_TICK, 0.6f); } break;
            case kbd::N_OK:
                if (it.action) { if (it.action()) return; }
                else if (it.change) it.change(1);
                break;
            case kbd::N_BACK: return;
            default: break;
        }
    }
}

void help()
{
    s_surf.render([](Gfx &g) {
        g.fill(0, 0, LCD_W, LCD_H, BG);
        g.fill(0, 0, LCD_W, 14, 0x10A6);
        g.text(6, 7, "How to play", &F::Font2, ACC, lgfx::middle_left);
        static const char *const L[][2] = {
            {"Left flipper", "Shift Fn Ctrl Tab Q A Z"}, {"Right flipper", "Enter Bksp / ' ; . P L"},
            {"Launch", "hold Space, let go"}, {"Nudge", "Space in play, or X / M"},
            {"", "or shake (menu: on)"}, {"Menu", "` or the G0 button"},
            {"Lock 2 balls", "targets, then black hole"}, {"Lanes", "flippers move the lit lanes"},
        };
        for (int i = 0; i < 8; i++) {
            g.text(4, 20 + i * 14, L[i][0], &F::Font0, ACC);
            g.text(84, 20 + i * 14, L[i][1], &F::Font0, TXT);
        }
    }, 0, LCD_H, true, [] { lcd::lock(); }, [] { lcd::unlock(); });
    kbd::flush_events();
    kbd::Event e;
    while (!kbd::next_event(&e, 100)) {}
}

// fit the screens: line the patterns up across the gap
void fit_screens()
{
    float gap0 = S.gap_mm, off0 = S.off_mm;
    s_surf.end();
    lower::redraw();
    s_menu = false;
    s_cal = true;
    kbd::flush_events();
    char a[32], b[32];
    for (;;) {
        snprintf(a, sizeof a, "GAP %.1f MM", S.gap_mm);
        snprintf(b, sizeof b, "OFFSET %.1f MM LEFT", S.off_mm);
        game::message(a, b, 2);
        kbd::Event e;
        if (!kbd::next_event(&e, 100)) continue;
        bool changed = true;
        if (e.nav == kbd::N_LEFT) S.off_mm += 0.25f;
        else if (e.nav == kbd::N_RIGHT) S.off_mm -= 0.25f;
        else if (e.nav == kbd::N_UP) S.gap_mm -= 0.5f;
        else if (e.nav == kbd::N_DOWN) S.gap_mm += 0.5f;
        else if (e.nav == kbd::N_OK) break;
        else if (e.nav == kbd::N_BACK) { S.gap_mm = gap0; S.off_mm = off0; break; }
        else changed = false;
        if (S.gap_mm < 0) S.gap_mm = 0;
        if (S.gap_mm > 45) S.gap_mm = 45;
        if (S.off_mm < -15) S.off_mm = -15;
        if (S.off_mm > 25) S.off_mm = 25;
        if (changed) {
            game::pause(true);
            vTaskDelay(pdMS_TO_TICKS(4));
            T.build(physics_gap(), S.off_mm);
            game::pause(false);
            sound::play(sound::S_BONUS_TICK, 0.6f);
        }
    }
    s_cal = false;
    game::message("SCREENS FITTED", "", 1.5f);
    game::save_settings();
    enter_menu();
}

void main_menu()
{
    bool was = game::paused();
    game::pause(true);
    enter_menu();
    static const char *const SPEED[3] = {"Gentle", "Normal", "Fast"};
    static const char *const SENS[3] = {"Forgiving", "Normal", "Strict"};
    std::vector<Item> v;
    bool quit = false;
    v.push_back({"Back to the table", nullptr, nullptr, [] { return true; }});
    v.push_back({"New game", nullptr, nullptr, [&] { quit = true; return true; }});
    v.push_back({"Volume", [] { return std::to_string(S.volume); },
                 [](int d) { int x = S.volume + d; S.volume = (uint8_t)(x < 0 ? 0 : x > 10 ? 10 : x); sound::volume(S.volume); }, nullptr});
    v.push_back({"Music", [] { return S.music ? std::to_string(S.music) : std::string("off"); },
                 [](int d) { int x = S.music + d; S.music = (uint8_t)(x < 0 ? 0 : x > 10 ? 10 : x); sound::music_level(S.music); }, nullptr});
    v.push_back({"Balls per game", [] { return std::to_string(S.balls); }, [](int) { S.balls = S.balls == 3 ? 5 : 3; }, nullptr});
    v.push_back({"Table speed", [] { return std::string(SPEED[S.speed % 3]); },
                 [](int d) { S.speed = (uint8_t)((S.speed + 3 + d) % 3); T.g = game::gravity(); }, nullptr});
    v.push_back({"Gap crossing", [] { return std::string(S.pad[0] == 1 ? "Real" : "Short"); },
                 [](int) { S.pad[0] = S.pad[0] == 1 ? 0 : 1; game::pause(true); vTaskDelay(pdMS_TO_TICKS(4)); T.build(physics_gap(), S.off_mm); game::pause(false); }, nullptr});
    v.push_back({"Shake to nudge", [] { return std::string(!imu::ok() ? "no sensor" : S.shake ? "On" : "Off"); }, [](int) { S.shake ^= 1; }, nullptr});
    v.push_back({"Tilt", [] { return std::string(SENS[S.tilt_sense % 3]); }, [](int d) { S.tilt_sense = (uint8_t)((S.tilt_sense + 3 + d) % 3); }, nullptr});
    v.push_back({"Fit the screens", nullptr, nullptr, [] { fit_screens(); return false; }});
    v.push_back({"How to play", nullptr, nullptr, [] { help(); return false; }});
    v.push_back({"Clear high scores", nullptr, nullptr, [] {
        for (auto &h : game::hi) h.score = 0;
        game::save_settings();
        game::init(&T);
        return false;
    }});
    run_menu("TinyDeck Pinball", v);
    game::save_settings();
    leave_menu();
    game::pause(was);
    if (quit) game::start_game();
}

// a new high score: three letters, typed
void initials()
{
    char name[4] = {0, 0, 0, 0};
    int n = 0;
    kbd::flush_events();
    lower::text("NEW HIGH SCORE", "type your initials, Enter");
    for (;;) {
        char shown[8];
        snprintf(shown, sizeof shown, "%c %c %c", n > 0 ? name[0] : '_', n > 1 ? name[1] : '_', n > 2 ? name[2] : '_');
        game::message("ENTER INITIALS", shown, 2);
        kbd::Event e;
        if (!kbd::next_event(&e, 100)) continue;
        if (e.key == kbd::K_BS && n > 0) { name[--n] = 0; sound::play(sound::S_CLICK); }
        else if (e.key == kbd::K_ENTER && n > 0) break;
        else if (e.ch && n < 3 && ((e.ch >= 'a' && e.ch <= 'z') || (e.ch >= 'A' && e.ch <= 'Z') || (e.ch >= '0' && e.ch <= '9'))) {
            name[n++] = (char)(e.ch >= 'a' && e.ch <= 'z' ? e.ch - 32 : e.ch);
            sound::play(sound::S_BONUS_TICK, 0.7f, 1 + n * 0.1f);
        }
    }
    lower::text(nullptr, nullptr);
    game::entry_done(name);
    game::message("WELL PLAYED", name, 2.5f);
}

}  // namespace

extern "C" void app_main(void)
{
    tdk_return_start();   // from TinyDeck Home: hold G0 for 2 s to go back
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    hw::init();
    lcd::init();
    lcd::brightness(85);
    kbd::init();
    imu::init();
    audio::init(32000);
    audio::set_volume(10);
    game::init(&T);
    T.build(physics_gap(), S.off_mm);
    sound::start();
    sound::volume(S.volume);
    sound::music_level(S.music);
    sound::music(sound::T_ATTRACT);
    lower::init();
    wire::start();
    xTaskCreatePinnedToCore(physics_task, "physics", 6144, nullptr, 20, nullptr, 0);
    xTaskCreatePinnedToCore(render_task, "lower", 6144, nullptr, 5, nullptr, 1);
    ESP_LOGI("pinball", "free RAM %u B", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    for (;;) {
        kbd::Event ev;
        if (!kbd::next_event(&ev, 20)) {
            if (game::mode() == game::M_ENTRY) initials();
            continue;
        }
        if (ev.key == kbd::K_GRAVE || ev.key == kbd::K_G0) { main_menu(); continue; }
        if (game::mode() == game::M_ENTRY) { initials(); continue; }
        if (game::mode() == game::M_ATTRACT && (ev.key == kbd::K_SPACE || ev.key == kbd::K_ENTER) && !ev.repeat) { game::start_game(); continue; }
        if (game::mode() == game::M_PLAY && !ev.repeat) {
            if (ev.key == kbd::K_X) { T.nudge(75, -40); game::nudge(1.0f); sound::play(sound::S_HIT_RUBBER, 0.6f); }
            if (ev.key == kbd::K_M) { T.nudge(-75, -40); game::nudge(1.0f); sound::play(sound::S_HIT_RUBBER, 0.6f); }
        }
    }
}
