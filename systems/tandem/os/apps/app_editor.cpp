// A text editor for thumbs: the usual Ctrl keys, undo, find, and colours for code and settings files. Under the text a terminal, where
// scripts are run; Opt B moves it to Core 1's screen.
#include "termview.h"
#include "editor/pynames.h"
#include "os.h"
#include "util.h"
#include "vfs.h"
#include <string.h>
#include <algorithm>
#include <memory>
#include <set>

using namespace wm;

namespace {
struct Pos { int l = 0, c = 0; bool operator<(const Pos &o) const { return l != o.l ? l < o.l : c < o.c; } bool operator==(const Pos &o) const { return l == o.l && c == o.c; } };
struct Edit { Pos at; std::string gone, put; Pos cur; bool joined; };   // text taken out and put in at one place

struct Editor : App {
    std::string path, find;
    std::vector<std::string> v{""};
    Pos cur, mark;
    bool sel = false, marking = false, changed = false, crlf = false, readonly = false;
    std::vector<Edit> undo, redo;
    float top = 0;
    int left = 0, font = 3;
    bool keep = true;             // keep the cursor in sight
    ListState sc;
    bool touching = false, dragging = false, finding = false, closing = false;
    int dx = 0, dy = 0;
    float top0 = 0;
    uint32_t down_at = 0;
    int lang = 0;                 // 1: # comments, 2: // comments, 3: Python
    std::vector<uint8_t> tri;     // Python: which triple quote is open where a line begins (0, ' or "), as far as it's been looked at
    // names that would fit, after Tab
    std::vector<std::string> fits;
    int fit_at = -1;
    Pos fit_from;
    // the line a script stopped at, and what that means
    int bad_line = -1;
    std::string bad_help;
    std::string into;             // Save as: the name that was given, until it's sure

    // ---- the terminal
    static constexpr int BAR = 30, STRIP = 16;
    std::unique_ptr<TermView> term;
    bool shown = false, tkeys = false;    // it's on the screen; it has the keys
    bool below = false, above = false;    // its place is Core 1's screen; it was under the text before it went there
    int share = 50;                       // of the room, in percent
    enum : uint8_t { NOWHERE, TEXT, TERM, EDGE } finger = NOWHERE;
    bool pulled = false;                  // the edge between the two, moved
    // ---- running: what's asked for, what's going on
    bool wants_run = false;               // once the file has a name
    bool waiting = false, running = false;
    uint32_t waits_since = 0, prompt_no = 0, deaf_until = 0;
    std::string ran;                      // its name
    int result = -1;                      // -1: none yet
    std::string trouble;                  // its error, in short

    void opened(const std::string &arg) override
    {
        ui.typing = true;
        font = cfg::num("editor.font", 3);
        share = std::max(20, std::min(80, cfg::num("editor.terminal", 50)));
        if (!arg.empty()) load(arg);
        else title("New text");
    }
    void load(const std::string &p)
    {
        path = vfs::abspath(p);
        std::string d;
        const int e = vfs::read_file(path, &d, 1024 * 1024);
        if (e && e != -ENOENT) toast(vfs::basename(path) + ": " + os::errstr(e), I_WARNING);
        vfs::Stat s;
        if (vfs::stat(path, &s) == 0 && s.size > 1024 * 1024) { toast("Only the first megabyte is shown; it can't be saved", I_WARNING); readonly = true; }
        if (!e && vfs::access(path, vfs::W_OK_)) readonly = true;
        v.clear();
        crlf = d.find("\r\n") != std::string::npos;
        size_t i = 0;
        for (;;) {
            size_t q = d.find('\n', i);
            std::string l = d.substr(i, q == std::string::npos ? q : q - i);
            if (!l.empty() && l.back() == '\r') l.pop_back();
            if (q == std::string::npos) { v.push_back(l); break; }
            v.push_back(l);
            i = q + 1;
        }
        colours();
        cur = Pos(), bad_line = -1, fits.clear(), undo.clear(), redo.clear(), changed = false;
        name();
    }
    void colours()                // which, by its name
    {
        const std::string b = vfs::basename(path), x = b.rfind('.') == std::string::npos ? "" : util::lower(b.substr(b.rfind('.') + 1));
        tri.clear();
        lang = x == "c" || x == "h" || x == "cpp" || x == "js" || x == "json" ? 2 : x == "py" || (v[0].compare(0, 2, "#!") == 0 && v[0].find("python") != std::string::npos) ? 3 : x == "sh" || x == "conf" || x == "ini" || x == "cfg" || x == "yml" || x == "yaml" || !v[0].compare(0, 2, "#!") || !path.compare(0, 5, "/etc/") ? 1 : 0;
    }
    void name() { title((changed ? "* " : "") + (path.empty() ? "New text" : vfs::basename(path)) + (readonly ? " (read only)" : "")); }
    bool save(bool quietly = false)
    {
        if (path.empty()) { ui.prompt("saveas", "Save as", wants_run ? "script.py" : "notes.txt", "Save"); return false; }
        std::string d;
        for (size_t i = 0; i < v.size(); i++) { d += v[i]; if (i + 1 < v.size()) d += crlf ? "\r\n" : "\n"; }
        const std::string tmp = path + ".new";   // written beside it first: a full disk can't cost the old one
        vfs::Stat s;
        const bool had = vfs::stat(path, &s) == 0;
        int e = readonly ? -EACCES : vfs::write_file(tmp, d, false, had ? s.mode & 0777 : 0644);
        if (!e) e = vfs::rename(tmp, path);
        if (e) { vfs::unlink(tmp); toast(std::string("Not saved: ") + os::errstr(e), I_WARNING); return false; }
        changed = false;
        name(), colours();
        if (!quietly) toast("Saved", I_CHECK);
        return true;
    }
    void saved_as()               // under the name in `into`
    {
        path = into, readonly = false;
        if (!save(wants_run)) { wants_run = false; return; }
        if (closing) quit();
        else if (wants_run) run();
    }
    bool close() override
    {
        if (!changed) return true;
        closing = ui.keys = true;   // what the keys are on shows at once
        ui.open_menu("close", "Save the changes?", {"Save", "Don't save", "Keep writing"}, {I_SAVE, I_TRASH, I_EDIT});
        return false;
    }

    // ---------------------------------------------------------------- the terminal, and running what's written
    const char *runner() const    // what runs it, nullptr: nothing does
    {
        const std::string x = path.rfind('.') == std::string::npos ? "" : util::lower(path.substr(path.rfind('.')));
        const std::string &l = v[0];
        if (path.empty()) return v.size() > 1 || !l.empty() ? "" : nullptr;   // it depends on the name it gets
        if (x == ".py" || (!l.compare(0, 2, "#!") && l.find("python") != std::string::npos)) return "python";
        if (x == ".sh" || (!l.compare(0, 2, "#!") && l.find("sh") != std::string::npos)) return "bash";
        return nullptr;
    }
    void show_terminal(bool on)
    {
        if (on && !term) {
            const std::string dir = path.empty() ? "" : vfs::dirname(path);
            term.reset(new TermView);
            shown = true;
            term->lower(below);
            term->start("", vfs::isdir(dir) ? dir : "", pane(), [this] { poke(); });
        }
        shown = on, tkeys = on, keep = true;
    }
    bool has_page() override { return true; }
    void turn_page() override     // Opt B. The keys stay with whoever has them
    {
        finger = NOWHERE, keep = true;
        if (below && shown) {
            below = false, shown = above || tkeys || running || waiting;   // back under the text, if it was there or is being used
        } else {
            above = shown, below = true;
            if (!shown) show_terminal(true), tkeys = false;
        }
        if (term) term->lower(below);
        lower_every = below ? 50 : 0;
    }
    void run()
    {
        wants_run = false;
        if (!runner()) { toast(path.empty() ? "There's nothing to run yet" : "Python and shell scripts can be run", I_INFO); return; }
        if (path.empty()) { wants_run = true, save(); return; }
        if ((changed || !vfs::exists(path)) && !save(true)) return;
        if (!runner() || !*runner()) return;
        const bool there = term != nullptr;
        if (there && !running && !waiting && !term->at_prompt() && term->prompts()) { show_terminal(true); toast("Something else is running here", I_TERMINAL); return; }
        if (running) term->type("\x03");   // the one before is stopped first
        show_terminal(true);
        waiting = true, waits_since = os::millis();
    }
    void why()                    // what Python said it was: there, and in plain words
    {
        const auto t = term->trouble();
        if (t.type.empty()) return;
        const bool here = vfs::basename(t.file) == ran && t.line > 0 && t.line <= (int)v.size() && ran == vfs::basename(path);
        trouble = (t.line ? (here ? "Line " : t.file + ", line ") + std::to_string(t.line) + ": " : "") + (t.text.empty() ? t.type : t.text);
        if (!here) return;
        bad_line = t.line - 1, bad_help = t.help;
        cur = {bad_line, (int)(v[(size_t)bad_line].find_last_not_of(' ') + 1)}, sel = marking = false, keep = true;
    }
    void follow()                 // how it's going, looked at in every pass
    {
        if (!term) return;
        const uint32_t now = os::millis();
        if (term->ended()) {      // exit, or Ctrl D
            term.reset(), shown = above = tkeys = running = waiting = false, result = -1, keep = true;
            return;
        }
        if (running && term->at_prompt() && term->prompts() != prompt_no) {
            running = false, result = term->status();
            if (result > 0 && result != 130) why();
            if (tkeys && !waiting) tkeys = false, deaf_until = now + 400, keep = true;   // back to the text; what was typed for the program doesn't end up in it
        }
        if (waiting && !running && term->at_prompt() && runner()) {
            const std::string dir = vfs::dirname(path);
            std::string b = vfs::basename(path);
            if (b[0] == '-') b = "./" + b;
            term->forget_trouble();
            prompt_no = term->prompts(), waiting = false, running = true, ran = vfs::basename(path), result = -1, trouble.clear(), bad_line = -1;
            term->type("\x05\x15" + (term->dir() == dir ? "" : "cd " + util::shell_quote(dir) + " && ") + runner() + " " + util::shell_quote(b) + "\r");   // whatever stood there goes first
        }
        if (waiting && now - waits_since > 5000) waiting = false, toast(running ? ran + " doesn't stop" : "The shell doesn't answer", I_WARNING);
    }
    int period() override { return 530; }
    bool tick() override
    {
        if (!term) return false;
        term->blink = !term->blink;
        return waiting || running || (shown && tkeys && focused());
    }

    // ---------------------------------------------------------------- changing the text
    Pos end_of(Pos a, const std::string &t) { for (char c : t) if (c == '\n') a.l++, a.c = 0; else a.c++; return a; }
    std::string text(Pos a, Pos b)
    {
        std::string s;
        for (int l = a.l; l <= b.l; l++) { const int f = l == a.l ? a.c : 0, t = l == b.l ? b.c : (int)v[(size_t)l].size(); s += v[(size_t)l].substr((size_t)f, (size_t)(t - f)); if (l < b.l) s += '\n'; }
        return s;
    }
    void raw(Pos a, const std::string &gone, const std::string &put)
    {
        const Pos b = end_of(a, gone);
        const std::string tail = v[(size_t)b.l].substr((size_t)b.c);
        v[(size_t)a.l].resize((size_t)a.c);
        v.erase(v.begin() + a.l + 1, v.begin() + b.l + 1);
        size_t i = 0;
        int l = a.l;
        for (;;) {
            const size_t q = put.find('\n', i);
            v[(size_t)l] += put.substr(i, q == std::string::npos ? q : q - i);
            if (q == std::string::npos) break;
            v.insert(v.begin() + ++l, "");
            i = q + 1;
        }
        v[(size_t)l] += tail;
        if (tri.size() > (size_t)a.l + 1) tri.resize((size_t)a.l + 1);
        bad_line = -1;
        if (!running) result = -1;
        if (path.empty() && !lang)   // no name to tell by yet: does it look like Python?
            for (int l = a.l; l < (int)v.size() && l < a.l + 40; l++) {
                const std::string &t = v[(size_t)l];
                auto has = [&](const char *w) { return !t.compare(0, strlen(w), w); };
                if (has("import ") || has("from ") || has("def ") || has("class ") || has("print(") || has("@") || ((has("for ") || has("while ") || has("if ") || has("with ") || has("try")) && t.back() == ':') || (has("#!") && t.find("python") != std::string::npos)) { lang = 3; break; }
            }
        if (!changed) { changed = true; name(); }
        keep = true;
    }
    void change(Pos a, const std::string &gone, const std::string &put)
    {
        if (readonly) { toast("This file can't be changed", I_LOCK); return; }
        redo.clear();
        const bool typing = put.size() == 1 && put != "\n" && gone.empty();
        if (typing && !undo.empty() && undo.back().joined && end_of(undo.back().at, undo.back().put) == a && undo.back().put.size() < 60 && !(put == " " && undo.back().put.back() != ' ')) undo.back().put += put;
        else undo.push_back({a, gone, put, cur, typing});
        if (undo.size() > 400) undo.erase(undo.begin());
        raw(a, gone, put);
        cur = end_of(a, put);
        sel = marking = false;
    }
    void span(Pos *a, Pos *b) { *a = std::min(cur, mark), *b = std::max(cur, mark); }
    void insert(const std::string &t) { if (sel) { Pos a, b; span(&a, &b); change(a, text(a, b), t); } else change(cur, "", t); }
    void step(std::vector<Edit> &from, std::vector<Edit> &to)
    {
        if (from.empty()) return;
        Edit e = from.back();
        from.pop_back();
        if (&from == &undo) raw(e.at, e.put, e.gone), cur = e.cur;
        else raw(e.at, e.gone, e.put), cur = end_of(e.at, e.put);
        to.push_back(e);
        sel = false;
    }
    void copy(bool cut)
    {
        if (!sel) { clip_set(v[(size_t)cur.l] + "\n"); toast("Copied the line", I_COPY); if (cut && !readonly) { const Pos a = {cur.l, 0}; if (cur.l + 1 < (int)v.size()) change(a, v[(size_t)cur.l] + "\n", ""); else change(a, v[(size_t)cur.l], ""); } return; }
        Pos a, b;
        span(&a, &b);
        clip_set(text(a, b));
        if (cut) change(a, text(a, b), "");
        else { toast("Copied", I_COPY); sel = marking = false; }
    }
    void next(bool from_here = false)
    {
        if (find.empty()) return;
        const std::string n = util::lower(find);
        for (int k = 0; k <= (int)v.size(); k++) {
            const int l = (cur.l + k) % (int)v.size();
            const size_t p = util::lower(v[(size_t)l]).find(n, k ? 0 : (size_t)(cur.c + (from_here ? 0 : 0)));
            if (p != std::string::npos) { mark = {l, (int)p}, cur = {l, (int)(p + n.size())}, sel = true, marking = false, keep = true; return; }
        }
        toast("\"" + find + "\" isn't there", I_SEARCH);
    }
    void move(Pos to, bool more = false)
    {
        to.l = std::max(0, std::min((int)v.size() - 1, to.l));
        to.c = std::max(0, std::min((int)v[(size_t)to.l].size(), to.c));
        while (to.c > 0 && to.c < (int)v[(size_t)to.l].size() && ((uint8_t)v[(size_t)to.l][(size_t)to.c] & 0xC0) == 0x80) to.c--;
        if (marking || more) { if (!sel) mark = cur; sel = true; }
        else sel = false;
        cur = to, keep = true;
    }

    // ---------------------------------------------------------------- names, by Tab
    static bool idc(char c) { return isalnum((uint8_t)c) || c == '_' || (uint8_t)c >= 0x80; }
    bool complete()
    {
        const std::string &l = v[(size_t)cur.l];
        int b = cur.c;
        while (b > 0 && idc(l[(size_t)b - 1])) b--;
        const bool dot = b > 0 && l[(size_t)b - 1] == '.';
        if ((b == cur.c && !dot) || (cur.c < (int)l.size() && idc(l[(size_t)cur.c]))) return false;
        const std::string part = l.substr((size_t)b, (size_t)(cur.c - b));
        std::set<std::string> got;
        auto add = [&](const std::string &w) { if (w.size() > part.size() && !w.compare(0, part.size(), part) && (w[0] != '_' || !part.empty())) got.insert(w); };
        auto all = [&](const char *s) { while (*s) { const char *e = s + strcspn(s, " "); add(std::string(s, e)); s = *e ? e + 1 : e; } };
        if (lang == 3) {
            const std::string t = l.substr(0, (size_t)b);
            const size_t w0 = t.find_first_not_of(' ');
            const bool imp = w0 != std::string::npos && (!t.compare(w0, 7, "import ") || (!t.compare(w0, 5, "from ") && t.find(" import ") == std::string::npos));
            std::string of;
            if (dot) { int k = b - 1; while (k > 0 && (idc(t[(size_t)k - 1]) || t[(size_t)k - 1] == '.')) k--; of = t.substr((size_t)k, (size_t)(b - 1 - k)); }
            else if (!imp && w0 != std::string::npos && !t.compare(w0, 5, "from ")) of = t.substr(w0 + 5, t.find(' ', w0 + 5) - w0 - 5);
            const char *known = nullptr;
            for (auto &m : pynames::MODULES) if (of == m.name) known = m.has;
            if (known) all(known);
            else if (dot) all(pynames::METHODS);
            else if (!imp) all(pynames::WORDS), all(pynames::BUILTINS);
            if (imp && !dot) for (auto &m : pynames::MODULES) add(m.name);
            if (known || (imp && !dot)) { offer(got, b); return true; }
        } else if (lang == 1 && !dot) { static std::vector<std::string> bin; if (bin.empty()) vfs::list("/bin", bin); if (l.find_first_not_of(' ') == (size_t)b) for (auto &w : bin) add(w); }
        for (size_t n = std::max(0, cur.l - 3000), e = std::min(v.size(), n + 6000); n < e && got.size() < 200; n++) {   // what's written here already
            const std::string &s = v[n];
            for (size_t i = 0; i < s.size();) {
                if (!idc(s[i])) { i++; continue; }
                size_t k = i;
                while (k < s.size() && idc(s[k])) k++;
                if (k - i > 2 && !isdigit((uint8_t)s[i]) && (!dot || (i && s[i - 1] == '.'))) add(s.substr(i, k - i));
                i = k;
            }
        }
        offer(got, b);
        return true;
    }
    void offer(const std::set<std::string> &got, int from)
    {
        fits.assign(got.begin(), got.end());
        if (fits.size() > 60) fits.resize(60);
        if (fits.empty()) return;
        fit_from = {cur.l, from}, fit_at = -1, keep = true;
        std::string most = fits[0];
        for (auto &w : fits) { size_t k = 0; while (k < most.size() && k < w.size() && most[k] == w[k]) k++; most.resize(k); }
        const std::string has = v[(size_t)cur.l].substr((size_t)from, (size_t)(cur.c - from));
        const auto keep_fits = fits.size() > 1 ? fits : std::vector<std::string>();
        if (most.size() > has.size()) change(cur, "", most.substr(has.size()));
        fits = keep_fits;
    }
    void take(int i)              // the i-th of them, in the place of what's there
    {
        const std::string w = fits[(size_t)i];
        const auto all = fits;
        change(fit_from, text(fit_from, cur), w);
        fits = all, fit_at = i;
    }

    // ---------------------------------------------------------------- events
    bool under() const { return shown && !below; }
    int pane_h() const            // how high the terminal is; in a window too low for both, whoever has the keys is there
    {
        const int room = ui.h - BAR - STRIP;
        if (!under()) return 0;
        if (term && term->pictured()) return room;
        if (room < 80) return tkeys ? room : 0;
        return std::max(32, std::min(room - 32, room * share / 100));
    }
    Rect area() const { return {0, BAR, ui.w, ui.h - BAR - (under() ? STRIP + pane_h() : 0)}; }
    Rect pane() const { return below ? Rect{0, STRIP, LW, LH - STRIP} : Rect{0, ui.h - pane_h(), ui.w, pane_h()}; }   // on Core 1's screen, or in the window
    Rect names() const { const Rect a = area(); return {0, a.b() - 34, ui.w, 34}; }   // what would fit
    Rect edge() const { return {0, pane().y - STRIP, ui.w, STRIP}; }
    int gutter() { return v.size() > 9999 ? 5 : v.size() > 999 ? 4 : 3; }
    Pos at(int x, int y)
    {
        const TermFont &f = mono_font(font);
        const Rect a = area();
        Pos p;
        p.l = std::max(0, std::min((int)v.size() - 1, (int)((y - a.y + top) / (f.h + 2))));
        int col = std::max(0, (x - a.x - gutter() * 5 - 4 + f.w / 2) / f.w) + left;
        p.c = std::min(col, (int)v[(size_t)p.l].size());
        return p;
    }
    bool event(Event &e) override
    {
        ui.typing = true;
        if (e.t == Event::USER) { if (changed) launch("editor", e.s, true); else load(e.s); return true; }
        if (ui.modal() || finding) return false;
        if (e.t == Event::KEY && e.key.mods == M_ALT && (e.key.code == '1' || e.key.code == '2')) {   // the text, the terminal; Alt 2 there puts it away (on Core 1's screen it's in nobody's way, and stays)
            if (e.key.code == '1' || (below && tkeys)) tkeys = false, keep = true;
            else show_terminal(!tkeys);
            return true;
        }
        if (shown) {
            if (e.t == Event::DOWN) {
                finger = below ? TEXT : edge().in(0, -7).has(e.x, e.y) ? EDGE : pane().has(e.x, e.y) ? TERM : TEXT;
                if (finger == TERM) tkeys = true;
                else if (finger == TEXT && area().has(e.x, e.y)) tkeys = false;
                dy = e.y, pulled = false;
            }
            const bool touch = e.t == Event::DOWN || e.t == Event::MOVE || e.t == Event::UP;
            if (touch && finger == EDGE) {
                if (e.t != Event::DOWN && abs(e.y - dy) > 5) pulled = true;
                if (pulled) share = std::max(20, std::min(80, (ui.h - e.y - STRIP / 2) * 100 / std::max(1, ui.h - BAR - STRIP))), keep = true;
                if (e.t == Event::UP) { finger = NOWHERE; if (pulled) cfg::set("editor.terminal", share); else tkeys = !tkeys; pulled = false; }
                return true;
            }
            const bool his = touch ? finger == TERM : tkeys;
            if (e.t == Event::UP) finger = NOWHERE;
            if (his && (touch || e.t == Event::KEY || e.t == Event::PASTE || e.t == Event::COPY || e.t == Event::CUT)) return term->event(e);
        }
        if (e.t == Event::KEY && os::millis() < deaf_until && !e.key.mods) return true;
        if (!fits.empty() && (e.t == Event::DOWN || e.t == Event::KEY)) {
            if (e.t == Event::DOWN && names().has(e.x, e.y)) return false;   // one of them is tapped: view() sees which
            if (e.t == Event::KEY && e.key.code == K_TAB && !e.key.mods) { take((fit_at + 1) % (int)fits.size()); return true; }
            fits.clear();
        }
        if (e.t == Event::DOWN || e.t == Event::KEY) bad_help.clear();
        switch (e.t) {
            case Event::PASTE: insert(e.s); return true;
            case Event::COPY: copy(false); return true;
            case Event::CUT: copy(true); return true;
            case Event::DOWN: if (!area().has(e.x, e.y)) return false; touching = true, dragging = false, dx = e.x, dy = e.y, top0 = top, down_at = os::millis(); return true;
            case Event::MOVE: {
                if (!touching) return false;
                if (marking && dragging) { move(at(e.x, e.y)); return true; }
                if (!dragging && os::millis() - down_at > 420 && abs(e.y - dy) < 8) { cur = at(dx, dy); mark = cur; sel = marking = dragging = true; return true; }
                if (abs(e.y - dy) > 7) dragging = true;
                if (dragging) { top = top0 - (float)(e.y - dy); keep = false; }
                return true;
            }
            case Event::UP: if (!touching) return false; touching = false; if (!dragging) { move(at(e.x, e.y)); if (!marking) sel = false; } else marking = false; return true;
            case Event::KEY: break;
            default: return false;
        }
        const Key &k = e.key;
        const TermFont &f = mono_font(font);
        const int page = std::max(1, area().h / (f.h + 2) - 1);
        std::string &line = v[(size_t)cur.l];
        const bool sh = k.mods & M_SHIFT, ctrl = k.mods & M_CTRL;
        if (k.mods & M_ALT) return false;
        switch (k.code) {
            case K_UP: move({cur.l - 1, cur.c}, sh); return true;
            case K_DOWN: move({cur.l + 1, cur.c}, sh); return true;
            case K_LEFT:
                if (ctrl) { int c = cur.c; while (c > 0 && line[(size_t)c - 1] == ' ') c--; while (c > 0 && line[(size_t)c - 1] != ' ') c--; move({cur.l, c}, sh); }
                else if (cur.c) move({cur.l, cur.c - 1}, sh); else if (cur.l) move({cur.l - 1, 1 << 20}, sh);
                return true;
            case K_RIGHT:
                if (ctrl) { size_t c = (size_t)cur.c; while (c < line.size() && line[c] != ' ') c++; while (c < line.size() && line[c] == ' ') c++; move({cur.l, (int)c}, sh); }
                else if (cur.c < (int)line.size()) { int c = cur.c + 1; while (c < (int)line.size() && ((uint8_t)line[(size_t)c] & 0xC0) == 0x80) c++; move({cur.l, c}, sh); }
                else if (cur.l + 1 < (int)v.size()) move({cur.l + 1, 0}, sh);
                return true;
            case K_HOME: move(ctrl ? Pos{0, 0} : Pos{cur.l, 0}, sh); return true;
            case K_END: move(ctrl ? Pos{1 << 20, 1 << 20} : Pos{cur.l, 1 << 20}, sh); return true;
            case K_PGUP: move({cur.l - page, cur.c}, sh); return true;
            case K_PGDN: move({cur.l + page, cur.c}, sh); return true;
            case K_ESC: sel = marking = false; return true;
            case K_ENTER: { size_t n = 0; while (n < line.size() && (int)n < cur.c && (line[n] == ' ' || line[n] == '\t')) n++; 
                std::string in = line.substr(0, n);
                if (lang == 3) {   // a block begins after a colon
                    std::vector<uint8_t> col;
                    paint(line, col, cur.l);
                    int c = (sel ? std::min(cur, mark).c : cur.c) - 1;
                    while (c >= 0 && (line[(size_t)c] == ' ' || col[(size_t)c] == 1)) c--;
                    if (c >= 0 && line[(size_t)c] == ':' && !col[(size_t)c]) in += "    ";
                }
                insert("\n" + in);
                return true;
            }
            case K_TAB: if (sel || !complete()) insert(lang == 3 ? std::string((size_t)(4 - cur.c % 4), ' ') : "    "); return true;
            case K_BKSP: case K_DEL: {
                if (sel && !(cur == mark)) { Pos a, b; span(&a, &b); change(a, text(a, b), ""); return true; }
                Pos a = cur, b = cur;
                if (k.code == K_BKSP) {
                    if (a.c && lang == 3 && line.find_first_not_of(' ') >= (size_t)a.c) a.c = (a.c - 1) / 4 * 4;   // a step of the indentation
                    else if (a.c) { a.c--; while (a.c > 0 && ((uint8_t)line[(size_t)a.c] & 0xC0) == 0x80) a.c--; } else if (a.l) a = {a.l - 1, (int)v[(size_t)a.l - 1].size()}; else return true;
                } else { if (b.c < (int)line.size()) { b.c++; while (b.c < (int)line.size() && ((uint8_t)line[(size_t)b.c] & 0xC0) == 0x80) b.c++; } else if (b.l + 1 < (int)v.size()) b = {b.l + 1, 0}; else return true; }
                change(a, text(a, b), "");
                return true;
            }
            default: break;
        }
        if (k.mods == M_CTRL) switch (k.code) {
            case 's': save(); return true;
            case 'r': run(); return true;
            case 'z': step(undo, redo); return true;
            case 'y': step(redo, undo); return true;
            case 'c': copy(false); return true;
            case 'x': copy(true); return true;
            case 'v': insert(clip_get()); return true;
            case 'a': mark = {0, 0}, cur = {(int)v.size() - 1, (int)v.back().size()}, sel = true; return true;
            case ' ': marking = !marking; if (marking) mark = cur, sel = true; return true;
            case 'f': finding = true; ui.focus("find"); return true;
            case 'g': next(); return true;
            case 'l': ui.prompt("line", "Go to line", "", "Go"); return true;
            case 'o': ui.prompt("open", "Open", path.empty() ? os::self()->getenv("HOME") + "/" : path, "Open"); return true;
            case '=': case '-': font = std::max(0, std::min(4, font + (k.code == '=' ? 1 : -1))); cfg::set("editor.font", font); keep = true; return true;
            default: return false;
        }
        if (k.ch) { insert(std::string(1, k.ch)); return true; }
        return false;
    }

    // ---------------------------------------------------------------- drawing
    static bool word_in(const char *all, const char *w, size_t n)
    {
        for (const char *s = all; *s;) { const char *e = s + strcspn(s, " "); if ((size_t)(e - s) == n && !memcmp(s, w, n)) return true; s = *e ? e + 1 : e; }
        return false;
    }
    uint8_t python(const std::string &s, std::vector<uint8_t> *col, uint8_t q)   // q: the triple quote it begins in; gives the one it ends in
    {
        auto put = [&](size_t a, size_t b, uint8_t c) { if (col) std::fill(col->begin() + (long)a, col->begin() + (long)std::min(b, s.size()), c); };
        const size_t n = s.size();
        size_t i = 0;
        while (i < n) {
            if (q) {
                size_t e = i;
                while (e < n && !(s[e] == (char)q && e + 2 < n && s[e + 1] == (char)q && s[e + 2] == (char)q)) e += s[e] == '\\' ? 2 : 1;
                if (e >= n) { put(i, n, 2); return q; }
                put(i, e + 3, 2), i = e + 3, q = 0;
                continue;
            }
            const char c = s[i];
            size_t e = i + 1;
            if (c == '#') { put(i, n, 1); break; }
            if (c == '"' || c == '\'') {
                if (i + 2 < n && s[i + 1] == c && s[i + 2] == c) { put(i, i + 3, 2), i += 3, q = (uint8_t)c; continue; }
                while (e < n && s[e] != c) e += s[e] == '\\' ? 2 : 1;
                put(i, e + 1, 2), i = e + 1;
            } else if (isdigit((uint8_t)c)) {
                while (e < n && (idc(s[e]) || s[e] == '.')) e++;
                put(i, e, 3), i = e;
            } else if (idc(c)) {
                while (e < n && idc(s[e])) e++;
                if (e < n && (s[e] == '"' || s[e] == '\'') && e - i < 3 && strspn(s.c_str() + i, "fFbBrRuU") >= e - i) put(i, e, 2);
                else if (col) {
                    if (word_in(pynames::WORDS, s.data() + i, e - i)) put(i, e, 4);
                    else if ((e < n && s[e] == '(') || (word_in(pynames::BUILTINS, s.data() + i, e - i) && !(i && s[i - 1] == '.'))) put(i, e, 5);
                }
                i = e;
            } else {
                if (c == '@' && s.find_first_not_of(' ') == i) { while (e < n && (idc(s[e]) || s[e] == '.')) e++; put(i, e, 5); }
                i = e;
            }
        }
        return 0;
    }
    void paint(const std::string &s, std::vector<uint8_t> &col, int l)   // 0 text, 1 comment, 2 string, 3 number, 4 word, 5 a function
    {
        col.assign(s.size(), 0);
        if (!lang) return;
        if (lang == 3) {
            if (tri.empty()) tri.push_back(0);
            while ((int)tri.size() <= l) tri.push_back(python(v[tri.size() - 1], nullptr, tri.back()));
            python(s, &col, tri[(size_t)l]);
            return;
        }
        static const char *const W[] = {"if", "then", "else", "elif", "fi", "for", "while", "do", "done", "case", "esac", "in", "function", "return", "def", "class", "import", "from", "int", "void", "char", "const", "static", "struct", "echo", "export", "true", "false", "null", "local"};
        char q = 0;
        for (size_t i = 0; i < s.size(); i++) {
            const char c = s[i];
            if (q) { col[i] = 2; if (c == '\\' && i + 1 < s.size()) col[++i] = 2; else if (c == q) q = 0; continue; }
            if (c == '"' || c == '\'') { q = c, col[i] = 2; continue; }
            if ((lang == 1 && c == '#' && (!i || s[i - 1] == ' ' || s[i - 1] == '\t')) || (lang == 2 && c == '/' && i + 1 < s.size() && s[i + 1] == '/')) { for (; i < s.size(); i++) col[i] = 1; break; }
            if ((isalpha((uint8_t)c) || c == '_') && (!i || !(isalnum((uint8_t)s[i - 1]) || s[i - 1] == '_'))) {
                size_t e = i;
                while (e < s.size() && (isalnum((uint8_t)s[e]) || s[e] == '_')) e++;
                for (auto w : W) if (e - i == strlen(w) && !s.compare(i, e - i, w)) for (size_t k = i; k < e; k++) col[k] = 4;
                i = e - 1;
            } else if (isdigit((uint8_t)c) && (!i || !isalnum((uint8_t)s[i - 1]))) while (i < s.size() && (isalnum((uint8_t)s[i]) || s[i] == '.')) { col[i] = 3; if (i + 1 >= s.size() || !(isalnum((uint8_t)s[i + 1]) || s[i + 1] == '.')) break; i++; }
        }
    }

    void name_bar()               // after the text, which would be drawn over it
    {
        if (fits.empty() || ui.modal() || finding) return;
        Rect r = names();
        if (ui.drawing) ui.g.fill(r, th.panel), ui.g.hline(0, r.y, r.w, th.line);
        r = r.in(3, 3);
        const int first = fit_at < 0 ? 0 : fit_at;
        for (int k = 0; k < (int)fits.size(); k++) {
            const int i = (first + k) % (int)fits.size(), w = text_w(fits[(size_t)i], F12) + 16;
            if (w > r.w && k) break;
            if (ui.button(r.left(std::min(w, r.w)), fits[(size_t)i].c_str(), I_NONE, i == fit_at)) { const int n = i; take(n), fits.clear(); break; }
        }
    }

    void view() override
    {
        ui.typing = true;
        follow();
        if (tkeys || finding) fits.clear();
        terminal = shown && tkeys && !finding && !ui.modal();
        if (!ui.modal() && !finding) ui.keys = false;   // the text has the keys, not the buttons
        Rect bar = {0, 0, ui.w, 30};
        if (ui.drawing) { ui.g.fill(bar, th.panel); ui.g.hline(0, 29, ui.w, th.line); }
        if (finding) {
            if (ui.icon_button(bar.right(32), I_CLOSE, "nofind") || ui.key(K_ESC)) { finding = false; return; }
            if (ui.icon_button(bar.right(32), I_DOWN, "nextfind")) next();
            ui.field(bar.in(4, 3), "find", &find, "Find", false, true);
            if (ui.submitted) next();
        } else {
            const int iw = ui.w < 240 ? 31 : 38;
            const bool go = runner() != nullptr;
            if (ui.icon_button(bar.left(iw), I_SAVE, "save", changed)) save();
            if (ui.w >= 300) {    // in half a screen Ctrl Z and Y do
                if (ui.icon_button(bar.left(iw), I_LEFT, "undo", false, !undo.empty())) step(undo, redo);
                if (ui.icon_button(bar.left(iw), I_RIGHT, "redo", false, !redo.empty())) step(redo, undo);
            }
            if (ui.icon_button(bar.left(iw), I_SEARCH, "search")) finding = true, tkeys = false;
            if (ui.icon_button(bar.right(iw), I_MORE, "more")) ui.open_menu("more", "", {"Open", "Save as", "New window", "Go to line", "Choose everything", "Bigger text", "Smaller text"}, {I_FILES, I_SAVE, I_PLUS, I_TEXT, I_COPY, I_PLUS, I_MINUS});
            if (ui.icon_button(bar.right(iw), I_TERMINAL, "terminal", shown)) show_terminal(!shown);
            if (ui.icon_button(bar.right(iw), running ? I_STOP : I_PLAY, "run", running, running || go)) { if (running) term->type("\x03"); else run(); }
            if (ui.drawing && bar.w > 30) ui.g.text_in(bar.in(3, 0), marking ? "Choosing" : std::to_string(cur.l + 1) + ":" + std::to_string(cur.c + 1), F10, marking ? th.accent : th.faint, CENTER);
        }
        int i;
        std::string t;
        if (ui.picked("close", &i)) { if (i == 0) { if (save()) quit(); } else if (i == 1) quit(); else closing = false; }
        if (ui.entered("saveas", &t) && !t.empty()) {
            into = vfs::abspath(t);
            if (vfs::exists(into) && into != path) ui.ask("over", "Replace \"" + vfs::basename(into) + "\"?", "A file with that name is there already.", "Replace", true);
            else saved_as();
        }
        if (ui.agreed("over")) saved_as();
        if (ui.entered("line", &t)) move({atoi(t.c_str()) - 1, 0});
        if (ui.entered("open", &t)) { if (changed) launch("editor", t, true); else load(t); }
        if (ui.picked("more", &i)) switch (i) {
            case 0: ui.prompt("open", "Open", path.empty() ? os::self()->getenv("HOME") + "/" : path, "Open"); break;
            case 1: ui.prompt("saveas", "Save as", path.empty() ? "notes.txt" : path, "Save"); break;
            case 2: launch("editor", "", true); break;
            case 3: ui.prompt("line", "Go to line", "", "Go"); break;
            case 4: mark = {0, 0}, cur = {(int)v.size() - 1, (int)v.back().size()}, sel = true; break;
            default: font = std::max(0, std::min(4, font + (i == 5 ? 1 : -1))); cfg::set("editor.font", font); keep = true;
        }
        if (!ui.modal()) closing = wants_run = false;   // left with Del: writing goes on
        if (!ui.drawing) { name_bar(); return; }

        const TermFont &f = mono_font(font);
        const Rect a = area();
        const int lh = f.h + 2, gw = gutter() * 5 + 4, cols = (a.w - gw - 4) / f.w;
        if (keep) {
            if (cur.l * lh < top) top = (float)(cur.l * lh);
            const int seen = std::max(lh, a.h - (fits.empty() ? 0 : 34));   // not behind the names
            if ((cur.l + 1) * lh > top + seen) top = (float)((cur.l + 1) * lh - seen);
            if (cur.c < left + 2) left = std::max(0, cur.c - cols / 3);
            if (cur.c > left + cols - 1) left = cur.c - cols + std::min(10, cols / 2);
        }
        top = std::max(0.0f, std::min(top, (float)std::max(0, (int)v.size() * lh - a.h + lh)));
        ui.g.clip = a.meet(ui.body());
        const Color bg = th.dark ? hex(0x0F1424) : hex(0xFAFBFF);
        ui.g.fill(a, bg);
        Pos s0, s1;
        span(&s0, &s1);
        const Color cc[] = {th.text, th.faint, th.good, th.warn, th.accent, hex(th.dark ? 0xC08BF5 : 0x8038C0)};
        std::vector<uint8_t> col;
        for (int l = (int)top / lh; l < (int)v.size(); l++) {
            const int y = a.y + l * lh - (int)top;
            if (y >= a.b()) break;
            if (l == bad_line) ui.g.fill({a.x, y, a.w, lh}, mix(bg, th.bad, 7));
            else if (l == cur.l) ui.g.fill({a.x, y, a.w, lh}, mix(bg, th.text, 2));
            const std::string no = std::to_string(l + 1);
            ui.g.mono(a.x + gw - 5 - (int)no.size() * 4, y + (lh - 6) / 2, no, mono_font(0), l == bad_line ? th.bad : th.faint);
            const std::string &s = v[(size_t)l];
            paint(s, col, l);
            const int x0 = a.x + gw;
            if (sel && l >= s0.l && l <= s1.l) {
                const int c0 = l == s0.l ? s0.c : 0, c1 = l == s1.l ? s1.c : (int)s.size() + 1;
                ui.g.fill(Rect{x0 + (c0 - left) * f.w, y, (c1 - c0) * f.w, lh}.meet({x0, y, a.w, lh}), mix(bg, th.accent, 12));
            }
            for (size_t c = (size_t)left; c < s.size() && (int)c < left + cols + 1;) {   // a run of one colour
                size_t e = c;
                while (e < s.size() && (int)e < left + cols + 1 && col[e] == col[c]) e++;
                ui.g.mono(x0 + ((int)c - left) * f.w, y + 1, s.data() + c, (int)(e - c), f, cc[col[c]]);
                c = e;
            }
            if (l == cur.l && !finding) ui.g.fill({x0 + (cur.c - left) * f.w - 1, y, 2, lh}, tkeys ? th.faint : th.accent);
        }
        ui.scrollbar(a, top, (int)v.size() * lh);
        if (bad_line >= 0 && !bad_help.empty()) {   // under the line, or above it if there's no room
            const int w = a.w - gw - 12, h = ui.g.wrap({0, 0, w - 16, 60}, bad_help, F10, th.text, false) + 10, y = a.y + (bad_line + 1) * lh - (int)top + 2;
            const Rect n = {a.x + gw, y + h <= a.b() ? y : y - lh - h - 4, w, h};
            if (n.y >= a.y - 4) ui.g.round(n, RAD, th.card), ui.g.fill({n.x, n.y + 5, 2, n.h - 10}, th.bad), ui.g.wrap(n.in(8, 5), bad_help, F10, th.text);
        }
        ui.g.clip = ui.body();
        name_bar();
        if (!under()) return;
        // the edge: a handle to pull, and how the last run went
        const Rect g = edge();
        ui.g.fill(g, finger == EDGE ? th.press : th.panel), ui.g.hline(0, g.y, g.w, th.line), ui.g.hline(0, g.b() - 1, g.w, th.line);
        ui.g.round({g.cx() - 14, g.cy() - 1, 28, 3}, 1, finger == EDGE ? th.accent : th.faint);
        how(ui.g, {8, g.y, g.cx() - 28, g.h});
        if (g.w >= 240) ui.g.text_in({g.cx() + 20, g.y, g.w - g.cx() - 28, g.h}, tkeys ? "Alt 1: the text" : "Alt 2: type here", F10, th.faint, RIGHT);
        if (pane_h()) term->draw(ui.g, pane(), writes(), !pulled);
    }
    bool writes() const { return tkeys && focused() && !finding && !ui.modal(); }   // the keys go to the terminal
    void how(Gfx &g, Rect r)      // the last run went, or goes
    {
        const bool bad = !running && result > 0;
        const std::string s = running ? "Running " + ran : result < 0 ? "Terminal" : bad && result != 130 && !trouble.empty() ? trouble : ran + (result == 130 ? ": stopped" : bad ? ": an error" : ": done");
        g.text_in(r, s, F10, bad && result != 130 ? th.bad : tkeys ? th.accent : th.dim);
    }
    bool lower(Gfx &g) override   // Core 1's screen: the terminal, if that's its place
    {
        if (!below || !shown || !term) return false;
        g.fill({0, 0, LW, STRIP}, th.panel), g.hline(0, STRIP - 1, LW, th.line);
        how(g, {6, 0, 142, STRIP - 1});
        g.text_in({150, 0, LW - 156, STRIP - 1}, tkeys ? "Alt 1: the text" : "Alt 2: type here", F10, th.faint, RIGHT);
        term->draw(g, pane(), writes());
        return true;
    }

    std::vector<Hint> hints() override
    {
        if (shown && tkeys) return {{"Alt 1", "The text"}, {"Alt 2", "Hide this"}, {"Ctrl C", "Stop it"}, {"Fn arrows", "Move, history"}, {"Fn [ ]", "Scroll"}, {"Opt V", "Paste"}, {"Ctrl - =", "Text size"}};
        return {{"Ctrl R", "Run it"}, {"Alt 2", "Terminal"}, {"Tab", "Complete"}, {"Ctrl S", "Save"}, {"Ctrl Z  Y", "Undo"}, {"Ctrl C X V", "Copy"}, {"Ctrl space", "Select"}, {"Ctrl F  G", "Find"},
                {"Fn arrows", "Move"}, {"Fn [  ]", "Page"}};
    }
};
}  // namespace
TANDEM_APP(editor, "Editor", I_EDITOR, 0xFFB02E, Editor, 16, 3, true, "Write and change text files, and run scripts")
