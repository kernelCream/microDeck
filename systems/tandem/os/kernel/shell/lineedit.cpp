// readline-style line editing for the interactive shell: emacs keys, history, incremental search,
// tab completion, multi-line wrapping.
#include "shell.h"
#include "../vfs.h"
#include "../util.h"
#include "../users.h"
#include <string.h>
#include <algorithm>

namespace sh {


static int vis_width(const std::string &s)
{
    // width of a prompt: skip \x01..\x02 regions and escape sequences
    std::string v;
    bool hide = false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '\x01') { hide = true; continue; }
        if (c == '\x02') { hide = false; continue; }
        if (hide) continue;
        if (c == '\033') {
            // skip CSI ... final
            if (i + 1 < s.size() && s[i + 1] == '[') {
                i += 2;
                while (i < s.size() && !(s[i] >= 0x40 && s[i] <= 0x7e)) i++;
            }
            continue;
        }
        if (c == '\r') { v.clear(); continue; }
        if (c == '\n') { v.clear(); continue; }
        v += c;
    }
    return util::utf8_width(v);
}

static std::string strip_markers(const std::string &s)
{
    std::string o;
    for (char c : s)
        if (c != '\x01' && c != '\x02') o += c;
    return o;
}

static void put(const std::string &s) { os::write(1, s.data(), s.size()); }

namespace {
struct Edit {
    Shell &sh;
    std::string prompt, buf;
    size_t cur = 0;
    int pw = 0;           // prompt width (last line)
    int cols = 80;
    int row = 0;          // cursor row relative to the prompt's first row
    size_t hist_i;
    std::string saved;    // the line being edited before browsing history
    bool last_tab = false;

    Edit(Shell &s, const std::string &p) : sh(s), prompt(p)
    {
        pw = vis_width(p);
        int r;
        os::tty_winsize(&r, &cols);
        if (cols < 10) cols = 80;
        hist_i = sh.history.size();
    }

    int width_to(size_t n) const { return util::utf8_width(buf.substr(0, n)); }

    void refresh()
    {
        std::string o;
        if (row > 0) o += "\033[" + std::to_string(row) + "A";
        o += "\r";
        o += strip_markers(prompt);
        o += buf;
        int end = pw + width_to(buf.size());
        int endrow = end / cols;
        if (end > 0 && end % cols == 0) o += " \r";   // on to the next row, which a full one only does with one more character; before J, which undoes that
        o += "\033[J";
        int pos = pw + width_to(cur);
        int crow = pos / cols, ccol = pos % cols;
        if (endrow > crow) o += "\033[" + std::to_string(endrow - crow) + "A";
        o += "\r";
        if (ccol) o += "\033[" + std::to_string(ccol) + "C";
        row = crow;
        put(o);
    }

    // after the line is accepted: move below it
    void finish()
    {
        int end = pw + width_to(buf.size());
        int endrow = end / cols;
        std::string o;
        if (endrow > row) o += "\033[" + std::to_string(endrow - row) + "B";
        o += "\r\n";
        put(o);
    }

    void insert(const std::string &s)
    {
        buf.insert(cur, s);
        cur += s.size();
        int end = pw + width_to(buf.size());
        if (cur == buf.size() && end % cols != 0 && s.find('\033') == std::string::npos) {
            // fast path: typing at the end of the line
            put(s);
            row = end / cols;
        } else refresh();
    }

    size_t prev_char(size_t p) const
    {
        if (p == 0) return 0;
        p--;
        while (p > 0 && ((unsigned char)buf[p] & 0xC0) == 0x80) p--;
        return p;
    }
    size_t next_char(size_t p) const
    {
        if (p >= buf.size()) return buf.size();
        p++;
        while (p < buf.size() && ((unsigned char)buf[p] & 0xC0) == 0x80) p++;
        return p;
    }
    static bool wordch(char c) { return isalnum((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80; }
    size_t word_left(size_t p) const
    {
        while (p > 0 && !wordch(buf[p - 1])) p--;
        while (p > 0 && wordch(buf[p - 1])) p--;
        return p;
    }
    size_t word_right(size_t p) const
    {
        while (p < buf.size() && !wordch(buf[p])) p++;
        while (p < buf.size() && wordch(buf[p])) p++;
        return p;
    }

    void set_line(const std::string &s)
    {
        buf = s;
        cur = buf.size();
        refresh();
    }

    void history_move(int d)
    {
        if (sh.history.empty()) return;
        if (hist_i == sh.history.size()) saved = buf;
        if (d < 0 && hist_i > 0) hist_i--;
        else if (d > 0 && hist_i < sh.history.size()) hist_i++;
        else return;
        set_line(hist_i == sh.history.size() ? saved : sh.history[hist_i]);
    }

    void complete()
    {
        size_t ws;
        std::vector<std::string> c = sh.complete(buf, cur, &ws);
        if (c.empty()) { put("\a"); last_tab = false; return; }
        std::string word = buf.substr(ws, cur - ws);
        // longest common prefix
        std::string pre = c[0];
        for (auto &x : c) {
            size_t k = 0;
            while (k < pre.size() && k < x.size() && pre[k] == x[k]) k++;
            pre.resize(k);
        }
        if (c.size() == 1) {
            std::string ins = c[0];
            buf.replace(ws, cur - ws, ins);
            cur = ws + ins.size();
            if (ins.empty() || (ins.back() != '/' && ins.back() != '=')) { buf.insert(cur, " "); cur++; }
            refresh();
            last_tab = false;
            return;
        }
        if (pre.size() > word.size()) {
            buf.replace(ws, cur - ws, pre);
            cur = ws + pre.size();
            refresh();
            last_tab = false;
            return;
        }
        if (!last_tab) { put("\a"); last_tab = true; return; }
        // second tab: list them
        finish();
        std::vector<std::string> shown;
        for (auto &x : c) {
            std::string s = x;
            if (s.size() > 1 && s.back() == '/') s.pop_back();
            size_t sl = s.rfind('/');
            std::string d = sl == std::string::npos ? x : x.substr(sl + 1);
            shown.push_back(d);
        }
        if (shown.size() > 100) {
            os::printf("Display all %d possibilities? (y or n)", (int)shown.size());
            os::flush();
            char ch = 0;
            os::read(0, &ch, 1);
            os::printf("\n");
            if (ch != 'y' && ch != 'Y') { row = 0; refresh(); return; }
        }
        size_t w = 0;
        for (auto &s : shown) w = std::max(w, (size_t)util::utf8_width(s));
        w += 2;
        int per = std::max(1, cols / (int)w);
        int rows = ((int)shown.size() + per - 1) / per;
        std::string o;
        for (int r = 0; r < rows; r++) {
            for (int k = 0; k < per; k++) {
                size_t idx = (size_t)(k * rows + r);
                if (idx >= shown.size()) break;
                o += shown[idx];
                if (k + 1 < per) o += std::string(w - util::utf8_width(shown[idx]), ' ');
            }
            o += "\n";
        }
        os::out(o);
        os::flush();
        row = 0;
        refresh();
    }

    // ^R
    bool search(int *key_out)
    {
        std::string q;
        size_t idx = sh.history.size();
        std::string match;
        auto show = [&]() {
            std::string o;
            if (row > 0) o += "\033[" + std::to_string(row) + "A";
            o += "\r(reverse-i-search)`" + q + "': " + match + "\033[J";
            row = 0;
            put(o);
        };
        show();
        for (;;) {
            unsigned char c;
            if (os::read(0, &c, 1) <= 0) return false;
            if (c == 0x12) {   // ^R again: older match
                for (size_t k = idx; k-- > 0;)
                    if (!q.empty() && sh.history[k].find(q) != std::string::npos) { idx = k; match = sh.history[k]; break; }
                show();
                continue;
            }
            if (c == 0x7f || c == 8) {
                if (!q.empty()) q.pop_back();
            } else if (c == 7 || c == 3) {   // ^G / ^C: cancel
                match.clear();
                buf.clear();
                cur = 0;
                row = 0;
                put("\r\033[J");
                refresh();
                return true;
            } else if (c >= 32 && c != 127) {
                q += (char)c;
            } else {
                buf = match;
                cur = buf.size();
                put("\r\033[J");
                row = 0;
                refresh();
                *key_out = c;
                return true;
            }
            match.clear();
            for (size_t k = sh.history.size(); k-- > 0;)
                if (!q.empty() && sh.history[k].find(q) != std::string::npos) { idx = k; match = sh.history[k]; break; }
            show();
        }
    }
};
}  // namespace

// What the user wants: 0 accepted, 1 EOF, 2 interrupted
static int edit_line(Shell &sh, const std::string &prompt, std::string *out)
{
    Edit e(sh, prompt);
    os::Termios saved = os::tty_getattr();
    os::Termios raw = saved;
    raw.icanon = false;
    raw.echo = false;
    raw.isig = false;
    raw.icrnl = true;
    os::tty_setattr(raw);
    put(strip_markers(prompt));
    int result = 0;
    int pending = -1;
    std::string utf;
    for (;;) {
        unsigned char c;
        if (pending >= 0) { c = (unsigned char)pending; pending = -1; }
        else {
            long k = os::read(0, &c, 1);
            if (k <= 0) {
                if (k == -EINTR) { os::check(); if (os::fatal_pending()) { result = 1; break; } continue; }
                result = 1;
                break;
            }
        }
        if (c != '\t') e.last_tab = false;
        if (c >= 0x80) {
            // collect a UTF-8 sequence
            utf += (char)c;
            int need = (utf[0] & 0xE0) == 0xC0 ? 2 : (utf[0] & 0xF0) == 0xE0 ? 3 : 4;
            if ((int)utf.size() >= need) { e.insert(utf); utf.clear(); }
            continue;
        }
        utf.clear();
        switch (c) {
            case '\n': case '\r': e.cur = e.buf.size(); e.refresh(); e.finish(); *out = e.buf; os::tty_setattr(saved); return 0;
            case 1: e.cur = 0; e.refresh(); break;                      // ^A
            case 5: e.cur = e.buf.size(); e.refresh(); break;           // ^E
            case 2: e.cur = e.prev_char(e.cur); e.refresh(); break;     // ^B
            case 6: e.cur = e.next_char(e.cur); e.refresh(); break;     // ^F
            case 3:                                                     // ^C
                e.cur = e.buf.size();
                e.refresh();
                put("^C");
                e.finish();
                os::tty_setattr(saved);
                return 2;
            case 4:                                                     // ^D
                if (e.buf.empty()) { os::tty_setattr(saved); return 1; }
                if (e.cur < e.buf.size()) { e.buf.erase(e.cur, e.next_char(e.cur) - e.cur); e.refresh(); }
                break;
            case 8: case 127:                                           // backspace
                if (e.cur > 0) {
                    size_t p = e.prev_char(e.cur);
                    e.buf.erase(p, e.cur - p);
                    e.cur = p;
                    e.refresh();
                }
                break;
            case 11:                                                    // ^K
                sh.editor->kill = e.buf.substr(e.cur);
                e.buf.erase(e.cur);
                e.refresh();
                break;
            case 21:                                                    // ^U
                sh.editor->kill = e.buf.substr(0, e.cur);
                e.buf.erase(0, e.cur);
                e.cur = 0;
                e.refresh();
                break;
            case 23: {                                                  // ^W
                size_t p = e.cur;
                while (p > 0 && e.buf[p - 1] == ' ') p--;
                while (p > 0 && e.buf[p - 1] != ' ') p--;
                sh.editor->kill = e.buf.substr(p, e.cur - p);
                e.buf.erase(p, e.cur - p);
                e.cur = p;
                e.refresh();
                break;
            }
            case 25: e.insert(sh.editor->kill); break;                  // ^Y
            case 20:                                                    // ^T
                if (e.cur > 0 && e.buf.size() >= 2) {
                    size_t p = e.cur == e.buf.size() ? e.cur - 1 : e.cur;
                    std::swap(e.buf[p - 1], e.buf[p]);
                    e.cur = p + 1;
                    e.refresh();
                }
                break;
            case 12: put("\033[H\033[2J"); e.row = 0; e.refresh(); break;   // ^L
            case 16: e.history_move(-1); break;                         // ^P
            case 14: e.history_move(1); break;                          // ^N
            case 18: {                                                  // ^R
                int k = -1;
                if (!e.search(&k)) { os::tty_setattr(saved); return 1; }
                if (k >= 0) pending = k;
                break;
            }
            case '\t': e.complete(); break;
            case 27: {
                unsigned char d;
                if (os::read(0, &d, 1) <= 0) break;
                if (d == '[' || d == 'O') {
                    std::string seq;
                    unsigned char x;
                    while (os::read(0, &x, 1) == 1) {
                        seq += (char)x;
                        if (x >= 0x40 && x <= 0x7e) break;
                    }
                    if (seq == "A") e.history_move(-1);
                    else if (seq == "B") e.history_move(1);
                    else if (seq == "C") { e.cur = e.next_char(e.cur); e.refresh(); }
                    else if (seq == "D") { e.cur = e.prev_char(e.cur); e.refresh(); }
                    else if (seq == "H" || seq == "1~" || seq == "7~") { e.cur = 0; e.refresh(); }
                    else if (seq == "F" || seq == "4~" || seq == "8~") { e.cur = e.buf.size(); e.refresh(); }
                    else if (seq == "3~") { if (e.cur < e.buf.size()) { e.buf.erase(e.cur, e.next_char(e.cur) - e.cur); e.refresh(); } }
                    else if (seq == "1;5C" || seq == "1;3C") { e.cur = e.word_right(e.cur); e.refresh(); }
                    else if (seq == "1;5D" || seq == "1;3D") { e.cur = e.word_left(e.cur); e.refresh(); }
                    else if (seq == "200~") {}   // bracketed paste start/end: ignore the markers
                    else if (seq == "201~") {}
                } else if (d == 'b') { e.cur = e.word_left(e.cur); e.refresh(); }
                else if (d == 'f') { e.cur = e.word_right(e.cur); e.refresh(); }
                else if (d == 'd') { size_t p = e.word_right(e.cur); sh.editor->kill = e.buf.substr(e.cur, p - e.cur); e.buf.erase(e.cur, p - e.cur); e.refresh(); }
                else if (d == 127 || d == 8) { size_t p = e.word_left(e.cur); sh.editor->kill = e.buf.substr(p, e.cur - p); e.buf.erase(p, e.cur - p); e.cur = p; e.refresh(); }
                else if (d == '.' || d == '_') {
                    if (!sh.history.empty()) {
                        auto w = util::split_ws(sh.history.back());
                        if (!w.empty()) e.insert(w.back());
                    }
                } else if (d == 'u' || d == 'l' || d == 'c') {
                    size_t p = e.word_right(e.cur);
                    for (size_t k = e.cur; k < p; k++) {
                        if (d == 'u') e.buf[k] = (char)toupper((unsigned char)e.buf[k]);
                        else if (d == 'l') e.buf[k] = (char)tolower((unsigned char)e.buf[k]);
                        else if (k == e.cur || !Edit::wordch(e.buf[k - 1])) e.buf[k] = (char)toupper((unsigned char)e.buf[k]);
                    }
                    e.cur = p;
                    e.refresh();
                } else if (d == '<') { if (!sh.history.empty()) { e.hist_i = 0; e.set_line(sh.history[0]); } }
                else if (d == '>') { e.hist_i = sh.history.size(); e.set_line(e.saved); }
                break;
            }
            default:
                if (c >= 32) e.insert(std::string(1, (char)c));
        }
    }
    os::tty_setattr(saved);
    return result;
}

bool Shell::read_line(const std::string &ps, std::string *line)
{
    if (!editor) editor = std::make_shared<LineEditor>();
    if (os::isatty(0) && interactive_) {
        int r = edit_line(*this, ps, line);
        if (r == 2) { *line = "\x03"; return true; }
        return r == 0;
    }
    if (interactive_) { os::eprintf("%s", strip_markers(ps).c_str()); }
    if (!editor->rd) editor->rd = std::make_shared<os::Reader>(0);
    return editor->rd->getline(*line);
}

// ---------------------------------------------------------------- history
void Shell::add_history(const std::string &line)
{
    std::string l = line;
    while (!l.empty() && (l.back() == '\n' || l.back() == ' ')) l.pop_back();
    if (l.empty()) return;
    std::string hc = get("HISTCONTROL");
    bool ignspace = hc.find("ignorespace") != std::string::npos || hc.find("ignoreboth") != std::string::npos;
    bool igndups = hc.find("ignoredups") != std::string::npos || hc.find("ignoreboth") != std::string::npos;
    if (ignspace && l[0] == ' ') return;
    if (igndups && !history.empty() && history.back() == l) return;
    history.push_back(l);
    long long max = 1000;
    util::to_long(get("HISTSIZE"), &max);
    if (max < 0) max = 1000;
    while ((long long)history.size() > max) { history.erase(history.begin()); hist_base++; }
    // append to the history file right away (a power cut must not lose it)
    if (!histfile.empty()) vfs::write_file(histfile, l + "\n", true, 0600);
}

void Shell::load_history()
{
    histfile = isset("HISTFILE") ? get("HISTFILE") : get("HOME") + "/.bash_history";
    std::string d;
    if (vfs::read_file(histfile, &d)) return;
    history.clear();
    for (auto &l : util::split(d, '\n'))
        if (!l.empty()) history.push_back(l);
    long long max = 2000;
    util::to_long(get("HISTFILESIZE"), &max);
    if ((long long)history.size() > max) {
        history.erase(history.begin(), history.end() - max);
        save_history();
    }
}

void Shell::save_history()
{
    if (histfile.empty()) return;
    std::string d;
    for (auto &l : history) d += l + "\n";
    vfs::write_file(histfile, d, false, 0600);
}

bool Shell::history_expand(std::string &line)
{
    if (line.find('!') == std::string::npos && (line.empty() || line[0] != '^')) return true;
    std::string out;
    bool changed = false;
    if (line[0] == '^') {
        size_t a = line.find('^', 1);
        if (a == std::string::npos || history.empty()) { os::eprintf("%s: :s%s: substitution failed\n", arg0.c_str(), line.c_str()); return false; }
        size_t b = line.find('^', a + 1);
        std::string from = line.substr(1, a - 1), to = line.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
        std::string last = history.back();
        size_t p = last.find(from);
        if (p == std::string::npos) { os::eprintf("%s: :s^%s^%s: substitution failed\n", arg0.c_str(), from.c_str(), to.c_str()); return false; }
        line = last.replace(p, from.size(), to);
        os::printf("%s\n", line.c_str());
        return true;
    }
    bool sq = false;
    for (size_t i = 0; i < line.size(); i++) {
        char c = line[i];
        if (c == '\'' ) sq = !sq;
        if (c == '\\' && i + 1 < line.size()) { out += c; out += line[++i]; continue; }
        if (c != '!' || sq || i + 1 >= line.size() || line[i + 1] == ' ' || line[i + 1] == '=' || line[i + 1] == '(' || line[i + 1] == '\t') { out += c; continue; }
        char d = line[i + 1];
        std::string ev;
        size_t j = i + 2;
        if (d == '!') ev = history.empty() ? "" : history.back();
        else if (d == '$' || d == '^' || d == '*') {
            if (history.empty()) { os::eprintf("%s: !%c: event not found\n", arg0.c_str(), d); return false; }
            auto w = util::split_ws(history.back());
            if (d == '$') ev = w.empty() ? "" : w.back();
            else if (d == '^') ev = w.size() > 1 ? w[1] : "";
            else { w.erase(w.begin()); ev = util::join(w, " "); }
            j = i + 2;
            out += ev;
            changed = true;
            i = j - 1;
            continue;
        } else if (isdigit((unsigned char)d) || d == '-') {
            size_t k = i + 1;
            if (line[k] == '-') k++;
            while (k < line.size() && isdigit((unsigned char)line[k])) k++;
            long long n = atoll(line.substr(i + 1, k - i - 1).c_str());
            long long idx = n < 0 ? (long long)history.size() + n : n - hist_base;
            if (idx < 0 || idx >= (long long)history.size()) { os::eprintf("%s: !%s: event not found\n", arg0.c_str(), line.substr(i + 1, k - i - 1).c_str()); return false; }
            ev = history[idx];
            j = k;
        } else if (d == '?') {
            size_t e = line.find('?', i + 2);
            std::string s = line.substr(i + 2, e == std::string::npos ? std::string::npos : e - i - 2);
            bool f = false;
            for (size_t k = history.size(); k-- > 0;)
                if (history[k].find(s) != std::string::npos) { ev = history[k]; f = true; break; }
            if (!f) { os::eprintf("%s: !?%s: event not found\n", arg0.c_str(), s.c_str()); return false; }
            j = e == std::string::npos ? line.size() : e + 1;
        } else if (isalpha((unsigned char)d) || d == '/' || d == '.' || d == '_') {
            size_t k = i + 1;
            while (k < line.size() && !isspace((unsigned char)line[k]) && line[k] != ';' && line[k] != '|' && line[k] != '&') k++;
            std::string pre = line.substr(i + 1, k - i - 1);
            bool f = false;
            for (size_t m = history.size(); m-- > 0;)
                if (util::starts_with(history[m], pre)) { ev = history[m]; f = true; break; }
            if (!f) { os::eprintf("%s: !%s: event not found\n", arg0.c_str(), pre.c_str()); return false; }
            j = k;
        } else { out += c; continue; }
        // word designators :N :$ :*
        if (j < line.size() && line[j] == ':' && j + 1 < line.size()) {
            auto w = util::split_ws(ev);
            char wd = line[j + 1];
            if (wd == '$') { ev = w.empty() ? "" : w.back(); j += 2; }
            else if (wd == '^') { ev = w.size() > 1 ? w[1] : ""; j += 2; }
            else if (wd == '*') { w.erase(w.begin()); ev = util::join(w, " "); j += 2; }
            else if (isdigit((unsigned char)wd)) { size_t k = (size_t)(wd - '0'); ev = k < w.size() ? w[k] : ""; j += 2; }
        }
        out += ev;
        changed = true;
        i = j - 1;
    }
    if (changed) {
        line = out;
        os::printf("%s\n", line.c_str());
    }
    return true;
}

// ---------------------------------------------------------------- completion
static std::string esc_name(const std::string &s)
{
    std::string o;
    for (char c : s) {
        if (strchr(" \t\\'\"()<>&;|*?[]$`!#{}", c)) o += '\\';
        o += c;
    }
    return o;
}

std::vector<std::string> Shell::complete(const std::string &line, size_t cursor, size_t *ws)
{
    // the word under the cursor (backslash-escaped spaces stay in the word)
    size_t s = cursor;
    while (s > 0) {
        char c = line[s - 1];
        if ((c == ' ' || c == '\t') && !(s >= 2 && line[s - 2] == '\\')) break;
        if (strchr(";|&(<>`", c)) break;
        s--;
    }
    *ws = s;
    std::string word = line.substr(s, cursor - s);
    std::string raw;   // unescaped
    for (size_t i = 0; i < word.size(); i++) {
        if (word[i] == '\\' && i + 1 < word.size()) { raw += word[++i]; continue; }
        if (word[i] == '\'' || word[i] == '"') continue;
        raw += word[i];
    }
    // command position?
    size_t p = s;
    while (p > 0 && (line[p - 1] == ' ' || line[p - 1] == '\t')) p--;
    bool cmdpos = p == 0 || strchr(";|&(`", line[p - 1]);
    if (!cmdpos) {
        // after sudo / time / command / env / exec / nohup / watch: a command again
        size_t q = p;
        while (q > 0 && line[q - 1] != ' ' && !strchr(";|&(", line[q - 1])) q--;
        std::string prev = line.substr(q, p - q);
        size_t q2 = q;
        while (q2 > 0 && (line[q2 - 1] == ' ')) q2--;
        bool prevcmd = q2 == 0 || strchr(";|&(`", line[q2 - 1]);
        if (prevcmd && (prev == "sudo" || prev == "time" || prev == "command" || prev == "exec" || prev == "nohup" || prev == "which" ||
                        prev == "man" || prev == "type" || prev == "watch" || prev == "env" || prev == "nice" || prev == "timeout"))
            cmdpos = true;
    }
    std::vector<std::string> out;
    if (!raw.empty() && raw[0] == '$') {
        std::string pre = raw.substr(1);
        bool brace = !pre.empty() && pre[0] == '{';
        if (brace) pre = pre.substr(1);
        for (auto &kv : vars)
            if (kv.first[0] != '\x01' && util::starts_with(kv.first, pre)) out.push_back((brace ? "${" : "$") + kv.first + (brace ? "}" : ""));
        for (const char *d : {"HOSTNAME", "RANDOM", "SECONDS", "UID", "EUID", "PPID", "LINENO", "COLUMNS", "LINES"})
            if (util::starts_with(d, pre)) out.push_back(std::string(brace ? "${" : "$") + d + (brace ? "}" : ""));
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }
    if (!raw.empty() && raw[0] == '~' && raw.find('/') == std::string::npos) {
        for (auto &u : users::all_users())
            if (util::starts_with("~" + u.name, raw)) out.push_back("~" + u.name + "/");
        return out;
    }
    if (cmdpos && raw.find('/') == std::string::npos) {
        std::vector<std::string> names = builtin_names();
        for (auto &kv : aliases) names.push_back(kv.first);
        for (auto &kv : funcs) names.push_back(kv.first);
        for (const char *k : {"if", "then", "else", "elif", "fi", "case", "esac", "for", "while", "until", "do", "done", "function", "time", "select"})
            names.push_back(k);
        for (auto &dir : util::split(get("PATH"), ':')) {
            std::vector<std::string> ls;
            if (vfs::list(dir.empty() ? "." : dir, ls)) continue;
            for (auto &n : ls) names.push_back(n);
        }
        for (auto &n : names)
            if (util::starts_with(n, raw)) out.push_back(esc_name(n));
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }
    // file names
    std::string dir, pre = raw;
    size_t sl = raw.rfind('/');
    if (sl != std::string::npos) { dir = raw.substr(0, sl + 1); pre = raw.substr(sl + 1); }
    std::string ldir = dir.empty() ? "." : dir;
    if (!ldir.empty() && ldir[0] == '~') ldir = tilde(ldir);
    std::vector<std::string> ls;
    if (vfs::list(ldir, ls)) return out;
    // the first word: is it cd/pushd (directories only)?
    std::string first;
    {
        size_t q = 0;
        while (q < line.size() && line[q] == ' ') q++;
        size_t e = line.find(' ', q);
        first = line.substr(q, e == std::string::npos ? std::string::npos : e - q);
    }
    bool dirs_only = first == "cd" || first == "pushd" || first == "rmdir";
    for (auto &n : ls) {
        if (!util::starts_with(n, pre)) continue;
        if (n[0] == '.' && (pre.empty() || pre[0] != '.')) continue;
        std::string full = vfs::join(ldir, n);
        bool d = vfs::isdir(full);
        if (dirs_only && !d) continue;
        out.push_back(esc_name(dir + n) + (d ? "/" : ""));
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace sh
