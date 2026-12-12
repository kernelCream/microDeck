// MicroKnowledge: the frame. Pages on a stack (Enter goes in, ` comes back), the list every app is built
// from, typing a line, asking yes or no, and what the CYD is told.
#include "kn_core.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>

namespace kn {

using namespace kbd;

// ================================================================ the CYD
static struct {
    KState st = {}, sent = {};
    uint32_t st_at = 0;
    KHome home = {};
    std::string doc;
    uint8_t view = KV_DOC;
    uint16_t rev = 0;
    bool have_doc = false;
    uint8_t mode = KV_HOME;
    std::string title, right;
    uint8_t app = KA_HOME;
    bool revealed = false;
} O;

static bool s_dirty = true;
static std::vector<std::unique_ptr<Page>> s_stack;
static std::string s_toast;
static uint32_t s_toast_at;

uint32_t now_ms() { return plat::ms(); }
void redraw() { s_dirty = true; }
void toast(const std::string &m) { s_toast = m; s_toast_at = plat::ms(); s_dirty = true; }

static void send_doc(uint32_t anchor)
{
    uint8_t m[11];
    m[0] = (uint8_t)O.rev, m[1] = (uint8_t)(O.rev >> 8);
    kl_put32(m + 2, (uint32_t)O.doc.size());
    m[6] = O.view;
    kl_put32(m + 7, anchor);
    plat::send(KL_DOC, m, 11);
    uint8_t b[KL_MAX];
    const int CH = KL_MAX - 6;
    for (size_t off = 0; off < O.doc.size(); off += CH) {
        int k = (int)std::min(O.doc.size() - off, (size_t)CH);
        b[0] = (uint8_t)O.rev, b[1] = (uint8_t)(O.rev >> 8);
        kl_put32(b + 2, (uint32_t)off);
        memcpy(b + 6, O.doc.data() + off, k);
        plat::send(KL_DATA, b, k + 6);
    }
}

static void send_state(bool force)
{
    KState s = {};
    s.view = O.mode == KV_HOME ? KV_HOME : O.view;
    s.app = O.app;
    s.battery = (int8_t)plat::battery();
    s.bright = 170;
    s.rev = O.rev;
    s.flags = (uint8_t)((plat::charging() ? KF_CHARGING : 0) | (O.revealed ? KF_REVEALED : 0));
    s.now = plat::now();
    snprintf(s.title, sizeof s.title, "%s", O.title.c_str());
    snprintf(s.right, sizeof s.right, "%s", O.right.c_str());
    uint32_t t = plat::ms();
    if (force || memcmp(&s, &O.sent, sizeof s) || t - O.st_at > 1000) {
        plat::send(KL_STATE, &s, sizeof s);
        O.sent = s;
        O.st_at = t;
    }
}

void cyd_doc(const std::string &md, uint8_t view, uint32_t anchor)
{
    bool was_home = O.mode == KV_HOME;
    O.mode = KV_DOC;
    if (O.have_doc && md == O.doc && view == O.view) {
        if (anchor) cyd_cmd(KC_ANCHOR, (int32_t)anchor);
        if (was_home) send_state(true);
        return;
    }
    O.doc = md;
    if (O.doc.size() > KL_DOC_MAX - 64) {   // the CYD keeps this much: cut at a paragraph
        size_t cut = O.doc.rfind("\n\n", KL_DOC_MAX - 200);
        O.doc.resize(cut != std::string::npos && cut > 1000 ? cut : KL_DOC_MAX - 200);
        O.doc += "\n\n> The rest doesn't fit on the screen's memory.\n";
    }
    O.view = view;
    O.rev++;
    O.have_doc = true;
    send_doc(anchor);
    send_state(true);
}
void cyd_home()
{
    O.mode = KV_HOME;
    O.app = KA_HOME;
    plat::send(KL_HOME, &O.home, sizeof O.home);
    send_state(true);
}
void home_refresh() { home_stats(O.home); }
const KHome &home_now() { return O.home; }
void home_pick(int app)
{
    if (O.home.sel == app) return;
    O.home.sel = (uint8_t)app;
    if (O.mode == KV_HOME) plat::send(KL_HOME, &O.home, sizeof O.home);
}
void cyd_cmd(uint8_t c, int32_t v)
{
    uint8_t m[5] = {c};
    kl_put32(m + 1, (uint32_t)v);
    plat::send(KL_CMD, m, 5);
}
void cyd_title(uint8_t app, const std::string &title, const std::string &right)
{
    O.app = app, O.title = title, O.right = right;
}
void cyd_right(const std::string &right) { O.right = right; }
void cyd_reveal(bool on) { O.revealed = on; }

// ================================================================ pages
Page *top() { return s_stack.empty() ? nullptr : s_stack.back().get(); }
void push(Page *p, bool light)
{
    if (top()) top()->cover(light);
    s_stack.emplace_back(p);
    p->show();
    s_dirty = true;
}
void pop()
{
    if (s_stack.size() <= 1) return;
    s_stack.back()->close();
    s_stack.pop_back();
    top()->show();
    s_dirty = true;
}
void replace(Page *p)
{
    if (!s_stack.empty()) { s_stack.back()->close(); s_stack.pop_back(); }
    s_stack.emplace_back(p);
    p->show();
    s_dirty = true;
}
void Page::follow(const std::string &k) { open_key(k); }

// ================================================================ drawing bits
void draw_head(Gfx &g, const std::string &left, const std::string &right, bool bright)
{
    int rw = right.empty() ? 0 : kui::width(afont::SMALL, right.c_str()) + 8;
    kui::text_fit(g, MX, 1, left.c_str(), afont::SMALL_B, bright ? th::TEXT : th::DIM, W - 2 * MX - rw);
    if (!right.empty()) kui::text(g, W - MX, 1, right.c_str(), afont::SMALL, th::FAINT, kui::RIGHT);
    g.fill(0, HEAD - 1, W, 1, kui::RULE);
}
void draw_foot(Gfx &g, const std::string &hint)
{
    g.fill(0, FOOT_Y - 1, W, 1, kui::RULE);
    bool t = !s_toast.empty() && plat::ms() - s_toast_at < 2600;
    kui::text_fit(g, MX, FOOT_Y, t ? s_toast.c_str() : hint.c_str(), afont::SMALL, t ? th::TEXT : th::FAINT, W - 2 * MX);
}

// ================================================================ lists
void ListPage::refill()
{
    if (fill) { items.clear(); fill(*this); }
    if (searchable && !query.empty()) { found.clear(); if (search) search(query, found); }
    marks = false;
    for (auto &i : cur()) if (i.mark) marks = true;
    fix_sel(1);
}
void ListPage::fix_sel(int dir)
{
    auto &v = cur();
    int n = (int)v.size();
    if (n == 0) { sel = top = 0; return; }
    if (sel >= n) sel = n - 1;
    if (sel < 0) sel = 0;
    int k = sel;
    while (k >= 0 && k < n && v[k].head) k += dir >= 0 ? 1 : -1;
    if (k < 0 || k >= n) { k = sel; while (k >= 0 && k < n && v[k].head) k += dir >= 0 ? -1 : 1; }
    if (k >= 0 && k < n) sel = k;
    if (sel < top) top = sel;
    if (sel > 0 && v[sel - 1].head && top == sel) top = sel - 1;
    if (sel >= top + ROWS) top = sel - ROWS + 1;
    if (top < 0) top = 0;
}
void ListPage::moved()
{
    settle_due = true;
    moved_at = plat::ms();
    s_dirty = true;
}
void ListPage::run_search()
{
    search_due = false;
    found.clear();
    if (search && !query.empty()) search(query, found);
    shown_query = query;
    sel = 0, top = 0;
    marks = false;
    for (auto &i : cur()) if (i.mark) marks = true;
    fix_sel(1);
    moved();
}
void ListPage::tell_cyd()
{
    settle_due = false;
    if (!quiet) cyd_title(app, title.empty() ? name : title, app == KA_HOME ? std::string() : right);
    Item *it = picked();
    if (on_show && (query.empty() || !searchable)) on_show();
    else {
        std::string md;
        if (it && preview) md = preview(*it);
        if (md.empty() && about) md = about();
        if (!md.empty()) cyd_doc(md, preview_view);
    }
    if (it && on_sel) on_sel(*it);
}
void ListPage::show()
{
    refill();
    tell_cyd();
}
void ListPage::tick(uint32_t now)
{
    if (search_due && now - typed_at > 160) run_search();
    if (settle_due && now - moved_at > 170) tell_cyd();
}
void ListPage::key(const Event &e)
{
    if (keys && keys(e, picked())) return;
    auto &v = cur();
    int n = (int)v.size();
    if (e.key == K_TAB) { if (menu) menu(); return; }
    if (e.key == K_LBRACKET || e.key == K_RBRACKET || e.nav == N_PGUP || e.nav == N_PGDN) {
        int d = (e.key == K_LBRACKET || e.nav == N_PGUP) ? -1 : 1;
        sel += d * ROWS;
        fix_sel(d);
        moved();
        return;
    }
    switch (e.nav) {
        case N_UP: if (n) { sel = sel > 0 ? sel - 1 : sel; if (v[sel].head && sel == 0) sel = 1; fix_sel(-1); moved(); } return;
        case N_DOWN: if (n) { sel = sel + 1 < n ? sel + 1 : sel; fix_sel(1); moved(); } return;
        case N_OK: case N_RIGHT: {
            Item *it = picked();
            if (!it) return;
            Item copy = *it;
            if (open) open(copy);
            else if (copy.act) copy.act();
            else if (!copy.key.empty()) open_key(copy.key);
            return;
        }
        case N_BACK: case N_LEFT:
            if (searchable && !query.empty()) { query.clear(); found.clear(); sel = 0; top = 0; refill(); tell_cyd(); s_dirty = true; return; }
            pop();
            return;
        default: break;
    }
    if (e.key == K_BS) {
        if (searchable && !query.empty()) {
            if (e.ctrl) query.clear();
            else {
                size_t k = query.size() - 1;
                while (k > 0 && ((uint8_t)query[k] & 0xC0) == 0x80) k--;
                query.erase(k);
            }
            if (query.empty()) { found.clear(); sel = 0; top = 0; fix_sel(1); tell_cyd(); }
            else { search_due = true; typed_at = plat::ms(); }
            s_dirty = true;
        }
        return;
    }
    if (searchable && e.ch && !e.ctrl && (e.ch != ' ' || !query.empty()) && query.size() < 60) {
        query += e.ch;
        search_due = true;
        typed_at = plat::ms();
        s_dirty = true;
    }
}
void ListPage::draw(Gfx &g)
{
    auto &v = cur();
    bool searching = searchable && !query.empty();
    if (searching) {
        std::string l = "Search  " + query;
        kui::text_fit(g, MX, 1, l.c_str(), afont::SMALL_B, th::TEXT, W - 2 * MX - 60);
        int cx = MX + std::min(kui::width(afont::SMALL_B, l.c_str()), W - 2 * MX - 60) + 1;
        if ((plat::ms() / 530) % 2 == 0) g.fill(cx, 3, 1, 12, th::TEXT);
        char r[24];
        if (search_due || shown_query != query) snprintf(r, sizeof r, "...");
        else snprintf(r, sizeof r, "%d found", (int)std::count_if(v.begin(), v.end(), [](const Item &i) { return !i.head; }));
        kui::text(g, W - MX, 1, r, afont::SMALL, th::FAINT, kui::RIGHT);
        g.fill(0, HEAD - 1, W, 1, kui::RULE);
    } else draw_head(g, name, right);
    int n = (int)v.size();
    if (n == 0) {
        kui::para(g, MX + 4, HEAD + 28, W - 2 * MX - 8, searching ? (search_due ? "Looking..." : "Nothing found") : empty.c_str(), afont::SMALL, th::DIM, 15, 5);
    }
    for (int i = 0; i < ROWS && top + i < n; i++) {
        const Item &it = v[top + i];
        int y = HEAD + 1 + i * RH;
        if (it.head) {
            kui::text_fit(g, MX + 2, y + 3, it.title.c_str(), afont::SMALL_B, th::FAINT, W - 2 * MX);
            continue;
        }
        bool on = top + i == sel;
        if (on) g.sround(2, y, W - 4, RH - 1, 4, kui::SEL_BG);
        int x = MX + 2;
        if (marks) {
            if (it.mark) kui::text(g, x, y + 1, it.mark, afont::SMALL, on ? th::TEXT : th::FAINT);
            x += 13;
        }
        int right_w = 0;
        if (it.progress >= 0) {
            right_w = 34;
            kui::progress(g, W - MX - 32, y + 8, 30, it.progress, on ? th::TEXT : th::FAINT);
        }
        int dw = 0;
        if (!it.detail.empty()) {
            int avail = (W - MX - 4 - right_w) - x;
            int want = kui::width(afont::SMALL, it.detail.c_str());
            int tw = kui::width(afont::SMALL, it.title.c_str());
            dw = std::min(want, std::max(avail - tw - 10, avail * 2 / 5));
            if (dw > 0) kui::text_fit(g, W - MX - 2 - right_w, y + 1, it.detail.c_str(), afont::SMALL, on ? th::DIM : th::FAINT, dw, kui::RIGHT);
        }
        kui::text_fit(g, x, y + 1, it.title.c_str(), afont::SMALL, on ? th::TEXT : th::DIM, W - MX - 4 - right_w - x - (dw ? dw + 8 : 0));
    }
    if (n > ROWS) {
        int bh = std::max(10, ROWS * RH * ROWS / n), by = HEAD + 1 + (ROWS * RH - bh) * top / std::max(1, n - ROWS);
        g.fill(W - 2, by, 2, bh, kui::BAR);
    }
    draw_foot(g, searching ? "Enter open   Del erase   ` clear" : hint);
}

struct MenuPage : ListPage {};
ListPage *menu_page(const std::string &name)
{
    ListPage *m = new MenuPage();
    m->name = name;
    m->app = top() ? top()->app : KA_HOME;
    m->hint = "Enter choose   ` back";
    m->quiet = true;
    m->open = [](const Item &it) {
        auto a = it.act;
        pop();   // the menu goes, then what it does happens on the page below
        if (a) a();
    };
    m->on_sel = nullptr;
    return m;
}
void add_act(ListPage *m, const std::string &title, std::function<void()> act, const std::string &detail)
{
    Item i;
    i.title = title;
    i.detail = detail;
    i.act = act;
    m->items.push_back(i);
}

// ================================================================ typing a line
struct EntryPage : Page {
    std::string title, hint, text;
    std::function<void(const std::string &)> done;
    void show() override {}
    void key(const Event &e) override
    {
        if ((e.key == K_GRAVE && !e.shift) || e.key == K_G0) { pop(); return; }
        if (e.key == K_ENTER) {
            std::string t = text;
            while (!t.empty() && t.back() == ' ') t.pop_back();
            while (!t.empty() && t[0] == ' ') t.erase(0, 1);
            auto d = done;
            pop();
            if (d) d(t);
            return;
        }
        if (e.key == K_BS) {
            if (e.ctrl) text.clear();
            else if (!text.empty()) {
                size_t k = text.size() - 1;
                while (k > 0 && ((uint8_t)text[k] & 0xC0) == 0x80) k--;
                text.erase(k);
            }
            s_dirty = true;
            return;
        }
        if (e.ch && !e.ctrl && text.size() < 300) { text += e.ch; s_dirty = true; }
    }
    void draw(Gfx &g) override
    {
        draw_head(g, title, "", true);
        int w = W - 2 * MX - 10, start = 0, k = (int)text.size();
        while (start < k && afont::width(afont::SMALL, text.c_str() + start, k - start) > w) start++;
        while (start < k && ((uint8_t)text[start] & 0xC0) == 0x80) start++;
        g.sround(MX - 2, 26, W - 2 * MX + 4, 22, 5, th::c565(28, 28, 31));
        kui::text(g, MX + 3, 30, text.c_str() + start, k - start, afont::SMALL, th::TEXT);
        if ((plat::ms() / 530) % 2 == 0) g.fill(MX + 3 + afont::width(afont::SMALL, text.c_str() + start, k - start) + 1, 30, 1, 14, th::TEXT);
        kui::para(g, MX, 58, W - 2 * MX, hint.c_str(), afont::SMALL, th::DIM, 15, 4);
        draw_foot(g, "Enter: keep    ` cancel    Del erase");
    }
};
void ask_text(const std::string &title, const std::string &hint, const std::string &initial, std::function<void(const std::string &)> done)
{
    EntryPage *p = new EntryPage();
    p->app = top() ? top()->app : KA_HOME;
    p->title = title, p->hint = hint, p->text = initial, p->done = done;
    push(p, true);
}

struct YesPage : Page {
    std::string title, msg;
    std::function<void()> yes;
    void show() override {}
    void key(const Event &e) override
    {
        if (e.key == K_ENTER || e.key == K_Y) { auto y = yes; pop(); if (y) y(); return; }
        if (e.nav == N_BACK || e.key == K_N || e.nav == N_LEFT) pop();
    }
    void draw(Gfx &g) override
    {
        draw_head(g, title, "", true);
        kui::para(g, MX + 2, 30, W - 2 * MX - 4, msg.c_str(), afont::SMALL, th::TEXT, 16, 5);
        draw_foot(g, "Enter: yes     ` no");
    }
};
void ask_yes(const std::string &title, const std::string &msg, std::function<void()> yes)
{
    YesPage *p = new YesPage();
    p->app = top() ? top()->app : KA_HOME;
    p->title = title, p->msg = msg, p->yes = yes;
    push(p, true);
}

// ================================================================ the entry points
void init()
{
    lib::init(plat::root());
    lib::tick_day(plat::now());
    home_refresh();
    open_app(KA_HOME);
}

void key(const Event &e)
{
    if (top()) top()->key(e);
    s_dirty = true;
}

void frame(uint8_t type, const uint8_t *p, int n)
{
    switch (type) {
        case KL_REQ:   // everything again
            send_state(true);
            plat::send(KL_HOME, &O.home, sizeof O.home);
            if (O.have_doc) send_doc(0);
            send_state(true);
            break;
        case KL_FOLLOW: {
            if (n < 2) return;
            uint16_t r = (uint16_t)(p[0] | p[1] << 8);
            std::string k((const char *)p + 2, n - 2);
            if (!k.compare(0, 4, "app:")) { if (O.mode == KV_HOME) open_app(atoi(k.c_str() + 4)); }
            else if (r == O.rev && top()) top()->follow(k);
            s_dirty = true;
            break;
        }
        case KL_POS:
            if (n >= 8 && (uint16_t)(p[0] | p[1] << 8) == O.rev && top()) top()->pos(kl_get32(p + 2), p[6], p[7]);
            s_dirty = true;
            break;
        case KL_TAP:
            if (n >= 4 && top()) top()->tap((int16_t)(p[0] | p[1] << 8), (int16_t)(p[2] | p[3] << 8));
            s_dirty = true;
            break;
    }
}

void tick()
{
    uint32_t t = plat::ms();
    static uint32_t day_at;
    if (t - day_at > 60000) { day_at = t; lib::tick_day(plat::now()); }
    if (top()) top()->tick(t);
    send_state(false);
    if (!s_toast.empty() && t - s_toast_at > 2700) { s_toast.clear(); s_dirty = true; }
}

bool dirty()
{
    // the blinking cursors and the "..." want a frame now and then
    static uint32_t last;
    uint32_t t = plat::ms();
    if (t - last > 265) { last = t; return true; }
    return s_dirty;
}

void draw(Gfx &g)
{
    s_dirty = false;
    g.fill(0, 0, W, H, th::BG);
    if (top()) top()->draw(g);
}

void before_home()
{
    while (s_stack.size() > 1) { s_stack.back()->close(); s_stack.pop_back(); }
    lib::srs_save();
    lib::save_state();
}

}  // namespace kn
