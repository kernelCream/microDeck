// Windows. Every app is a process with a window: its own thread, its own surface, its own events. The shell (shell.cpp)
// puts the surfaces on the screen, moves the focus, and draws the panel, menu, switcher and Core 1's screen.
#pragma once
#include <time.h>
#include <string>
#include <vector>
#include "ui.h"

namespace wm {

constexpr int SW = 320, SH = 240;       // Core 2's screen
constexpr int LW = 240, LH = 135;       // Core 1's
constexpr int PANEL = 24, TITLE = 22;   // the bar at the top, a floating window's title

struct Hint { std::string keys, what; };
struct Window;
struct AppInfo;

struct App {
    Ui ui;
    Window *win = nullptr;
    const AppInfo *info = nullptr;
    virtual ~App() {}
    virtual void view() = 0;                              // the window (ui.h)
    virtual void opened(const std::string &arg) {}        // once, before the first view()
    virtual bool tick() { return false; }                 // every period() ms; true: draw again
    virtual int period() { return 1000; }
    virtual bool lower(Gfx &g) { return false; }          // Core 1's screen while this has the focus; false: its shortcuts
    virtual std::vector<Hint> hints() { return {}; }
    // Something of its own that Opt B puts on Core 1's screen in place of the shortcuts, and takes off again: whether there is
    // such a thing, and doing it. While it's there lower() draws it.
    virtual bool has_page() { return false; }
    virtual void turn_page() {}
    virtual bool event(Event &e) { return false; }        // before view() gets it; true: used
    virtual bool close() { return true; }                 // false: not yet (it asked something first)
    void title(const std::string &t);
    void quit() { quit_ = true; }
    void poke();                                          // from any thread: draw again
    void lower_dirty() { low_ = true; }
    bool focused() const;
    bool covers = false;                                  // view() paints all of the window: it isn't cleared first
    bool terminal = false;                                // a program in a terminal has the keys: Ctrl C and V are its own, copying is on Opt
    int lower_every = 0;                                  // ms at least between two drawings of Core 1's screen (when the window moves all the time)
    int run(const std::string &arg);
private:
    bool quit_ = false, low_ = true;
    uint32_t low_at_ = 0;
    void pass(const Event &e);
};

struct AppInfo {
    const char *id, *name;
    Icon icon;
    uint32_t color;               // its icon's
    const char *about;            // one line, for the menu and `man`
    App *(*make)();
    uint16_t stack_kb;
    int order;                    // in the menu
    bool many;                    // each launch opens another window
    const AppInfo *next;
};
inline Color app_ink(const AppInfo *a) { const Color c = hex(a->color); return th.dark ? mix(c, 0xFFFF, 7) : mix(c, 0, 7); }   // its colour, for its sign alone
const AppInfo *first_app();
const AppInfo *find_app(const std::string &id_or_name);
std::vector<const AppInfo *> apps();      // in the menu's order
struct AppReg { AppReg(AppInfo *a); };
#define TANDEM_APP(id, name, icon, color, cls, stack_kb, order, many, about)                                                     \
    static ::wm::App *make_##id() { return new cls; }                                                                            \
    static ::wm::AppInfo info_##id = {#id, name, icon, color, about, make_##id, stack_kb, order, many, nullptr};                  \
    static ::wm::AppReg reg_##id(&info_##id);

// Open an app (or bring its window up). Returns its pid, or -errno.
int launch(const std::string &id, const std::string &arg = "", bool another = false);
bool open_file(const std::string &path);  // with the app for it

void toast(const std::string &text, Icon icon = I_INFO);
void notify(const std::string &title, const std::string &text, Icon icon = I_BELL, const std::string &app = "", const std::string &arg = "");
struct Note { std::string title, text, app, arg; Icon icon; uint32_t at; };
std::vector<Note> notes();

void clip_set(const std::string &s);
std::string clip_get();

// ---- input, from the drivers' threads
void input_key(int raw, bool down);
void input_keys_lost();                   // Core 1 went quiet: let go of everything
void input_touch(bool down, int x, int y, int x2 = -1, int y2 = -1);   // x2, y2: a second finger

// ---- the shell
extern bool g_first_tour;                 // the tour opens by itself on the first start (the tests turn that off)
void start();                             // the desktop process
void go_home();                           // the desktop, with every app left open
void open_tour();                         // how it all works, step by step
void edit_dock();                         // choose the apps on the home screen
std::vector<const AppInfo *> dock();      // those, in order
void refresh();                           // something the panel shows changed
void post(Window *w, const Event &e);
struct WinInfo { int id, pid; std::string title, app, state; Rect r; bool focused; };
std::vector<WinInfo> windows();
bool focus_window(int id);
bool close_window(int id);
std::string screenshot();                 // both screens, a PNG; the path
uint32_t idle_ms();                       // since the last key or touch
// For games. The keys that are down right now (bit = raw key, keys.h), for the app whose process this is; false: something
// else has the keys (another window, the menu, the screens are off) and it had better wait. With Ctrl, Opt or Alt held none is.
bool keys_held(int pid, uint64_t *down);
void stay_awake();                        // as if a key had been pressed: the screens stay on
void hold_saver();                        // no screensaver for the next 3 seconds: something here is being watched
std::string day_text(time_t t, bool year = false);   // Monday, December 28; Monday, 28 December with the 24-hour clock
std::string clock_text(time_t t, char how = 'p');   // a time of day, in 12 hours or 24 as it's set. d: just the digits, p: with AM or PM, s: and seconds

}  // namespace wm

// ---- the screens (a driver each on the device, a window on the PC)
namespace disp {
Color *back();                            // the frame to draw into
void flip(int y0, int y1);                // rows [y0, y1) of it are new: show them
// Without copying it first: rows [y0, y1) of a picture as wide as the screen (px is where its row 0 would be). It's read while
// it goes out, so nothing may touch it before let_go(first) has returned. first: what the picture's owner knows it by.
void show(const Color *px, int y0, int y1, const Color *first);
void let_go(const Color *first);          // waits until it's out; nullptr: until whatever is on its way is
void light(int top, int lower);           // 0..100
void lower(const Color *px);              // Core 1's 240 x 135: what changed goes over the link
int vcom();                               // the voltage that keeps fine patterns from flickering, 1..127: each panel has its own
void vcom(int v);                         // 0: keeps the one it has for good
std::string about();                      // how the panel is doing, in a line
}

// ---- settings: ~/.config/tandem.conf, plain "name = value" lines
namespace cfg {
std::string get(const char *key, const char *def = "");
int num(const char *key, int def);
void set(const char *key, const std::string &v);
void set(const char *key, int v);
void load();
void flush();                             // now (it's saved by itself a moment after a change)
}
