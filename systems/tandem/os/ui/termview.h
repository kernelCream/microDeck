// A terminal in a part of a window: a shell on a pseudo terminal of its own, what it has written, scrolling and copying.
// The Terminal is one that fills its window; the Editor has one under the text.
#pragma once
#include "wm.h"
#include "vt.h"
#include "os.h"
#include <atomic>
#include <mutex>

namespace wm {
struct TermView {
    TermView() = default;
    TermView(const TermView &) = delete;
    ~TermView();
    // cmd: run that first, then a shell; "": a shell. dir: where, "" for here. poke: called from any thread when there's something new to draw
    void start(const std::string &cmd, const std::string &dir, Rect where, std::function<void()> poke);
    bool ended();                          // the shell is gone (ask now and then: it's waited for here)
    void type(const std::string &s);       // as if from the keys
    bool event(Event &e);                  // keys, paste, copy, and touches (in the window); true: used
    // keys: it has them. fit: false while its size is still being changed by a finger
    void draw(Gfx &g, Rect where, bool keys, bool fit = true);
    void lower(bool on);                   // it's on Core 1's screen now, or not: that has a text size of its own, and no touch

    bool at_prompt() const { return tty && tty->prompting; }
    uint32_t prompts() const { return tty ? (uint32_t)tty->prompts : 0; }
    int status() const { return tty ? (int)tty->status : 0; }
    std::string dir() const;               // where the shell is
    bool pictured() const { return drawn; }   // a program shows a picture over the text (scr, deck.picture): give it room
    os::TtyDev::Trouble trouble() const;   // the error the last Python script here ended with
    void forget_trouble();
    std::string title();                   // what the program calls it, "" for nothing
    bool blink = true;                     // the cursor: the app turns it over

private:
    static constexpr int KEEP = 600;       // lines that scrolled out
    std::mutex mx;
    vt::Term *t = nullptr;
    vt::Cell *back = nullptr;              // KEEP rows of MAXC
    uint8_t *backw = nullptr;              // how wide each was
    int nback = 0, at = 0;                 // rows kept, the next one's place
    os::TtyP tty;
    uint16_t *pic = nullptr;               // under mx
    int pw = 0, ph = 0;
    std::atomic<bool> drawn{false};
    Rect box;
    int child = 0, off = 0;                // off: lines scrolled up
    bool bell = false;
    int font = 3;
    bool low = false;
    const char *font_key() const { return low ? "terminal.font.lower" : "terminal.font"; }
    // choosing text: in lines counted from the oldest kept one
    bool sel = false, picking = false;
    int s0r = 0, s0c = 0, s1r = 0, s1c = 0, off0 = 0;
    bool pressing = false, moved = false;
    uint32_t down_at = 0;
    int px = 0, py = 0;
    std::string answers;                   // what the screen has to say to the program (where the cursor is...), sent once mx is free

    void size(int *r, int *c) const;
    void resize();
    void set_font(int f);
    void keep(const vt::Cell *row, int cols);
    const vt::Cell *line(int i, int *w);
    std::string picked();
};
}  // namespace wm
