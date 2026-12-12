#include "menu.h"
#include <string.h>
#include <math.h>

// ---------------------------------------------------------------- MenuPage
void MenuPage::build(MenuView &m)
{
    memset(&m, 0, sizeof m);
    snprintf(m.title, sizeof m.title, "%s", title_.c_str());
    m.n = (uint8_t)(items.size() < 24 ? items.size() : 24);
    m.sel = (uint8_t)sel_;
    m.top = (uint8_t)top_;
    for (int i = 0; i < m.n; i++) {
        MenuItem &it = items[i];
        snprintf(m.items[i].label, sizeof m.items[i].label, "%s", it.label.c_str());
        if (it.value) snprintf(m.items[i].value, sizeof m.items[i].value, "%s", it.value().c_str());
        m.items[i].flags = it.flags;
        if (it.value) m.flags |= 1;
    }
}

void MenuPage::enter()
{
    // start on the first item that can be chosen
    while (sel_ < (int)items.size() - 1 && (items[sel_].flags & MI_HEADER)) sel_++;
    hl_ = sel_;
    last_hash_ = 0;
}

void MenuPage::move(int d)
{
    int n = (int)items.size();
    if (!n) return;
    int s = sel_;
    for (int k = 0; k < n; k++) {
        s = (s + d + n) % n;
        if (!(items[s].flags & MI_HEADER)) break;
    }
    sel_ = s;
    if (sel_ < top_) top_ = sel_;
    if (sel_ >= top_ + 6) top_ = sel_ - 5;
    if (top_ > 0 && (items[top_ - 1].flags & MI_HEADER) && sel_ - (top_ - 1) < 6) top_--;   // keep a section's header in view
}

void MenuPage::key(const kbd::Event &e)
{
    if (on_key && on_key(e)) return;
    if (items.empty()) { if (e.nav == kbd::N_BACK) nav::pop(); return; }
    MenuItem &it = items[sel_];
    switch (e.nav) {
        case kbd::N_UP: move(-1); break;
        case kbd::N_DOWN: move(1); break;
        case kbd::N_LEFT: case kbd::N_RIGHT:
            if (it.change && !(it.flags & MI_DISABLED)) it.change(e.nav == kbd::N_LEFT ? -1 : 1);
            else if (e.nav == kbd::N_LEFT) nav::pop();
            break;
        case kbd::N_OK:
            if (it.flags & MI_DISABLED) break;
            if (it.action) it.action();
            else if (it.change) it.change(1);
            break;
        case kbd::N_BACK: nav::pop(); break;
        default: break;
    }
}

void MenuPage::touch(uint8_t action, uint8_t index)
{
    if (index >= items.size()) { if (action == TA_BACK) nav::pop(); return; }
    if (action == TA_BACK) { nav::pop(); return; }
    if (items[index].flags & (MI_HEADER | MI_DISABLED)) return;
    sel_ = index;
    if (sel_ < top_) top_ = sel_;
    if (sel_ >= top_ + 6) top_ = sel_ - 5;
    MenuItem &it = items[sel_];
    if (action == TA_OK) { if (it.action) it.action(); else if (it.change) it.change(1); }
    else if (action == TA_LEFT && it.change) it.change(-1);
    else if (action == TA_RIGHT && it.change) it.change(1);
}

void MenuPage::tick(float dt)
{
    hl_ = th::approach(hl_, (float)sel_, 22, dt);
    t_ += dt;
    static float acc = 0;
    acc += dt;
    if (acc > 0.2f) { acc = 0; if (on_tick) on_tick(); }
}

void MenuPage::draw(Gfx &g)
{
    MenuView m;
    build(m);
    cp_draw_menu(g, g_st, m, hl_, acc_, icon_);
}

void MenuPage::sync(bool all)
{
    static uint8_t buf[LINK_MAX];
    MenuView m;
    build(m);
    int n = menu_pack(m, buf, sizeof buf);
    // only when it changed (values tick over now and then)
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ buf[i]) * 16777619u;
    if (!all && h == last_hash_) return;
    last_hash_ = h;
    lnk::send(L_MENU, buf, n);
}

// ---------------------------------------------------------------- TextInputPage
void TextInputPage::key(const kbd::Event &e)
{
    if (e.key == kbd::K_ENTER) { auto d = done_; std::string t = text_; nav::pop(); if (d) d(t); return; }
    if (e.key == kbd::K_GRAVE && !e.shift && text_.empty()) { nav::pop(); return; }
    if (e.key == kbd::K_BS) { if (!text_.empty()) text_.pop_back(); return; }
    if (e.key == kbd::K_TAB) { shown_ = !shown_; return; }
    if (e.fn && e.key == kbd::K_GRAVE) { nav::pop(); return; }   // Fn+` (Esc) cancels
    if (e.ch && text_.size() < 63) text_ += e.ch;
}

void TextInputPage::draw(Gfx &g)
{
    uint16_t acc = sys::accent();
    g.fill(0, 0, 240, 135, th::BG);
    cp_status_bar(g, g_st, nullptr, acc);
    g.text(10, 28, title_.c_str(), th::f_title(), th::TEXT, lgfx::middle_left);
    g.text(10, 46, hint_.c_str(), th::f_small(), th::DIM, lgfx::middle_left);
    g.sround(8, 58, 224, 28, 8, th::CARD);
    g.frame(8, 58, 224, 28, 8, th::mix(th::CARD, acc, 0.6f));
    std::string shown = secret_ && !shown_ ? std::string(text_.size(), '*') : text_;
    // keep the end in view
    while (shown.size() > 1 && g.textw(shown.c_str(), th::f_body()) > 200) shown.erase(0, 1);
    g.text(16, 72, shown.c_str(), th::f_body(), th::TEXT, lgfx::middle_left);
    if (fmodf(t_, 1.0f) < 0.6f) {
        int x = 17 + g.textw(shown.c_str(), th::f_body());
        g.fill(x, 64, 2, 15, acc);
    }
    int x = 10;
    x += key_hint(g, x, 100, "Enter", "done", acc);
    x += key_hint(g, x, 100, "Fn+`", "cancel", acc);
    if (secret_) key_hint(g, x, 100, "Tab", shown_ ? "hide" : "show", acc);
}

void TextInputPage::sync(bool all)
{
    std::string s = title_ + "\n" + hint_ + "\n" + (secret_ && !shown_ ? std::string(text_.size(), '*') : text_);
    static std::string last;
    if (!all && s == last) return;
    last = s;
    lnk::text(s.c_str());
}

// ---------------------------------------------------------------- TextPage
void TextPage::key(const kbd::Event &e)
{
    if (e.nav == kbd::N_UP && scroll_ > 0) { scroll_--; dirty_ = true; }
    else if (e.nav == kbd::N_DOWN) { scroll_++; dirty_ = true; }
    else if (e.nav == kbd::N_BACK || e.nav == kbd::N_OK || e.nav == kbd::N_LEFT) nav::pop();
}

void TextPage::touch(uint8_t action, uint8_t index)
{
    if (action == TA_BACK) nav::pop();
    else if (action == TA_SCROLL) {   // a finger dragging the page
        scroll_ += index - 128;
        if (scroll_ < 0) scroll_ = 0;
        dirty_ = true;
    }
}

void TextPage::draw(Gfx &g)
{
    uint16_t acc = sys::accent();
    g.fill(0, 0, 240, 135, th::BG);
    cp_status_bar(g, g_st, nullptr, acc);
    int tx = 8;
    if (icon_ >= 0) { draw_icon(g, icon_, 15, 25, 13, acc, th::BG); tx = 26; }
    g.text(tx, 25, title_.c_str(), th::f_body(), th::TEXT, lgfx::middle_left);
    // the body: lines, scrolled
    int line = 0, y = 40;
    const char *p = body_.c_str();
    while (*p && y < 132) {
        const char *e = strchr(p, '\n');
        int n = e ? (int)(e - p) : (int)strlen(p);
        if (line >= scroll_) {
            char b[64];
            int c = n < 63 ? n : 63;
            memcpy(b, p, c);
            b[c] = 0;
            bool head = b[0] == '#';
            g.text(10, y, head ? b + 1 : b, th::f_small(), head ? acc : th::TEXT, lgfx::middle_left);
            y += 11;
        }
        line++;
        p += n + (e ? 1 : 0);
        if (!e) break;
    }
    if (line > scroll_ + 8 && line > 8) scroll_ = scroll_ > line - 8 ? line - 8 : scroll_;
}

void TextPage::sync(bool all)
{
    if (!all && !dirty_) return;
    dirty_ = false;
    std::string s = "#" + title_ + "\n" + body_;
    lnk::text(s.c_str(), scroll_);
}
