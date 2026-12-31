#include "ui.h"
#include <algorithm>
#include <ctype.h>
#include <math.h>
#include <string.h>

namespace wm { std::string clip_get(); }

void Ui::begin(const Event *e, Color *px, int w_, int h_, uint32_t now_)
{
    now = now_, w = w_, h = h_;
    drawing = !e;
    g = Gfx(px, w, h);
    was_typing_ = over_ == O_NONE ? typing : over_typing_;   // the window under a menu may be a text: the menu's keys are its own
    typing = home_ = false;
    submitted = false;
    foc_.clear();
    saw_focus_ = false;
    first_ = tabs_ = 0;
    lim_ = {0, 0, w, h};
    if (drawing) { ev.t = Event::NONE; raw_.t = Event::NONE; anim = false; return; }
    g.clip = {0, 0, 0, 0};   // the event pass draws nothing
    ev = *e;
    switch (ev.t) {
        case Event::KEY: {
            keys = true;
            Key &k = ev.key;
            if (k.nav && !was_typing_ && !(k.mods & (M_CTRL | M_OPT | M_ALT | M_SHIFT))) k.code = k.nav, k.ch = 0;
            break;
        }
        case Event::DOWN:
            keys = false;
            active_ = 0, drag_ = slide_ = held_ = false;
            dx_ = lx_ = ev.x, dy_ = ly_ = ev.y;
            down_at_ = last_t_ = now, vel_ = 0;
            break;
        case Event::MOVE: {
            if (!drag_ && (abs(ev.x - dx_) > 7 || abs(ev.y - dy_) > 7)) drag_ = true;
            const float dt = (float)(now - last_t_);
            if (dt > 0) { vel_ = vel_ * 0.4f + 0.6f * (ly_ - ev.y) / dt; last_t_ = now; }
            break;
        }
        case Event::UP:
            if (now - last_t_ > 80) vel_ = 0;   // it stood still before letting go
            // a quick swipe to the right goes back, as Del does
            if (drag_ && !slide_ && ev.x - dx_ > 70 && abs(ev.y - dy_) < 40 && now - down_at_ < 600) {
                ev = Event();
                ev.t = Event::KEY;
                ev.key.code = K_ESC;
                active_ = 0;
            }
            break;
        default: break;
    }
    raw_ = ev, just_opened_ = false;
}

void Ui::end()
{
    if (!drawing) {
        if (ev.t == Event::KEY && !ev.key.mods)
            switch (ev.key.code) {
                case K_UP: case K_DOWN: case K_LEFT: case K_RIGHT: case K_TAB: move_focus(ev.key.code); break;
                default: break;
            }
        else if (ev.t == Event::KEY && ev.key.code == K_TAB && ev.key.mods == M_SHIFT) move_focus(K_TAB | 0x8000);
        home_ = over_ == O_NONE && !was_typing_ && ev.t == Event::KEY && ev.key.code == K_BKSP && !ev.key.mods && !ev.key.repeat;
        if (raw_.t == Event::MOVE || raw_.t == Event::DOWN) lx_ = raw_.x, ly_ = raw_.y;
        if (raw_.t == Event::UP || (raw_.t == Event::KEY && raw_.key.code == K_ESC && drag_)) active_ = 0, drag_ = slide_ = false;
        return;
    }
    if (!saw_focus_ && !foc_.empty()) {   // the page's main part, or the first thing on it that isn't its tabs
        focus_ = foc_[0].id;
        if (focus_ == tabs_ && foc_.size() > 1) focus_ = foc_[1].id;
        for (auto &f : foc_) if (f.id == first_) focus_ = first_;
        dirty = true;
    }
    if (active_) anim = true;
}

void Ui::move_focus(uint16_t code)
{
    if (foc_.empty()) return;
    size_t cur = 0;
    while (cur < foc_.size() && foc_[cur].id != focus_) cur++;
    if (cur == foc_.size()) { focus_ = foc_[0].id; return; }
    if (code == K_TAB) { focus_ = foc_[(cur + 1) % foc_.size()].id; ev.t = Event::NONE; return; }
    if (code == (K_TAB | 0x8000)) { focus_ = foc_[(cur + foc_.size() - 1) % foc_.size()].id; ev.t = Event::NONE; return; }
    const Rect c = foc_[cur].r;
    int best = 1 << 30;
    uint32_t to = 0;
    for (auto &f : foc_) {
        if (f.id == focus_) continue;
        const bool vert = code == K_UP || code == K_DOWN;
        const int sign = code == K_DOWN || code == K_RIGHT ? 1 : -1;
        const int along = vert ? (sign > 0 ? f.r.y - c.b() : c.y - f.r.b()) : (sign > 0 ? f.r.x - c.r() : c.x - f.r.r());
        const int mid = vert ? (f.r.cy() - c.cy()) * sign : (f.r.cx() - c.cx()) * sign;
        if (mid <= 2 || along < (vert ? -c.h : -c.w) / 2) continue;
        const int cross = vert ? (f.r.x > c.r() ? f.r.x - c.r() : c.x > f.r.r() ? c.x - f.r.r() : 0) : (f.r.y >= c.b() ? f.r.y - c.b() + 40 : c.y >= f.r.b() ? c.y - f.r.b() + 40 : 0);
        const int off = vert ? abs(f.r.cx() - c.cx()) / 8 : 0;
        const int score = (along > 0 ? along : 0) + cross * 3 + off;
        if (score < best) best = score, to = f.id;
    }
    if (to) { focus_ = to; ev.t = Event::NONE; }
}

bool Ui::key(uint16_t code, uint8_t mods)
{
    if (!live() || ev.t != Event::KEY || ev.key.code != code) return false;
    if ((ev.key.mods & ~M_FN) != mods) return false;
    ev.t = Event::NONE;
    return true;
}

// ---------------------------------------------------------------- the base of every widget
Ui::Hit Ui::hit(uint32_t id, Rect r, bool focusable, bool drag)
{
    Hit H;
    if (!live()) return H;
    if (focusable) {
        foc_.push_back({id, r});
        if (focus_ == id) saw_focus_ = true;
    }
    switch (ev.t) {
        case Event::DOWN:
            if (r.has(ev.x, ev.y) && lim_.has(ev.x, ev.y)) { active_ = id; if (focusable) focus_ = id; }
            break;
        case Event::MOVE:
            if (active_ == id && drag && drag_ && (slide_ || abs(ev.x - dx_) > abs(ev.y - dy_))) slide_ = true;
            break;
        case Event::UP:
            if (active_ == id && !held_ && !drag_ && r.has(ev.x, ev.y)) { H.click = true; ev.t = Event::NONE; }
            break;
        case Event::TICK:
            if (active_ == id && !drag_ && !held_ && now - down_at_ > 480) held_ = H.hold = true;
            break;
        case Event::KEY:
            if (focusable && focus_ == id && !ev.key.mods && ev.key.code == K_ENTER && !was_typing_) { H.click = true; ev.t = Event::NONE; }
            break;
        default: break;
    }
    H.focus = focusable && focus_ == id && keys;
    H.down = active_ == id && !drag_;
    return H;
}

bool Ui::button(Rect r, const char *label, Icon icon, bool primary, bool enabled)
{
    const uint32_t i = hash(label);
    Hit h = enabled ? hit(i, r) : Hit();
    if (drawing) {
        const bool lit = h.focus;
        const Color bg = lit ? th.accent : h.down ? th.press : primary ? th.sel : th.card;
        const Color fg = !enabled ? th.faint : lit ? th.on_accent : primary ? th.accent : th.text;
        g.round(r, RAD, bg);
        const int tw = text_w(label, F12B), iw = icon ? 16 + (*label ? 6 : 0) : 0;
        int x = r.x + (r.w - tw - iw) / 2;
        if (x < r.x + 4) x = r.x + 4;
        if (icon) g.icon(x, r.cy() - 8, icon, fg);
        g.text(x + iw, r.y + (r.h - F12B.h) / 2, label, F12B, fg, r.r() - 4 - x - iw);
    }
    return h.click;
}

bool Ui::icon_button(Rect r, Icon icon, const char *name, bool on, bool enabled)
{
    Hit h = enabled ? hit(name ? hash(name) : 7000u + icon, r) : Hit();
    if (drawing) {
        if (h.focus) g.round(r.in(1), RAD, th.accent);
        else if (h.down) g.round(r.in(1), RAD, th.press);
        else if (on) g.round(r.in(1), RAD, th.sel);
        g.icon_in(r, icon, !enabled ? th.faint : h.focus ? th.on_accent : on ? th.accent : th.dim);
    }
    return h.click;
}

bool Ui::tabs(Rect r, const std::vector<const char *> &names, int *sel)
{
    const int n = (int)names.size(), was = *sel;
    if (!n) return false;
    uint32_t id = 77;
    for (auto s : names) id = id * 31 + hash(s);
    tabs_ = id;
    Hit whole = hit(id, r);
    if (live()) {
        if (raw_.t == Event::UP && whole.click) *sel = (raw_.x - r.x) * n / (r.w ? r.w : 1), focus_ = 0;
        if (ev.t == Event::KEY && ev.key.mods == M_ALT && ev.key.code >= '1' && ev.key.code < '1' + n) { *sel = ev.key.code - '1'; ev.t = Event::NONE; focus_ = 0; }
        if (focus_ == id) {
            if (*sel > 0 && key(K_LEFT)) --*sel;
            else if (*sel < n - 1 && key(K_RIGHT)) ++*sel;
        }
    }
    *sel = *sel < 0 ? 0 : *sel >= n ? n - 1 : *sel;
    if (drawing) {
        g.fill(r, th.panel);
        for (int i = 0; i < n; i++) {
            const Rect t = {r.x + r.w * i / n, r.y, r.w * (i + 1) / n - r.w * i / n, r.h};
            const bool on = i == *sel;
            if (on && whole.focus) g.round(t.in(3, 4), RAD, th.sel);
            g.text_in(t.in(3, 0), names[i], on ? F12B : F12, on ? th.accent : th.dim, CENTER);
            if (on) g.fill({t.x + 8, r.b() - 2, t.w - 16, 2}, th.accent);
        }
    }
    return *sel != was;
}

static void draw_switch(Gfx &g, int x, int y, bool on, bool focus)
{
    g.round({x, y, 30, 16}, 8, on ? th.accent : focus ? th.faint : th.press);
    g.circle(x + (on ? 22 : 8), y + 8, 6, on ? th.on_accent : th.text);
}

bool Ui::toggle(Rect r, const char *label, bool *v, const char *sub)
{
    Hit h = hit(hash(label), r);
    if (h.click) *v = !*v;
    if (drawing) {
        if (h.focus || h.down) g.round(r, RAD, h.focus ? th.sel : th.press);
        const Rect t = {r.x + 8, r.y, r.w - 54, r.h};
        if (sub) { g.text(t.x, r.cy() - 14, label, F12, th.text, t.w); g.text(t.x, r.cy() + 1, sub, F10, th.dim, t.w); }
        else g.text_in(t, label, F12, th.text);
        draw_switch(g, r.r() - 38, r.cy() - 8, *v, h.focus);
    }
    return h.click;
}

bool Ui::slider(Rect r, const char *name, int *v, int lo, int hi, int step)
{
    const uint32_t id = hash(name);
    const int was = *v;
    const Rect bar = r.in(10, 0);
    Hit h = hit(id, r, true, true);
    if (live() && active_ == id && ((raw_.t == Event::MOVE && slide_) || (raw_.t == Event::UP && (slide_ || h.click)))) {
        const int x = raw_.x < bar.x ? bar.x : raw_.x > bar.r() ? bar.r() : raw_.x;
        *v = lo + ((x - bar.x) * (hi - lo) / (bar.w ? bar.w : 1) + step / 2) / step * step;
    }
    if (live() && focus_ == id) {
        if (*v > lo && key(K_LEFT)) *v -= step;
        else if (*v < hi && key(K_RIGHT)) *v += step;
    }
    *v = *v < lo ? lo : *v > hi ? hi : *v;
    if (drawing) {
        const int x = bar.x + (*v - lo) * bar.w / (hi > lo ? hi - lo : 1), y = r.cy();
        g.round({bar.x, y - 2, bar.w, 4}, 2, th.press);
        g.round({bar.x, y - 2, x - bar.x, 4}, 2, h.focus || h.down || slide_ ? th.accent : th.dim);
        g.circle(x, y, h.focus || active_ == id ? 8 : 7, h.focus || active_ == id ? th.accent : th.text);
    }
    return *v != was;
}

// What the keys do to the text that has them. lines: it may have several
void Ui::edit(uint32_t id, std::string *s, bool lines)
{
    if (cursor_id_ != id) { cursor_id_ = id; cursor_ = (int)s->size(); }
    if (cursor_ > (int)s->size()) cursor_ = (int)s->size();
    auto put = [&](const std::string &t) { s->insert((size_t)cursor_, t); cursor_ += (int)t.size(); };
    auto prev = [&] { int c = cursor_; while (c > 0 && ((uint8_t)(*s)[--c] & 0xC0) == 0x80) {} return c; };
    auto next = [&] { int c = cursor_; if (c < (int)s->size()) { c++; while (c < (int)s->size() && ((uint8_t)(*s)[c] & 0xC0) == 0x80) c++; } return c; };
    auto paste = [&](const std::string &from) {
        std::string t;
        for (char c : from) if ((uint8_t)c >= 0x20 || (lines && c == '\n')) t += c; else if (c == '\t') t += ' '; else if (c == '\n') break;
        put(t);
    };
    if (ev.t == Event::PASTE) { paste(ev.s); ev.t = Event::NONE; }
    if (ev.t != Event::KEY) return;
    const Key &k = ev.key;
    if (k.ch) { put(std::string(1, k.ch)); ev.t = Event::NONE; }
    else if ((cursor_ > 0 || !lines) && key(K_BKSP)) { int c = prev(); s->erase((size_t)c, (size_t)(cursor_ - c)); cursor_ = c; }
    else if (key(K_BKSP, M_CTRL)) {   // a word
        int c = cursor_;
        while (c > 0 && isspace((uint8_t)(*s)[(size_t)c - 1])) c--;
        while (c > 0 && !isspace((uint8_t)(*s)[(size_t)c - 1])) c--;
        s->erase((size_t)c, (size_t)(cursor_ - c)), cursor_ = c;
    }
    else if (key(K_DEL)) s->erase((size_t)cursor_, (size_t)(next() - cursor_));
    else if (cursor_ > 0 && key(K_LEFT)) cursor_ = prev();
    else if (cursor_ < (int)s->size() && key(K_RIGHT)) cursor_ = next();
    else if (key(K_HOME)) cursor_ = 0;
    else if (key(K_END)) cursor_ = (int)s->size();
    else if (key('u', M_CTRL)) { s->clear(); cursor_ = 0; }
    else if (key('v', M_CTRL)) paste(wm::clip_get());
    else if (lines && key(K_ENTER, M_SHIFT)) put("\n");
    else if (key(K_ENTER)) submitted = true;
}

bool Ui::field(Rect r, const char *name, std::string *s, const char *hint, bool secret, bool grab)
{
    const uint32_t id = hash(name);
    const std::string was = *s;
    Hit h = hit(id, r);
    if (grab && live()) { focus_ = id; saw_focus_ = true; }
    const bool on = live() && focus_ == id;
    if (on) typing = true, edit(id, s, false);
    if (drawing) {
        g.round(r, RAD, th.card);
        if (on) g.fill({r.x + 5, r.b() - 2, r.w - 10, 2}, th.accent);
        const Rect in = r.in(9, 0), clip = g.clip;
        g.clip = clip.meet(in.in(-1, 0));
        std::string shown = *s;
        int cur = cursor_;
        if (secret) { shown.clear(); for (size_t i = 0; i < s->size(); i++) shown += "\xE2\x80\xA2"; cur *= 3; }
        if (shown.empty()) g.text_in(in, hint, F12, th.faint);
        const int cx = on ? text_w(shown.substr(0, (size_t)cur), F12) : 0;
        const int shift = cx > in.w - 6 ? cx - in.w + 6 : 0;
        const int y = r.y + (r.h - F12.h) / 2;
        if (!shown.empty()) g.text(in.x - shift, y, shown, F12, th.text);
        if (on) g.fill({in.x - shift + cx, y + 1, 1, F12.h - 2}, th.accent);
        g.clip = clip;
    }
    (void)h;
    return *s != was;
}

// Where the lines of a text begin when it's set `w` wide; the last entry is its end.
std::vector<int> text_lines(const std::string &s, int w, const Font &f)
{
    std::vector<int> v = {0};
    const char *const b = s.c_str();
    int x = 0, brk = -1;
    for (const char *p = b; *p;) {
        const char *q = p;
        const uint32_t cp = utf8_next(q);
        if (cp == '\n') { v.push_back((int)(q - b)), x = 0, brk = -1, p = q; continue; }
        const int cw = letter_w(cp, f);
        if (x + cw > w && cp != ' ' && p - b > v.back()) {
            v.push_back(brk > v.back() ? brk : (int)(p - b));
            x = text_w(s.substr((size_t)v.back(), (size_t)(p - b - v.back())), f), brk = -1;
        }
        x += cw, p = q;
        if (cp == ' ') brk = (int)(p - b);
    }
    v.push_back((int)s.size());
    return v;
}
int Ui::lines_of(const std::string &s, int w) { return (int)text_lines(s, w - 20, F12).size() - 1; }

bool Ui::area(Rect r, const char *name, std::string *s, const char *hint)
{
    const uint32_t id = hash(name);
    const std::string was = *s;
    if (hit(id, r).click && keys) submitted = true;   // Enter with nothing written: the page may have a use for it
    // a letter begins it wherever the keys are on the page
    if (live() && ev.t == Event::PASTE) focus_ = id, saw_focus_ = true;
    if (live() && ev.t == Event::KEY && ev.key.ch && !(ev.key.mods & (M_CTRL | M_ALT | M_OPT)) && focus_ != id) focus_ = id, saw_focus_ = true;
    const bool on = live() && focus_ == id;
    if (on && !(s->empty() && ev.t == Event::KEY && !ev.key.ch && ev.key.code != 'v')) edit(id, s, true);
    if (on && !s->empty()) typing = true;
    if (drawing) {
        g.round(r, RAD, th.card);
        if (on) g.fill({r.x + 5, r.b() - 2, r.w - 10, 2}, s->empty() && !keys ? th.line : th.accent);
        const Rect in = r.in(9, 0), clip = g.clip;
        g.clip = clip.meet(r.in(2, 2));
        const std::vector<int> v = text_lines(*s, in.w - 2, F12);
        const int n = (int)v.size() - 1, room = std::max(1, (r.h - 6) / F12.h);
        int at = n - 1;
        while (at > 0 && v[(size_t)at] > cursor_) at--;
        const int from = !on || n <= room ? 0 : std::max(0, std::min(n - room, at - room + 1)), y0 = r.y + (r.h - std::min(n, room) * F12.h) / 2;
        if (s->empty()) g.text_in(in, hint, F12, th.faint);
        for (int i = from; i < n && i < from + room; i++) {
            std::string l = s->substr((size_t)v[(size_t)i], (size_t)(v[(size_t)i + 1] - v[(size_t)i]));
            if (!l.empty() && l.back() == '\n') l.pop_back();
            g.text(in.x, y0 + (i - from) * F12.h, l, F12, th.text);
            if (on && i == at && !s->empty()) g.fill({in.x + text_w(l.substr(0, (size_t)std::max(0, cursor_ - v[(size_t)i])), F12), y0 + (i - from) * F12.h + 1, 1, F12.h - 2}, th.accent);
        }
        g.clip = clip;
    }
    return *s != was;
}

// ---------------------------------------------------------------- scrolling
void Ui::scroll_by_touch(ListState &st, Rect r, int content)
{
    const float most = content > r.h ? (float)(content - r.h) : 0;
    if (live()) {
        const bool mine = r.has(dx_, dy_) && active_;
        if (raw_.t == Event::DOWN && r.has(raw_.x, raw_.y)) st.vel = 0;
        if (raw_.t == Event::MOVE && drag_ && !slide_ && mine) st.off += (float)(ly_ - raw_.y);
        if (raw_.t == Event::UP && drag_ && !slide_ && mine && fabsf(vel_) > 0.05f) st.vel = vel_, last_t_ = now;
        if (raw_.t == Event::TICK && st.vel != 0) {
            float dt = (float)(now - last_t_);
            if (dt > 60) dt = 60;
            last_t_ = now;
            st.off += st.vel * dt;
            st.vel *= powf(0.996f, dt);
            if (fabsf(st.vel) < 0.02f || st.off <= 0 || st.off >= most) st.vel = 0;
        }
    }
    if (st.off > most) st.off = most;
    if (st.off < 0) st.off = 0;
    if (st.vel != 0) anim = true;
}

void Ui::into_view(ListState &st, int y, int rowh, int view, int content)
{
    if (y < st.off) st.off = (float)y;
    if (y + rowh > st.off + view) st.off = (float)(y + rowh - view);
    if (st.off > content - view) st.off = (float)(content - view);
    if (st.off < 0) st.off = 0;
}

void Ui::wheel(ListState &st, Rect r, int content)
{
    if (live() && ev.t == Event::DOWN && r.has(ev.x, ev.y)) active_ = 9999;
    scroll_by_touch(st, r, content);
}

void Ui::scrollbar(Gfx &g, Rect r, float off, int content)
{
    if (r.h <= 0 || content <= r.h) return;
    int len = r.h * r.h / content;
    if (len < 16) len = 16;
    const int y = r.y + (int)(off * (r.h - len) / (content - r.h));
    g.round({r.r() - 3, y, 2, len}, 1, th.faint);
}

int Ui::list(const char *name, Rect r, int n, int rowh, ListState &st, const std::function<void(int, Rect, bool)> &row, int *held)
{
    const uint32_t id = hash(name);
    const int content = n * rowh;
    int out = -1;
    if (st.sel >= n) st.sel = n - 1;
    if (st.sel < 0) st.sel = 0;
    const Hit h = hit(id, r);
    if (live() && n) {
        const int at = (int)((dy_ - r.y + st.off) / rowh);
        if (raw_.t == Event::UP && h.click && at < n) { st.sel = st.shown = at; out = at; }
        if (h.hold && held && at < n) { st.sel = st.shown = at; *held = at; }
        if (raw_.t == Event::KEY && h.click) out = st.sel;
        if (focus_ == id && ev.t == Event::KEY) {
            const int page = r.h / rowh > 1 ? r.h / rowh - 1 : 1;
            if (st.sel > 0 && key(K_UP)) st.sel--;
            else if (st.sel < n - 1 && key(K_DOWN)) st.sel++;
            else if (key(K_PGUP)) st.sel = st.sel > page ? st.sel - page : 0;
            else if (key(K_PGDN)) st.sel = st.sel + page < n ? st.sel + page : n - 1;
            else if (key(K_HOME)) st.sel = 0;
            else if (key(K_END)) st.sel = n - 1;
            else if (held && plain('m')) *held = st.sel;
        }
    }
    scroll_by_touch(st, r, content);
    if (st.sel != st.shown) { into_view(st, st.sel * rowh, rowh, r.h, content); st.shown = st.sel; }
    if (drawing) {
        const Rect clip = g.clip;
        g.clip = clip.meet(r);
        const int first = (int)st.off / rowh;
        const int press = h.down ? (int)((dy_ - r.y + st.off) / rowh) : -1;
        for (int i = first; i < n && r.y + i * rowh - (int)st.off < r.b(); i++)
            row(i, {r.x, r.y + i * rowh - (int)st.off, r.w, rowh}, (h.focus && i == st.sel) || i == press);
        scrollbar(r, st.off, content);
        g.clip = clip;
    }
    return out;
}

static int ui_page(bool all, int y, int by, int content = 0) { return all ? by < 0 ? 0 : content : y + by; }
int Ui::flow(const char *name, Rect r, int n, const std::function<int(int, bool *)> &size, ListState &st, const std::function<void(int, Rect, bool)> &row, int *held)
{
    std::vector<int> &ys = flow_y_;
    ys.resize((size_t)n + 1);
    int content = 0;
    for (int i = 0; i < n; i++) { bool pick = true; const int hh = size(i, &pick); ys[(size_t)i] = pick ? content : ~content; content += hh; }
    ys[(size_t)n] = content;
    const auto top = [&](int i) { const int y = ys[(size_t)i]; return y < 0 ? ~y : y; };
    const auto can = [&](int i) { return i >= 0 && i < n && ys[(size_t)i] >= 0; };
    const auto at = [&](int y) { int lo = 0, hi = n - 1; while (lo < hi) { const int m = (lo + hi + 1) / 2; if (top(m) <= y) lo = m; else hi = m - 1; } return n && y >= 0 && y < content ? lo : -1; };
    const auto next = [&](int i, int d) { do i += d; while (i >= 0 && i < n && !can(i)); return can(i) ? i : -1; };
    const uint32_t id = hash(name);
    int out = -1;
    if (!can(st.sel)) { const int k = next(st.sel < 0 || st.sel >= n ? -1 : st.sel, 1); st.sel = k < 0 ? 0 : k; if (st.shown >= 0) st.shown = st.sel; }
    const Hit h = hit(id, r);
    const int under = r.has(dx_, dy_) ? at(dy_ - r.y + (int)st.off) : -1;
    if (live() && n) {
        if (raw_.t == Event::UP && h.click && can(under)) st.sel = st.shown = out = under;
        if (h.hold && held && can(under)) st.sel = st.shown = *held = under;
        if (raw_.t == Event::KEY && h.click && can(st.sel)) out = st.sel;
        if (focus_ == id && ev.t == Event::KEY) {
            const int up = next(st.sel, -1), down = next(st.sel, 1);
            if (up >= 0 && key(K_UP)) st.sel = up;
            else if (up < 0 && st.off > 0 && key(K_UP)) st.off = 0;   // what's above the first that can be chosen
            else if (down >= 0 && key(K_DOWN)) st.sel = down;
            else if (key(K_PGUP) || key(K_HOME)) { const int y = ui_page(raw_.key.code == K_HOME, top(st.sel), -r.h); int k = at(y < 0 ? 0 : y); if (!can(k)) k = next(k, 1); if (k >= 0) st.sel = k; }
            else if (key(K_PGDN) || key(K_END)) { const int y = ui_page(raw_.key.code == K_END, top(st.sel), r.h, content); int k = at(y >= content ? content - 1 : y); if (!can(k)) k = next(k, -1); if (k >= 0) st.sel = k; }
            else if (held && can(st.sel) && plain('m')) *held = st.sel;
        }
    }
    scroll_by_touch(st, r, content);
    if (st.sel != st.shown) { if (can(st.sel) && st.shown >= 0) into_view(st, next(st.sel, -1) < 0 ? 0 : top(st.sel), next(st.sel, -1) < 0 ? top(st.sel) + top(st.sel + 1) - top(st.sel) : top(st.sel + 1) - top(st.sel), r.h, content); st.shown = st.sel; }
    if (drawing) {
        const Rect clip = g.clip;
        g.clip = clip.meet(r);
        const int off = (int)st.off, press = h.down ? under : -1;
        for (int i = std::max(0, at(off)); i < n && r.y + top(i) - off < r.b(); i++)
            row(i, {r.x, r.y + top(i) - off, r.w, top(i + 1) - top(i)}, can(i) && ((h.focus && i == st.sel) || i == press));
        scrollbar(r, st.off, content);
        g.clip = clip;
    }
    return out;
}

void Ui::row(Rect r, bool sel, Icon icon, const std::string &title, const std::string &sub, const std::string &right, Color tint, uint32_t tile)
{
    if (!drawing) return;
    if (sel) g.round(r.in(4, 1), RAD, th.sel);
    Rect in = r.in(12, 0);
    if (tile) { g.tile({in.x - 2, r.cy() - 12, 24, 24}, icon, tile); in.left(32); }
    else if (icon) { g.icon(in.x, r.cy() - 8, icon, tint ? tint : sel ? th.accent : th.dim); in.left(24); }
    if (!right.empty()) {
        const int w = text_w(right, F10);
        const Rect rr = in.right(w < in.w / 2 ? w : in.w / 2);
        g.text_in(rr, right, F10, th.dim, RIGHT);
        in.w -= 8;
    }
    if (sub.empty()) g.text_in(in, title, F12, th.text);
    else { g.text(in.x, r.cy() - 15, title, F12, th.text, in.w); g.text(in.x, r.cy() + 1, sub, F10, th.dim, in.w); }
}

// ---------------------------------------------------------------- pages of settings
void Ui::form_begin(Form &f, const char *name, Rect r)
{
    f.r = r, f.id = hash(name), f.n = 0;
    ListState &st = st_[f.id];
    f.y = (float)r.y + 4 - st.off;
    lim_ = r;
    if (live() && ev.t == Event::DOWN && r.has(ev.x, ev.y)) active_ = 9998;
    if (drawing) g.clip = g.clip.meet(r);
}

Rect Ui::form_row(Form &f, int h_)
{
    Rect r = {f.r.x + 6, (int)f.y, f.r.w - 12, h_};
    f.y += (float)h_;
    f.n++;
    return r;
}

void Ui::form_end(Form &f)
{
    ListState &st = st_[f.id];
    const int content = (int)(f.y + st.off - f.r.y) + 6;
    st.sel = (int)focus_;
    if (keys && live() && st.sel != st.shown) {   // the focus moved: bring its row in
        for (auto &c : foc_)
            if (c.id == focus_ && c.r.x >= f.r.x && c.r.r() <= f.r.r()) {
                int y = c.r.y - f.r.y + (int)st.off;
                if (y < 60) y = 0;   // with the title above it
                into_view(st, y, c.r.h + 4, f.r.h, content);
                if (drawing) dirty = true;
            }
        st.shown = st.sel;
    }
    scroll_by_touch(st, f.r, content);
    if (drawing) { scrollbar(f.r, st.off, content); g.clip = {0, 0, w, h}; }
    lim_ = {0, 0, w, h};
}

void Ui::form_title(Form &f, const char *t)
{
    Rect r = form_row(f, f.n ? 28 : 22);
    if (drawing) g.text(r.x + 8, r.b() - F10.h - 4, t, F10, th.accent, r.w - 16);
}
void Ui::form_text(Form &f, const char *t, Color c)
{
    const Rect at = {f.r.x + 14, (int)f.y + 3, f.r.w - 28, 1000};
    const int n = g.wrap(at, t, F10, c ? c : th.dim, drawing);
    form_row(f, n + 8);
}
void Ui::form_info(Form &f, const char *label, const std::string &v)
{
    Rect r = form_row(f, 24);
    if (!drawing) return;
    Rect in = r.in(8, 0);
    const int lw = text_w(label, F12);
    g.text_in(in, label, F12, th.dim);
    in.left(lw + 10);
    g.text_in(in, v, F12, th.text, RIGHT);
}
bool Ui::form_toggle(Form &f, const char *label, bool *v, const char *sub) { return toggle(form_row(f, sub ? 40 : TOUCH), label, v, sub); }
bool Ui::form_slider(Form &f, const char *label, int *v, int lo, int hi, int step, const char *unit)
{
    Rect r = form_row(f, TOUCH + 4);
    Rect l = r.left(98);
    const bool ch = slider({r.x, r.y, r.w - 40, r.h}, label, v, lo, hi, step);
    if (drawing) {
        g.text_in(l.in(8, 0), label, F12, th.text);
        g.text_in({r.r() - 40, r.y, 34, r.h}, std::to_string(*v) + unit, F10, th.dim, RIGHT);
    }
    return ch;
}
bool Ui::form_choice(Form &f, const char *label, int *v, const std::vector<const char *> &names)
{
    Rect r = form_row(f, TOUCH);
    const uint32_t id = hash(label);
    const int was = *v, n = (int)names.size();
    Hit h = hit(id, r);
    if (live() && focus_ == id) {
        if (*v > 0 && key(K_LEFT)) --*v;
        else if (*v < n - 1 && key(K_RIGHT)) ++*v;
    }
    if (h.click) { open_menu(label, label, std::vector<std::string>(names.begin(), names.end())); menu_st_.sel = *v; }
    int p;
    if (picked(label, &p)) *v = p;
    if (drawing) {
        if (h.focus || h.down) g.round(r, RAD, h.focus ? th.sel : th.press);
        g.text_in(r.in(8, 0), label, F12, th.text);
        const Rect right = {r.x + r.w / 2 - 14, r.y, r.w / 2, r.h};
        g.text_in(right, *v >= 0 && *v < n ? names[*v] : "", F12, h.focus ? th.accent : th.dim, RIGHT);
        g.icon(r.r() - 13, r.cy() - 8, I_RIGHT, th.faint);
    }
    return *v != was;
}
bool Ui::form_item(Form &f, Icon icon, const char *label, const std::string &v, bool chevron)
{
    Rect r = form_row(f, TOUCH);
    Hit h = hit(hash(label), r);
    if (drawing) {
        if (h.focus || h.down) g.round(r, RAD, h.focus ? th.sel : th.press);
        Rect in = r.in(8, 0);
        if (icon) { g.icon(in.x, r.cy() - 8, icon, h.focus ? th.accent : th.dim); in.left(24); }
        if (chevron) { g.icon(r.r() - 13, r.cy() - 8, I_RIGHT, th.faint); in.w -= 8; }
        const int lw = text_w(label, F12);
        g.text_in(in, label, F12, th.text);
        in.left(lw + 8);
        if (in.w > 0) g.text_in(in, v, F12, h.focus ? th.accent : th.dim, RIGHT);
    }
    return h.click;
}
bool Ui::form_field(Form &f, const char *label, std::string *s, const char *hint, bool secret)
{
    Rect r = form_row(f, TOUCH + 2);
    if (drawing) g.text_in({r.x + 8, r.y, 82, r.h}, label, F12, th.text);
    return field({r.x + 92, r.y + 3, r.w - 98, r.h - 6}, label, s, hint, secret);
}
bool Ui::form_button(Form &f, const char *label, bool primary, Color c)
{
    Rect r = form_row(f, TOUCH + 4);
    Hit h = hit(hash(label), r);
    if (drawing) {
        const Rect b = r.in(6, 3);
        g.round(b, RAD, h.focus ? (c ? c : th.accent) : h.down ? th.press : primary ? th.sel : th.card);
        g.text_in(b, label, F12B, h.focus ? th.on_accent : c ? c : primary ? th.accent : th.text, CENTER);
    }
    return h.click;
}

// ---------------------------------------------------------------- menus, questions, prompts
void Ui::close_over() { over_ = O_NONE; focus_ = kept_focus_; typing = false; active_ = 0; dirty = true; }

void Ui::open_menu(const char *id, const std::string &title, std::vector<std::string> items, std::vector<Icon> icons)
{
    if (over_ == O_NONE) kept_focus_ = focus_;
    over_typing_ = false, just_opened_ = true;   // by a finger, maybe: its lifting isn't a tap beside the box
    over_ = O_MENU, over_id_ = hash(id), over_title_ = title;
    menu_items_ = std::move(items), menu_icons_ = std::move(icons);
    menu_st_ = ListState();
    focus_ = hash("~menu");
    dirty = true;
}
void Ui::ask(const char *id, const std::string &title, const std::string &text, const char *yes, bool danger)
{
    if (over_ == O_NONE) kept_focus_ = focus_;
    over_typing_ = false, just_opened_ = true;   // by a finger, maybe: its lifting isn't a tap beside the box
    over_ = O_ASK, over_id_ = hash(id), over_title_ = title, over_text_ = text, over_yes_ = yes, over_danger_ = danger;
    focus_ = danger ? hash("Cancel") : hash(yes);
    dirty = true;
}
void Ui::prompt(const char *id, const std::string &title, const std::string &value, const char *ok, bool secret, const std::string &text)
{
    if (over_ == O_NONE) kept_focus_ = focus_;
    over_typing_ = false, just_opened_ = true;   // by a finger, maybe: its lifting isn't a tap beside the box
    over_ = O_PROMPT, over_id_ = hash(id), over_title_ = title, over_text_ = text, over_val_ = value, over_yes_ = ok, over_secret_ = secret;
    focus_ = hash("~prompt"), over_typing_ = true;
    cursor_id_ = 0;
    dirty = true;
}
bool Ui::picked(const char *id, int *i)
{
    if (!ans_ || ans_ != hash(id)) return false;
    ans_ = 0, *i = ans_i_;
    return true;
}
bool Ui::agreed(const char *id) { int i; return picked(id, &i); }
bool Ui::entered(const char *id, std::string *out)
{
    int i;
    if (!picked(id, &i)) return false;
    *out = ans_s_;
    return true;
}

Rect Ui::over_box(int bw, int bh)
{
    if (bw > w - 16) bw = w - 16;
    if (bh > h - 8) bh = h - 8;
    const Rect r = {(w - bw) / 2, (h - bh) / 2, bw, bh};
    if (drawing) {
        g.tint({0, 0, w, h}, 0, th.dark ? 15 : 9);
        g.shadow(r, 8, 8);
        g.round_box(r, 9, th.line, th.panel);
    }
    return r;
}

void Ui::overlay()
{
    if (over_ == O_NONE) return;
    in_over_ = true;
    foc_.clear();
    saw_focus_ = false;
    first_ = tabs_ = 0;
    typing = false;
    const Over was = over_;
    if (over_ == O_MENU) {
        const int n = (int)menu_items_.size(), rowh = 32, head = over_title_.empty() ? 6 : 30;
        int wide = text_w(over_title_, F12B) + 40;
        for (auto &s : menu_items_) { const int k = text_w(s, F12) + 64; if (k > wide) wide = k; }
        Rect r = over_box(wide < 170 ? 170 : wide, head + n * rowh + 6);
        const bool outside = !just_opened_ && !held_ && raw_.t == Event::UP && !drag_ && !r.has(raw_.x, raw_.y) && !r.has(dx_, dy_);
        if (drawing && !over_title_.empty()) g.text_in({r.x + 14, r.y + 2, r.w - 28, 28}, over_title_, F12B, th.dim);
        r.top(head), r.bottom(6);
        const int i = list("~menu", r, n, rowh, menu_st_, [&](int k, Rect q, bool sel) {
            row(q, sel, k < (int)menu_icons_.size() ? menu_icons_[k] : I_NONE, menu_items_[k]);
        });
        // a letter goes to the next item that starts with it
        if (ev.t == Event::KEY && ev.key.ch)
            for (int k = 1; k <= n; k++) {
                const int j = (menu_st_.sel + k) % n;
                if ((menu_items_[j][0] | 32) == (ev.key.ch | 32)) { menu_st_.sel = j; ev.t = Event::NONE; break; }
            }
        if (i >= 0) { ans_ = over_id_, ans_i_ = i; close_over(); }
        else if (outside || key(K_ESC) || key(K_BKSP)) close_over();
    } else {
        Rect probe = {0, 0, (w - 16 < 270 ? w - 16 : 270) - 32, 1000};
        const int th_ = over_text_.empty() ? 0 : g.wrap(probe, over_text_, F12, 0, false) + 6;
        Rect r = over_box(270, 34 + th_ + (over_ == O_PROMPT ? 38 : 0) + 44);
        const std::string yes = over_yes_;
        if (drawing) {
            g.text_in({r.x + 16, r.y + 6, r.w - 32, 26}, over_title_, F12B, th.text);
            const Rect clip = g.clip;
            g.clip = clip.meet({r.x, r.y, r.w, r.h - 44});
            if (th_) g.wrap({r.x + 16, r.y + 34, r.w - 32, 200}, over_text_, F12, th.dim);
            g.clip = clip;
        }
        Rect b = r.bottom(44).in(12, 5);
        bool ok = false;
        if (over_ == O_PROMPT) {
            field(Rect{r.x + 14, r.b() - 36, r.w - 28, 32}, "~prompt", &over_val_, "", over_secret_, cursor_id_ == 0);
            ok = submitted;
        }
        const bool no = button({b.x, b.y, b.w / 2 - 4, b.h}, "Cancel");
        if (over_ == O_ASK && over_danger_) {
            const Rect q = {b.cx() + 4, b.y, b.w / 2 - 4, b.h};
            const Hit k = hit(hash(yes.c_str()), q);
            if (drawing) {
                g.round(q, RAD, k.focus ? th.bad : k.down ? th.press : th.card);
                g.text_in(q, yes, F12B, k.focus ? th.on_accent : th.bad, CENTER);
            }
            ok = ok || k.click;
        } else ok = button({b.cx() + 4, b.y, b.w / 2 - 4, b.h}, yes.c_str(), I_NONE, true) || ok;
        if (ok) { ans_ = over_id_, ans_i_ = 1, ans_s_ = over_val_; close_over(); }
        else if (no || key(K_ESC) || (!typing && key(K_BKSP))) close_over();
    }
    if (!drawing && over_ == was && ev.t == Event::KEY && !ev.key.mods) {
        const uint16_t c = ev.key.code;
        if (c == K_UP || c == K_DOWN || c == K_LEFT || c == K_RIGHT || c == K_TAB) move_focus(c);
    }
    if (over_ == was || !drawing) ev.t = Event::NONE;   // nothing falls through to the window
    in_over_ = false, over_typing_ = typing;
    if (over_ == O_NONE) foc_.clear(), saw_focus_ = true;
}
