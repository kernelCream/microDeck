// Between wm.cpp and shell.cpp only.
#pragma once
#include "wm.h"
#include <condition_variable>
#include <deque>
#include <mutex>

namespace wm {
struct Window {
    enum State : uint8_t { MAX, FLOAT, SNAP_L, SNAP_R, SNAP_T, SNAP_B };
    int id = 0, pid = 0, uid = 0;
    const AppInfo *info = nullptr;
    App *app = nullptr;
    std::string title;
    State state = MAX;
    bool hidden = false;
    Rect r;                         // the content, on the screen
    Rect floating;                  // where it floats when it does
    std::mutex mx;                  // the rest
    std::condition_variable cv;
    std::deque<Event> q;
    Color *front = nullptr, *back = nullptr;
    int fw = 0, fh = 0, bw = 0, bh = 0;
    Color *low_front = nullptr, *low_back = nullptr;
    bool has_low = false, low_fresh = false, fresh = false, typing = false, terminal = false;
    std::vector<Hint> hints;
    bool page = false;              // Opt B puts something of its own on Core 1's screen (App::has_page)
    ~Window();
};
extern std::recursive_mutex g_wins;
extern std::vector<Window *> g_z;   // bottom to top
// the shell's side (call with g_wins held)
Window *top_window();               // the one with the focus, nullptr: the desktop
void place(Window *w, Window::State s);
void raise(Window *w);
void shown(Window *w, bool picture, bool low);   // it has a new picture, or a new one for Core 1: that alone goes out, if nothing else is new
void focus_changed();
void slide_in(Window *w);           // it's new on the screen
void appeared();                    // a window came up: menus and the like close
void forget(Window *w);             // it's going: nothing may point at it
}
namespace cfg { bool due(); }
