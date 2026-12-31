// A terminal in a part of a window (termview.h).
#include "termview.h"
#include "port.h"
#include "users.h"
#include "shell/shell.h"
#include <algorithm>
#include <string.h>

namespace wm {
TermView::~TermView()
{
    if (tty) os::tty_hangup(tty);
    std::lock_guard<std::mutex> lk(mx);
    if (t) t->~Term();
    port::big_free(t), port::big_free(back), port::big_free(backw), port::big_free(pic);
    t = nullptr, pic = nullptr;
}

void TermView::start(const std::string &cmd, const std::string &dir, Rect where, std::function<void()> poke)
{
    box = where;
    font = cfg::num(font_key(), 3);
    void *m = port::big_alloc(sizeof(vt::Term));
    back = (vt::Cell *)port::big_alloc(KEEP * vt::Term::MAXC * sizeof(vt::Cell));
    backw = (uint8_t *)port::big_alloc(KEEP);
    if (!m || !back || !backw) { port::big_free(m); toast("Not enough memory: close a window first", I_WARNING); return; }   // ended() says so
    t = new (m) vt::Term;
    int r, c;
    size(&r, &c);
    t->init(r, c);
    t->ctx = this;
    t->scroll_out = [](void *ctx, const vt::Cell *row, int cols) { ((TermView *)ctx)->keep(row, cols); };
    t->reply = [](void *ctx, const char *s, size_t n) { ((TermView *)ctx)->answers.append(s, n); };
    t->bell = [](void *ctx) { ((TermView *)ctx)->bell = true; };
    tty = os::tty_new([this, poke](const char *s, size_t n) {
        std::string a;
        {
            std::lock_guard<std::mutex> lk(mx);
            if (!t) return;
            t->feed(s, n);
            a.swap(answers);
        }
        poke();
        if (!a.empty()) os::tty_input(a.data(), a.size(), tty);
    });
    tty->picture = [this, poke](const uint16_t *px, int w, int h) {
        {
            std::lock_guard<std::mutex> lk(mx);
            if (!t) return;
            if (px && (!pic || w != pw || h != ph)) {
                port::big_free(pic);
                pic = (uint16_t *)port::big_alloc((size_t)(w * h) * 2);
                pw = w, ph = h;
            }
            if (px && pic) memcpy(pic, px, (size_t)(w * h) * 2);
            if (!px) port::big_free(pic), pic = nullptr;
            drawn = pic != nullptr;
        }
        poke();
    };
    os::tty_set_winsize(r, c, tty);
    std::vector<std::string> av = {cmd.empty() ? "-bash" : "bash"};
    if (!cmd.empty()) { av.push_back("-c"); av.push_back(cmd + "; exec bash"); }
    auto self_tty = tty;
    child = os::spawn("bash", cmd.empty() ? "-bash" : "bash -c " + cmd, 20 * 1024, 0, [av] {
        std::vector<std::string> a = av;
        std::vector<char *> p;
        for (auto &s : a) p.push_back(&s[0]);
        p.push_back(nullptr);
        return sh::shell_main((int)a.size(), p.data());
    }, [&](os::Proc *p) {
        p->sid = p->pid;
        p->ctty = self_tty;
        p->gui = false;
        if (!dir.empty()) p->cwd = dir;
        p->fd[0] = p->fd[1] = p->fd[2] = os::tty_file(self_tty);
        p->setenv("TERM", "xterm-256color");
        self_tty->fg = p->pid;
    });
    if (child < 0) { child = 0; const char *m = "The shell couldn't be started: there isn't enough memory.\r\n"; std::lock_guard<std::mutex> lk(mx); t->feed(m, strlen(m)); }
}
bool TermView::ended()
{
    os::WaitResult r;
    if (!t) return true;
    if (!child || os::wait(child, &r, true, false) != child) return false;
    child = 0;
    return true;
}
std::string TermView::dir() const
{
    os::proc_lock();
    const os::Proc *p = child ? os::find(child) : nullptr;
    const std::string d = p ? p->cwd : "";
    os::proc_unlock();
    return d;
}
os::TtyDev::Trouble TermView::trouble() const { if (!tty) return {}; std::lock_guard<std::recursive_mutex> lk(tty->outmx); return tty->trouble; }
void TermView::forget_trouble() { if (!tty) return; std::lock_guard<std::recursive_mutex> lk(tty->outmx); tty->trouble = {}; }
std::string TermView::title() { std::lock_guard<std::mutex> lk(mx); return t ? t->title : ""; }

void TermView::size(int *r, int *c) const
{
    const TermFont &f = mono_font(font);
    *c = std::min((box.w - 2) / f.w, (int)vt::Term::MAXC);
    *r = std::min(box.h / f.h, (int)vt::Term::MAXR);
}

void TermView::keep(const vt::Cell *row, int cols)
{
    memcpy(back + at * vt::Term::MAXC, row, (size_t)cols * sizeof(vt::Cell));
    backw[at] = (uint8_t)cols;
    at = (at + 1) % KEEP;
    if (nback < KEEP) nback++;
    else if (sel) { s0r--, s1r--; if (s0r < 0 || s1r < 0) sel = false; }
    if (off && off < nback) off++;   // what's being read stays put
}
const vt::Cell *TermView::line(int i, int *w)   // i: 0 the oldest kept
{
    if (i < nback) { const int k = (at - nback + i + KEEP) % KEEP; *w = backw[k]; return back + k * vt::Term::MAXC; }
    i -= nback;
    *w = t->cols;
    return i < t->rows ? t->row(i) : nullptr;
}
std::string TermView::picked()
{
    std::string o;
    int a = s0r, ac = s0c, b = s1r, bc = s1c;
    if (a > b || (a == b && ac > bc)) std::swap(a, b), std::swap(ac, bc);
    for (int r = a; r <= b; r++) {
        int w;
        const vt::Cell *l = line(r, &w);
        if (!l) break;
        std::string s;
        for (int c = r == a ? ac : 0; c < w && (r < b || c <= bc); c++) {
            const uint32_t cp = vt::Term::cp_of(l[c].ch);
            if (cp < 0x80) s += (char)(cp ? cp : ' ');
            else if (cp < 0x800) s += (char)(0xC0 | cp >> 6), s += (char)(0x80 | (cp & 63));
            else s += (char)(0xE0 | cp >> 12), s += (char)(0x80 | (cp >> 6 & 63)), s += (char)(0x80 | (cp & 63));
        }
        while (!s.empty() && s.back() == ' ') s.pop_back();
        o += s;
        if (r < b) o += '\n';
    }
    return o;
}

// Never with mx held: what a running program reads is echoed at once, and that comes back here through the tty's output.
void TermView::type(const std::string &s) { off = 0, sel = false, blink = true; if (tty) os::tty_input(s.data(), s.size(), tty); }
void TermView::set_font(int f)
{
    font = f < 0 ? 0 : f > 4 ? 4 : f;
    cfg::set(font_key(), font);
    resize();
}
void TermView::lower(bool on) { low = on, font = cfg::num(font_key(), 3); }   // draw() does the rest
void TermView::resize()
{
    int r, c;
    size(&r, &c);
    { std::lock_guard<std::mutex> lk(mx); const int r0 = t->rows, c0 = t->cols; t->resize(r, c); if (r0 == t->rows && c0 == t->cols) return; r = t->rows, c = t->cols; }
    os::tty_set_winsize(r, c, tty);
}

bool TermView::event(Event &e)
{
    const TermFont &f = mono_font(font);
    if (!t) return false;
    if (drawn && (e.t == Event::DOWN || e.t == Event::MOVE || e.t == Event::UP)) {   // "press a key": a tap will do
        if (e.t == Event::UP) type("\r");
        return true;
    }
    auto cell = [&](int x, int y, int *r, int *c) {
        *c = std::max(0, std::min(t->cols - 1, (x - box.x - 1) / f.w));
        *r = nback - off + std::max(0, std::min(t->rows - 1, (y - box.y) / f.h));
    };
    switch (e.t) {
        case Event::KEY: {
            const Key &k = e.key;
            if (k.mods == M_ALT || k.mods == (M_ALT | M_SHIFT)) return false;
            if (k.mods == M_CTRL && k.code == '=') { set_font(font + 1); return true; }
            if (k.mods == M_CTRL && k.code == '-') { set_font(font - 1); return true; }
            std::unique_lock<std::mutex> lk(mx);
            const int page = t->rows - 1, most = t->alt ? 0 : nback;
            if (!t->alt && k.code == K_PGUP) { off = std::min(most, off + page); return true; }
            if (!t->alt && k.code == K_PGDN) { off = std::max(0, off - page); return true; }
            const std::string s = key_bytes(k, t->app_cursor);
            lk.unlock();
            if (!s.empty() || k.code == ' ') type(s.empty() ? std::string(1, '\0') : s);
            return true;
        }
        case Event::PASTE: {
            bool marked;
            { std::lock_guard<std::mutex> lk(mx); marked = t->bracketed_paste; }
            std::string s;
            for (char c : e.s) if (c != '\r') s += c == '\n' ? '\r' : c;
            type(marked ? "\033[200~" + s + "\033[201~" : s);
            return true;
        }
        case Event::COPY: case Event::CUT: {
            std::lock_guard<std::mutex> lk(mx);
            if (sel) { clip_set(picked()); toast("Copied", I_COPY); sel = false; }
            else toast(low ? "To copy, bring it to the top screen: Opt B" : "Hold a finger on the text to choose it", I_COPY);
            return true;
        }
        case Event::DOWN: pressing = true, moved = false, picking = false, down_at = os::millis(); px = e.x, py = e.y, off0 = off; return true;
        case Event::MOVE: {
            if (!pressing) return true;
            std::lock_guard<std::mutex> lk(mx);
            if (picking) { cell(e.x, e.y, &s1r, &s1c); return true; }
            if (!moved && os::millis() - down_at > 420) { picking = sel = true; cell(px, py, &s0r, &s0c); s1r = s0r, s1c = s0c; return true; }
            if (abs(e.y - py) > 7) moved = true;
            if (moved && !t->alt) off = std::max(0, std::min(nback, off0 + (e.y - py) / f.h));
            return true;
        }
        case Event::UP: {
            if (!pressing) return true;
            pressing = false;
            std::lock_guard<std::mutex> lk(mx);
            if (!moved && !picking && os::millis() - down_at > 420) {   // a long press takes the word
                int w;
                cell(px, py, &s0r, &s0c);
                s1r = s0r, s1c = s0c;
                if (const vt::Cell *l = line(s0r, &w)) {
                    auto space = [&](int c) { return vt::Term::cp_of(l[c].ch) == ' '; };
                    while (s0c > 0 && !space(s0c - 1)) s0c--;
                    while (s1c + 1 < w && !space(s1c + 1)) s1c++;
                }
                sel = true;
            } else if (!moved && !picking) sel = false;
            if (sel) { clip_set(picked()); toast("Copied", I_COPY); }
            return true;
        }
        case Event::RESIZE: return false;
        default: return false;
    }
}

static Color ink(uint8_t i)
{
    if (i < 16) {   // the 16 names, to suit the theme
        static const uint32_t D[16] = {0x2A3038, 0xF26B5E, 0x74C776, 0xE8B34B, 0x6CA8FF, 0xC08BF5, 0x4FC5CF, 0xD5DAE0, 0x6B7682, 0xFF8A7D, 0x92DD8F, 0xFFD071, 0x8DBEFF, 0xD3A9FF, 0x79DEE6, 0xFFFFFF};
        static const uint32_t L[16] = {0x15191E, 0xC0342A, 0x2B7E35, 0x966200, 0x1F62C8, 0x8038C0, 0x0E7C86, 0x59636E, 0x7B8692, 0xD9483C, 0x37943F, 0xB07700, 0x3079E4, 0x9A52DC, 0x13959F, 0x15191E};
        return hex((th.dark ? D : L)[i]);
    }
    return hex(vt::Term::rgb_of(i));
}

void TermView::draw(Gfx &g, Rect where, bool keys, bool fit)
{
    box = where;
    const Color bg0 = th.dark ? hex(0x0F1424) : hex(0xFAFBFF);
    const Rect clip = g.clip;
    g.clip = clip.meet(box);
    g.fill(box, bg0);
    if (!t) { g.clip = clip; return; }
    if (fit && !drawn) resize();
    std::lock_guard<std::mutex> lk(mx);
    if (pic) {   // as large as it goes in whole steps; smaller if it must be
        int w = pw, h = ph;
        while (w + pw <= box.w && h + ph <= box.h) w += pw, h += ph;
        if (w > box.w || h > box.h) { if (w * box.h > h * box.w) h = std::max(1, h * box.w / w), w = box.w; else w = std::max(1, w * box.h / h), h = box.h; }
        const int x0 = box.cx() - w / 2, y0 = box.cy() - h / 2;
        std::vector<Color> row((size_t)w);
        for (int y = 0; y < h; y++) {
            const uint16_t *s = pic + (size_t)(y * ph / h) * (size_t)pw;
            if (w == pw) { g.blit(x0, y0 + y, s, w, 1, w); continue; }
            for (int x = 0; x < w; x++) row[(size_t)x] = s[x * pw / w];
            g.blit(x0, y0 + y, row.data(), w, 1, w);
        }
        g.clip = clip;
        return;
    }
    const TermFont &f = mono_font(font);
    if (bell) { bell = false; port::beep(880, 40, 40); }
    if (off > nback) off = nback;
    int a = s0r, ac = s0c, b = s1r, bc = s1c;
    if (a > b || (a == b && ac > bc)) std::swap(a, b), std::swap(ac, bc);
    for (int r = 0; r < t->rows; r++) {
        if (box.y + r * f.h >= box.b()) break;
        const int i = nback - off + r;
        int w;
        const vt::Cell *l = line(i, &w);
        if (!l) break;
        for (int c = 0; c < w && c < t->cols; c++) {
            const vt::Cell &k = l[c];
            Color fg = k.attr & vt::A_DEFFG ? th.text : ink(k.attr & vt::A_BOLD && k.fg < 8 ? k.fg + 8 : k.fg), bg = k.attr & vt::A_DEFBG ? bg0 : ink(k.bg);
            if (((k.attr & vt::A_REV) != 0) != t->reverse_screen) std::swap(fg, bg);
            if (k.attr & vt::A_DIM) fg = mix(fg, bg, 14);
            if (k.attr & vt::A_INVIS) fg = bg;
            if (sel && (i > a || (i == a && c >= ac)) && (i < b || (i == b && c <= bc))) bg = mix(bg0, th.accent, 14);
            const bool cur = !off && t->cursor_on && r == t->y && c == t->x;
            if (cur && keys && blink) bg = th.accent, fg = bg0;
            const int x = box.x + 1 + c * f.w, y = box.y + r * f.h;
            if (k.ch || bg != bg0) g.mono_glyph(x, y, k.ch, f, fg, bg, k.attr & vt::A_BOLD);
            if (k.attr & vt::A_UNDER) g.hline(x, y + f.h - 1, f.w, fg);
            if (cur && !keys) g.box({x, y, f.w, f.h}, th.dim);
        }
    }
    if (off) Ui::scrollbar(g, box, (float)(nback - off) * f.h, (nback + t->rows) * f.h);
    g.clip = clip;
}
}  // namespace wm
