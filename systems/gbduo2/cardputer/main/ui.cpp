// The Cardputer's own screen when no game picture is on it: the library, the pause menu, settings,
// progress and messages. Also the in-game loop of the UI task (menus, hotkeys, CYD requests).
#include "ui.h"
#include "lcd.h"
#include "kbd.h"
#include "emu.h"
#include "cydui.h"
#include "pages.h"
#include "cyd.h"
#include "audio.h"
#include "hw.h"
#include "library.h"
#include "palettes.h"
#include "settings.h"
#include "sdcard.h"
#include "board.h"
#include "gbcore.h"
#include "home.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <vector>
#include <string>
#include <functional>

static const char *TAG = "ui";

namespace ui {
namespace {

Surface s_surf(LCD_W, LCD_H, 15);
volatile uint64_t s_suppress;   // keys still held from a menu: kept from the game until released

void render(const std::function<void(Gfx &)> &draw, bool force = true)
{
    s_surf.render(draw, 0, LCD_H, force, [] { lcd::lock(); }, [] { lcd::unlock(); });
}

void draw_battery(Gfx &g, int x, int y)
{
    int p = hw::battery_pct();
    g.frame(x, y, 18, 9, 2, col::DIM);
    g.fill(x + 18, y + 2, 2, 5, col::DIM);
    if (p >= 0) g.fill(x + 2, y + 2, 14 * p / 100, 5, p < 15 ? col::RED : p < 35 ? col::YEL : col::GRN);
}

void title_bar(Gfx &g, const char *title, const char *right, uint16_t acc = col::ACCENT)
{
    g.fill(0, 0, LCD_W, 17, col::CARD);
    g.fill(0, 0, 3, 17, acc);
    g.text(8, 9, title, &F::Font2, col::TEXT, lgfx::middle_left);
    if (right) g.text(LCD_W - 28, 9, right, &F::Font0, col::DIM, lgfx::middle_right);
    draw_battery(g, LCD_W - 23, 4);
}

void ellipsize(LGFX_Sprite *s, const IFont *f, const char *in, int w, char *out, size_t n)
{
    s->setFont(f);
    snprintf(out, n, "%s", in);
    if (s->textWidth(out) <= w) return;
    for (int k = (int)strlen(out); k > 0; k--) {
        out[k] = 0;
        char tmp[200];
        snprintf(tmp, sizeof tmp, "%s..", out);
        if (s->textWidth(tmp) <= w) { snprintf(out, n, "%s", tmp); return; }
    }
}

// ============================================================================ messages, progress
void progress_cb(uint32_t done, uint32_t total, const char *what, void *)
{
    int pct = total ? (int)((uint64_t)done * 100 / total) : 0;
    static int last = -1;
    if (pct == last && pct != 100) return;
    last = pct;
    render([&](Gfx &g) {
        title_bar(g, "Loading", nullptr);
        g.text(LCD_W / 2, 50, what, &F::Font2, col::TEXT, lgfx::middle_center);
        g.round(20, 70, 200, 12, 6, col::CARD);
        g.round(20, 70, 200 * pct / 100, 12, 6, col::ACCENT);
        g.text(LCD_W / 2, 100, "First run of this cartridge:", &F::Font0, col::DIM, lgfx::middle_center);
        g.text(LCD_W / 2, 112, "it goes into flash, once.", &F::Font0, col::DIM, lgfx::middle_center);
    });
    cydui::show_progress(what, pct);
}

// The cartridge going to the CYD (the first time it plays there): this screen tells, the CYD shows a bar.
void cyd_progress_cb(uint32_t done, uint32_t total, bool preparing, void *)
{
    int pct = preparing ? (int)(done / 10) : 10 + (total ? (int)((uint64_t)done * 90 / total) : 0);
    static int last = -1;
    if (pct == last) return;
    last = pct;
    render([&](Gfx &g) {
        title_bar(g, "Big screen", nullptr);
        g.text(LCD_W / 2, 50, preparing ? "Making room on the CYD" : "Sending the cartridge", &F::Font2, col::TEXT, lgfx::middle_center);
        g.round(20, 70, 200, 12, 6, col::CARD);
        g.round(20, 70, 200 * pct / 100, 12, 6, col::ACCENT);
        g.text(LCD_W / 2, 100, "Only the first time: the CYD", &F::Font0, col::DIM, lgfx::middle_center);
        g.text(LCD_W / 2, 112, "keeps it in its own flash.", &F::Font0, col::DIM, lgfx::middle_center);
    });
}

// A setting the CYD shows changed: in a game it goes over the game link, otherwise the panel link.
void cyd_settings_changed()
{
    if (emu::running() && emu::output_cyd()) emu::send_cfg(emu::paused());
    else cydui::apply_settings();
}

// ============================================================================ menus
struct Item {
    std::string label;
    std::function<std::string()> value;    // shown on the right; empty = plain action
    std::function<void(int)> change;       // left/right
    std::function<bool()> action;          // Enter; true closes the menu
};

uint16_t s_thumb[emu::THUMB_W * emu::THUMB_H];
bool s_thumb_ok;

void make_thumb()
{
    const uint16_t *fb = emu::frame();
    if (!fb) { s_thumb_ok = false; return; }
    for (int y = 0; y < emu::THUMB_H; y++)
        for (int x = 0; x < emu::THUMB_W; x++) s_thumb[y * emu::THUMB_W + x] = fb[(y * 2) * GB_W + x * 2];
    s_thumb_ok = true;
}

std::string s_menu_note;

// Returns when an action closes it (true) or Back is pressed (false).
bool run_menu(const char *title, std::vector<Item> &items, bool game)
{
    int sel = 0, top = 0;
    const int ROWS = 7, RH = 16, Y0 = 20;
    const int LW = game ? 152 : LCD_W;
    kbd::flush_events();
    s_surf.invalidate();
    bool redraw = true;
    uint32_t last_draw = 0;
    for (;;) {
        if (redraw || hw::millis() - last_draw > 2000) {
            redraw = false;
            last_draw = hw::millis();
            if (sel < top) top = sel;
            if (sel >= top + ROWS) top = sel - ROWS + 1;
            render([&](Gfx &g) {
                char t[64];
                ellipsize(g.s, &F::Font2, title, 180, t, sizeof t);
                title_bar(g, t, nullptr, game && emu::is_cgb() ? col::ACCENT : game ? col::GB : col::ACCENT);
                for (int i = 0; i < ROWS && top + i < (int)items.size(); i++) {
                    Item &it = items[top + i];
                    int y = Y0 + i * RH;
                    bool on = top + i == sel;
                    if (on) {
                        g.round(2, y, LW - 4, RH - 1, 4, col::CARD2);
                        g.fill(2, y + 3, 2, RH - 7, col::ACCENT);
                    }
                    g.text(8, y + RH / 2, it.label.c_str(), &F::Font2, on ? col::TEXT : col::DIM, lgfx::middle_left);
                    if (it.value) {
                        std::string v = it.value();
                        char vb[48];
                        snprintf(vb, sizeof vb, on && it.change ? "< %s >" : "%s", v.c_str());
                        g.text(LW - 8, y + RH / 2, vb, &F::Font0, on ? col::ACCENT : col::FAINT, lgfx::middle_right);
                    }
                }
                if ((int)items.size() > ROWS) {
                    int h = 112 * ROWS / (int)items.size();
                    int y = Y0 + (112 - h) * top / ((int)items.size() - ROWS);
                    g.fill(LW - 2, y, 2, h, col::LINE);
                }
                if (game) {
                    int tx = LW + 4, ty = 22;
                    g.round(tx - 2, ty - 2, emu::THUMB_W + 4, emu::THUMB_H + 4, 4, col::CARD);
                    if (s_thumb_ok) g.image(tx, ty, emu::THUMB_W, emu::THUMB_H, s_thumb);
                    char a[32];
                    uint32_t s = emu::play_seconds();
                    snprintf(a, sizeof a, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
                    g.text(tx + 40, ty + 80, a, &F::Font0, col::DIM, lgfx::top_center);
                    if (!s_menu_note.empty()) g.text(tx + 40, ty + 94, s_menu_note.c_str(), &F::Font0, col::YEL, lgfx::top_center);
                }
            });
        }
        kbd::Event e;
        int req, arg;
        if (cydui::take_request(&req, &arg) && req == cydui::R_MENU) return false;
        if (!kbd::next_event(&e, 50)) continue;
        Item &it = items[sel];
        // Game keys work in menus too: E/S up/down, A/D left/right, K select, J back.
        kbd::Nav nav = e.nav;
        if (nav == kbd::N_NONE && !e.fn) {
            switch (e.key) {
                case kbd::K_E: nav = kbd::N_UP; break;
                case kbd::K_S: nav = kbd::N_DOWN; break;
                case kbd::K_A: nav = kbd::N_LEFT; break;
                case kbd::K_D: nav = kbd::N_RIGHT; break;
                case kbd::K_K: nav = kbd::N_OK; break;
                case kbd::K_J: case kbd::K_BS: nav = kbd::N_BACK; break;
                default: break;
            }
        }
        if (e.key >= kbd::K_1 && e.key <= kbd::K_9 && !e.fn) {   // 1-9 jump to a row
            int r = e.key - kbd::K_1;
            if (r < (int)items.size()) { sel = r; redraw = true; }
            continue;
        }
        switch (nav) {
            case kbd::N_UP: sel = (sel + (int)items.size() - 1) % (int)items.size(); redraw = true; break;
            case kbd::N_DOWN: sel = (sel + 1) % (int)items.size(); redraw = true; break;
            case kbd::N_LEFT: case kbd::N_RIGHT:
                if (it.change) { it.change(nav == kbd::N_LEFT ? -1 : 1); redraw = true; }
                break;
            case kbd::N_OK:
                if (it.action) {
                    if (it.action()) return true;
                    s_surf.invalidate();
                    redraw = true;
                } else if (it.change) { it.change(1); redraw = true; }
                break;
            case kbd::N_BACK: return false;
            default: break;
        }
    }
}

void wait_key()
{
    kbd::flush_events();
    kbd::Event e;
    while (!kbd::next_event(&e, 100)) {}
}

void show_controls()
{
    render([](Gfx &g) {
        title_bar(g, "Controls", nullptr);
        static const char *const rows[][2] = {
            {"D-pad", "E S A D  or  ; , . /"}, {"A  /  B", "K  /  J"}, {"Start / Select", "Enter / Space"},
            {"Fast forward", "hold Tab"}, {"Menu / Home", "`  Del  G0 / hold G0"}, {"Volume", "-  ="},
            {"Quick save / load", "Fn+S  Fn+L"}, {"Bottom screen", "[ ]  Fn+; Fn+."},
        };
        for (int i = 0; i < 8; i++) {
            int y = 22 + i * 14;
            g.text(6, y, rows[i][0], &F::Font0, col::DIM);
            g.text(100, y, rows[i][1], &F::Font0, col::TEXT);
        }
    });
    wait_key();
}

const char *const SCALE_NAMES[SC_COUNT] = {"Smooth", "Sharp", "Crop 1:1", "Stretch"};
const char *const SCALE_NAMES_CYD[SC_COUNT] = {"Smooth", "Sharp", "1.5x", "Stretch"};

void add_settings(std::vector<Item> &v, bool game)
{
    v.push_back({"Screen", [] { return std::string((emu::running() ? emu::output_cyd() : cydui::can_show_game()) ? SCALE_NAMES_CYD[g_set.scale] : SCALE_NAMES[g_set.scale]); },
                 [game](int d) {
                     g_set.scale = (uint8_t)((g_set.scale + SC_COUNT + d) % SC_COUNT);
                     lcd::set_mode(g_set.scale);
                     cyd_settings_changed();
                 }, nullptr});
    if (!game || !emu::is_cgb())
        v.push_back({"Colours", [] { return std::string(pal_name(g_set.palette)); },
                     [](int d) {
                         g_set.palette = (uint8_t)((g_set.palette + pal_count() + d) % pal_count());
                         emu::apply_palette();
                     }, nullptr});
    v.push_back({"Volume", [] { return std::to_string(g_set.volume); },
                 [](int d) {
                     int x = g_set.volume + d;
                     g_set.volume = (uint8_t)(x < 0 ? 0 : x > 10 ? 10 : x);
                     audio::set_volume(g_set.volume);
                 }, nullptr});
    v.push_back({"Brightness", [] { return std::to_string(g_set.lcd_bright) + "%"; },
                 [](int d) {
                     int x = g_set.lcd_bright + d * 10;
                     g_set.lcd_bright = (uint8_t)(x < 10 ? 10 : x > 100 ? 100 : x);
                     lcd::brightness(g_set.lcd_bright);
                 }, nullptr});
    v.push_back({"Frame skip", [] { return std::string(g_set.frameskip ? "Off" : "Auto"); },
                 [](int) { g_set.frameskip ^= 1; }, nullptr});
    v.push_back({"Second screen", [] { return std::string(!g_set.cyd_on ? "Off" : cyd::connected() ? "On" : "Searching"); },
                 [](int) { g_set.cyd_on ^= 1; if (g_set.cyd_on) cydui::reconnect(); }, nullptr});
    v.push_back({"2nd brightness", [] { return std::to_string(g_set.cyd_bright) + "%"; },
                 [](int d) {
                     int x = g_set.cyd_bright + d * 10;
                     g_set.cyd_bright = (uint8_t)(x < 10 ? 10 : x > 100 ? 100 : x);
                     cyd_settings_changed();
                 }, nullptr});
    v.push_back({"2nd rotation", [] { return std::string(g_set.cyd_rot ? "180" : "Normal"); },
                 [](int) { g_set.cyd_rot ^= 1; cyd_settings_changed(); }, nullptr});
    v.push_back({"Controls", nullptr, nullptr, [] { show_controls(); return false; }});
    if (!game && home::present()) v.push_back({"TinyDeck Home", nullptr, nullptr, [] { home::go(); return true; }});
    if (!game)
        v.push_back({"About", nullptr, nullptr, [] {
                         render([](Gfx &g) {
                             title_bar(g, "About GBDuo 2", nullptr);
                             g.text(6, 24, "Game Boy & Color on two screens: the CYD", &F::Font0, col::TEXT);
                             g.text(6, 36, "runs the game, in step with the Cardputer.", &F::Font0, col::TEXT);
                             g.text(6, 54, "Cores: Peanut-GB, Walnut-CGB (MIT),", &F::Font0, col::DIM);
                             g.text(6, 66, "sound: minigb_apu (MIT), patches from NucleoOS.", &F::Font0, col::DIM);
                             char t[64];
                             snprintf(t, sizeof t, "Free RAM %u KB, cartridge room %u KB",
                                      (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                                      (unsigned)(romstore::capacity() >> 10));
                             g.text(6, 86, t, &F::Font0, col::DIM);
                             g.text(6, 104, "SD: /gbduo/roms  /gbduo/guides  /gbduo/art", &F::Font0, col::FAINT);
                         });
                         wait_key();
                         return false;
                     }});
}

// ============================================================================ in game
uint32_t s_toast_until;
bool s_quit;

void bezel(bool clear)
{
    lcd::lock();
    LGFX_Device &d = lcd::dev();
    int gx = lcd::game_x(), gw = lcd::game_w();
    if (clear) d.fillScreen(0);
    if (gx >= 30) {
        bool cgb = emu::is_cgb();
        uint16_t acc = cgb ? col::ACCENT : col::GB;
        d.fillRect(0, 0, gx, LCD_H, col::BG);
        d.fillRect(gx + gw, 0, LCD_W - gx - gw, LCD_H, col::BG);
        d.fillRoundRect(gx / 2 - 16, 6, 32, 14, 4, acc);
        d.setFont(&F::Font0);
        d.setTextDatum(lgfx::middle_center);
        d.setTextColor(col::BG);
        d.drawString(cgb ? "COLOR" : "GB", gx / 2, 13);
        int p = hw::battery_pct();
        int bx = gx + gw + (LCD_W - gx - gw) / 2;
        d.drawRoundRect(bx - 10, LCD_H - 14, 18, 9, 2, col::DIM);
        d.fillRect(bx + 8, LCD_H - 12, 2, 5, col::DIM);
        if (p >= 0) d.fillRect(bx - 8, LCD_H - 12, 14 * p / 100, 5, p < 15 ? col::RED : p < 35 ? col::YEL : col::GRN);
    }
    lcd::unlock();
}

void lcd_toast(const char *a, const char *b)
{
    if (emu::output_cyd() || emu::lost()) {   // the companion pages are up
        pages::toast(b && b[0] ? (std::string(a) + " " + b).c_str() : a);
        return;
    }
    int gx = lcd::game_x();
    if (gx < 30) return;
    lcd::lock();
    LGFX_Device &d = lcd::dev();
    d.fillRect(0, 40, gx, 50, col::BG);
    d.setFont(&F::Font0);
    d.setTextDatum(lgfx::middle_center);
    d.setTextColor(col::TEXT);
    d.drawString(a, gx / 2, 56);
    if (b) {
        d.setTextColor(col::YEL);
        d.drawString(b, gx / 2, 70);
    }
    lcd::unlock();
    s_toast_until = hw::millis() + 2000;
}

void toast_expire()
{
    if (emu::output_cyd() || emu::lost() || !s_toast_until || hw::millis() < s_toast_until) return;
    s_toast_until = 0;
    int gx = lcd::game_x();
    if (gx < 30) return;
    lcd::lock();
    lcd::dev().fillRect(0, 40, gx, 50, col::BG);
    lcd::unlock();
}

int s_slot = 0;

bool do_save(int slot)
{
    bool ok = emu::state_save(slot);
    char b[16];
    snprintf(b, sizeof b, "slot %d", slot + 1);
    lcd_toast(ok ? "Saved" : "Save failed", b);
    pages::refresh_saves();
    return ok;
}

bool do_load(int slot)
{
    bool ok = emu::state_load(slot);
    char b[16];
    snprintf(b, sizeof b, "slot %d", slot + 1);
    lcd_toast(ok ? "Loaded" : "No state", b);
    pages::refresh_saves();
    return ok;
}

void resume_game()
{
    s_suppress = kbd::held();
    kbd::flush_events();
    if (emu::output_cyd() || emu::lost()) {
        emu::send_cfg(false);   // the CYD's picture back to full brightness, with any new settings
        s_surf.invalidate();
        pages::enter(&s_surf);
    } else {
        lcd::set_mode(g_set.scale);
        bezel(true);
    }
    emu::resume();
}

void pause_menu()
{
    emu::pause();
    emu::send_cfg(true);   // the CYD dims its picture while the menu is up
    pages::leave(false);
    emu::autosave_tick(true);
    make_thumb();
    s_menu_note.clear();
    std::vector<Item> v;
    v.push_back({"Resume", nullptr, nullptr, [] { return true; }});
    v.push_back({"Save state", [] { return std::to_string(s_slot + 1); },
                 [](int d) { s_slot = (s_slot + emu::SLOTS + d) % emu::SLOTS; },
                 [] {
                     bool ok = emu::state_save(s_slot);
                     pages::refresh_saves();
                     s_menu_note = ok ? "saved slot " + std::to_string(s_slot + 1) : "save failed";
                     return false;
                 }});
    v.push_back({"Load state", [] { return std::to_string(s_slot + 1) + (emu::slot_info(s_slot).used ? "" : " -"); },
                 [](int d) { s_slot = (s_slot + emu::SLOTS + d) % emu::SLOTS; },
                 [] {
                     if (!emu::state_load(s_slot)) { s_menu_note = "slot empty"; return false; }
                     return true;
                 }});
    add_settings(v, true);
    v.push_back({"Reset game", nullptr, nullptr, [] { emu::reset(); return true; }});
    v.push_back({"Quit to library", nullptr, nullptr, [] { s_quit = true; return true; }});
    if (home::present()) v.push_back({"TinyDeck Home", nullptr, nullptr, [] { home::go(); return true; }});
    char title[64];
    snprintf(title, sizeof title, "%s", emu::base());
    run_menu(title, v, true);
    settings_save();
    if (!s_quit) resume_game();
}

}  // namespace

// ============================================================================ API
void init()
{
    s_surf.begin(&lcd::dev());
}

void splash(const char *line)
{
    render([&](Gfx &g) {
        g.text(LCD_W / 2, 52, "GBDuo", &F::FreeSansBold12pt7b, col::ACCENT, lgfx::middle_center);
        g.text(LCD_W / 2, 80, line, &F::Font2, col::DIM, lgfx::middle_center);
    });
}

void message(const char *title, const char *text)
{
    cydui::show_message(title, text);
    render([&](Gfx &g) {
        title_bar(g, title, nullptr, col::RED);
        // simple wrap at ~36 chars
        std::string s = text;
        int y = 30;
        while (!s.empty() && y < 120) {
            size_t n = s.size() <= 36 ? s.size() : s.rfind(' ', 36);
            if (n == std::string::npos || n == 0) n = 36;
            g.text(8, y, s.substr(0, n).c_str(), &F::Font2, col::TEXT);
            s = s.substr(n);
            while (!s.empty() && s[0] == ' ') s.erase(0, 1);
            y += 18;
        }
    });
    wait_key();
}

uint8_t game_buttons(uint64_t held)
{
    s_suppress &= held;   // a key leaves the suppressed set once it is released
    held &= ~s_suppress;
    if (kbd::is_held(held, kbd::K_FN)) return 0;   // Fn is the companion pages' layer
    using namespace kbd;
    auto any = [held](int a, int b) { return is_held(held, a) || is_held(held, b); };
    uint8_t m = 0;
    if (any(K_E, K_SEMI)) m |= GBB_UP;
    if (any(K_S, K_DOT)) m |= GBB_DOWN;
    if (any(K_A, K_COMMA)) m |= GBB_LEFT;
    if (any(K_D, K_SLASH)) m |= GBB_RIGHT;
    if (is_held(held, K_K)) m |= GBB_A;
    if (is_held(held, K_J)) m |= GBB_B;
    if (is_held(held, K_ENTER)) m |= GBB_START;
    if (is_held(held, K_SPACE)) m |= GBB_SELECT;
    return m;
}

bool fast_held(uint64_t held)
{
    return kbd::is_held(held & ~s_suppress, kbd::K_TAB) && !kbd::is_held(held, kbd::K_FN);
}

void settings_menu()
{
    std::vector<Item> v;
    add_settings(v, false);
    s_menu_note.clear();
    run_menu("Settings", v, false);
    settings_save();
}

void play(const char *path)
{
    char err[120];
    // With a CYD running GBDuo 2, the game runs there too, in step with this side, and its picture is
    // there; this screen shows the companion pages. Alone, the Cardputer shows the game.
    if (g_set.cyd_on && !cyd::connected()) {   // not found yet (still starting?): one more look first
        cydui::reconnect();
        for (int i = 0; i < 40 && !cyd::connected(); i++) vTaskDelay(pdMS_TO_TICKS(50));
        ESP_LOGI(TAG, "second screen before the game: %s", cyd::connected() ? "found" : "not found");
    }
    const bool want_cyd = cydui::can_show_game();
    progress_cb(0, 1, "Opening cartridge", nullptr);
    if (!emu::start(path, progress_cb, nullptr, err, sizeof err)) {
        message("Cannot start", err);
        return;
    }
    snprintf(g_set.last_rom, sizeof g_set.last_rom, "%s", path);
    settings_save();
    s_quit = false;
    s_slot = 0;
    s_surf.invalidate();
    if (want_cyd) {
        cydui::show_game();   // the panel link lets go of the CYD
        if (!emu::attach(cyd_progress_cb, nullptr, err, sizeof err)) {
            cydui::show_message("Playing on the Cardputer", err);
            message("Big screen", err);
        }
    }
    resume_game();
    uint32_t t_save = hw::millis(), t_bezel = hw::millis(), t_retry = 0;
    bool was_linked = emu::output_cyd();
    while (!s_quit) {
        kbd::Event e;
        if (kbd::next_event(&e, 20)) {
            using namespace kbd;
            if (e.key == K_GRAVE || e.key == K_BS || e.key == K_G0) {
                if (!e.repeat) pause_menu();
                continue;
            }
            if (e.fn && e.key == K_S && !e.repeat) { do_save(0); continue; }
            if (e.fn && e.key == K_L && !e.repeat) { do_load(0); continue; }
            if (!e.fn && (e.key == K_MINUS || e.key == K_EQUAL)) {
                int v = g_set.volume + (e.key == K_EQUAL ? 1 : -1);
                g_set.volume = (uint8_t)(v < 0 ? 0 : v > 10 ? 10 : v);
                audio::set_volume(g_set.volume);
                char b[16];
                snprintf(b, sizeof b, "%d", g_set.volume);
                lcd_toast("Volume", b);
                continue;
            }
            if (e.key == K_LBRACKET || e.key == K_RBRACKET || e.fn) pages::key(e);
        }
        int req, arg;
        while (cydui::take_request(&req, &arg)) {
            if (req == cydui::R_MENU) pause_menu();
            if (s_quit) break;
        }
        if (s_quit) break;
        uint32_t now = hw::millis();
        // The two consoles must stay the same: a difference (or a CYD that restarted) copies this one over.
        if (emu::need_sync()) {
            if (emu::resync()) pages::toast("Big screen caught up");
        }
        if (was_linked && emu::lost()) {   // it stopped answering: the picture comes here
            was_linked = false;
            pages::show_game_page();
            pages::toast("Big screen lost");
            t_retry = now;
        }
        if (emu::lost() && now - t_retry > 3000) {   // back? (a hello costs the game nothing)
            t_retry = now;
            if (emu::cyd_answers() && emu::attach(nullptr, nullptr, err, sizeof err)) {
                was_linked = true;
                pages::toast("Big screen back");
            }
        }
        toast_expire();
        pages::tick();
        if (now - t_save > 500) {
            t_save = now;
            emu::autosave_tick(false);
        }
        if (!emu::output_cyd() && !emu::lost() && now - t_bezel > 30000) {
            t_bezel = now;
            bezel(false);
        }
    }
    pages::leave(true);
    emu::stop();
    settings_save();
    lcd::lock();
    lcd::dev().fillScreen(col::BG);
    lcd::unlock();
    s_surf.invalidate();
}

// The library: every cartridge on the card, filtered as you type.
std::string browser()
{
    splash("Reading the card...");
    if (!sdcard::mounted() && !sdcard::mount()) {
        cydui::show_library("", 0, 0);
        render([](Gfx &g) {
            title_bar(g, "No SD card", nullptr, col::RED);
            g.text(LCD_W / 2, 55, "Insert a FAT32 card with ROMs", &F::Font2, col::TEXT, lgfx::middle_center);
            g.text(LCD_W / 2, 75, "in /gbduo/roms or /roms", &F::Font2, col::TEXT, lgfx::middle_center);
            g.text(LCD_W / 2, 105, "any key to retry, Tab for settings", &F::Font0, col::DIM, lgfx::middle_center);
        });
        kbd::Event e;
        kbd::flush_events();
        while (!kbd::next_event(&e, 100)) {}
        if (e.key == kbd::K_TAB) settings_menu();
        return "";
    }
    int total = library::scan();
    ESP_LOGI(TAG, "%d cartridges", total);
    std::vector<int> shown;
    std::string filter;
    int sel = 0, top = 0;
    auto refilter = [&] {
        shown.clear();
        for (int i = 0; i < total; i++) {
            if (filter.empty() || strcasestr(library::name(i), filter.c_str())) shown.push_back(i);
        }
        if (sel >= (int)shown.size()) sel = shown.empty() ? 0 : (int)shown.size() - 1;
    };
    refilter();
    int last = library::find(g_set.last_rom);
    for (int i = 0; i < (int)shown.size(); i++)
        if (shown[i] == last) sel = i;
    const int ROWS = 7, RH = 16, Y0 = 19;
    bool redraw = true;
    int told = -2;
    s_surf.invalidate();
    kbd::flush_events();
    uint32_t last_draw = 0;
    for (;;) {
        if (sel != told) {
            told = sel;
            char p[300] = "";
            if (!shown.empty()) library::path(shown[sel], p, sizeof p);
            cydui::show_library(p, shown.empty() ? 0 : sel, (int)shown.size());
        }
        if (redraw || hw::millis() - last_draw > 10000) {
            redraw = false;
            last_draw = hw::millis();
            if (sel < top) top = sel;
            if (sel >= top + ROWS) top = sel - ROWS + 1;
            if (top > (int)shown.size() - ROWS) top = std::max(0, (int)shown.size() - ROWS);
            render([&](Gfx &g) {
                char right[40];
                if (!filter.empty()) snprintf(right, sizeof right, "\"%s\" %d", filter.c_str(), (int)shown.size());
                else snprintf(right, sizeof right, "%d games", total);
                title_bar(g, "GBDuo", right);
                if (shown.empty()) {
                    g.text(LCD_W / 2, 55, total ? "Nothing matches" : "No cartridges found", &F::Font2, col::TEXT, lgfx::middle_center);
                    g.text(LCD_W / 2, 78, total ? "Backspace to edit the search" : "Put .gb / .gbc files in /gbduo/roms",
                           &F::Font0, col::DIM, lgfx::middle_center);
                    g.text(LCD_W / 2, 100, "Tab: settings", &F::Font0, col::FAINT, lgfx::middle_center);
                    return;
                }
                for (int i = 0; i < ROWS && top + i < (int)shown.size(); i++) {
                    int idx = shown[top + i];
                    int y = Y0 + i * RH;
                    bool on = top + i == sel;
                    if (on) g.round(1, y, LCD_W - 6, RH - 1, 4, col::CARD2);
                    bool gbc = library::ext_gbc(idx);
                    g.round(5, y + 3, 24, 9, 2, gbc ? col::ACCENT : col::GB);
                    g.text(17, y + 8, gbc ? "GBC" : "GB", &F::Font0, col::BG, lgfx::middle_center);
                    char nm[160], e[160];
                    library::base_name(library::name(idx), nm, sizeof nm);
                    ellipsize(g.s, &F::Font2, nm, LCD_W - 44, e, sizeof e);
                    g.text(34, y + RH / 2, e, &F::Font2, on ? col::TEXT : col::DIM, lgfx::middle_left);
                }
                if ((int)shown.size() > ROWS) {
                    int h = std::max(6, 112 * ROWS / (int)shown.size());
                    int y = Y0 + (112 - h) * top / std::max(1, (int)shown.size() - ROWS);
                    g.fill(LCD_W - 3, y, 2, h, col::LINE);
                }
            }, false);
        }
        int req, arg;
        if (cydui::take_request(&req, &arg) && req == cydui::R_MENU) { settings_menu(); s_surf.invalidate(); redraw = true; }
        kbd::Event e;
        if (!kbd::next_event(&e, 50)) continue;
        int n = (int)shown.size();
        switch (e.nav) {
            case kbd::N_UP: if (n) sel = (sel + n - 1) % n; redraw = true; continue;
            case kbd::N_DOWN: if (n) sel = (sel + 1) % n; redraw = true; continue;
            case kbd::N_LEFT: case kbd::N_PGUP: sel = std::max(0, sel - ROWS); redraw = true; continue;
            case kbd::N_RIGHT: case kbd::N_PGDN: if (n) sel = std::min(n - 1, sel + ROWS); redraw = true; continue;
            case kbd::N_OK:
                if (n) {
                    char p[300];
                    library::path(shown[sel], p, sizeof p);
                    library::free_all();
                    return p;
                }
                continue;
            case kbd::N_BACK:
                if (e.key == kbd::K_G0) { settings_menu(); s_surf.invalidate(); }
                else if (!filter.empty()) { filter.clear(); refilter(); }
                redraw = true;
                continue;
            default: break;
        }
        if (e.key == kbd::K_TAB) { settings_menu(); s_surf.invalidate(); redraw = true; continue; }
        if (e.key == kbd::K_BS) {
            if (!filter.empty()) { filter.pop_back(); refilter(); redraw = true; }
            continue;
        }
        if (e.ch && e.ch != ' ' && filter.size() < 20) {
            filter += e.ch;
            sel = 0;
            refilter();
            redraw = true;
        } else if (e.ch == ' ' && !filter.empty()) {
            filter += ' ';
            refilter();
            redraw = true;
        }
    }
}

}  // namespace ui
