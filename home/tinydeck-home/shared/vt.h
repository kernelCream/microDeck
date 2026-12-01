// A VT100/xterm-compatible terminal emulator: the screen model the CYD and the Cardputer draw.
// Supports what Linux programs use: cursor addressing, scroll regions, insert/delete, SGR with
// 16/256/true colour, the alternate screen, DEC line drawing, UTF-8, tab stops, and the reports
// programs ask for (DA, DSR/CPR, window size). Portable C++ (Arduino, ESP-IDF, PC).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace vt {

enum : uint8_t { A_BOLD = 1, A_UNDER = 2, A_REV = 4, A_BLINK = 8, A_DIM = 16, A_DEFBG = 32, A_INVIS = 64, A_DEFFG = 128 };

struct Cell {
    uint8_t ch;    // glyph index into the font's code point table
    uint8_t attr;
    uint8_t fg, bg;   // xterm 256-colour indices (ignored when A_DEFFG / A_DEFBG)
};

struct Term;
typedef void (*ReplyFn)(void *ctx, const char *s, size_t n);
typedef void (*ScrollOutFn)(void *ctx, const Cell *row, int cols);

struct Term {
    static const int MAXR = 48, MAXC = 96;
    int rows = 30, cols = 80;
    Cell main_buf[MAXR * MAXC];
    Cell alt_buf[MAXR * MAXC];
    Cell *buf = main_buf;
    bool alt = false;
    int x = 0, y = 0;
    bool pending_wrap = false;
    uint8_t attr = A_DEFFG | A_DEFBG, fg = 7, bg = 0;
    int top = 0, bot = 29;
    bool autowrap = true, origin = false, insert = false, cursor_on = true, app_cursor = false, app_keypad = false, reverse_screen = false;
    bool bracketed_paste = false, lnm = false;
    uint8_t charset[2] = {0, 0};   // 0 = ASCII, 1 = DEC special graphics
    int gl = 0;
    bool tabs[MAXC];
    struct Saved { int x, y; uint8_t attr, fg, bg; uint8_t charset[2]; int gl; bool origin, pending; } saved, saved_alt;
    uint32_t dirty[MAXR / 32 + 1];
    bool all_dirty = true;
    char title[64] = "";
    // parser
    int state = 0;
    int params[16];
    int nparams = 0;
    bool param_started = false;
    char priv = 0, inter = 0;
    char osc[128];
    int osclen = 0;
    uint32_t utf = 0;
    int utf_left = 0;
    uint16_t last_glyph = ' ';
    // hooks
    ReplyFn reply = nullptr;
    ScrollOutFn scroll_out = nullptr;
    void *ctx = nullptr;
    void (*bell)(void *ctx) = nullptr;
    void (*resized)(void *ctx, int rows, int cols) = nullptr;   // the host asked (CSI 8;r;c t)

    void init(int r, int c);
    void resize(int r, int c);
    void reset();
    void feed(const char *s, size_t n);
    void feed(uint8_t b);
    Cell *row(int r) { return buf + r * MAXC; }
    bool row_dirty(int r) const { return all_dirty || (dirty[r >> 5] >> (r & 31) & 1); }
    void clear_dirty() { memset(dirty, 0, sizeof dirty); all_dirty = false; }
    void touch(int r) { if (r >= 0 && r < rows) dirty[r >> 5] |= 1u << (r & 31); }
    // Write the visible screen as ANSI text that recreates it (to repaint a terminal that rebooted).
    size_t dump(char *out, size_t cap);

    static uint8_t glyph_of(uint32_t cp);   // code point -> glyph index ('?' when the font lacks it)
    static uint32_t cp_of(uint8_t glyph);
    static uint32_t rgb_of(uint8_t idx);    // 256-colour index -> 0xRRGGBB
    static uint8_t nearest(int r, int g, int b);

private:
    void put(uint32_t cp);
    void linefeed();
    void index_up(int n = 1);
    void index_down(int n = 1);
    void clear_cells(int r, int c0, int c1);
    void csi(char final);
    void sgr();
    void set_mode(bool on);
    void esc(char c);
    void do_osc();
    void respond(const char *s);
    void save_cursor();
    void restore_cursor();
    Cell blank() const;
    int p(int i, int def) const { return i < nparams && params[i] > 0 ? params[i] : def; }
};

}  // namespace vt
