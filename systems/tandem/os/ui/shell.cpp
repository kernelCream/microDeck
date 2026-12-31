// The desktop: wallpaper, panel, dock, app menu, window switcher, quick settings, notifications, the system's shortcuts,
// Core 1's screen, and the compositor that puts it all together. Runs as the process "desktop".
#include "wm_int.h"
#include "tour.h"
#include "wall.h"
#include "core1.h"
#include "net.h"
#include "os.h"
#include "port.h"
#include "users.h"
#include "vfs.h"
#include "procfs.h"
#include <math.h>
#include <string.h>
#include <time.h>
#include <algorithm>
#include <atomic>

namespace wm {
namespace {

enum Over : uint8_t { V_NONE, V_MENU, V_SWITCH, V_QUICK, V_POWER, V_LOCK, V_DOCK, V_TOUR };
enum Grab : uint8_t { G_NONE, G_PANEL, G_OVER, G_TITLE, G_WIN, G_DESK, G_NOTE, G_EDGE };

std::mutex s_mx;                 // input and wake-ups
std::condition_variable s_cv;
struct In { uint8_t t; int a, b; bool down; int c = -1, d = -1; };   // t: 0 key, 1 touch, 2 keys lost
std::deque<In> s_in;
std::atomic<bool> s_wake{true};
std::atomic<bool> s_pic{false}, s_lpic{false};   // a window has a new picture, or one for Core 1, and that's all there is
Window *s_direct;                // whose picture went to the panel by itself last: the desktop's own frame hasn't got it
std::atomic<uint32_t> s_last_input{0};
std::atomic<uint32_t> s_down[2];  // the keys as they are, straight from the driver: a game can't wait for the shell
std::atomic<int> s_keys_pid{0};  // whose they are
std::atomic<int> s_ask{0};       // from another thread: 1 home, 2 the tour, 3 the dock
std::atomic<bool> s_came{false}; // from another thread: a window came up

Keyboard kb;
Ui oui, dui;                     // overlays and the desktop, drawn by the same toolkit as the windows
Over over = V_NONE;
Grab grab = G_NONE;
Window *grabbed;
int gx, gy, gwx, gwy;            // where the finger went down, and the window then
bool swiped;
Event s_edge;                    // a finger that went down on the bottom edge, for the window if it isn't a swipe up
std::string s_find;              // what's typed into the menu
uint8_t s_alt_tab;               // switching apps: M_ALT while it's held for it
bool s_asleep, s_dimmed;
bool s_saver;                    // the clock on black, Core 1's screen off: nothing has been touched for a while
std::atomic<uint32_t> s_hold{0}; // not before this: something is being watched
std::atomic<uint32_t> s_news{0}; // when the last notification came
int s_pw_note = -1;

struct Toast { std::string text; Icon icon = I_NONE; uint32_t until = 0; int bar = -1; } s_toast;
std::vector<Note> s_notes;
uint32_t s_card_until;           // the newest notification, shown at the top until then
Color *s_low;
c1::Status s_c1;
net::WifiStatus s_wifi;
uint32_t s_mod_at;
struct { bool dark; int accent, top, low, vol, sleep, saver; } s_set;

ListState s_grid;                // how far the menu is scrolled
int s_slot;                      // the dock's place being changed
// A window that has just come up slides in, and one that Home puts away slides out.
struct { Window *w = nullptr; uint32_t at = 0; bool out = false; } s_slide;
constexpr uint32_t SLIDE = 170;

// ---------------------------------------------------------------- settings that show
Window *front_window();
void go_over(Over o);
void lights()   // both screens' light, for whatever they're doing
{
    if (s_asleep) disp::light(0, 0);
    else if (s_saver) disp::light(std::min(s_set.top, s_card_until ? 70 : 30), 0);
    else if (s_dimmed) disp::light(std::min(s_set.top, 20), std::min(s_set.low, 20));
    else disp::light(s_set.top, s_set.low);
}
void apply(bool all)
{
    const bool dark = cfg::num("look.dark", 1);
    const int accent = cfg::num("look.accent", 0), top = cfg::num("display.top", 75), low = cfg::num("display.lower", 70), vol = cfg::num("sound.volume", 60);
    if (all || dark != s_set.dark || accent != s_set.accent) {
        s_set.dark = dark, s_set.accent = accent;
        theme_set(dark, accent);
        s_wake = true;
        std::lock_guard<std::recursive_mutex> lk(g_wins);
        for (auto *w : g_z) { Event e; e.t = Event::RESIZE; post(w, e); }
    }
    if (all || top != s_set.top || low != s_set.low) { s_set.top = top, s_set.low = low, lights(); }
    if (all || vol != s_set.vol) { s_set.vol = vol; c1::volume(vol); }
    s_set.sleep = cfg::num("display.sleep", 10), s_set.saver = cfg::num("display.saver", 30);
    kb.latching = cfg::num("keys.latch", 1);
    static const int HOLD[] = {600, 1000, 2000};
    kb.esc_hold = HOLD[std::max(0, std::min(2, cfg::num("keys.esc", 0)))];
    kb.repeat_delay = 280 + 100 * cfg::num("keys.delay", 1);
    kb.repeat_every = cfg::num("keys.rate", 1) == 0 ? 80 : cfg::num("keys.rate", 1) == 1 ? 45 : 28;
}

// ---------------------------------------------------------------- windows
bool s_keyed = true;   // the last thing used was a key, not a finger
void put_away()   // every window out of sight, still running
{
    if (Window *w = front_window()) {
        s_slide = {w, os::millis(), true};
        for (auto *a : dock()) if (a && a == w->info) dui.focus(a->id);   // Enter goes back in
    }
    for (auto *x : g_z) x->hidden = true;
    focus_changed();
}
void home_now()
{
    std::lock_guard<std::recursive_mutex> lk(g_wins);
    if (over == V_LOCK || over == V_TOUR) return;
    go_over(V_NONE);
    if (front_window()) put_away();
    s_wake = true;
}
void tour_now() { if (over == V_LOCK) return; go_over(V_TOUR); tour::begin(); }
void dock_now() { if (over != V_LOCK && over != V_TOUR) go_over(V_DOCK); }
Rect content_area() { return {0, PANEL, SW, SH - PANEL}; }

void show_osd(const char *what, Icon ic, int v) { s_toast = {what, ic, os::millis() + 1200, v}; }

void set_num(const char *key, int v, int lo, int hi) { cfg::set(key, v < lo ? lo : v > hi ? hi : v); apply(false); }

void go_over(Over o)
{
    if (over == o) return;
    over = o;
    s_grid = ListState();
    s_find.clear();
    s_alt_tab = 0;
    oui = Ui();
    if (o == V_POWER) oui.open_menu("power", "Power", {"Screens off", "Restart", "Power off", "Cancel"}, {I_MOON, I_REFRESH, I_POWER, I_CLOSE});
    s_wake = true;
}

Window *front_window()   // the top one that isn't hidden
{
    for (int i = (int)g_z.size() - 1; i >= 0; i--) if (!g_z[i]->hidden) return g_z[i];
    return nullptr;
}

void sleep_now(bool on)
{
    if (s_asleep == on) return;
    s_asleep = on;
    s_dimmed = s_saver = false;
    lights();
    s_last_input = os::millis();
    if (on && cfg::num("lock.on", 0) && users::has_password(users::DEFAULT_USER)) { s_find.clear(); go_over(V_LOCK); }
}

void saver(bool on)
{
    if (s_saver == on || s_asleep) return;
    s_saver = on, s_dimmed = false;
    lights();
    s_wake = true;
}
void close_front()
{
    std::lock_guard<std::recursive_mutex> lk(g_wins);
    if (Window *w = front_window()) { Event e; e.t = Event::CLOSE; post(w, e); }
}

bool in_terminal(Window *w) { if (!w) return false; std::lock_guard<std::mutex> lk(w->mx); return w->terminal; }
void shortcut(const Key &k)
{
    std::unique_lock<std::recursive_mutex> lk(g_wins);
    Window *w = top_window();
    const uint16_t c = k.nav ? k.nav : k.code;
    const bool term = in_terminal(w);
    auto open = [&](const char *id, bool another) { go_over(V_NONE); lk.unlock(); launch(id, "", another); lk.lock(); };
    switch (c) {
        case 't': open("terminal", true); break;
        case 'f': open("files", false); break;
        case 's': open("settings", false); break;
        case 'm': open("monitor", false); break;
        case 'e': open("editor", false); break;
        case 'h': open("help", false); break;
        case 'n': go_over(over == V_QUICK ? V_NONE : V_QUICK); break;
        // in the terminal Ctrl C, X and V are the program's
        case 'c': if (term) { Event e; e.t = Event::COPY; post(w, e); } break;
        case 'v': if (term) { Event e; e.t = Event::PASTE; e.s = clip_get(); post(w, e); } break;
        case 'p': { lk.unlock(); const std::string p = screenshot(); lk.lock(); s_toast = {p.empty() ? "The picture couldn't be saved" : "Saved to Pictures", I_CAMERA, os::millis() + 1800, -1}; break; }
        case 'l': sleep_now(true); break;
        case 'b': {   // Core 1's screen: the shortcuts, or what the app has for it
            if (over != V_NONE) break;
            bool has = false;
            if (w) { std::lock_guard<std::mutex> lm(w->mx); has = w->page; }
            if (has) { Event e; e.t = Event::PAGE; post(w, e); } else toast("There's no other page for the bottom screen here", I_INFO);
            break;
        }
        case '-': set_num("sound.volume", s_set.vol - 10, 0, 100); show_osd("Sound", s_set.vol ? I_VOLUME : I_MUTE, s_set.vol); break;
        case '=': set_num("sound.volume", s_set.vol + 10, 0, 100); show_osd("Sound", I_VOLUME, s_set.vol); break;
        case '[': set_num("display.top", s_set.top - 10, 5, 100); set_num("display.lower", s_set.low - 10, 5, 100); show_osd("Light", I_SUN, s_set.top); break;
        case ']': set_num("display.top", s_set.top + 10, 5, 100); set_num("display.lower", s_set.low + 10, 5, 100); show_osd("Light", I_SUN, s_set.top); break;
        case K_LEFT: if (w) place(w, Window::SNAP_L); break;
        case K_RIGHT: if (w) place(w, Window::SNAP_R); break;
        case K_UP: if (w) place(w, w->state == Window::MAX ? Window::SNAP_T : Window::MAX); break;
        case K_DOWN: if (w) place(w, w->state == Window::FLOAT ? Window::SNAP_B : Window::FLOAT); break;
        default:
            if (c >= '1' && c <= '9') {   // the windows in the order they were opened
                std::vector<Window *> v = g_z;
                std::sort(v.begin(), v.end(), [](Window *a, Window *b) { return a->id < b->id; });
                if ((size_t)(c - '1') < v.size()) { go_over(V_NONE); raise(v[(size_t)(c - '1')]); }
            }
    }
    s_wake = true;
}

// ---------------------------------------------------------------- the dock: up to six apps, by name in the settings, "-" an empty place
constexpr int DOCK_MAX = 6;
std::vector<std::string> dock_slots()
{
    std::vector<std::string> v;
    const std::string s = cfg::get("dock", "terminal files maps gps groove settings");
    for (size_t i = 0; i < s.size() && v.size() < DOCK_MAX;) {
        const size_t e = std::min(s.find(' ', i), s.size());
        if (e > i) { const std::string id = s.substr(i, e - i); v.push_back(find_app(id) && std::find(v.begin(), v.end(), id) == v.end() ? id : "-"); }
        i = e + 1;
    }
    v.resize(DOCK_MAX, "-");
    return v;
}

// ---------------------------------------------------------------- the panel
int wifi_icon() { return !s_wifi.enabled ? I_WIFI_OFF : !s_wifi.connected ? I_WIFI3 : s_wifi.rssi > -60 ? I_WIFI3 : s_wifi.rssi > -72 ? I_WIFI2 : I_WIFI1; }

void draw_battery(Gfx &g, int x, int y, Color c)
{
    const int p = s_c1.batt_pct;
    g.round({x, y, 20, 10}, 3, c, 14);
    g.fill({x + 20, y + 3, 2, 4}, c);
    if (p >= 0) g.fill({x + 2, y + 2, (16 * p + 50) / 100, 6}, s_c1.charging ? th.good : p <= 15 ? th.bad : c);
    if (s_c1.charging) g.tri(x + 12, y + 0.5f, x + 6.5f, y + 5.8f, x + 10.6f, y + 5.8f, th.text), g.tri(x + 8, y + 9.5f, x + 13.5f, y + 4.2f, x + 9.4f, y + 4.2f, th.text);
}

// Glass: the blurred wallpaper, brightened where something is chosen.
void glass(Gfx &g, Rect r, int rad, int light = 3) { g.round_blit(r, rad, wall::soft(), SW); g.round(r, rad, 0xFFFF, th.dark ? light : light * 3); }
Color on_glass(bool lit) { return th.dark ? (lit ? hex(0xF6F8FF) : hex(0xCDD5E8)) : (lit ? hex(0x1A2340) : hex(0x36415E)); }
// What the keys are on: lit up softly, all round it.
void plate(Gfx &g, Rect r, int rad, bool down = false) { g.round(r, rad, 0xFFFF, (th.dark ? 6 : 17) + (down ? 4 : 0)); }

struct PanelLayout { Rect title, close, tray; };
PanelLayout panel_layout()
{
    Rect r = {0, 0, SW, PANEL};
    PanelLayout p;
    r.left(10);
    p.tray = r.right(112);
    p.close = r.right(32);
    p.title = r;
    return p;
}

void draw_panel(Gfx &g)
{
    const PanelLayout p = panel_layout();
    Window *w = top_window();
    const bool home = over == V_NONE && !w, glass = over == V_MENU || over == V_SWITCH || over == V_DOCK;   // these have the wallpaper behind them
    const Color ink = home ? (Color)0xFFFF : glass ? on_glass(true) : th.text;
    if (!glass && !home) { g.fill({0, 0, SW, PANEL}, th.panel); g.hline(0, PANEL - 1, SW, th.line); }
    if (over == V_MENU || over == V_SWITCH || over == V_DOCK) {
        g.text_in({p.title.x, 0, p.title.w, PANEL}, over == V_MENU ? "Apps" : over == V_SWITCH ? "Open apps" : "Your dock", F12B, ink);
        g.icon_in(p.close, I_CLOSE, ink);
    } else if (w) {
        g.icon(p.title.x, 4, w->info->icon, app_ink(w->info));
        g.text_in({p.title.x + 22, 0, p.title.w - 24, PANEL}, w->title, F12B, th.text);
        g.icon_in(p.close, I_CLOSE, grab == G_PANEL && p.close.has(gx, gy) ? th.bad : th.dim);
    } else if (!g_z.empty()) {   // on the home screen: what's waiting behind it
        g.icon(p.title.x, 4, I_RESTORE, ink);
        g.text_in({p.title.x + 22, 0, p.title.w - 24, PANEL}, g_z.size() == 1 ? g_z[0]->title + " is open" : std::to_string(g_z.size()) + " apps open", F12, ink);
    }
    Rect t = p.tray;
    t.right(8);
    if (!home) {   // the home screen has a bigger one
        const std::string ck = clock_text(time(nullptr));
        g.text_in(t.right(text_w(ck, F12B)), ck, F12B, over == V_QUICK ? th.accent : ink);
        t.right(8);
    }
    draw_battery(g, t.right(22).x, 7, ink);
    t.right(6);
    g.icon(t.right(16).x, 4, (Icon)wifi_icon(), s_wifi.connected ? ink : home || glass ? mix(ink, home || th.dark ? 0 : (Color)0xFFFF, 12) : th.faint);
    t.right(4);
    // a modifier that was tapped waits here
    if (const uint8_t m = kb.latched()) {
        const char *n = m & M_CTRL ? "Ctrl" : m & M_SHIFT ? "Shift" : m & M_FN ? "Fn" : m & M_ALT ? "Alt" : "";
        const int mw = text_w(n, F10);
        const Rect q = {p.close.x - mw - 4, 4, mw + 10, 16};
        g.round(q, 4, kb.locked() ? th.accent : th.sel);
        g.text_in(q, n, F10, kb.locked() ? th.on_accent : th.accent, CENTER);
    } else if (!s_notes.empty() && t.w > 14) g.icon(t.right(16).x, 4, I_BELL, home ? ink : th.accent);
}

// ---------------------------------------------------------------- the menu
void view_menu(Ui &ui)
{
    if (ui.ev.t == Event::KEY) {
        const Key k = ui.ev.key;
        if (k.ch && !k.nav && (k.ch != ' ' || !s_find.empty())) { s_find += k.ch; ui.unfocus(); ui.ev.t = Event::NONE; }
        else if (k.code == K_BKSP && !s_find.empty()) { s_find.pop_back(); ui.unfocus(); ui.ev.t = Event::NONE; }
        else if (k.code == K_BKSP || k.code == K_ESC) { if (s_find.empty()) { go_over(V_NONE); return; } s_find.clear(); ui.ev.t = Event::NONE; }
    }
    Rect r = {0, PANEL, SW, SH - PANEL};
    if (ui.drawing) ui.g.blit(0, 0, wall::soft(), SW, SH, SW);
    Rect top = r.top(38);
    if (ui.icon_button({SW - 44, top.y + 3, 36, 32}, I_HOME, "home")) { home_now(); return; }
    if (ui.drawing) {
        const Rect s = {10, top.y + 5, SW - 60, 28};
        ui.g.round(s, 9, 0xFFFF, th.dark ? 4 : 18);
        ui.g.icon(s.x + 9, s.y + 6, I_SEARCH, s_find.empty() ? on_glass(false) : th.accent);
        const int w = ui.g.text(s.x + 32, s.y + 6, s_find.empty() ? "Type to search" : s_find.c_str(), F12, s_find.empty() ? mix(on_glass(false), th.dark ? 0 : (Color)0xFFFF, 10) : on_glass(true));
        if (!s_find.empty()) ui.g.fill({s.x + 33 + w, s.y + 7, 1, 14}, th.accent);
    }
    std::vector<const AppInfo *> v;
    auto has = [&](const char *hay) {
        std::string h = hay, n = s_find;
        for (auto &c : h) c = (char)tolower(c);
        for (auto &c : n) c = (char)tolower(c);
        return h.compare(0, n.size(), n) == 0 || h.find(" " + n) != std::string::npos;
    };
    for (auto *a : apps()) if (s_find.empty() || has(a->name)) v.push_back(a);
    for (auto *a : apps()) if (!s_find.empty() && !has(a->name) && has(a->about)) v.push_back(a);
    const int cw = SW / 4, ch = 62, content = ((int)v.size() + 3) / 4 * ch;
    ui.wheel(s_grid, r, content);
    ui.limit(r);
    if (!v.empty()) ui.first(v[0]->id);
    if (ui.drawing) ui.g.clip = r;
    for (size_t i = 0; i < v.size(); i++) {
        const int row = (int)(i / 4) * ch, y = r.y + row - (int)s_grid.off;
        const Rect c = Rect{(int)(i % 4) * cw, y, cw, ch}.in(3, 1);
        const auto h = ui.hit(ui.id(v[i]->id), c);
        if (h.focus && s_grid.sel != (int)i) {   // the keys moved here: it scrolls into view
            s_grid.sel = (int)i;
            if (row < s_grid.off) s_grid.off = (float)row;
            if (row + ch > (int)s_grid.off + r.h) s_grid.off = (float)(row + ch - r.h);
            s_wake = true;
        }
        if (h.click) {
            const std::string id = v[i]->id;
            go_over(V_NONE);
            launch(id);
            return;
        }
        if (!ui.drawing || c.b() < r.y || c.y > r.b()) continue;
        const bool on = h.focus || h.down;
        if (on) plate(ui.g, c, 12, h.down);
        ui.g.tile({c.cx() - 20, c.y + 3, 40, 40}, v[i]->icon, v[i]->color, h.down);
        ui.g.text_in({c.x + 3, c.y + 43, c.w - 6, 15}, v[i]->name, F10, on_glass(on), CENTER);
    }
    if (ui.drawing) { ui.scrollbar(r, s_grid.off, content); ui.g.clip = {0, 0, SW, SH}; }
    if (v.empty() && ui.drawing) ui.g.text_in({0, r.y + 40, SW, 20}, "No app is called that", F12, on_glass(false), CENTER);
}

// ---------------------------------------------------------------- the switcher
void view_switch(Ui &ui)
{
    std::lock_guard<std::recursive_mutex> lk(g_wins);
    std::vector<Window *> v(g_z.rbegin(), g_z.rend());   // the last used first
    if (ui.back()) { go_over(V_NONE); return; }
    const bool shut = ui.key(K_BKSP, M_ALT);   // as in a window
    Rect r = content_area();
    if (ui.drawing) ui.g.blit(0, 0, wall::soft(), SW, SH, SW);
    if (v.empty()) {
        if (ui.drawing) ui.g.text_in({0, r.y + 80, SW, 20}, "Nothing is open", F12, on_glass(false), CENTER);
        return;
    }
    const int cols = v.size() <= 2 ? (int)v.size() : v.size() <= 4 ? 2 : 3, rows = ((int)std::min<size_t>(v.size(), 9) + cols - 1) / cols;
    const int cw = std::min(150, (SW - 12) / cols), ch = std::min(130, (r.h - 8) / rows), ox = (SW - cw * cols) / 2, oy = r.y + (r.h - ch * rows) / 2;
    for (size_t i = 0; i < v.size() && i < 9; i++) {
        Window *w = v[i];
        const Rect c = Rect{ox + (int)(i % (size_t)cols) * cw, oy + (int)(i / (size_t)cols) * ch, cw, ch}.in(4);
        const std::string id = "w" + std::to_string(w->id);
        const Rect x = {c.r() - 28, c.y, 28, 26};
        const auto h = ui.hit(ui.id(id.c_str()), c);
        const auto hx = ui.hit(ui.id((id + "x").c_str()), x, false);   // on top of the card
        if (hx.click || (h.focus && shut)) { Event e; e.t = Event::CLOSE; post(w, e); return; }
        if (h.click) { go_over(V_NONE); raise(w); return; }
        if (!ui.drawing) continue;
        const bool lit = h.focus || h.down;
        ui.g.round(c, 11, 0xFFFF, th.dark ? (lit ? 9 : 2) : (lit ? 24 : 8));
        ui.g.tile({c.x + 6, c.y + 4, 18, 18}, w->info->icon, w->info->color);
        ui.g.text_in({c.x + 29, c.y + 2, c.w - 57, 22}, w->title, F10, on_glass(lit));
        ui.g.icon_in(x, I_CLOSE, hx.down ? th.bad : on_glass(lit));
        std::lock_guard<std::mutex> lm(w->mx);
        if (!w->front) continue;
        // the window, made small
        const Rect t = {c.x + 5, c.y + 26, c.w - 10, c.h - 31};
        const int sx = (w->fw << 8) / t.w, sy = (w->fh << 8) / t.h, s = std::max(sx, sy);
        const int tw = (w->fw << 8) / s, tht = (w->fh << 8) / s, x0 = t.x + (t.w - tw) / 2, y0 = t.y + (t.h - tht) / 2;
        for (int yy = 0; yy < tht; yy++)
            for (int xx = 0; xx < tw; xx++) {
                const int px = xx * s >> 8, py = yy * s >> 8, qx = std::min(w->fw - 1, px + (s >> 9)), qy = std::min(w->fh - 1, py + (s >> 9));
                const Color a = mix(w->front[py * w->fw + px], w->front[py * w->fw + qx], 16), b = mix(w->front[qy * w->fw + px], w->front[qy * w->fw + qx], 16);
                ui.g.dot(x0 + xx, y0 + yy, mix(a, b, 16), 32);
            }
    }
}

// ---------------------------------------------------------------- quick settings and notifications
void view_quick(Ui &ui)
{
    if (ui.back()) { go_over(V_NONE); return; }
    Rect r = {SW - 232, PANEL, 232, SH - PANEL};
    if (ui.ev.t == Event::UP && !r.has(gx, gy) && ui.ev.x < r.x) { go_over(V_NONE); return; }
    if (ui.drawing) { ui.g.tint({0, PANEL, SW - 232, SH - PANEL}, 0, th.dark ? 15 : 9); ui.g.fill(r, th.panel); ui.g.vline(r.x, r.y, r.h, th.line); }
    r = r.in(4, 3);
    Ui::Form f;
    ui.form_begin(f, "quick", r);
    // two big switches: what's on is in colour
    Rect two = ui.form_row(f, 54).in(0, 3);
    auto big = [&](Rect q, const char *id, Icon ic, bool on, const char *a, const std::string &b) {
        const auto h = ui.hit(ui.id(id), q);
        if (ui.drawing) {
            if (on) ui.g.round_grad(q, 10, h.focus || h.down ? 0x6FA8FF : 0x4A90FF, h.focus || h.down ? 0x4478F5 : 0x2F66E8);
            else ui.g.round(q, 10, h.focus || h.down ? th.press : th.card);
            ui.g.icon(q.x + 9, q.y + 6, ic, on ? (Color)0xFFFF : th.dim);
            ui.g.text(q.x + 31, q.y + 6, a, F12B, on ? (Color)0xFFFF : th.text, q.w - 36);
            ui.g.text(q.x + 9, q.y + 27, b, F10, on ? hex(0xDCE8FF) : th.dim, q.w - 16);
        }
        return h.click;
    };
    if (big({two.x, two.y, two.w / 2 - 3, two.h}, "Wi-Fi", (Icon)wifi_icon(), s_wifi.enabled && s_wifi.connected, "Wi-Fi", !s_wifi.enabled ? "Off" : s_wifi.connected ? s_wifi.ssid : "Not connected")) { go_over(V_NONE); launch("settings", "wifi"); return; }
    if (big({two.x + two.w / 2 + 3, two.y, two.w / 2 - 3, two.h}, "Dark", th.dark ? I_MOON : I_SUN, th.dark, th.dark ? "Dark" : "Light", th.dark ? "Night colours" : "Day colours")) { cfg::set("look.dark", (int)!th.dark); apply(false); }
    int vol = s_set.vol, top = s_set.top;
    auto slide = [&](Icon ic, const char *id, int *v, int lo) {
        Rect q = ui.form_row(f, 34);
        if (ui.drawing) ui.g.icon(q.x + 8, q.cy() - 8, ic, th.dim);
        q.left(28);
        return ui.slider(q, id, v, lo, 100, 5);
    };
    if (slide(vol ? I_VOLUME : I_MUTE, "vol", &vol, 0)) set_num("sound.volume", vol, 0, 100);
    if (slide(I_SUN, "top", &top, 5)) { cfg::set("display.lower", top); set_num("display.top", top, 5, 100); }
    if (!s_notes.empty()) {
        ui.form_title(f, "Notifications");
        for (size_t i = s_notes.size(); i-- > 0 && i + 4 >= s_notes.size();) {
            const Note n = s_notes[i];
            const Rect q = ui.form_row(f, 38);
            const auto h = ui.hit(9000u + n.at + (uint32_t)i, q);
            if (h.click) { go_over(V_NONE); s_notes.erase(s_notes.begin() + (long)i); if (!n.app.empty()) launch(n.app, n.arg); return; }
            ui.row(Rect{q.x - 4, q.y, q.w + 8, q.h}, h.focus || h.down, n.icon, n.title, n.text);
        }
        if (ui.form_button(f, "Clear them")) s_notes.clear();
    }
    Rect b = ui.form_row(f, 44).in(2, 5);
    if (ui.button(b.left(b.w / 2 - 3), "Settings", I_SETTINGS)) { go_over(V_NONE); launch("settings"); return; }
    b.left(6);
    if (ui.button(b, "Power", I_POWER)) { go_over(V_POWER); return; }
    ui.form_end(f);
}

void view_power(Ui &ui)
{
    int i;
    if (ui.picked("power", &i)) {
        go_over(V_NONE);
        if (i == 0) sleep_now(true);
        if (i == 1 || i == 2) { cfg::flush(); vfs::save_meta(); if (i == 1) c1::restart(); else c1::power_off(); }
        return;
    }
    if (!ui.modal()) go_over(V_NONE);
}

// ---------------------------------------------------------------- locked
void view_lock(Ui &ui)
{
    static std::string pw, why;
    if (ui.drawing) {
        ui.g.blit(0, 0, wall::soft(), SW, SH, SW);
        ui.g.text_in({0, 30, SW, 60}, clock_text(time(nullptr), 'd'), F48, on_glass(true), CENTER);
        ui.g.text_in({0, 96, SW, 18}, why.empty() ? std::string(users::DEFAULT_USER) : why, F12, why.empty() ? th.dim : th.bad, CENTER);
    }
    if (ui.field({70, 122, 180, 32}, "lockpw", &pw, "Password", true, true)) why.clear();
    if (ui.button({110, 164, 100, 32}, "Unlock", I_LOCK) || ui.submitted) {
        users::AsRoot r;
        const bool ok = users::check_password(users::DEFAULT_USER, pw);
        pw.clear();
        why = ok ? "" : "That isn't the password";
        if (ok) go_over(V_NONE);
    }
}

// ---------------------------------------------------------------- the desktop itself
void big_clock(Gfx &g, int cx, int y, Color c, Color dim)   // the time and the date, middle at cx, 80 high
{
    const time_t t = time(nullptr);
    const bool known = t > 1700000000, h24 = cfg::num("clock.24h", 0);
    struct tm tm;
    localtime_r(&t, &tm);
    const std::string s = clock_text(t, 'd');
    const int w = text_w(s, F72);
    const int base = y + F72.asc;   // the digits' foot
    g.text(cx - w / 2, y - (F72.h - F72.asc) / 2, s, F72, c);
    if (known && !h24) g.text(cx + w / 2 + 5, base - F16.asc - (F16.h - F16.asc) / 2, tm.tm_hour < 12 ? "AM" : "PM", F16, dim);
    g.text_in({cx - SW / 2, base + 12, SW, 20}, known ? day_text(t) : "Settings, Date and time sets the clock", F16, dim, CENTER);
}
constexpr int DOCK_CELL = 38, DOCK_H = 42;
void view_desktop(Ui &ui)
{
    if (ui.drawing) big_clock(ui.g, SW / 2, 42, 0xFFFF, 0xFFFF);
    // the dock: all the apps at its left end, then the chosen ones
    const auto v = dock();
    const int n = (int)v.size(), gap = n ? 9 : 0, w = (n + 1) * DOCK_CELL + gap + 8;
    const Rect bar = {(SW - w) / 2, SH - DOCK_H - 6, w, DOCK_H};
    if (ui.drawing) {
        glass(ui.g, bar, 13, 5);
        if (n) ui.g.tint({bar.x + 4 + DOCK_CELL + gap / 2, bar.y + 9, 1, bar.h - 18}, th.dark ? (Color)0xFFFF : 0, 7);
    }
    if (n) ui.first(v[0]->id);
    const auto id = [&](int i) { return i < 0 ? "all apps" : v[(size_t)i]->id; };
    if (ui.focused(id(-1)) && ui.key(K_LEFT)) ui.focus(id(n - 1));   // round and round
    else if (ui.focused(id(n - 1)) && ui.key(K_RIGHT)) ui.focus(id(-1));
    for (int i = -1; i < n; i++) {
        const AppInfo *a = i < 0 ? nullptr : v[(size_t)i];
        const Rect c = {bar.x + 4 + (i + 1) * DOCK_CELL + (i < 0 ? 0 : gap), bar.y - 8, DOCK_CELL, SH - bar.y + 8};   // easy to hit: down to the edge
        const auto h = ui.hit(ui.id(id(i)), c);
        if (h.click) { if (a) launch(a->id); else { go_over(V_MENU); return; } }
        if (!ui.drawing) continue;
        const bool on = h.focus || h.down;
        if (on) plate(ui.g, {c.x, bar.y + 2, c.w, bar.h - 4}, 11, h.down);
        ui.g.tile({c.cx() - 16, bar.y + 4 - (on ? 2 : 0), 32, 32}, a ? a->icon : I_APPS, a ? a->color : 0x4D5A80, h.down);
        if (a) for (auto *x : g_z) if (x->info == a) { ui.g.circle((float)c.cx() - 0.5f, (float)bar.b() - 3.5f, 1.6f, on_glass(true)); break; }   // it's open
        if (!on) continue;
        const char *name = a ? a->name : "All apps";
        const int nw = text_w(name, F12B) + 20, x = std::max(4, std::min(SW - 4 - nw, c.cx() - nw / 2));
        glass(ui.g, {x, bar.y - 28, nw, 22}, 8);
        ui.g.text_in({x, bar.y - 28, nw, 22}, name, F12B, on_glass(true), CENTER);
    }
    if (ui.ev.t == Event::KEY && ui.ev.key.ch && isalnum((uint8_t)ui.ev.key.ch)) { const char c = ui.ev.key.ch; go_over(V_MENU); s_find = std::string(1, c); ui.ev.t = Event::NONE; }   // typing looks for an app
}

// ---------------------------------------------------------------- choosing what's in the dock
void put_in_dock(int slot, const std::string &id)   // an app that's in it already swaps places
{
    auto v = dock_slots();
    const std::string was = v[(size_t)slot];
    if (id != "-") for (auto &x : v) if (x == id) x = was;
    v[(size_t)slot] = id;
    std::string s;
    for (auto &x : v) s += (s.empty() ? "" : " ") + x;
    cfg::set("dock", s);
}
void view_dock(Ui &ui)
{
    if (ui.back()) { go_over(V_NONE); return; }
    const auto slots = dock_slots();
    if (ui.drawing) {
        ui.g.blit(0, 0, wall::soft(), SW, SH, SW);
        ui.g.text_in({12, PANEL + 1, SW - 24, 20}, "Choose a place, then the app for it", F12, on_glass(true));
    }
    const Rect bar = {8, PANEL + 22, SW - 16, 50};
    if (ui.drawing) ui.g.round(bar, 14, 0xFFFF, th.dark ? 4 : 18);
    ui.first(("slot" + std::to_string(s_slot)).c_str());
    for (int i = 0; i < DOCK_MAX; i++) {
        const Rect c = Rect{bar.x + 2 + i * 50, bar.y, 50, bar.h}.in(2, 3);
        const auto h = ui.hit(ui.id(("slot" + std::to_string(i)).c_str()), c);
        if (h.focus || h.click) s_slot = i;
        if (h.click) {
            if (ui.keys) ui.focus(slots[(size_t)i] == "-" ? apps()[0]->id : slots[(size_t)i].c_str());   // Enter: on to the apps
            return;
        }
        if (!ui.drawing) continue;
        const AppInfo *a = find_app(slots[(size_t)i]);
        if (i == s_slot) ui.g.round(c, 11, th.accent, h.focus || h.down ? 26 : 14);
        if (a) ui.g.tile({c.cx() - 16, c.cy() - 16, 32, 32}, a->icon, a->color, h.down);
        else { ui.g.round({c.cx() - 16, c.cy() - 16, 32, 32}, 9, 0xFFFF, th.dark ? 4 : 12); ui.g.icon(c.cx() - 8, c.cy() - 8, I_PLUS, on_glass(false)); }
    }
    Rect r = {0, bar.b() + 4, SW, SH - bar.b() - 4};
    const auto v = apps();
    const int cw = 52, ch = 56, n = (int)v.size() + 1, ox = (SW - 6 * cw) / 2, content = (n + 5) / 6 * ch;
    ui.wheel(s_grid, r, content);
    ui.limit(r);
    if (ui.drawing) ui.g.clip = r;
    for (int i = 0; i < n; i++) {
        const AppInfo *a = i < n - 1 ? v[(size_t)i] : nullptr;
        const int row = i / 6 * ch;
        const Rect c = Rect{ox + i % 6 * cw, r.y + row - (int)s_grid.off, cw, ch}.in(1);
        const auto h = ui.hit(ui.id(a ? a->id : "empty"), c);
        if (h.focus && s_grid.sel != i) {
            s_grid.sel = i;
            if (row < s_grid.off) s_grid.off = (float)row;
            if (row + ch > (int)s_grid.off + r.h) s_grid.off = (float)(row + ch - r.h);
            s_wake = true;
        }
        if (h.click) { put_in_dock(s_slot, a ? a->id : "-"); ui.focus(("slot" + std::to_string(s_slot)).c_str()); return; }
        if (!ui.drawing || c.b() < r.y || c.y > r.b()) continue;
        const bool on = h.focus || h.down, in = a && std::find(slots.begin(), slots.end(), a->id) != slots.end();
        if (on) plate(ui.g, c, 11, h.down);
        const Rect t = {c.cx() - 16, c.y + 4, 32, 32};
        if (a) ui.g.tile(t, a->icon, a->color, h.down);
        else { ui.g.round(t, 9, 0xFFFF, th.dark ? 4 : 12); ui.g.icon_in(t, I_MINUS, on_glass(false)); }
        if (in) { ui.g.circle((float)t.r() - 3, (float)t.y + 3, 6.5f, th.good); ui.g.icon(t.r() - 11, t.y - 5, I_CHECK, 0xFFFF); }
        ui.g.text_in({c.x, c.y + 38, c.w, 14}, a ? a->name : "Empty", F10, on_glass(on), CENTER);
    }
    if (ui.drawing) { ui.scrollbar(r, s_grid.off, content); ui.g.clip = {0, 0, SW, SH}; }
}

// ---------------------------------------------------------------- composing
void draw_title(Gfx &g, Window *w, bool top)
{
    const Rect t = {w->r.x, w->r.y - TITLE, w->r.w, TITLE};
    g.fill(t, top ? th.card : th.panel);
    g.icon(t.x + 6, t.y + 3, w->info->icon, top ? app_ink(w->info) : th.faint);
    g.text_in({t.x + 27, t.y, t.w - 27 - 58, t.h}, w->title, F12B, top ? th.text : th.faint);
    g.icon(t.r() - 52, t.y + 3, I_MAX, th.dim);
    g.icon(t.r() - 23, t.y + 3, I_CLOSE, th.dim);
}

int slide_of(const Window *w, uint32_t now)   // how far down it is on its way in or out
{
    if (s_slide.w != w || now - s_slide.at >= SLIDE) return 0;
    const float t = (float)(now - s_slide.at) / SLIDE, e = (1 - t) * (1 - t);
    return s_slide.out ? (int)((float)SH * t * t) : (int)(54 * e);
}
void draw_window(Gfx &g, Window *w, bool top, int down = 0)
{
    if (down) {   // moving: its picture alone
        std::lock_guard<std::mutex> lk(w->mx);
        const Rect was = g.clip;
        g.clip = was.meet({w->r.x, std::max(PANEL, w->r.y - TITLE), w->r.w, SH});
        const Rect at = {w->r.x, w->r.y + down, w->r.w, w->r.h};
        if (w->front && w->fw == w->r.w && w->fh == w->r.h) g.blit(at.x, at.y, w->front, w->fw, w->fh, w->fw); else g.fill(at, th.bg);
        g.clip = was;
        return;
    }
    const bool framed = w->state != Window::MAX;
    if (w->state == Window::FLOAT) g.shadow({w->r.x, w->r.y - TITLE, w->r.w, w->r.h + TITLE}, 4, 10);
    if (framed) draw_title(g, w, top);
    std::lock_guard<std::mutex> lk(w->mx);
    w->fresh = false;
    if (w->fw != w->r.w || w->fh != w->r.h || !w->front) g.fill(w->r, th.bg);
    if (w->front) {
        const Rect was = g.clip;
        g.clip = was.meet(w->r);
        g.blit(w->r.x, w->r.y, w->front, w->fw, w->fh, w->fw);
        g.clip = was;
    }
    if (w->state == Window::FLOAT) g.box({w->r.x - 1, w->r.y - TITLE - 1, w->r.w + 2, w->r.h + TITLE + 2}, th.line);
    else if (framed) { if (w->r.x) g.vline(w->r.x, w->r.y - TITLE, w->r.h + TITLE, th.line); }
}

void draw_toast(Gfx &g, uint32_t now)
{
    if (const int p = kb.home_progress(now)) {
        const Rect r = {SW / 2 - 78, SH - 54, 156, 44};
        g.shadow(r, 12, 8);
        g.round(r, 12, th.panel);
        g.tile({r.x + 7, r.y + 7, 30, 30}, I_HOME, 0x4F9BFF);
        g.text(r.x + 46, r.y + 7, "Home", F12B, th.text);
        g.round({r.x + 46, r.y + 29, 98, 5}, 2, th.press);
        g.round({r.x + 46, r.y + 29, std::max(5, 98 * p / 100), 5}, 2, th.accent);
        return;
    }
    if (s_toast.until && (int32_t)(s_toast.until - now) > 0) {
        const int tw = s_toast.bar >= 0 ? 150 : std::min(text_w(s_toast.text, F12), SW - 80);
        const Rect r = {(SW - tw - 46) / 2, SH - 46, tw + 46, 34};
        g.shadow(r, 8, 6);
        g.round_box(r, 8, th.line, th.card);
        g.icon(r.x + 11, r.y + 9, s_toast.icon, th.accent);
        if (s_toast.bar >= 0) { g.round({r.x + 38, r.cy() - 2, tw - 4, 4}, 2, th.press); g.round({r.x + 38, r.cy() - 2, (tw - 4) * s_toast.bar / 100, 4}, 2, th.accent); }
        else g.text_in({r.x + 34, r.y, tw + 4, r.h}, s_toast.text, F12, th.text);
    }
    if (s_card_until && (int32_t)(s_card_until - now) > 0 && !s_notes.empty() && over != V_QUICK) {
        const Note &n = s_notes.back();
        const Rect r = {SW - 226, PANEL + 6, 220, 46};
        g.shadow(r, 8, 8);
        g.round_box(r, 8, th.line, th.card);
        g.icon(r.x + 11, r.y + 15, n.icon, th.accent);
        g.text(r.x + 36, r.y + 7, n.title, F12B, th.text, r.w - 46);
        g.text(r.x + 36, r.y + 25, n.text, F10, th.dim, r.w - 46);
    }
}

// The screensaver: the time, what's come in, and black. It wanders a little, so that nothing is ever burnt in.
void draw_saver(Gfx &g)
{
    g.fill(0);
    const int m = (int)(time(nullptr) / 60), n = std::min(3, (int)s_notes.size());
    static const int8_t DX[] = {0, 7, 12, 5, -4, -11, -8}, DY[] = {0, 5, -4, -7, 3};
    const int dx = DX[m % 7], dy = DY[m % 5];
    int y = (n ? 54 - n * 13 : 74) + dy;
    big_clock(g, SW / 2 + dx, y, hex(0xDCE3F2), hex(0x8D98B4));
    y += 108;
    for (int i = 0; i < n; i++, y += 34) {
        const Note &k = s_notes[s_notes.size() - 1 - (size_t)i];
        const int x = 52 + dx, w = SW - 104;
        g.icon(x, y + 6, k.icon, th.accent);
        g.text(x + 26, y, k.title, F12B, hex(0xDCE3F2), w - 26);
        g.text(x + 26, y + 16, k.text, F10, hex(0x8D98B4), w - 26);
    }
}

// A full-screen window with a new picture and nothing over it: that goes to the panel from where it is.
bool show_direct(uint32_t now)
{
    disp::let_go(nullptr);   // while the one before goes out a newer one may come
    std::lock_guard<std::recursive_mutex> lk(g_wins);
    Window *w = front_window();
    if (over != V_NONE || !w || w->state != Window::MAX || s_slide.w || s_toast.until || s_card_until || kb.home_progress(now)) return false;
    std::lock_guard<std::mutex> lm(w->mx);
    if (!w->front || w->r.x || w->fw != SW || w->fh != w->r.h || w->r.h != SH - w->r.y) return false;
    w->fresh = false;
    disp::show(w->front - w->r.y * SW, w->r.y, SH, w->front);
    s_direct = w;
    return true;
}

void compose(uint32_t now)
{
    s_direct = nullptr;
    Gfx g(disp::back(), SW, SH);
    if (s_saver) {
        { std::lock_guard<std::recursive_mutex> lk(g_wins); draw_saver(g); }
        disp::flip(0, SH);
        return;
    }
    {
        std::lock_guard<std::recursive_mutex> lk(g_wins);
        wall::paint(cfg::num("look.wallpaper", 0), th.dark, ACCENTS[cfg::num("look.accent", 0) % ACCENT_N].dark);
        Window *top = front_window();
        const bool covered = over == V_MENU || over == V_SWITCH || over == V_DOCK || over == V_TOUR || over == V_LOCK;   // these fill the screen
        const bool sliding = s_slide.w && now - s_slide.at < SLIDE;
        if (!covered) {
            size_t from = 0;
            for (size_t i = 0; i < g_z.size(); i++) if (!g_z[i]->hidden && g_z[i]->state == Window::MAX && !(sliding && g_z[i] == s_slide.w)) from = i + 1;   // nothing under it shows
            if (!from) {
                memcpy(g.px, wall::sharp(), SW * SH * 2);
                if (!top || top->state != Window::MAX || sliding) {
                    dui.begin(nullptr, g.px, SW, SH, now);
                    dui.keys = s_keyed && !top;   // come home with a key: it shows at once where the keys are
                    view_desktop(dui);
                    dui.end();
                }
            } else from--;
            for (size_t i = from; i < g_z.size(); i++) if (!g_z[i]->hidden || (sliding && s_slide.out && g_z[i] == s_slide.w)) draw_window(g, g_z[i], g_z[i] == top, slide_of(g_z[i], now));
        }
        if (sliding) s_wake = true; else s_slide.w = nullptr;
    }
    if (over != V_NONE) {
        oui.begin(nullptr, g.px, SW, SH, now);
        if (over == V_MENU) view_menu(oui);
        else if (over == V_SWITCH) view_switch(oui);
        else if (over == V_QUICK) view_quick(oui);
        else if (over == V_LOCK) view_lock(oui);
        else if (over == V_DOCK) view_dock(oui);
        else if (over == V_TOUR) tour::view(oui);
        else view_power(oui);
        oui.overlay();
        oui.end();
    }
    if (over != V_LOCK && over != V_TOUR) {
        std::lock_guard<std::recursive_mutex> lk(g_wins);
        draw_panel(g);
        draw_toast(g, now);
    }
    disp::flip(0, SH);
}

// ---------------------------------------------------------------- Core 1's screen
void keycap(Gfx &g, Rect r, const char *s, bool on)
{
    if (on) g.round_grad(r, 4, 0x6FA8FF, 0x3563E8); else g.round(r, 4, th.card, 20);
    if (*s) g.text_in(r, s, F10, on ? (Color)0xFFFF : th.faint, CENTER);
}

void draw_hints(Gfx &g, const std::vector<Hint> &v, int y, int rows)
{
    const bool two = (int)v.size() > rows;
    const int colw = two ? LW / 2 : LW, ph = rows > 6 ? 15 : 16;
    int col[2] = {two ? 30 : 50, 30};
    for (size_t i = 0; i < v.size() && (int)i < rows * 2; i++) col[(int)i / rows] = std::max(col[(int)i / rows], std::min(64, text_w(v[i].keys, F10) + 13));
    for (size_t i = 0; i < v.size() && (int)i < rows * 2; i++) {
        const int c = (int)i / rows, x = 7 + c * colw, yy = y + ((int)i % rows) * ph;
        const int w = text_w(v[i].keys, F10) + 8;
        g.round({x, yy + 1, w, 14}, 4, th.card);
        g.text_in({x, yy + 1, w, 14}, v[i].keys, F10, th.accent, CENTER);
        const int tx = x + std::max(w + 5, col[c]);
        g.text_in({tx, yy, (c + 1) * colw - tx - 2, 16}, v[i].what, F10, th.text);
    }
}

void lower_head(Gfx &g, const std::string &t, Icon ic, uint32_t rgb)
{
    g.fill({0, 0, LW, 23}, th.panel);
    g.tile({4, 2, 19, 19}, ic, rgb);
    g.text_in({30, 0, LW - 90, 23}, t, F12B, th.text);
    g.text_in({LW - 60, 0, 53, 23}, clock_text(time(nullptr), 'p'), F10, th.dim, RIGHT);
}
constexpr uint32_t BLUE = 0x4F9BFF, PINK = 0xFF5FA2, VIOLET = 0x9B7BFF, AMBER = 0xFFB02E, GREEN = 0x3CCB5A, TEAL = 0x19C2B4;

void draw_mods(Gfx &g, uint8_t m)
{
    if (m & M_FN) {   // where the keys are is the point here: the right-hand end of the keyboard
        lower_head(g, "Fn: arrows while typing", I_KEYS, AMBER);
        struct { int c, r; const char *t; bool on; } K[] = {
            {0, 0, "9", false}, {1, 0, "0", false}, {2, 0, "-", false}, {3, 0, "=", false}, {4, 0, "Delete", true},
            {0, 1, "O", false}, {1, 1, "P", false}, {2, 1, "PgUp", true}, {3, 1, "PgDn", true}, {4, 1, "\\", false},
            {0, 2, "K", false}, {1, 2, "Home", true}, {2, 2, "Up", true}, {3, 2, "End", true}, {4, 2, "Enter", false},
            {0, 3, "M", false}, {1, 3, "Left", true}, {2, 3, "Down", true}, {3, 3, "Right", true}, {4, 3, "Space", false}};
        for (auto &k : K) keycap(g, {66 + k.c * 34, 27 + k.r * 21, 32, 19}, k.t, k.on);
        keycap(g, {6, 27, 40, 19}, "Esc", true);
        keycap(g, {6, 48, 40, 19}, "Tab", false);
        g.text_in({6, 114, LW - 12, 18}, "Fn 1 to 0: F1 to F10.  Tap Fn twice to keep it on.", F10, th.dim);
        return;
    }
    if (m & M_OPT) {
        lower_head(g, "Opt: the system", I_APPS, BLUE);
        std::vector<Hint> v = {{"arrows", "Split"}, {"-  =", "Sound"}, {"[  ]", "Light"}, {"N", "Quick"}, {"P", "Picture"}, {"L", "Screens off"},
                               {"T", "Terminal"}, {"F", "Files"}, {"E", "Editor"}, {"M", "Monitor"}, {"S", "Settings"}, {"H", "Help"}};
        Window *w = top_window();
        if (in_terminal(w)) v.insert(v.begin(), {"C  V", "Copy, paste"});
        if (w) { std::lock_guard<std::mutex> lm(w->mx); if (w->page) v.insert(v.begin(), {"B", "Turn page"}); }
        draw_hints(g, v, 26, 7);
        return;
    }
    if (m & M_ALT) {
        lower_head(g, "Alt: switch, close", I_RESTORE, PINK);
        tour::keyboard(g, {2, 25, LW - 4, 62}, {RAW_ALT, RAW_ENTER, RAW_DEL}, kb.down());
        draw_hints(g, {{"Enter", "The app before; again for the next"}, {"Del", "Close this app"}, {"1 to 9", "This app's pages"}}, 88, 3);
        return;
    }
    if (m & M_CTRL) {
        lower_head(g, "Ctrl: in this app", I_KEY, VIOLET);
        draw_hints(g, {{"C", "Copy"}, {"X", "Cut"}, {"V", "Paste"}, {"A", "All of it"}, {"S", "Save"}, {"Z", "Undo"}, {"F", "Find"}}, 26, 4);
        g.wrap({7, 94, LW - 14, 40}, "In the terminal: C stops what's running, D ends it, L clears, R looks back.", F10, th.dim);
        return;
    }
}

void draw_status(Gfx &g)
{
    lower_head(g, procfs::hostname(), I_DEVICE, BLUE);
    auto card = [&](int i, Icon ic, uint32_t c, const std::string &a, const std::string &b) {
        const Rect r = {4 + i % 2 * 118, 27 + i / 2 * 44, 114, 40};
        g.round(r, 9, th.panel);
        g.tile({r.x + 6, r.y + 8, 24, 24}, ic, c);
        g.text(r.x + 37, r.y + 5, a, F10, th.dim, r.w - 41);
        g.text(r.x + 37, r.y + 19, b, F10, th.text, r.w - 41);
    };
    std::string ip = "Not connected";
    for (auto &i : net::ifaces()) if (i.wireless && i.ip) ip = net::ntoa(i.ip);
    card(0, (Icon)wifi_icon(), BLUE, s_wifi.connected ? s_wifi.ssid : "Wi-Fi", s_wifi.enabled ? ip : "Off");
    card(1, I_BOLT, s_c1.batt_pct >= 0 && s_c1.batt_pct <= 15 ? 0xFF6B5E : GREEN, s_c1.charging ? "Charging" : "Battery", s_c1.batt_pct < 0 ? "-" : std::to_string(s_c1.batt_pct) + "%");
    uint64_t tot = 0, fr = 0;
    card(2, I_CARD, AMBER, "Card", !s_c1.card ? "None" : c1::card_info(&tot, &fr) ? os::human(fr) + " free" : "Ready");
    const port::MemInfo m = port::mem();
    card(3, I_CHIP, VIOLET, "Memory", os::human(m.free) + " free");
    draw_hints(g, {{"Enter", "Open"}, {"Opt", "All apps"}}, 117, 1);
}

void compose_low()
{
    if (!s_low) s_low = (Color *)port::big_alloc(LW * LH * 2);
    Gfx g(s_low, LW, LH);
    uint8_t m = (kb.held() | kb.latched()) & (M_FN | M_OPT | M_ALT | M_CTRL);
    std::lock_guard<std::recursive_mutex> lk(g_wins);
    Window *w = top_window();
    // what was put here with Opt B stays while Fn and Ctrl are held: they're part of typing in it
    if (w && over == V_NONE) { std::lock_guard<std::mutex> lm(w->mx); if (w->page && w->has_low) m &= (uint8_t)~(M_FN | M_CTRL); }
    bool own = w && over == V_NONE && !m;   // all of it is the window's
    if (own) { std::lock_guard<std::mutex> lm(w->mx); own = w->has_low; }
    if (!own) g.fill(th.bg);
    if (m && over != V_LOCK && !(over == V_SWITCH && s_alt_tab) && (over != V_TOUR || tour::shows_mods()) && os::millis() - s_mod_at > (m == M_CTRL ? 500 : 250)) draw_mods(g, m);
    else if (over == V_TOUR) tour::lower(g, kb.down());
    else if (over == V_MENU) { lower_head(g, "All apps", I_APPS, BLUE); draw_hints(g, {{"letters", "Find an app"}, {"arrows", "Choose"}, {"Enter", "Open"}, {"Del", "Back"}, {"Esc", "Home"}}, 28, 6); }
    else if (over == V_SWITCH && s_alt_tab) {
        lower_head(g, "Open apps", I_RESTORE, PINK);
        tour::keyboard(g, {2, 27, LW - 4, 62}, {RAW_ALT, RAW_ENTER, RAW_DEL}, kb.down());
        draw_hints(g, {{"Enter", "The next one.  Let go of Alt: go to it"}, {"Del", "Close it"}}, 96, 2);
    } else if (over == V_SWITCH) { lower_head(g, "Open apps", I_RESTORE, PINK); draw_hints(g, {{"arrows", "Choose"}, {"Enter", "Bring it up"}, {"Alt Del", "Close it"}, {"Del", "Back"}, {"Esc", "Home"}}, 28, 6); }
    else if (over == V_DOCK) { lower_head(g, "Your dock", I_DOCK, PINK); draw_hints(g, {{"arrows", "Choose a place"}, {"Enter", "Then an app for it, and Enter"}, {"Empty", "Takes one out"}, {"Del", "Done"}, {"Esc", "Home"}}, 28, 6); }
    else if (over == V_LOCK) { lower_head(g, "Locked", I_LOCK, VIOLET); draw_hints(g, {{"letters", "The password"}, {"Enter", "Unlock"}}, 28, 6); }
    else if (over != V_NONE) { lower_head(g, over == V_QUICK ? "Quick settings" : "Power", over == V_QUICK ? I_SETTINGS : I_POWER, over == V_QUICK ? BLUE : 0xFF6B5E); draw_hints(g, {{"arrows", "Choose, change"}, {"Enter", "Do it"}, {"Del", "Back"}, {"Esc", "Home"}}, 28, 6); }
    else if (!w) draw_status(g);
    else {
        std::lock_guard<std::mutex> lm(w->mx);
        w->low_fresh = false;
        if (w->has_low && w->low_front) memcpy(g.px, w->low_front, LW * LH * 2);
        else {
            lower_head(g, w->title, w->info->icon, w->info->color);
            std::vector<Hint> v = w->hints;
            if (v.empty()) v = {{w->typing ? "Fn arrows" : "arrows", "Move"}, {"Enter", "Choose"}, {w->typing ? "Fn Esc" : "Del", "Back"}};
            if (w->page) v.push_back({"Opt B", "Turn page"});
            v.push_back({"Alt Del", "Close"});
            v.push_back({w->typing ? "Hold Esc" : "Esc", "Home"});
            v.push_back({"Opt", "All apps"});
            draw_hints(g, v, 27, 7);
        }
    }
    disp::lower(s_low);
}

// ---------------------------------------------------------------- input
void end_tour()
{
    const auto d = tour::done();
    cfg::set("tour.done", 1);
    go_over(V_NONE);
    if (d == tour::WIFI) launch("settings", "wifi");
}
void ui_pass(Ui &ui, const Event &e)
{
    for (int k = 0; k < 2; k++) {
        Event none;
        const Over was = over;
        ui.begin(k ? &none : &e, disp::back(), SW, SH, os::millis());
        if (&ui == &dui) view_desktop(ui);
        else if (over == V_MENU) view_menu(ui);
        else if (over == V_SWITCH) view_switch(ui);
        else if (over == V_QUICK) view_quick(ui);
        else if (over == V_POWER) view_power(ui);
        else if (over == V_LOCK) view_lock(ui);
        else if (over == V_DOCK) view_dock(ui);
        else if (over == V_TOUR) { tour::view(ui); if (tour::done()) { end_tour(); return; } }
        if (over != was) return;   // it closed, or another opened: this Ui starts afresh
        ui.overlay();
        ui.end();
        if (!ui.answered()) return;
    }
}

bool front_now() { std::lock_guard<std::recursive_mutex> lk(g_wins); return front_window() != nullptr; }
bool typing_now()   // whether the keys are writing something: then a tap of Esc is no way home
{
    if (over == V_MENU) return !s_find.empty();
    if (over != V_NONE) return over != V_TOUR && oui.typing;
    std::lock_guard<std::recursive_mutex> lk(g_wins);
    Window *w = front_window();
    if (!w) return false;
    std::lock_guard<std::mutex> lm(w->mx);
    return w->typing;
}

void on_key(const Key &k)
{
    if (over != V_NONE || !front_now()) s_wake = true;   // a held key comes by itself, with nothing from Core 1 to wake the picture
    if (over == V_LOCK) { Event e; e.t = Event::KEY, e.key = k; if (k.code != K_OPT_TAP && !(k.mods & M_OPT)) ui_pass(oui, e); return; }
    if (k.code == K_G0_LONG && !(over == V_TOUR && tour::wants_g0())) { go_over(V_POWER); return; }
    if (over == V_TOUR) { if (tour::key(k, kb)) s_wake = true; if (tour::done()) end_tour(); return; }   // it's tried out there: nothing happens for real
    if (k.code == K_OPT_TAP) { go_over(over == V_MENU ? V_NONE : V_MENU); return; }
    if (k.code == K_ESC_LONG || (k.nav == K_ESC && !k.mods && !kb.typing)) { home_now(); return; }
    if (k.mods == M_ALT && k.code == K_ENTER) {   // held: letting go takes the one it's on
        size_t n;
        { std::lock_guard<std::recursive_mutex> lk(g_wins); n = g_z.size(); }
        if (!n) { toast("Nothing is open", I_RESTORE); return; }
        if (over != V_SWITCH) {
            go_over(V_SWITCH);
            s_alt_tab = kb.held() & M_ALT;
            std::lock_guard<std::recursive_mutex> lk(g_wins);
            // the one used before this
            oui.focus(("w" + std::to_string(g_z[n > 1 && top_window() ? n - 2 : n - 1]->id)).c_str());
        } else {
            Event e;
            e.t = Event::KEY, e.key.code = K_TAB;
            ui_pass(oui, e);
        }
        return;
    }
    if (k.mods == M_ALT && k.code == K_BKSP) {   // closes: the app in front, or the one that's chosen among the open ones
        if (over == V_SWITCH) { Event e; e.t = Event::KEY, e.key = k; ui_pass(oui, e); }
        else if (over == V_NONE) close_front();
        else go_over(V_NONE);
        return;
    }
    if (over == V_SWITCH && s_alt_tab && k.mods == s_alt_tab) {   // Alt is still down: the arrows work as they do without it
        Event e;
        e.t = Event::KEY, e.key = k, e.key.mods = 0;
        ui_pass(oui, e);
        return;
    }
    if (k.mods == M_OPT) { shortcut(k); return; }
    Event e;
    e.t = Event::KEY, e.key = k;
    if (over != V_NONE) { ui_pass(oui, e); return; }
    Window *w;
    {
        std::lock_guard<std::recursive_mutex> lk(g_wins);
        w = top_window();
        if (w) post(w, e);
    }
    if (!w) ui_pass(dui, e);
}

void on_touch(bool down, int x, int y, bool move, int x2, int y2)
{
    std::unique_lock<std::recursive_mutex> lk(g_wins);
    Event e;
    e.t = !down ? Event::UP : move ? Event::MOVE : Event::DOWN;
    e.x = x, e.y = y, e.x2 = x2, e.y2 = y2;
    if (down && !move) {
        gx = x, gy = y, swiped = false, grabbed = nullptr;
        if (over == V_LOCK) grab = G_OVER;
        else if (s_card_until && (int32_t)(s_card_until - os::millis()) > 0 && x > SW - 226 && y > PANEL && y < PANEL + 54) grab = G_NOTE;
        else if (y < PANEL) grab = G_PANEL;
        else if (over != V_NONE) grab = G_OVER;
        else {
            grab = G_DESK;
            for (int i = (int)g_z.size() - 1; i >= 0; i--) {
                Window *w = g_z[i];
                if (w->hidden) continue;
                const Rect t = {w->r.x, w->r.y - TITLE, w->r.w, TITLE};
                const bool title = w->state != Window::MAX && t.has(x, y);
                if (!title && !w->r.has(x, y)) continue;
                grabbed = w, grab = title ? G_TITLE : G_WIN;
                gwx = w->r.x, gwy = w->r.y;
                if (w != front_window()) raise(w);
                break;
            }
            if (y >= SH - 10 && front_window()) { if (grab == G_WIN) s_edge = e; else s_edge.t = Event::NONE; grab = G_EDGE; }
        }
        if (grab == G_OVER && y >= SH - 10 && (over == V_MENU || over == V_SWITCH || over == V_DOCK || over == V_QUICK)) { s_edge.t = Event::NONE; grab = G_EDGE; }
    }
    const int dx = x - gx, dy = y - gy;
    const PanelLayout p = panel_layout();
    auto to_window = [&](Event v) { if (grabbed && std::find(g_z.begin(), g_z.end(), grabbed) != g_z.end()) { v.x -= grabbed->r.x, v.y -= grabbed->r.y; if (v.x2 >= 0) v.x2 -= grabbed->r.x, v.y2 -= grabbed->r.y; post(grabbed, v); } };
    switch (grab) {
        case G_EDGE:   // it may be a tap or a drag along the window's last rows: the window hears of it once it can't be a swipe up
            if (swiped) break;
            if (dy < -34) { swiped = true; home_now(); break; }
            if (s_edge.t == Event::NONE) { if (!down && abs(dy) < 8 && over != V_NONE) { Event v; v.t = Event::DOWN, v.x = gx, v.y = gy; lk.unlock(); ui_pass(oui, v); ui_pass(oui, e); lk.lock(); } }
            else if (!down || abs(dx) > 12) { to_window(s_edge), to_window(e); grab = G_WIN; }
            break;
        case G_NOTE:
            if (!down) {
                s_card_until = 0;
                const Note n = s_notes.empty() ? Note() : s_notes.back();
                if (!s_notes.empty()) s_notes.pop_back();
                if (dx < 60 && !n.app.empty()) { lk.unlock(); launch(n.app, n.arg); lk.lock(); }
            }
            break;
        case G_PANEL:
            if (move && dy > 24 && !swiped) { swiped = true; go_over(gx < SW / 2 ? V_MENU : V_QUICK); }   // pulled down
            if (!down && !swiped && abs(dx) < 24) {
                if (p.tray.has(gx, gy)) go_over(over == V_QUICK ? V_NONE : V_QUICK);
                else if (p.close.has(gx, gy)) { Window *w = top_window(); if (over != V_NONE) go_over(V_NONE); else if (w) { Event c; c.t = Event::CLOSE; post(w, c); } }
                else go_over(over == V_SWITCH ? V_NONE : V_SWITCH);
            }
            break;
        case G_OVER: lk.unlock(); if (over != V_NONE) ui_pass(oui, e); lk.lock(); break;
        case G_DESK: lk.unlock(); ui_pass(dui, e); lk.lock(); break;
        case G_WIN:
            to_window(e);
            break;
        case G_TITLE: {
            Window *w = grabbed;
            if (!w || std::find(g_z.begin(), g_z.end(), w) == g_z.end()) break;
            if (move && (swiped || abs(dx) + abs(dy) > 8)) {
                if (w->state != Window::FLOAT) { place(w, Window::FLOAT); gwx = w->r.x = std::max(2, x - w->r.w / 2), gwy = w->r.y; gx = x; }
                swiped = true;
                w->r.x = std::max(30 - w->r.w, std::min(SW - 30, gwx + x - gx));
                w->r.y = std::max(PANEL + TITLE, std::min(SH - 8, gwy + y - gy));
                w->floating = w->r;
            }
            if (!down && !swiped) {
                const int from_r = w->r.x + w->r.w - gx;
                if (from_r < 31) { Event c; c.t = Event::CLOSE; post(w, c); }
                else if (from_r < 62) place(w, Window::MAX);
            }
            if (!down && swiped) {   // let go at an edge: it snaps there
                if (y < PANEL + 6) place(w, Window::MAX);
                else if (x < 8) place(w, Window::SNAP_L);
                else if (x > SW - 9) place(w, Window::SNAP_R);
            }
            break;
        }
        default: break;
    }
    if (!down) grab = G_NONE;
}

int shell_main()
{
    cfg::load();
    apply(true);
    kb.out = on_key;
    kb.mods_changed = [] {
        s_mod_at = os::millis();
        s_wake = true;
        if (over == V_TOUR) { tour::held(kb.held()); return; }
        if (s_alt_tab && !(kb.held() & s_alt_tab)) {   // Alt let go: that window
            s_alt_tab = 0;
            Event e;
            e.t = Event::KEY, e.key.code = K_ENTER;
            if (over == V_SWITCH) ui_pass(oui, e);
        }
    };
    c1::on_status([] { refresh(); });
    s_last_input = os::millis();
    if (g_first_tour && !cfg::num("tour.done", 0)) tour_now();
    uint32_t slow = 0, clock_at = 0;
    bool touching = false;
    int minute = -1;
    for (;;) {
        os::check();   // the desktop can't be killed: it would be started again
        std::deque<In> in;
        const uint32_t t0 = os::millis();
        bool moving = oui.anim || dui.anim || kb.home_progress(t0);
        { std::lock_guard<std::recursive_mutex> lk(g_wins); moving = moving || s_slide.w || (s_toast.until && !s_asleep); }
        {
            std::unique_lock<std::mutex> lk(s_mx);
            if (s_in.empty() && !s_wake && !s_pic && !s_lpic) s_cv.wait_for(lk, std::chrono::milliseconds(std::min(kb.due(t0), moving ? 16 : kb.held() || kb.latched() ? 60 : 200)));
            in.swap(s_in);
        }
        const uint32_t now = os::millis();
        for (auto &i : in) {
            const bool woke = s_asleep || s_saver;
            if (woke && i.down) sleep_now(false), saver(false);
            s_last_input = now;
            if (s_dimmed) s_dimmed = false, lights();
            static bool eat;   // the touch or key that woke the screens does nothing else
            if (i.t == 0) {
                if (woke) { kb.release_all(now); continue; }
                kb.typing = typing_now(), s_keyed = true;
                kb.key(i.a, i.down, now);
            } else if (i.t == 1) {
                s_keyed = false;
                if (i.down && !touching && woke) eat = true;
                if (!eat && (i.down || touching)) on_touch(i.down, i.a, i.b, touching && i.down, i.c, i.d);
                touching = i.down;
                if (!i.down) eat = false;
            } else kb.release_all(now);
            s_wake = true;
        }
        if (s_came.exchange(false) && over != V_NONE && over != V_LOCK && over != V_TOUR) over = V_NONE, s_find.clear(), s_wake = true;
        switch (s_ask.exchange(0)) { case 1: home_now(); break; case 2: tour_now(); break; case 3: dock_now(); break; default: break; }
        kb.tick(now);
        { std::lock_guard<std::recursive_mutex> lk(g_wins); Window *w = over == V_NONE && !s_asleep && !s_saver ? front_window() : nullptr; s_keys_pid = w ? w->pid : 0; }
        static int held_was;   // the bar that fills while Esc is held
        if (const int p = kb.home_progress(now); p || held_was) held_was = p, s_wake = true;
        if (oui.anim && over != V_NONE) { Event e; e.t = Event::TICK; ui_pass(oui, e); s_wake = true; }
        if (dui.anim && over == V_NONE) { Event e; e.t = Event::TICK; ui_pass(dui, e); s_wake = true; }
        { std::lock_guard<std::recursive_mutex> lk(g_wins); if (s_toast.until && (int32_t)(now - s_toast.until) >= 0) { s_toast.until = 0; s_wake = true; } }
        if (s_card_until && (int32_t)(now - s_card_until) >= 0) { s_card_until = 0; s_wake = true; if (s_saver) lights(); }
        if ((kb.held() || kb.latched()) && now - s_mod_at < 400) s_wake = true;
        if (s_low && !s_wake && c1::blit_lost()) disp::lower(s_low);   // the wire dropped some of it
        if (now - slow > 2000 || !slow) {
            slow = now;
            const auto w = net::wifi_status();
            if (w.connected != s_wifi.connected || w.enabled != s_wifi.enabled || w.ssid != s_wifi.ssid || abs(w.rssi - s_wifi.rssi) > 4) s_wake = true;
            if (w.connected && !s_wifi.connected) toast("Connected to " + w.ssid, I_WIFI3);
            else if (!w.connected && s_wifi.connected) toast("Wi-Fi disconnected", I_WIFI_OFF);
            s_wifi = w;
            const auto c = c1::status();
            if (c.batt_pct != s_c1.batt_pct || c.charging != s_c1.charging || c.card != s_c1.card) s_wake = true;
            if (c.batt_pct >= 0 && c.batt_pct <= 10 && !c.charging && s_pw_note != 10) { s_pw_note = 10; notify("Battery low", std::to_string(c.batt_pct) + "% left", I_BOLT); }
            if (c.charging) s_pw_note = -1;
            s_c1 = c;
            if (cfg::due()) cfg::flush();
            apply(false);
        }
        if (now - clock_at > 500) {
            clock_at = now;
            const time_t t = time(nullptr);
            if ((int)(t / 60 % 60) != minute) { minute = (int)(t / 60 % 60); s_wake = true; }
        }
        if (!s_asleep) {
            const uint32_t idle = now - s_last_input, lim = (uint32_t)s_set.sleep * 60000;
            if (lim && idle > lim) sleep_now(true);
            else if (!s_saver && s_set.saver && idle > (uint32_t)s_set.saver * 1000 && (int32_t)(now - s_hold) >= 0) saver(true);
            else if (!s_saver && lim && idle > lim - 12000 && !s_dimmed) s_dimmed = true, lights();
            static uint32_t news;   // something came in: brighter for a moment
            if (s_news != news) { news = s_news; if (s_saver) lights(); }
        }
        if (oui.dirty || dui.dirty) { oui.dirty = dui.dirty = false; s_wake = true; }
        const bool pic = s_pic.exchange(false), low = s_lpic.exchange(false);
        bool all = s_wake.exchange(false);
        if (s_asleep) continue;
        if (s_saver) { if (all) compose(now); continue; }
        if (!all && pic) {   // a game's every picture comes this way
            if (!show_direct(now)) { compose(now); all = over != V_NONE; }
        } else if (all) compose(now);
        if (all || low) compose_low();
        if (all) {
            const uint32_t took = os::millis() - t0;
            if (took < 14) os::sleep_ms(14 - took);   // 60 frames a second are plenty
        }
    }
    return 0;
}

}  // namespace

// ---------------------------------------------------------------- the other threads' side
Window *top_window() { return over == V_NONE || over == V_SWITCH || over == V_QUICK || over == V_MENU || over == V_POWER ? front_window() : nullptr; }

static void wake() { { std::lock_guard<std::mutex> lk(s_mx); } s_cv.notify_all(); }   // (the lock: it may be just about to sleep)
void refresh() { s_wake = true; wake(); }
void shown(Window *w, bool picture, bool low)
{
    if (over != V_NONE) { refresh(); return; }   // the switcher shows them small
    if (w->hidden) return;
    if (picture) s_pic = true;
    if (low) s_lpic = true;
    wake();
}

void focus_changed()
{
    static Window *was;
    Window *w = front_window();
    if (w != was) {
        Event e;
        if (was && std::find(g_z.begin(), g_z.end(), was) != g_z.end()) { e.t = Event::BLUR; post(was, e); }
        if (w) { e.t = Event::FOCUS; post(w, e); }
        was = w;
    }
    refresh();
}

void appeared() { s_came = true; }

void forget(Window *w) { if (grabbed == w) grabbed = nullptr; if (s_slide.w == w) s_slide.w = nullptr; if (s_direct == w) s_direct = nullptr; }

void slide_in(Window *w) { s_slide = {w, os::millis(), false}; }

std::string clock_text(time_t t, char how)
{
    if (t < 1700000000) return "--:--";
    struct tm tm;
    localtime_r(&t, &tm);
    const bool h24 = cfg::num("clock.24h", 0);
    char b[24];
    strftime(b, sizeof b, h24 ? (how == 's' ? "%H:%M:%S" : "%H:%M") : how == 's' ? "%I:%M:%S %p" : how == 'd' ? "%I:%M" : "%I:%M %p", &tm);
    return !h24 && b[0] == '0' ? b + 1 : b;   // (the chip's strftime has no %-I)
}
std::string day_text(time_t t, bool year)
{
    struct tm tm;
    localtime_r(&t, &tm);
    char day[16], mon[16];
    strftime(day, sizeof day, "%A", &tm), strftime(mon, sizeof mon, "%B", &tm);
    const std::string d = std::to_string(tm.tm_mday), y = std::to_string(tm.tm_year + 1900);
    return cfg::num("clock.24h", 0) ? day + (", " + d) + " " + mon + (year ? " " + y : "") : day + std::string(", ") + mon + " " + d + (year ? ", " + y : "");
}

bool g_first_tour = true;
// Any thread may ask; the shell's does it.
void go_home() { s_ask = 1; refresh(); }
void open_tour() { s_ask = 2; refresh(); }
void edit_dock() { s_ask = 3; refresh(); }
std::vector<const AppInfo *> dock()
{
    std::vector<const AppInfo *> v;
    for (auto &id : dock_slots()) if (const AppInfo *a = find_app(id)) v.push_back(a);
    return v;
}

void raise(Window *w)
{
    if (w != front_window()) slide_in(w);
    g_z.erase(std::remove(g_z.begin(), g_z.end(), w), g_z.end());
    g_z.push_back(w);
    w->hidden = false;
    focus_changed();
}

void place(Window *w, Window::State s)
{
    const Rect a = content_area();
    static int nth;
    if (s == Window::FLOAT && w->floating.empty()) {
        const int k = nth++ % 4;
        w->floating = {28 + k * 14, a.y + TITLE + 12 + k * 12, 236, 146};
    }
    w->state = s;
    switch (s) {
        case Window::MAX: w->r = a; break;
        case Window::FLOAT: w->r = w->floating; break;
        case Window::SNAP_L: w->r = {0, a.y + TITLE, SW / 2, a.h - TITLE}; break;
        case Window::SNAP_R: w->r = {SW / 2, a.y + TITLE, SW / 2, a.h - TITLE}; break;
        case Window::SNAP_T: w->r = {0, a.y + TITLE, SW, a.h / 2 - TITLE}; break;
        case Window::SNAP_B: w->r = {0, a.y + a.h / 2 + TITLE, SW, a.h - a.h / 2 - TITLE}; break;
    }
    Event e;
    e.t = Event::RESIZE;
    post(w, e);
    refresh();
}

void toast(const std::string &t, Icon i) { std::lock_guard<std::recursive_mutex> lk(g_wins); s_toast = {t, i, os::millis() + 2200, -1}; refresh(); }
void notify(const std::string &title, const std::string &text, Icon i, const std::string &app, const std::string &arg)
{
    std::lock_guard<std::recursive_mutex> lk(g_wins);
    s_notes.push_back({title, text, app, arg, i, os::millis()});
    if (s_notes.size() > 20) s_notes.erase(s_notes.begin());
    s_card_until = os::millis() + 4500, s_news = os::millis();
    refresh();
}
std::vector<Note> notes() { std::lock_guard<std::recursive_mutex> lk(g_wins); return s_notes; }

static void input(const In &i) { { std::lock_guard<std::mutex> lk(s_mx); if (s_in.size() < 128) s_in.push_back(i); } s_cv.notify_all(); }
void input_key(int raw, bool down)
{
    if (raw >= 0 && raw < 64) { if (down) s_down[raw >> 5] |= 1u << (raw & 31); else s_down[raw >> 5] &= ~(1u << (raw & 31)); }
    input({0, raw, 0, down});
}
void input_keys_lost() { s_down[0] = s_down[1] = 0; input({2, 0, 0, false}); }
bool keys_held(int pid, uint64_t *down)
{
    const uint64_t d = s_down[0] | (uint64_t)s_down[1] << 32, chord = 1ull << RAW_OPT | 1ull << RAW_ALT | 1ull << RAW_CTRL;
    *down = 0;
    if (s_keys_pid != pid) return false;
    if (!(d & chord)) *down = d;
    return true;
}
void stay_awake() { s_last_input = os::millis(); }
void hold_saver() { s_hold = os::millis() + 3000; }
void input_touch(bool down, int x, int y, int x2, int y2) { input({1, x, y, down, x2, y2}); }
uint32_t idle_ms() { return os::millis() - s_last_input; }

void start()
{
    os::spawn("desktop", "/usr/bin/desktop", 24 * 1024, 0, shell_main, [](os::Proc *p) { p->ppid = 1; p->sid = p->pid; p->ctty = nullptr; p->sigignore = 0xFFFFFFFF; });
}

// ---------------------------------------------------------------- pictures of the screens
static uint32_t crc32_of(const uint8_t *p, size_t n, uint32_t c)
{
    c = ~c;
    while (n--) { c ^= *p++; for (int i = 0; i < 8; i++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1))); }
    return ~c;
}
std::string screenshot()
{
    // both screens as they sit, on one picture; a PNG with its data stored as it is
    const int W = SW, H = SH + 8 + LH, x0 = (SW - LW) / 2;
    {
        std::lock_guard<std::recursive_mutex> lk(g_wins);
        if (Window *w = s_direct) { std::lock_guard<std::mutex> lm(w->mx); if (w->front && w->fw == SW) memcpy(disp::back() + w->r.y * SW, w->front, (size_t)std::min(w->fh, SH - w->r.y) * SW * 2); }
    }
    std::string d;
    d.reserve((size_t)(W * 3 + 1) * H + 200);
    for (int y = 0; y < H; y++) {
        d += '\0';
        for (int x = 0; x < W; x++) {
            Color c = 0;
            if (y < SH) c = disp::back()[y * SW + x];
            else if (y >= SH + 8 && s_low && x >= x0 && x < x0 + LW) c = s_low[(y - SH - 8) * LW + x - x0];
            d += (char)((c >> 11) * 255 / 31), d += (char)((c >> 5 & 63) * 255 / 63), d += (char)((c & 31) * 255 / 31);
        }
    }
    std::string z = "\x78\x01";
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < d.size(); i += 65535) {
        const size_t n = std::min<size_t>(65535, d.size() - i);
        const char h[5] = {(char)(i + n == d.size()), (char)n, (char)(n >> 8), (char)~n, (char)(~n >> 8)};
        z.append(h, 5);
        z.append(d, i, n);
    }
    for (size_t i = 0; i < d.size(); i++) { a = (a + (uint8_t)d[i]) % 65521; b = (b + a) % 65521; }
    auto be = [](std::string &s, uint32_t v) { for (int i = 24; i >= 0; i -= 8) s += (char)(v >> i); };
    be(z, b << 16 | a);
    std::string o = "\x89PNG\r\n\x1a\n";
    auto chunk = [&](const char *t, const std::string &body) { be(o, (uint32_t)body.size()); std::string x = t + body; o += x; be(o, crc32_of((const uint8_t *)x.data(), x.size(), 0)); };
    std::string h;
    be(h, (uint32_t)W), be(h, (uint32_t)H);
    h += "\x08\x02"; h += std::string(3, '\0');
    chunk("IHDR", h), chunk("IDAT", z), chunk("IEND", "");
    users::AsRoot r;
    const std::string dir = vfs::isdir("/mnt/sd") && s_c1.card ? "/mnt/sd/Pictures" : std::string("/home/") + users::DEFAULT_USER + "/Pictures";
    if (!vfs::exists(dir)) { vfs::mkdir(dir, 0755); vfs::chown(dir, 1000, 1000); }
    char name[64];
    const time_t t = time(nullptr);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(name, sizeof name, "/Screen %Y-%m-%d %H.%M.%S.png", &tm);
    if (vfs::write_file(dir + name, o)) return "";
    vfs::chown(dir + name, 1000, 1000);
    return dir + name;
}

}  // namespace wm
