// The toolkit. A window is one function, view(), written top to bottom:
//
//     Rect r = ui.body();
//     if (ui.button(r.bottom(40).in(6, 4), "Scan")) start_scan();
//     int hit = ui.list("nets", r, n, 34, st, [&](int i, Rect row, bool sel) { ... });
//
// It runs once with an event (nothing is drawn; a widget that was tapped or got Enter says so) and once more to draw.
// Fingers, keys, focus, scrolling and dialogs are done here, so they are the same in every window.
#pragma once
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>
#include "gfx.h"
#include "theme.h"
#include "keys.h"

struct Event {
    enum T : uint8_t { NONE, KEY, DOWN, MOVE, UP, TICK, RESIZE, FOCUS, BLUR, CLOSE, PASTE, COPY, CUT, USER, PAGE } t = NONE;   // PAGE: Opt B (App::turn_page)
    Key key;
    int x = 0, y = 0;      // touch, in the window
    int x2 = -1, y2 = -1;  // a second finger, -1: none
    int a = 0;
    std::string s;         // PASTE: the text; USER: anything
};

struct ListState { int sel = 0; float off = 0, vel = 0; int shown = -1; };

struct Ui {
    Gfx g;                 // draws nothing during the event pass
    bool drawing = false;
    Event ev;              // the event; .t = NONE once somebody used it
    int w = 0, h = 0;
    uint32_t now = 0;
    bool typing = false;   // a text field has the keys (or the app says so)
    bool keys = true;      // keys were used last, not a finger: show where the focus is
    bool anim = false;     // something moves: draw again soon
    bool dirty = true;     // the app: draw again

    // ---- a pass (App::run and the shell do this)
    void begin(const Event *e, Color *px, int w, int h, uint32_t now);
    void end();
    Rect body() const { return {0, 0, w, h}; }

    // ---- widgets
    struct Hit { bool click = false, down = false, focus = false, hold = false; };
    Hit hit(uint32_t id, Rect r, bool focusable = true, bool drag = false);   // the base of the rest
    bool button(Rect r, const char *label, Icon icon = I_NONE, bool primary = false, bool enabled = true);
    bool icon_button(Rect r, Icon icon, const char *id = nullptr, bool on = false, bool enabled = true);
    bool tabs(Rect r, const std::vector<const char *> &names, int *sel);          // Alt 1-9 too
    bool toggle(Rect r, const char *label, bool *v, const char *sub = nullptr);
    bool slider(Rect r, const char *id, int *v, int lo, int hi, int step);
    // One line of text. True when it changed; submitted is true on Enter.
    bool field(Rect r, const char *id, std::string *s, const char *hint = "", bool secret = false, bool grab = false);
    // The same over several lines (Shift Enter begins one). While it's empty it isn't typing yet: the arrows go on moving the page, and the
    // first letter begins. lines_of: how many it takes at a width, at least 1.
    bool area(Rect r, const char *name, std::string *s, const char *hint = "");
    int lines_of(const std::string &s, int w);
    int cursor() const { return cursor_; }           // in the field that has the keys
    bool submitted = false;
    // Rows. Returns the row tapped or entered, -1 for none; held gets a row held down (or `m`, the menu key).
    int list(const char *id, Rect r, int n, int rowh, ListState &st, const std::function<void(int, Rect, bool)> &row, int *held = nullptr);
    // The same for things of different heights: size(i, &pick) says how high the i-th is, and whether it can be chosen.
    int flow(const char *id, Rect r, int n, const std::function<int(int, bool *)> &size, ListState &st, const std::function<void(int, Rect, bool)> &row, int *held = nullptr);
    // The usual row: icon, title, a second line, something on the right.
    void row(Rect r, bool sel, Icon icon, const std::string &title, const std::string &sub = "", const std::string &right = "", Color tint = 0, uint32_t tile = 0);   // tile: the icon on a tile of that colour

    // ---- a page of settings, scrolling
    struct Form { Rect r; float y = 0; uint32_t id = 0; int n = 0; };
    void form_begin(Form &f, const char *id, Rect r);
    void form_end(Form &f);
    Rect form_row(Form &f, int h);
    void form_title(Form &f, const char *t);
    void form_text(Form &f, const char *t, Color c = 0);
    void form_info(Form &f, const char *label, const std::string &v);
    bool form_toggle(Form &f, const char *label, bool *v, const char *sub = nullptr);
    bool form_slider(Form &f, const char *label, int *v, int lo, int hi, int step, const char *unit = "");
    bool form_choice(Form &f, const char *label, int *v, const std::vector<const char *> &names);
    bool form_item(Form &f, Icon icon, const char *label, const std::string &v = "", bool chevron = true);
    bool form_field(Form &f, const char *label, std::string *s, const char *hint = "", bool secret = false);
    bool form_button(Form &f, const char *label, bool primary = false, Color c = 0);

    // ---- over the window: ask now, read the answer in a later pass (each answer is given once)
    void open_menu(const char *id, const std::string &title, std::vector<std::string> items, std::vector<Icon> icons = {});
    bool picked(const char *id, int *i);
    void ask(const char *id, const std::string &title, const std::string &text, const char *yes, bool danger = false);
    bool agreed(const char *id);
    void prompt(const char *id, const std::string &title, const std::string &value, const char *ok, bool secret = false, const std::string &text = "");
    bool entered(const char *id, std::string *out);
    bool modal() const { return over_ != O_NONE; }
    void overlay();                                // after view(): draws and runs whichever is open
    bool answered() const { return ans_ != 0; }    // run view() once more before drawing

    // ---- keys and focus
    bool key(uint16_t code, uint8_t mods = 0);     // true (and used up) if this is the event
    // Back a page: Del where nothing is being typed, a swipe to the right, or Fn Esc. (Esc by itself is the desktop's: home.)
    bool back() { return !modal() && (key(K_ESC) || (!was_typing_ && key(K_BKSP))); }
    bool plain(char c) { return !was_typing_ && key((uint8_t)c); }   // a letter on its own, where nothing is typed
    bool outermost() const { return home_; }        // Del was pressed and nothing here had a use for it: there's no page left to go back to
    void focus(const char *id) { focus_ = hash(id); }
    bool focused(const char *id) const { return focus_ == hash(id); }
    uint32_t id(const char *s) const { return hash(s); }
    void wheel(ListState &st, Rect r, int content);          // drag and fling for the app's own scrolling
    void scrollbar(Rect r, float off, int content) { if (drawing) scrollbar(g, r, off, content); }
    static void scrollbar(Gfx &g, Rect r, float off, int content);
    void limit(Rect r) { lim_ = r; }                         // from here on only touches in it count: what scrolls under something
    void unfocus() { focus_ = 0; }
    void first(const char *id) { first_ = hash(id); }        // where the keys go on this page to begin with

private:
    enum Over : uint8_t { O_NONE, O_MENU, O_ASK, O_PROMPT };
    struct Foc { uint32_t id; Rect r; };
    std::vector<Foc> foc_;
    Event raw_;
    Rect lim_;                 // touches outside don't count (a scrolling page's window)
    uint32_t focus_ = 0, active_ = 0, down_at_ = 0, last_t_ = 0, kept_focus_ = 0, first_ = 0, tabs_ = 0;
    int dx_ = 0, dy_ = 0, lx_ = 0, ly_ = 0;
    float vel_ = 0;
    bool just_opened_ = false, drag_ = false, slide_ = false, held_ = false, was_typing_ = false, over_typing_ = false, home_ = false, saw_focus_ = false, in_over_ = false;
    Over over_ = O_NONE;
    uint32_t over_id_ = 0, ans_ = 0;
    int ans_i_ = 0;
    std::string ans_s_, over_title_, over_text_, over_yes_, over_val_;
    bool over_danger_ = false, over_secret_ = false;
    std::vector<std::string> menu_items_;
    std::vector<Icon> menu_icons_;
    ListState menu_st_;
    uint32_t choice_ = 0;
    int cursor_ = 0;
    uint32_t cursor_id_ = 0;
    std::unordered_map<uint32_t, ListState> st_;
    std::vector<int> flow_y_;  // flow()'s: where each begins, negative (~y) if it can't be chosen
    static uint32_t hash(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h ? h : 1; }
    void move_focus(uint16_t code);
    void edit(uint32_t id, std::string *s, bool lines);
    bool live() const { return over_ == O_NONE || in_over_; }
    void close_over();
    Rect over_box(int bw, int bh);
    void scroll_by_touch(ListState &st, Rect r, int content);
    void into_view(ListState &st, int y, int rowh, int view, int content);
    int form_id(Form &f, const char *label) { return (int)(f.id * 31 + hash(label)); }
};

std::vector<int> text_lines(const std::string &s, int w, const Font &f);   // where each line begins when it's set w wide, and the end
