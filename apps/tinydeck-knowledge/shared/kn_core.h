// MicroKnowledge's insides, shared by kn_app.cpp (the frame: pages, lists, the CYD) and kn_pages.cpp
// (the five apps). A page is a screen on the Cardputer that also says what the CYD shows.
#pragma once
#include "kn.h"
#include "kn_link.h"
#include "kn_lib.h"
#include "kn_ui.h"
#include <string>
#include <vector>
#include <memory>
#include <functional>

namespace kn {

using kbd::Event;
constexpr int W = 240, H = 135, MX = 6, HEAD = 17, RH = 17, ROWS = 6;
constexpr int FOOT_Y = H - 14;

// ---------------------------------------------------------------- the CYD
void cyd_doc(const std::string &md, uint8_t view = KV_DOC, uint32_t anchor = 0);   // sent only if it changed
void cyd_home();
void cyd_cmd(uint8_t c, int32_t v = 0);
void cyd_title(uint8_t app, const std::string &title, const std::string &right = "");
void cyd_right(const std::string &right);
void cyd_reveal(bool on);
void home_refresh();                        // the dashboard's numbers, again
const KHome &home_now();
void home_pick(int app);                    // the dashboard's lit row

// ---------------------------------------------------------------- pages
struct Page {
    uint8_t app = KA_HOME;
    virtual ~Page() {}
    virtual void show() = 0;                // on top: say what the CYD shows
    virtual void key(const Event &e) = 0;
    virtual void draw(Gfx &g) = 0;
    virtual void tick(uint32_t now) { (void)now; }
    virtual void follow(const std::string &k);   // a link from the CYD
    virtual void pos(uint32_t off, int pct, uint8_t flags) { (void)off, (void)pct, (void)flags; }
    virtual void tap(int x, int y) { (void)x, (void)y; }
    virtual void cover(bool light) { (void)light; }   // another page goes on top (light: a menu, an entry)
    virtual void close() {}                 // it's leaving for good
    virtual void refresh() {}               // what it shows may have changed
};
void push(Page *p, bool light = false);
void pop();
void replace(Page *p);                      // the top one, for this
Page *top();
void toast(const std::string &msg);
void redraw();
uint32_t now_ms();

// ---------------------------------------------------------------- lists: what almost every page is
struct Item {
    std::string title, detail, key;
    const char *mark = nullptr;             // drawn before the title ("★", "✓")
    int progress = -1;                      // a bar, 0..100
    int n = 0;                              // for the page
    bool head = false;                      // a group's name: not picked
    std::function<void()> act;
};

struct ListPage : Page {
    std::string name, right, hint = "Enter open   ` back", empty = "Nothing here yet", title;
    std::vector<Item> items, found;
    std::string query;
    bool searchable = false, marks = false, quiet = false;   // quiet: leaves the CYD's header alone (a menu)
    int sel = 0, top = 0;
    std::function<void(ListPage &)> fill;                                   // the items (again on show)
    std::function<void(const std::string &, std::vector<Item> &)> search;   // what a query finds
    std::function<void(const Item &)> open;                                 // default: act, or open_key
    std::function<std::string(const Item &)> preview;                       // the CYD's page for an item
    std::function<std::string()> about;                                     // the CYD's page otherwise
    std::function<void(const Item &)> on_sel;                               // after the pick settles
    std::function<bool(const Event &, Item *)> keys;                        // other keys
    std::function<void()> menu;                                             // Tab
    std::function<void()> on_show;                                          // instead of the preview
    uint8_t preview_view = KV_DOC;
    // the inside
    bool settle_due = false, search_due = false;
    uint32_t moved_at = 0, typed_at = 0;
    std::string shown_query;

    std::vector<Item> &cur() { return query.empty() || !searchable ? items : found; }
    Item *picked() { auto &v = cur(); return sel >= 0 && sel < (int)v.size() && !v[sel].head ? &v[sel] : nullptr; }
    void refill();
    void fix_sel(int dir);
    void moved();
    void run_search();
    void show() override;
    void key(const Event &e) override;
    void draw(Gfx &g) override;
    void tick(uint32_t now) override;
    void tell_cyd();
    void refresh() override { refill(); tell_cyd(); }
};

// a list of things to do (Tab)
ListPage *menu_page(const std::string &name);
void add_act(ListPage *m, const std::string &title, std::function<void()> act, const std::string &detail = "");

// one line of text to type, then `done`
void ask_text(const std::string &title, const std::string &hint, const std::string &initial, std::function<void(const std::string &)> done);
// yes or no
void ask_yes(const std::string &title, const std::string &msg, std::function<void()> yes);

// ---------------------------------------------------------------- the apps (kn_pages.cpp)
void open_app(int app);
bool open_key(const std::string &key, uint32_t anchor = 0);   // w:, r:, l:, n:, d:, app:, or a title
std::string preview_of(const std::string &key);               // a short page for it
void search_all(const std::string &q, std::vector<Item> &out, bool notes_too = true);
void home_stats(KHome &h);

// drawing on the Cardputer
void draw_head(Gfx &g, const std::string &left, const std::string &right, bool left_bright = false);
void draw_foot(Gfx &g, const std::string &hint);

}  // namespace kn
