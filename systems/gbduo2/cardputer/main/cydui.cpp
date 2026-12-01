// The CYD (the big screen). While a game runs, the CYD runs it too, in step with this side (emu.cpp,
// shared/gblink), and draws it itself; this task then only watches for taps (a tap opens the menu). Outside a game it draws, through the panel link: the library card for the selected
// cartridge (box art, system, mapper, sizes, extras), progress and messages.
#include "cydui.h"
#include "cyd.h"
#include "emu.h"
#include "hw.h"
#include "library.h"
#include "settings.h"
#include "uihelp.h"
#include "board.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <stdio.h>
#include <string.h>
#include <algorithm>

static const char *TAG = "cydui";

namespace cydui {
namespace {

enum Mode { M_BOOT, M_LIBRARY, M_PROGRESS, M_MESSAGE, M_GAME };
constexpr int HEAD_H = 28, FOOT_Y = 214;

Surface s_surf(CYD_W, CYD_H, 16);
QueueHandle_t s_reqs;
volatile Mode s_mode = M_BOOT;
volatile bool s_in_game;          // the task has let go of the panel for the game stream
char s_lib_path[300];
int s_lib_index, s_lib_count;
char s_msg_title[64], s_msg_text[160];
int s_progress = -1;
volatile bool s_dirty = true, s_reconnect, s_apply;

struct ReqMsg { int req, arg; };

// ---- box art ----
constexpr int ART = 112;
LGFX_Sprite s_art;
char s_art_for[200];
bool s_art_ok;

void art_free()
{
    s_art.deleteSprite();
    s_art_for[0] = 0;
    s_art_ok = false;
}

void art_load(const char *base)
{
    if (!strcmp(s_art_for, base)) return;
    snprintf(s_art_for, sizeof s_art_for, "%s", base);
    s_art_ok = false;
    char p[300];
    if (!find_file(DIR_ART, base, p, sizeof p)) { s_art.deleteSprite(); return; }
    if (!s_art.getBuffer()) {
        if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < ART * ART * 2 + 48 * 1024) return;
        s_art.setColorDepth(16);
        s_art.setPsram(false);
        if (!s_art.createSprite(ART, ART)) return;
    }
    s_art.fillScreen(col::CARD);
    int w = 0, h = 0;
    float sc = 1;
    if (image_size(p, &w, &h)) sc = std::min((float)ART / w, (float)ART / h);
    s_art_ok = draw_image_file(&s_art, p, (ART - (int)(w * sc)) / 2, (ART - (int)(h * sc)) / 2, ART, ART, 0, 0, sc);
}

void draw_cart(Gfx &g, int x, int y, const char *label, uint16_t accent)
{
    g.round(x + 8, y + 4, 96, 104, 6, col::CARD2);
    g.tri(x + 88, y + 4, x + 104, y + 4, x + 104, y + 20, col::BG);
    g.round(x + 18, y + 20, 76, 56, 4, accent);
    g.round(x + 22, y + 24, 68, 48, 3, col::CARD);
    for (int i = 0; i < 4; i++) g.fill(x + 26 + i * 16, y + 92, 10, 10, col::LINE);
    char lines[2][64];
    int n = wrap(g.s, &F::Font0, label, 62, lines, 2);
    for (int i = 0; i < n; i++) g.text(x + 56, y + 40 + i * 12, lines[i], &F::Font0, col::TEXT, lgfx::top_center);
}

void draw_battery(Gfx &g, int x, int y)
{
    int p = hw::battery_pct();
    g.frame(x, y, 22, 11, 2, col::DIM);
    g.fill(x + 22, y + 3, 2, 5, col::DIM);
    if (p >= 0) {
        g.fill(x + 2, y + 2, 18 * p / 100, 7, p < 15 ? col::RED : p < 35 ? col::YEL : col::GRN);
        char t[8];
        snprintf(t, sizeof t, "%d%%", p);
        g.text(x + 28, y + 6, t, &F::Font0, col::DIM, lgfx::middle_left);
    }
}

// ---- the library card ----
void draw_card(Gfx &g, const RomInfo &ri, const char *base)
{
    const int ax = 8, ay = HEAD_H + 8;
    uint16_t acc = accent_for(ri);
    if (g.rows(ay, ART)) {
        if (s_art_ok && s_art.getBuffer()) {
            g.round(ax - 2, ay - 2, ART + 4, ART + 4, 6, col::CARD);
            g.image(ax, ay, ART, ART, (const uint16_t *)s_art.getBuffer());
        } else {
            draw_cart(g, ax, ay, ri.title[0] ? ri.title : base, acc);
        }
    }
    const int tx = 130, tw = CYD_W - tx - 6;
    char lines[2][64];
    int n = wrap(g.s, &F::FreeSansBold9pt7b, base, tw, lines, 2);
    int y = HEAD_H + 8;
    for (int i = 0; i < n; i++, y += 18) g.text(tx, y, lines[i], &F::FreeSansBold9pt7b, col::TEXT);
    y += 4;
    g.round(tx, y, text_w(g.s, system_name(ri), &F::Font0) + 12, 14, 4, acc);
    g.text(tx + 6, y + 7, system_name(ri), &F::Font0, col::BG, lgfx::middle_left);
    y += 20;
    char t[96], a[24], b[24];
    auto row = [&](const char *k, const char *v) {
        g.text(tx, y, k, &F::Font0, col::FAINT);
        g.text(tx + 52, y, v, &F::Font0, col::TEXT);
        y += 12;
    };
    row("Mapper", library::cart_name(ri.type));
    fmt_size(a, sizeof a, ri.size);
    uint32_t ram = library::ram_bytes(ri.type, ri.ram_code);
    if (ram) fmt_size(b, sizeof b, ram);
    else snprintf(b, sizeof b, "none");
    snprintf(t, sizeof t, "%s  RAM %s", a, b);
    row("ROM", t);
    snprintf(t, sizeof t, "%s%s", library::has_battery(ri.type) ? "battery" : "no battery",
             library::has_rtc(ri.type) ? " + clock" : "");
    row("Save", t);
    snprintf(t, sizeof t, "%s  v%d", ri.title, ri.version);
    row("Header", t);
    static char ex_for[200];
    static bool guide, maps, sav;
    if (strcmp(ex_for, base)) {
        snprintf(ex_for, sizeof ex_for, "%s", base);
        char p[300];
        snprintf(p, sizeof p, DIR_GUIDES "/%s.txt", base);
        guide = library::file_exists(p);
        if (!guide) { snprintf(p, sizeof p, DIR_GUIDES "/%s.md", base); guide = library::file_exists(p); }
        snprintf(p, sizeof p, DIR_GUIDES "/%s", base);
        maps = library::file_exists(p);
        snprintf(p, sizeof p, DIR_SAVES "/%s.sav", base);
        sav = library::file_exists(p);
    }
    row("Progress", sav ? "saved game on the card" : "new");
    snprintf(t, sizeof t, "%s%s", guide ? "guide  " : "", maps ? "maps" : "");
    row("Extras", t[0] ? t : "add a guide in /gbduo/guides");
}

void draw_library(Gfx &g)
{
    if (g.rows(0, HEAD_H)) {
        g.text(8, HEAD_H / 2, "LIBRARY", &F::FreeSansBold9pt7b, col::TEXT, lgfx::middle_left);
        char t[32];
        if (s_lib_count) snprintf(t, sizeof t, "%d / %d", s_lib_index + 1, s_lib_count);
        else snprintf(t, sizeof t, "no cartridges");
        g.text(CYD_W - 8, HEAD_H / 2, t, &F::Font2, col::DIM, lgfx::middle_right);
        g.hline(0, HEAD_H - 1, CYD_W, col::LINE);
    }
    static RomInfo ri;
    static char ri_for[300];
    static bool ri_ok;
    if (!s_lib_path[0]) {
        g.text(CYD_W / 2, 90, "Put Game Boy ROMs (.gb .gbc) in", &F::Font2, col::DIM, lgfx::middle_center);
        g.text(CYD_W / 2, 110, "/gbduo/roms or /roms on the SD card", &F::Font2, col::TEXT, lgfx::middle_center);
    } else {
        if (strcmp(ri_for, s_lib_path)) {
            snprintf(ri_for, sizeof ri_for, "%s", s_lib_path);
            ri_ok = library::read_info(s_lib_path, &ri);
        }
        char base[200];
        library::base_name(s_lib_path, base, sizeof base);
        if (ri_ok) draw_card(g, ri, base);
    }
    if (g.rows(FOOT_Y, CYD_H - FOOT_Y)) {
        g.fill(0, FOOT_Y, CYD_W, CYD_H - FOOT_Y, col::CARD);
        g.text(8, FOOT_Y + 13, "Enter play   type to search   Tab settings", &F::Font0, col::DIM, lgfx::middle_left);
        draw_battery(g, CYD_W - 60, FOOT_Y + 8);
    }
}

void draw_progress(Gfx &g)
{
    g.text(CYD_W / 2, 70, s_msg_title, &F::FreeSansBold9pt7b, col::TEXT, lgfx::middle_center);
    g.text(CYD_W / 2, 96, s_msg_text, &F::Font2, col::DIM, lgfx::middle_center);
    if (s_progress >= 0) {
        g.round(40, 120, 240, 14, 7, col::CARD);
        g.round(40, 120, 240 * s_progress / 100, 14, 7, col::ACCENT);
        char t[8];
        snprintf(t, sizeof t, "%d%%", s_progress);
        g.text(CYD_W / 2, 150, t, &F::Font2, col::DIM, lgfx::middle_center);
        g.text(CYD_W / 2, 190, "Only the first time: then it starts at once.", &F::Font0, col::FAINT, lgfx::middle_center);
    }
}

void draw_all(Gfx &g)
{
    switch (s_mode) {
        case M_LIBRARY: draw_library(g); break;
        case M_PROGRESS:
        case M_MESSAGE: draw_progress(g); break;
        default:
            g.text(CYD_W / 2, 100, "GBDuo", &F::FreeSansBold12pt7b, col::ACCENT, lgfx::middle_center);
            g.text(CYD_W / 2, 130, "Game Boy & Color, two screens", &F::Font2, col::DIM, lgfx::middle_center);
            break;
    }
}

// A tap anywhere on the game opens the menu (no calibration needed for that).
void poll_tap()
{
    static bool down = false;
    int x, y;
    bool d = cyd::touch_raw(&x, &y);
    if (!d && down) {
        ReqMsg q = {R_MENU, 0};
        xQueueSend(s_reqs, &q, 0);
    }
    down = d;
}

void task(void *)
{
    uint32_t last_probe = 0, last_status = 0;
    ESP_LOGI("cydui", "task up, second screen %s", g_set.cyd_on ? "on" : "off");
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(25));
        if (!g_set.cyd_on) { s_in_game = s_mode == M_GAME; vTaskDelay(pdMS_TO_TICKS(300)); continue; }
        if (s_mode == M_GAME) {
            if (!s_in_game) {
                // Let go of the panel: the display task streams the game from now on.
                s_surf.end();
                art_free();
                s_in_game = true;
            }
            if (!cyd::connected()) continue;
            cyd::poll();
            cyd::take_reset();   // the CYD draws the game itself: nothing to send again
            poll_tap();
            continue;
        }
        bool full = false;
        if (s_in_game) {   // back from a game: take the panel again through the link
            s_in_game = false;
            if (cyd::connected()) cyd::probe();
            full = true;
        }
        // Right away, then every second while the CYD may still be starting (Home restarts both chips
        // together), then every 4 s.
        const uint32_t every = hw::millis() < 15000 ? 1000 : 4000;
        if (s_reconnect || (!cyd::connected() && (!last_probe || hw::millis() - last_probe > every))) {
            s_reconnect = false;
            last_probe = hw::millis();
            if (!cyd::probe()) continue;
            full = true;
        }
        if (!cyd::connected()) continue;
        if (!s_surf.device() || !s_surf.sprite()->getBuffer()) {
            if (!s_surf.begin(cyd::dev())) continue;
            full = true;
        }
        cyd::poll();
        if (cyd::take_reset()) {
            cyd::probe();
            full = true;
        }
        if (s_apply) {
            s_apply = false;
            cyd::set_rotation(g_set.cyd_rot);
            cyd::backlight(g_set.cyd_bright);
            full = true;
        }
        int x, y;
        cyd::touch_raw(&x, &y);   // keep the touch state fresh
        if (s_mode == M_LIBRARY && s_lib_path[0]) {
            char base[200];
            library::base_name(s_lib_path, base, sizeof base);
            if (strcmp(base, s_art_for)) { art_load(base); s_dirty = true; }
        }
        if (full || s_dirty) {
            if (full) s_surf.invalidate();
            s_dirty = false;
            s_surf.render(draw_all, 0, CYD_H, full);
            last_status = hw::millis();
        } else if (hw::millis() - last_status > 5000) {
            last_status = hw::millis();
            s_surf.render(draw_all, FOOT_Y - FOOT_Y % 16, CYD_H, false);
        }
    }
}

}  // namespace

void start()
{
    s_reqs = xQueueCreate(8, sizeof(ReqMsg));
    xTaskCreatePinnedToCore(task, "cydui", 7168, nullptr, 4, nullptr, 0);
}

bool present() { return g_set.cyd_on && cyd::connected(); }
bool can_show_game() { return g_set.cyd_on && cyd::has_lockstep(); }

void show_library(const char *path, int index, int count)
{
    snprintf(s_lib_path, sizeof s_lib_path, "%s", path ? path : "");
    s_lib_index = index;
    s_lib_count = count;
    s_mode = M_LIBRARY;
    s_dirty = true;
}

void show_progress(const char *what, int pct)
{
    snprintf(s_msg_title, sizeof s_msg_title, "Copying cartridge to flash");
    snprintf(s_msg_text, sizeof s_msg_text, "%s", what);
    s_progress = pct;
    s_mode = M_PROGRESS;
    s_dirty = true;
}

void show_message(const char *title, const char *text)
{
    snprintf(s_msg_title, sizeof s_msg_title, "%s", title);
    snprintf(s_msg_text, sizeof s_msg_text, "%s", text);
    s_progress = -1;
    s_mode = M_MESSAGE;
    s_dirty = true;
}

void show_game()
{
    s_mode = M_GAME;
    // Wait until the task has stopped drawing: a panel-link frame after the game stream started
    // would take the CYD out of game mode.
    for (int i = 0; i < 200 && !s_in_game; i++) vTaskDelay(pdMS_TO_TICKS(5));
}

void reconnect() { s_reconnect = true; }
void apply_settings() { s_apply = true; }

bool take_request(int *req, int *arg)
{
    ReqMsg q;
    if (!s_reqs || xQueueReceive(s_reqs, &q, 0) != pdTRUE) return false;
    *req = q.req;
    *arg = q.arg;
    return true;
}

}  // namespace cydui
