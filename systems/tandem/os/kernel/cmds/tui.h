// Full-screen terminal programs (nano, vi, less, top): raw mode, key decoding, a diffing screen.
#pragma once
#include "../os.h"
#include <string>
#include <vector>

namespace tui {

enum Key : int {
    K_NONE = -1, K_EOF = -2,
    K_UP = 0x100, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END, K_PGUP, K_PGDN, K_DEL, K_INS,
    K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_F11, K_F12,
    K_CUP, K_CDOWN, K_CLEFT, K_CRIGHT,   // ctrl+arrows
    K_ALT = 0x1000,                      // Alt/Meta + key: K_ALT | ch
};

struct Raw {   // raw mode + alternate screen for the lifetime of the object
    os::Termios saved;
    bool alt;
    explicit Raw(bool alt_screen = true, bool keep_isig = false);
    ~Raw();
};

int read_key(int timeout_ms = -1);   // -1 waits forever; K_NONE on timeout
extern thread_local bool alt_keys;   // ESC+key = Alt+key (nano, less); vi turns it off: ESC always ends a mode
std::string key_name(int k);

// A screen buffer: set lines, then flush() sends only the rows that changed.
struct Screen {
    int rows = 0, cols = 0;
    std::vector<std::string> want, have;   // full rows including escape sequences
    int cur_r = 0, cur_c = 0;
    bool cursor = true;
    Screen();
    void resize();
    void clear();
    void put(int row, const std::string &text);   // the row's whole content
    void flush();
    void invalidate();
};

// Visible width of a string with ANSI escapes removed.
int visible_width(const std::string &s);
// Cut a plain-text string to fit n columns (by display width).
std::string fit(const std::string &s, int n, bool pad = true);

}  // namespace tui
