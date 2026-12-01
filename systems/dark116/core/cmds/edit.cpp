// Text editors: nano (modeless, shortcut bar) and vi/vim (modal), sharing one buffer and renderer.
#include "common.h"
#include "tui.h"
#include "../shell/shell.h"
#include <string.h>
#include <stdlib.h>
#include <algorithm>

using namespace cmd;
using namespace tui;

namespace {

const int TAB = 8;

struct Snap { std::vector<std::string> L; int cy, cx; };

struct Buffer {
    std::vector<std::string> L{""};
    std::string path;
    bool modified = false, isnew = false, readonly = false, crlf = false, noeol = false;
    int cy = 0, cx = 0, want = -1;
    int top = 0, left = 0;
    std::vector<Snap> undo, redo;
    bool numbers = false;

    int load(const std::string &p)
    {
        path = p;
        L.assign(1, "");
        std::string d;
        int e = vfs::read_file(p, &d, 1024 * 1024);
        if (e == -ENOENT) { isnew = true; return 0; }
        if (e) return e;
        if (vfs::access(p, vfs::W_OK_)) readonly = true;
        L.clear();
        size_t i = 0;
        while (i < d.size()) {
            size_t j = d.find('\n', i);
            if (j == std::string::npos) { L.push_back(d.substr(i)); noeol = true; break; }
            std::string l = d.substr(i, j - i);
            if (!l.empty() && l.back() == '\r') { l.pop_back(); crlf = true; }
            L.push_back(l);
            i = j + 1;
        }
        if (L.empty()) L.push_back("");
        return 0;
    }
    std::string text() const
    {
        std::string d;
        for (size_t i = 0; i < L.size(); i++) {
            d += L[i];
            if (i + 1 < L.size() || !noeol) d += crlf ? "\r\n" : "\n";
        }
        if (L.size() == 1 && L[0].empty()) d.clear();
        return d;
    }
    int save(const std::string &p, std::string *err)
    {
        std::string d = text();
        int e = vfs::write_file(p, d);
        if (e) { *err = os::errstr(e); return e; }
        modified = false;
        isnew = false;
        return 0;
    }
    void snapshot()
    {
        size_t bytes = 0;
        for (auto &l : L) bytes += l.size();
        if (bytes > 128 * 1024) { undo.clear(); return; }
        undo.push_back({L, cy, cx});
        if (undo.size() > 40) undo.erase(undo.begin());
        redo.clear();
    }
    bool do_undo()
    {
        if (undo.empty()) return false;
        redo.push_back({L, cy, cx});
        Snap s = undo.back();
        undo.pop_back();
        L = s.L, cy = s.cy, cx = s.cx;
        modified = true;
        clamp();
        return true;
    }
    bool do_redo()
    {
        if (redo.empty()) return false;
        undo.push_back({L, cy, cx});
        Snap s = redo.back();
        redo.pop_back();
        L = s.L, cy = s.cy, cx = s.cx;
        modified = true;
        clamp();
        return true;
    }
    void clamp(bool past_end = true)
    {
        if (L.empty()) L.push_back("");
        if (cy < 0) cy = 0;
        if (cy >= (int)L.size()) cy = (int)L.size() - 1;
        int max = (int)L[cy].size();
        if (!past_end && max > 0) max = prev(cy, max);
        if (cx > max) cx = max;
        if (cx < 0) cx = 0;
    }
    int next(int y, int x) const
    {
        const std::string &s = L[y];
        if (x >= (int)s.size()) return (int)s.size();
        x++;
        while (x < (int)s.size() && ((unsigned char)s[x] & 0xC0) == 0x80) x++;
        return x;
    }
    int prev(int y, int x) const
    {
        const std::string &s = L[y];
        if (x <= 0) return 0;
        x--;
        while (x > 0 && ((unsigned char)s[x] & 0xC0) == 0x80) x--;
        return x;
    }
    int col_of(int y, int x) const
    {
        const std::string &s = L[y];
        int c = 0;
        for (int i = 0; i < x && i < (int)s.size();) {
            if (s[i] == '\t') { c = (c / TAB + 1) * TAB; i++; continue; }
            unsigned char ch = (unsigned char)s[i];
            int len = ch >= 0xF0 ? 4 : ch >= 0xE0 ? 3 : ch >= 0xC0 ? 2 : 1;
            c += util::utf8_width(s.substr(i, len));
            i += len;
        }
        return c;
    }
    int x_for_col(int y, int col) const
    {
        const std::string &s = L[y];
        int c = 0, i = 0;
        while (i < (int)s.size()) {
            int nc;
            int len = 1;
            if (s[i] == '\t') nc = (c / TAB + 1) * TAB;
            else {
                unsigned char ch = (unsigned char)s[i];
                len = ch >= 0xF0 ? 4 : ch >= 0xE0 ? 3 : ch >= 0xC0 ? 2 : 1;
                nc = c + util::utf8_width(s.substr(i, len));
            }
            if (nc > col) break;
            c = nc;
            i += len;
        }
        return i;
    }
    void vmove(int dy)
    {
        if (want < 0) want = col_of(cy, cx);
        cy += dy;
        if (cy < 0) cy = 0;
        if (cy >= (int)L.size()) cy = (int)L.size() - 1;
        cx = x_for_col(cy, want);
    }
    // the visible part of a line from display column `left`, `width` columns wide
    std::string view(int y, int width) const
    {
        const std::string &s = L[y];
        std::string o;
        int c = 0;
        for (size_t i = 0; i < s.size();) {
            if (c >= left + width) break;
            if (s[i] == '\t') {
                int nc = (c / TAB + 1) * TAB;
                for (int k = c; k < nc; k++) if (k >= left && k < left + width) o += ' ';
                c = nc;
                i++;
                continue;
            }
            unsigned char ch = (unsigned char)s[i];
            int len = ch >= 0xF0 ? 4 : ch >= 0xE0 ? 3 : ch >= 0xC0 ? 2 : 1;
            std::string g = s.substr(i, len);
            int w = util::utf8_width(g);
            if (c >= left) {
                if (ch < 32) o += "\033[7m^" + std::string(1, (char)(ch + 64)) + "\033[27m";
                else o += g;
            }
            c += ch < 32 ? 2 : w;
            i += len;
        }
        return o;
    }
    void scroll(int height, int width)
    {
        if (cy < top) top = cy;
        if (cy >= top + height) top = cy - height + 1;
        int col = col_of(cy, cx);
        if (col < left) left = col;
        if (col >= left + width) left = col - width + 1;
        if (left < 0) left = 0;
    }
    int gutter() const { return numbers ? (int)std::to_string(L.size()).size() + 1 : 0; }
};

// ---------------------------------------------------------------- nano
struct Nano {
    Buffer b;
    Screen sc;
    std::string msg, cut;
    bool cut_append = false;
    std::string last_search;
    bool quit = false;

    int height() const { return sc.rows - 4; }

    void draw()
    {
        sc.resize();
        int w = sc.cols;
        std::string title = "  nano (dark116)";
        std::string name = b.path.empty() ? "New Buffer" : b.path;
        std::string right = b.modified ? "Modified  " : "";
        int mid = std::max(0, (w - (int)name.size()) / 2 - (int)title.size());
        std::string t = title + std::string(mid, ' ') + name;
        t = fit(t, w - (int)right.size()) + right;
        sc.put(0, "\033[7m" + fit(t, w) + "\033[27m");
        int g = b.gutter();
        int H = height();
        b.scroll(H, w - g);
        for (int r = 0; r < H; r++) {
            int y = b.top + r;
            std::string line;
            if (y < (int)b.L.size()) {
                if (g) line += "\033[2m" + os::format("%*d ", g - 1, y + 1) + "\033[22m";
                line += b.view(y, w - g);
            }
            sc.put(r + 1, line);
        }
        if (!msg.empty()) {
            std::string m = "[ " + msg + " ]";
            int pad = std::max(0, (w - (int)m.size()) / 2);
            sc.put(sc.rows - 3, std::string(pad, ' ') + "\033[7m" + fit(m, std::min(w, (int)m.size()), false) + "\033[27m");
        } else sc.put(sc.rows - 3, "");
        static const char *row1[][2] = {{"^G", "Help"}, {"^O", "Write Out"}, {"^W", "Where Is"}, {"^K", "Cut"}, {"^T", "Execute"}, {"^C", "Location"}};
        static const char *row2[][2] = {{"^X", "Exit"}, {"^R", "Read File"}, {"^\\", "Replace"}, {"^U", "Paste"}, {"^_", "Go To Line"}, {"M-U", "Undo"}};
        int cw = std::max(8, w / 6);
        for (int k = 0; k < 2; k++) {
            std::string l;
            for (int i = 0; i < 6; i++) {
                auto &e = k ? row2[i] : row1[i];
                std::string cell = std::string("\033[7m") + e[0] + "\033[27m " + e[1];
                int vis = (int)strlen(e[0]) + 1 + (int)strlen(e[1]);
                if ((i + 1) * cw > w) break;
                l += cell + std::string(std::max(0, cw - vis), ' ');
            }
            sc.put(sc.rows - 2 + k, l);
        }
        sc.cur_r = 1 + b.cy - b.top;
        sc.cur_c = g + b.col_of(b.cy, b.cx) - b.left;
        sc.flush();
    }

    // a one-line prompt on the status row; false when cancelled
    bool prompt(const std::string &label, std::string *val, const std::string &hint = "")
    {
        std::string s = *val;
        for (;;) {
            std::string l = "\033[7m" + label + s;
            int w = sc.cols;
            sc.put(sc.rows - 3, fit(l, w + 8, false) + std::string(std::max(0, w - visible_width(l)), ' ') + "\033[27m");
            if (!hint.empty()) sc.put(sc.rows - 2, hint), sc.put(sc.rows - 1, "\033[7m^C\033[27m Cancel");
            sc.cur_r = sc.rows - 3;
            sc.cur_c = std::min(w - 1, (int)label.size() + util::utf8_width(s));
            sc.flush();
            int k = read_key();
            if (k == K_EOF || k == 3) { msg = "Cancelled"; return false; }
            if (k == '\n') { *val = s; return true; }
            if (k == 8) { if (!s.empty()) { size_t p = s.size() - 1; while (p > 0 && ((unsigned char)s[p] & 0xC0) == 0x80) p--; s.erase(p); } continue; }
            if (k == 21) { s.clear(); continue; }
            if (k >= 32 && k < 256) s += (char)k;
        }
    }

    int yesno(const std::string &q)
    {
        sc.put(sc.rows - 3, "\033[7m" + fit(q, sc.cols) + "\033[27m");
        sc.put(sc.rows - 2, " \033[7mY\033[27m Yes");
        sc.put(sc.rows - 1, " \033[7mN\033[27m No           \033[7m^C\033[27m Cancel");
        sc.cur_r = sc.rows - 3;
        sc.cur_c = std::min(sc.cols - 1, (int)q.size());
        sc.flush();
        for (;;) {
            int k = read_key();
            if (k == 'y' || k == 'Y') return 1;
            if (k == 'n' || k == 'N') return 0;
            if (k == 3 || k == K_EOF) return -1;
            if (k == 'a' || k == 'A') return 2;
        }
    }

    bool write_out(bool ask)
    {
        std::string name = b.path;
        if (ask || name.empty()) {
            if (!prompt("File Name to Write: ", &name, " \033[7m^G\033[27m Help                 \033[7mM-D\033[27m DOS Format")) return false;
        }
        if (name.empty()) { msg = "Cancelled"; return false; }
        std::string err;
        if (b.save(name, &err)) { msg = "Error writing " + name + ": " + err; return false; }
        b.path = name;
        msg = "Wrote " + std::to_string(b.L.size() - (b.L.size() == 1 && b.L[0].empty() ? 1 : 0)) + " line" + (b.L.size() == 1 ? "" : "s");
        return true;
    }

    bool find_next(const std::string &q, bool from_next)
    {
        if (q.empty()) return false;
        int y = b.cy, x = b.cx + (from_next ? 1 : 0);
        for (size_t n = 0; n <= b.L.size(); n++) {
            const std::string &l = b.L[y];
            size_t p = x <= (int)l.size() ? util::lower(l).find(util::lower(q), x) : std::string::npos;
            if (p != std::string::npos) {
                if (n == b.L.size() || (y == b.cy && (int)p == b.cx)) msg = "This is the only occurrence";
                else if (y < b.cy || (y == b.cy && (int)p < b.cx)) msg = "Search Wrapped";
                b.cy = y;
                b.cx = (int)p;
                return true;
            }
            y = (y + 1) % (int)b.L.size();
            x = 0;
        }
        msg = "\"" + q + "\" not found";
        return false;
    }

    void help()
    {
        static const char *H =
            "Main nano help text\n\n"
            "The editor shows the file in the middle, a status line and two rows of shortcuts at\n"
            "the bottom. ^ means Ctrl (Ctrl key + letter), M- means Alt.\n\n"
            "^G  this help               ^X  exit (asks to save)\n"
            "^O  write the file          ^S  save without asking\n"
            "^R  insert another file     ^T  run a command, insert its output\n"
            "^W  search                  M-W repeat the search\n"
            "^\\  search and replace      ^_  go to line[,column]\n"
            "^K  cut the line            ^U  paste\n"
            "^C  show the cursor position\n"
            "^A  start of line           ^E  end of line\n"
            "^Y  page up                 ^V  page down\n"
            "M-\\ first line              M-/ last line\n"
            "M-U undo                    M-E redo\n"
            "M-N line numbers on/off     ^D  delete the character under the cursor\n\n"
            "Cardputer keys: Fn+; Fn+. Fn+, Fn+/ are the arrows; Ctrl is Ctrl; Alt or Opt is M-.\n\n"
            "Press any key to return.";
        sc.clear();
        int r = 0;
        for (auto &l : util::split(H, '\n')) if (r < sc.rows) sc.put(r++, fit(l, sc.cols));
        sc.flush();
        read_key();
        sc.invalidate();
    }

    void insert_text(const std::string &t)
    {
        b.snapshot();
        auto parts = util::split(t, '\n');
        std::string rest = b.L[b.cy].substr(b.cx);
        b.L[b.cy] = b.L[b.cy].substr(0, b.cx) + parts[0];
        for (size_t k = 1; k < parts.size(); k++) b.L.insert(b.L.begin() + b.cy + k, parts[k]);
        b.cy += (int)parts.size() - 1;
        b.cx = (int)b.L[b.cy].size();
        b.L[b.cy] += rest;
        b.modified = true;
    }

    void run()
    {
        Raw raw(true, false);
        if (b.isnew) msg = "New File";
        else msg = "Read " + std::to_string(b.L.size()) + " line" + (b.L.size() == 1 ? "" : "s") + (b.readonly ? " (Warning: No write permission)" : "");
        bool prev_cut = false;
        while (!quit) {
            draw();
            int k = read_key();
            if (k == K_EOF) break;
            bool was_cut = false;
            if (k != 3) msg.clear();
            int H = height();
            switch (k) {
                case 24: {   // ^X
                    if (b.modified) {
                        int a = yesno("Save modified buffer?  (Answering \"No\" will DISCARD changes.)");
                        if (a < 0) { msg.clear(); sc.invalidate(); break; }
                        if (a == 1 && !write_out(true)) { sc.invalidate(); break; }
                    }
                    quit = true;
                    break;
                }
                case 15: write_out(true); sc.invalidate(); break;   // ^O
                case 19: write_out(false); break;                   // ^S
                case 7: help(); break;                              // ^G
                case 23: {                                          // ^W
                    std::string q = last_search;
                    if (prompt("Search" + (last_search.empty() ? "" : " [" + last_search + "]") + ": ", &q)) {
                        if (q.empty()) q = last_search;
                        last_search = q;
                        find_next(q, true);
                    }
                    sc.invalidate();
                    break;
                }
                case K_ALT | 'w': case K_ALT | 'W': if (!last_search.empty()) find_next(last_search, true); else msg = "No current search pattern"; break;
                case 28: {                                          // ^\ replace
                    std::string q, r;
                    if (!prompt("Search (to replace): ", &q) || q.empty()) { sc.invalidate(); break; }
                    if (!prompt("Replace with: ", &r)) { sc.invalidate(); break; }
                    b.snapshot();
                    int n = 0;
                    bool all = false;
                    int sy = b.cy, sx = b.cx;
                    b.cx = std::max(0, b.cx - 1);
                    while (find_next(q, true)) {
                        if (b.cy < sy || (b.cy == sy && b.cx < sx)) { if (n || all) {} }
                        int a = all ? 1 : (draw(), yesno("Replace this instance?"));
                        if (a < 0) break;
                        if (a == 2) { all = true; a = 1; }
                        if (a == 1) {
                            b.L[b.cy].replace(b.cx, q.size(), r);
                            b.cx += (int)r.size() - 1;
                            n++;
                            b.modified = true;
                        }
                        if (msg == "This is the only occurrence" || n > 10000) break;
                        if (msg == "Search Wrapped" && all) break;
                    }
                    msg = "Replaced " + std::to_string(n) + " occurrence" + (n == 1 ? "" : "s");
                    sc.invalidate();
                    break;
                }
                case 31: {                                          // ^_ goto
                    std::string s;
                    if (prompt("Enter line number, column number: ", &s)) {
                        auto p = util::split(s, ',');
                        int ln = atoi(p[0].c_str());
                        if (ln < 0) ln = (int)b.L.size() + ln + 1;
                        b.cy = std::max(1, ln) - 1;
                        b.clamp();
                        b.cx = p.size() > 1 ? b.x_for_col(b.cy, std::max(1, atoi(p[1].c_str())) - 1) : 0;
                    }
                    sc.invalidate();
                    break;
                }
                case 3: {                                           // ^C
                    size_t chars = 0, at = 0;
                    for (int y = 0; y < (int)b.L.size(); y++) { if (y == b.cy) at = chars + b.cx; chars += b.L[y].size() + 1; }
                    int col = b.col_of(b.cy, b.cx) + 1, cols = b.col_of(b.cy, (int)b.L[b.cy].size()) + 1;
                    msg = os::format("line %d/%d (%d%%), col %d/%d (%d%%), char %zu/%zu (%d%%)", b.cy + 1, (int)b.L.size(), (int)(100 * (b.cy + 1) / b.L.size()), col, cols,
                                     100 * col / cols, at, chars, chars ? (int)(100 * at / chars) : 0);
                    break;
                }
                case 11: {                                          // ^K
                    b.snapshot();
                    if (!prev_cut) cut.clear();
                    cut += b.L[b.cy] + "\n";
                    if (b.L.size() > 1) b.L.erase(b.L.begin() + b.cy);
                    else b.L[0].clear();
                    b.clamp();
                    b.cx = 0;
                    b.modified = true;
                    was_cut = true;
                    break;
                }
                case 21:                                            // ^U
                    if (cut.empty()) { msg = "Cutbuffer is empty"; break; }
                    {
                        std::string t = cut;
                        b.snapshot();
                        auto ls = util::split(t, '\n');
                        if (!ls.empty() && ls.back().empty()) ls.pop_back();
                        b.L.insert(b.L.begin() + b.cy, ls.begin(), ls.end());
                        b.cy += (int)ls.size();
                        b.cx = 0;
                        b.modified = true;
                    }
                    break;
                case 18: {                                          // ^R
                    std::string f;
                    if (prompt("File to insert [from ./]: ", &f) && !f.empty()) {
                        std::string d;
                        int e = vfs::read_file(f, &d);
                        if (e) msg = "Error reading " + f + ": " + os::errstr(e);
                        else { insert_text(d); msg = "Read " + std::to_string(std::count(d.begin(), d.end(), '\n')) + " lines"; }
                    }
                    sc.invalidate();
                    break;
                }
                case 20: {                                          // ^T execute
                    std::string c2;
                    if (prompt("Command to execute: ", &c2) && !c2.empty()) {
                        os::FileP rd, wr;
                        os::make_pipe(&rd, &wr, 2048);
                        int pid = os::spawn("bash", c2, 20 * 1024, -1, [c2]() { return sh::run_shell_command(c2); }, [&](os::Proc *p) { p->fd[1] = wr; p->fd[2] = wr; p->fd[0] = nullptr; });
                        wr.reset();
                        std::string o;
                        char buf[256];
                        long n;
                        while ((n = rd->read(buf, sizeof buf)) > 0) o.append(buf, n);
                        os::WaitResult r;
                        if (pid > 0) os::wait(pid, &r, false, false);
                        insert_text(o);
                    }
                    sc.invalidate();
                    break;
                }
                case K_ALT | 'u': case K_ALT | 'U': if (!b.do_undo()) msg = "Nothing to undo"; break;
                case K_ALT | 'e': case K_ALT | 'E': if (!b.do_redo()) msg = "Nothing to redo"; break;
                case K_ALT | 'n': case K_ALT | 'N': case K_ALT | '#': b.numbers = !b.numbers; sc.invalidate(); break;
                case K_ALT | '\\': b.cy = 0; b.cx = 0; break;
                case K_ALT | '/': b.cy = (int)b.L.size() - 1; b.cx = (int)b.L[b.cy].size(); break;
                case K_UP: case 16: b.vmove(-1); break;
                case K_DOWN: case 14: b.vmove(1); break;
                case K_LEFT: case 2:
                    if (b.cx > 0) b.cx = b.prev(b.cy, b.cx);
                    else if (b.cy > 0) { b.cy--; b.cx = (int)b.L[b.cy].size(); }
                    b.want = -1;
                    break;
                case K_RIGHT: case 6:
                    if (b.cx < (int)b.L[b.cy].size()) b.cx = b.next(b.cy, b.cx);
                    else if (b.cy + 1 < (int)b.L.size()) { b.cy++; b.cx = 0; }
                    b.want = -1;
                    break;
                case K_HOME: case 1: b.cx = 0; b.want = -1; break;
                case K_END: case 5: b.cx = (int)b.L[b.cy].size(); b.want = -1; break;
                case K_PGUP: case 25: b.vmove(-(H - 2)); b.top = std::max(0, b.top - (H - 2)); break;
                case K_PGDN: case 22: b.vmove(H - 2); b.top = std::min(std::max(0, (int)b.L.size() - 1), b.top + (H - 2)); break;
                case K_CLEFT: { int y = b.cy, x = b.cx; while (x > 0 && !isalnum((unsigned char)b.L[y][x - 1])) x--; while (x > 0 && isalnum((unsigned char)b.L[y][x - 1])) x--; b.cx = x; break; }
                case K_CRIGHT: { auto &l = b.L[b.cy]; int x = b.cx; while (x < (int)l.size() && isalnum((unsigned char)l[x])) x++; while (x < (int)l.size() && !isalnum((unsigned char)l[x])) x++; b.cx = x; break; }
                case '\n': {
                    b.snapshot();
                    std::string rest = b.L[b.cy].substr(b.cx);
                    b.L[b.cy].erase(b.cx);
                    b.L.insert(b.L.begin() + b.cy + 1, rest);
                    b.cy++;
                    b.cx = 0;
                    b.modified = true;
                    b.want = -1;
                    break;
                }
                case 8:
                    if (b.cx > 0) {
                        b.snapshot();
                        int p = b.prev(b.cy, b.cx);
                        b.L[b.cy].erase(p, b.cx - p);
                        b.cx = p;
                        b.modified = true;
                    } else if (b.cy > 0) {
                        b.snapshot();
                        b.cx = (int)b.L[b.cy - 1].size();
                        b.L[b.cy - 1] += b.L[b.cy];
                        b.L.erase(b.L.begin() + b.cy);
                        b.cy--;
                        b.modified = true;
                    }
                    b.want = -1;
                    break;
                case K_DEL: case 4:
                    if (b.cx < (int)b.L[b.cy].size()) {
                        b.snapshot();
                        b.L[b.cy].erase(b.cx, b.next(b.cy, b.cx) - b.cx);
                        b.modified = true;
                    } else if (b.cy + 1 < (int)b.L.size()) {
                        b.snapshot();
                        b.L[b.cy] += b.L[b.cy + 1];
                        b.L.erase(b.L.begin() + b.cy + 1);
                        b.modified = true;
                    }
                    break;
                case 12: sc.invalidate(); break;   // ^L
                default:
                    if (k == '\t' || (k >= 32 && k < 256)) {
                        // collect a UTF-8 sequence
                        std::string ch(1, (char)k);
                        if (k >= 0xC0) {
                            int need = k >= 0xF0 ? 3 : k >= 0xE0 ? 2 : 1;
                            for (int q = 0; q < need; q++) { int c2 = read_key(100); if (c2 >= 0x80 && c2 < 0xC0) ch += (char)c2; }
                        }
                        if (b.undo.empty() || b.modified == false) b.snapshot();
                        b.L[b.cy].insert(b.cx, ch);
                        b.cx += (int)ch.size();
                        b.modified = true;
                        b.want = -1;
                    }
            }
            prev_cut = was_cut;
            b.clamp();
        }
    }
};

// ---------------------------------------------------------------- vi
struct Vi {
    Buffer b;
    Screen sc;
    enum Mode { NORMAL, INSERT, REPLACE, VISUAL, VLINE } mode = NORMAL;
    std::string msg;
    bool msg_err = false;
    std::string reg;
    bool reg_lines = false;
    std::string last_search;
    bool search_back = false;
    bool quit = false;
    int vy = 0, vx = 0;   // visual start
    std::vector<int> dot, rec;   // repeat (.)
    bool recording = false;
    std::vector<int> pending;    // keys to replay
    bool hlsearch = true;
    int last_ftype = 0, last_fch = 0;

    int height() const { return sc.rows - 1; }

    int key()
    {
        int k;
        if (!pending.empty()) { k = pending.front(); pending.erase(pending.begin()); }
        else k = read_key();
        if (recording) rec.push_back(k);
        return k;
    }

    void draw()
    {
        sc.resize();
        int w = sc.cols;
        int g = b.gutter();
        int H = height();
        b.scroll(H, w - g);
        int sy = std::min(vy, b.cy), ey = std::max(vy, b.cy);
        for (int r = 0; r < H; r++) {
            int y = b.top + r;
            std::string line;
            if (y < (int)b.L.size()) {
                if (g) line += "\033[33m" + os::format("%*d ", g - 1, y + 1) + "\033[39m";
                std::string v = b.view(y, w - g);
                bool sel = (mode == VLINE && y >= sy && y <= ey) || (mode == VISUAL && y >= sy && y <= ey);
                if (sel && mode == VLINE) v = "\033[7m" + (v.empty() ? std::string(" ") : v) + "\033[27m";
                else if (sel && mode == VISUAL) {
                    int a = y == sy ? (vy < b.cy || (vy == b.cy && vx <= b.cx) ? (y == vy ? vx : b.cx) : (y == b.cy ? b.cx : vx)) : 0;
                    int e2 = (int)b.L[y].size();
                    bool fwd = vy < b.cy || (vy == b.cy && vx <= b.cx);
                    int s0 = fwd ? (y == vy ? vx : 0) : (y == b.cy ? b.cx : 0);
                    int e0 = fwd ? (y == b.cy ? b.next(y, b.cx) : e2) : (y == vy ? b.next(y, vx) : e2);
                    (void)a;
                    int c0 = b.col_of(y, s0) - b.left, c1 = b.col_of(y, e0) - b.left;
                    std::string plain = b.view(y, w - g);
                    c0 = std::max(0, c0), c1 = std::max(c0, c1);
                    v = fit(plain, c0, false) + "\033[7m" + fit(plain.substr(std::min(plain.size(), (size_t)fit(plain, c0, false).size())), c1 - c0, false) + "\033[27m" +
                        plain.substr(std::min(plain.size(), fit(plain, c1, false).size()));
                } else if (hlsearch && !last_search.empty() && v.find('\033') == std::string::npos) {
                    util::Regex re;
                    if (re.compile(last_search, 0)) {
                        std::string o;
                        size_t from = 0;
                        util::Match m;
                        while (from <= v.size() && re.search(v.data(), v.size(), from, &m, from > 0) && m.eo[0] > m.so[0]) {
                            o += v.substr(from, m.so[0] - from) + "\033[30;43m" + v.substr(m.so[0], m.eo[0] - m.so[0]) + "\033[0m";
                            from = m.eo[0];
                        }
                        v = o + v.substr(std::min(from, v.size()));
                    }
                }
                line += v;
            } else line = "\033[34m~\033[39m";
            sc.put(r, line);
        }
        std::string status;
        if (!msg.empty()) status = msg_err ? "\033[37;41m" + msg + "\033[0m" : msg;
        else if (mode == INSERT) status = "\033[1m-- INSERT --\033[22m";
        else if (mode == REPLACE) status = "\033[1m-- REPLACE --\033[22m";
        else if (mode == VISUAL) status = "\033[1m-- VISUAL --\033[22m";
        else if (mode == VLINE) status = "\033[1m-- VISUAL LINE --\033[22m";
        std::string pos = os::format("%d,%d", b.cy + 1, b.cx + 1);
        if (b.col_of(b.cy, b.cx) != b.cx) pos += "-" + std::to_string(b.col_of(b.cy, b.cx) + 1);
        int total = (int)b.L.size();
        std::string pct = total <= H ? "All" : b.top == 0 ? "Top" : b.top + H >= total ? "Bot" : std::to_string(100 * b.top / std::max(1, total - H)) + "%";
        std::string ruler = os::format("%-14s%s", pos.c_str(), pct.c_str());
        int pad = w - visible_width(status) - (int)ruler.size() - 1;
        sc.put(sc.rows - 1, status + std::string(std::max(1, pad), ' ') + ruler);
        sc.cur_r = b.cy - b.top;
        sc.cur_c = g + b.col_of(b.cy, b.cx) - b.left;
        sc.flush();
    }

    void set_msg(const std::string &m, bool err = false) { msg = m; msg_err = err; }

    bool cmdline(char lead, std::string *out)
    {
        std::string s;
        for (;;) {
            sc.put(sc.rows - 1, std::string(1, lead) + s);
            sc.cur_r = sc.rows - 1;
            sc.cur_c = std::min(sc.cols - 1, 1 + util::utf8_width(s));
            sc.flush();
            int k = read_key();
            if (k == 27 || k == 3 || k == K_EOF) return false;
            if (k == '\n') { *out = s; return true; }
            if (k == 8) { if (s.empty()) return false; s.pop_back(); continue; }
            if (k == 21) { s.clear(); continue; }
            if (k == '\t' && lead == ':') {
                // complete a file name after :e/:w/:r
                size_t sp = s.rfind(' ');
                if (sp != std::string::npos) {
                    std::string part = s.substr(sp + 1);
                    std::string dir = part.find('/') != std::string::npos ? part.substr(0, part.rfind('/') + 1) : "";
                    std::vector<std::string> names;
                    vfs::list(dir.empty() ? "." : dir, names);
                    for (auto &n : names)
                        if (util::starts_with(dir + n, part)) { s = s.substr(0, sp + 1) + dir + n; break; }
                }
                continue;
            }
            if (k >= 32 && k < 256) s += (char)k;
        }
    }

    // ---- motions: move the cursor; returns false when the motion failed
    struct Range { int y0, x0, y1, x1; bool lines; bool incl; };

    static bool isword(char c) { return isalnum((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80; }
    int cls(int y, int x) const
    {
        const std::string &l = b.L[y];
        if (x >= (int)l.size()) return 0;
        char c = l[x];
        if (isspace((unsigned char)c)) return 0;
        return isword(c) ? 1 : 2;
    }
    void word_fwd(int &y, int &x, bool big) const
    {
        int c0 = cls(y, x);
        auto same = [&](int c) { return big ? c != 0 : c == c0; };
        if (c0) while (x < (int)b.L[y].size() && same(cls(y, x))) x++;
        for (;;) {
            while (x < (int)b.L[y].size() && cls(y, x) == 0) x++;
            if (x < (int)b.L[y].size()) return;
            if (y + 1 >= (int)b.L.size()) { x = std::max(0, (int)b.L[y].size() - 1); return; }
            y++;
            x = 0;
            if (b.L[y].empty()) return;
        }
    }
    void word_end(int &y, int &x, bool big) const
    {
        x++;
        for (;;) {
            while (x < (int)b.L[y].size() && cls(y, x) == 0) x++;
            if (x < (int)b.L[y].size()) break;
            if (y + 1 >= (int)b.L.size()) { x = std::max(0, (int)b.L[y].size() - 1); return; }
            y++;
            x = 0;
        }
        int c0 = cls(y, x);
        while (x + 1 < (int)b.L[y].size() && (big ? cls(y, x + 1) != 0 : cls(y, x + 1) == c0)) x++;
    }
    void word_back(int &y, int &x, bool big) const
    {
        for (;;) {
            if (x == 0) {
                if (y == 0) return;
                y--;
                x = (int)b.L[y].size();
                if (x == 0) return;
                continue;
            }
            x--;
            if (cls(y, x) != 0) break;
        }
        int c0 = cls(y, x);
        while (x > 0 && (big ? cls(y, x - 1) != 0 : cls(y, x - 1) == c0)) x--;
    }

    bool search(const std::string &pat, bool back, int &y, int &x)
    {
        util::Regex re;
        std::string err;
        std::string p = pat;
        int flags = 0;
        if (util::starts_with(p, "\\v")) { p = p.substr(2); flags |= util::RE_EXTENDED; }
        if (p.find("\\c") != std::string::npos) { p.erase(p.find("\\c"), 2); flags |= util::RE_ICASE; }
        if (!re.compile(p, flags, &err)) { set_msg("E383: Invalid search string: " + pat, true); return false; }
        int n = (int)b.L.size();
        util::Match m;
        if (!back) {
            for (int k = 0; k <= n; k++) {
                int yy = (y + k) % n;
                size_t from = k == 0 ? x + 1 : 0;
                const std::string &l = b.L[yy];
                if (from <= l.size() && re.search(l.data(), l.size(), from, &m, from > 0)) {
                    if (yy < y || (k == n)) set_msg("search hit BOTTOM, continuing at TOP", true);
                    y = yy;
                    x = m.so[0];
                    return true;
                }
            }
        } else {
            for (int k = 0; k <= n; k++) {
                int yy = ((y - k) % n + n) % n;
                const std::string &l = b.L[yy];
                int best = -1;
                size_t from = 0;
                while (from <= l.size() && re.search(l.data(), l.size(), from, &m, from > 0)) {
                    if (k == 0 && m.so[0] >= x) break;
                    best = m.so[0];
                    from = m.so[0] + 1;
                }
                if (best >= 0) {
                    if (yy > y) set_msg("search hit TOP, continuing at BOTTOM", true);
                    y = yy;
                    x = best;
                    return true;
                }
            }
        }
        set_msg("E486: Pattern not found: " + pat, true);
        return false;
    }

    // Read a motion (after count/operator); fills the target position. linewise/inclusive flags.
    bool motion(int k, int count, int &y, int &x, bool *lines, bool *incl, bool op_pending)
    {
        *lines = false;
        *incl = false;
        int n = std::max(1, count);
        switch (k) {
            case 'h': case K_LEFT: case 8: for (int i = 0; i < n; i++) x = b.prev(y, x); return true;
            case 'l': case K_RIGHT: case ' ':
                for (int i = 0; i < n; i++) {
                    int nx = b.next(y, x);
                    if (!op_pending && nx >= (int)b.L[y].size()) break;
                    x = nx;
                }
                return true;
            case 'j': case K_DOWN: case 14: *lines = true; if (y + n >= (int)b.L.size() && op_pending && y + 1 >= (int)b.L.size()) return false; y = std::min((int)b.L.size() - 1, y + n); return true;
            case 'k': case K_UP: case 16: *lines = true; if (y == 0 && op_pending) return false; y = std::max(0, y - n); return true;
            case '+': case '\n': *lines = true; y = std::min((int)b.L.size() - 1, y + n); x = first_nb(y); return true;
            case '-': *lines = true; y = std::max(0, y - n); x = first_nb(y); return true;
            case '0': case K_HOME: x = 0; return true;
            case '^': x = first_nb(y); return true;
            case '$': case K_END: y = std::min((int)b.L.size() - 1, y + n - 1); x = op_pending ? (int)b.L[y].size() : std::max(0, (int)b.L[y].size() - 1); *incl = false; return true;
            case 'w': case 'W':
                for (int i = 0; i < n; i++) {
                    int oy = y;
                    word_fwd(y, x, k == 'W');
                    if (op_pending && y > oy && i == n - 1) { y = oy; x = (int)b.L[oy].size(); }
                }
                return true;
            case 'e': case 'E': for (int i = 0; i < n; i++) word_end(y, x, k == 'E'); *incl = true; return true;
            case 'b': case 'B': for (int i = 0; i < n; i++) word_back(y, x, k == 'B'); return true;
            case 'G': *lines = true; y = count ? std::min((int)b.L.size(), count) - 1 : (int)b.L.size() - 1; x = first_nb(y); return true;
            case '}': for (int i = 0; i < n; i++) { y++; while (y < (int)b.L.size() && !util::trim(b.L[y]).empty()) y++; } if (y >= (int)b.L.size()) y = (int)b.L.size() - 1; x = 0; return true;
            case '{': for (int i = 0; i < n; i++) { y--; while (y > 0 && !util::trim(b.L[y]).empty()) y--; } if (y < 0) y = 0; x = 0; return true;
            case 'H': *lines = true; y = b.top; x = first_nb(y); return true;
            case 'L': *lines = true; y = std::min((int)b.L.size() - 1, b.top + height() - 1); x = first_nb(y); return true;
            case 'M': *lines = true; y = std::min((int)b.L.size() - 1, b.top + height() / 2); x = first_nb(y); return true;
            case '%': {
                const std::string &l = b.L[y];
                int p = x;
                while (p < (int)l.size() && !strchr("()[]{}", l[p])) p++;
                if (p >= (int)l.size()) return false;
                char o = l[p];
                const char *pairs = "()[]{}";
                int idx = (int)(strchr(pairs, o) - pairs);
                char want = pairs[idx ^ 1];
                bool fwd = idx % 2 == 0;
                int depth = 0, yy = y, xx = p;
                for (;;) {
                    char c = b.L[yy].size() > (size_t)xx ? b.L[yy][xx] : 0;
                    if (c == o) depth++;
                    else if (c == want && --depth == 0) { y = yy; x = xx; *incl = true; return true; }
                    if (fwd) { xx++; while (xx >= (int)b.L[yy].size()) { if (++yy >= (int)b.L.size()) return false; xx = 0; if (!b.L[yy].empty()) break; } }
                    else { xx--; while (xx < 0) { if (--yy < 0) return false; xx = (int)b.L[yy].size() - 1; } }
                }
            }
            case 'f': case 't': case 'F': case 'T': case ';': case ',': {
                int t = k, ch;
                if (k == ';' || k == ',') {
                    if (!last_ftype) return false;
                    t = last_ftype;
                    ch = last_fch;
                    if (k == ',') t = t == 'f' ? 'F' : t == 'F' ? 'f' : t == 't' ? 'T' : 't';
                } else {
                    ch = key();
                    last_ftype = k;
                    last_fch = ch;
                }
                const std::string &l = b.L[y];
                int p = x;
                for (int i = 0; i < n; i++) {
                    if (t == 'f' || t == 't') {
                        size_t q = l.find((char)ch, p + 1 + (t == 't' && i == 0 && k == ';' ? 1 : 0));
                        if (q == std::string::npos) return false;
                        p = (int)q;
                    } else {
                        if (p == 0) return false;
                        size_t q = l.rfind((char)ch, p - 1 - (t == 'T' && k == ';' ? 1 : 0));
                        if (q == std::string::npos) return false;
                        p = (int)q;
                    }
                }
                if (t == 't') p--;
                if (t == 'T') p++;
                x = p;
                *incl = t == 'f' || t == 't';
                return true;
            }
            case 'n': case 'N': {
                if (last_search.empty()) { set_msg("E35: No previous regular expression", true); return false; }
                bool back = (k == 'N') != search_back;
                for (int i = 0; i < n; i++) if (!search(last_search, back, y, x)) return false;
                if (!msg_err) set_msg(std::string(back ? "?" : "/") + last_search);
                return true;
            }
            case '*': case '#': {
                int s = x, e = x;
                const std::string &l = b.L[y];
                while (s > 0 && isword(l[s - 1])) s--;
                while (e < (int)l.size() && isword(l[e])) e++;
                if (e == s) return false;
                last_search = "\\<" + l.substr(s, e - s) + "\\>";
                search_back = k == '#';
                x = s;
                return search(last_search, search_back, y, x);
            }
            case 'g': {
                int k2 = key();
                if (k2 == 'g') { *lines = true; y = count ? std::min((int)b.L.size(), count) - 1 : 0; x = first_nb(y); return true; }
                if (k2 == '_') { x = std::max(0, (int)b.L[y].size() - 1); return true; }
                return false;
            }
        }
        return false;
    }

    int first_nb(int y) const
    {
        const std::string &l = b.L[y];
        int x = 0;
        while (x < (int)l.size() && (l[x] == ' ' || l[x] == '\t')) x++;
        return x;
    }

    // apply an operator over a range
    void apply(int op, Range r)
    {
        if (r.y0 > r.y1 || (r.y0 == r.y1 && r.x0 > r.x1)) { std::swap(r.y0, r.y1); std::swap(r.x0, r.x1); }
        if (op == '>' || op == '<') {
            b.snapshot();
            for (int y = r.y0; y <= r.y1; y++) {
                if (op == '>') { if (!b.L[y].empty()) b.L[y].insert(0, "\t"); }
                else {
                    std::string &l = b.L[y];
                    if (!l.empty() && l[0] == '\t') l.erase(0, 1);
                    else { int k = 0; while (k < TAB && k < (int)l.size() && l[k] == ' ') k++; l.erase(0, k); }
                }
            }
            b.cy = r.y0;
            b.cx = first_nb(r.y0);
            b.modified = true;
            int n = r.y1 - r.y0 + 1;
            if (n > 2) set_msg(std::to_string(n) + " lines " + (op == '>' ? ">" : "<") + "ed 1 time");
            return;
        }
        if (r.lines) {
            reg.clear();
            for (int y = r.y0; y <= r.y1; y++) reg += b.L[y] + "\n";
            reg_lines = true;
            int n = r.y1 - r.y0 + 1;
            if (op == 'y') {
                if (n > 2) set_msg(std::to_string(n) + " lines yanked");
                b.cy = r.y0;
                return;
            }
            b.snapshot();
            if (op == 'c') {
                b.L.erase(b.L.begin() + r.y0 + 1, b.L.begin() + r.y1 + 1);
                std::string ind = b.L[r.y0].substr(0, first_nb(r.y0));
                b.L[r.y0] = ind;
                b.cy = r.y0;
                b.cx = (int)ind.size();
                mode = INSERT;
            } else {
                b.L.erase(b.L.begin() + r.y0, b.L.begin() + r.y1 + 1);
                if (b.L.empty()) b.L.push_back("");
                b.cy = std::min(r.y0, (int)b.L.size() - 1);
                b.cx = first_nb(b.cy);
                if (n > 2) set_msg(std::to_string(n) + " fewer lines");
            }
            b.modified = true;
            return;
        }
        int x1 = r.incl ? b.next(r.y1, r.x1) : r.x1;
        std::string text;
        if (r.y0 == r.y1) text = b.L[r.y0].substr(r.x0, x1 - r.x0);
        else {
            text = b.L[r.y0].substr(r.x0) + "\n";
            for (int y = r.y0 + 1; y < r.y1; y++) text += b.L[y] + "\n";
            text += b.L[r.y1].substr(0, x1);
        }
        reg = text;
        reg_lines = false;
        if (op == 'y') { b.cy = r.y0; b.cx = r.x0; return; }
        b.snapshot();
        std::string tail = b.L[r.y1].substr(std::min((size_t)x1, b.L[r.y1].size()));
        b.L[r.y0] = b.L[r.y0].substr(0, r.x0) + tail;
        if (r.y1 > r.y0) b.L.erase(b.L.begin() + r.y0 + 1, b.L.begin() + r.y1 + 1);
        b.cy = r.y0;
        b.cx = r.x0;
        b.modified = true;
        if (op == 'c') mode = INSERT;
    }

    void put(bool before, int count)
    {
        if (reg.empty()) return;
        b.snapshot();
        for (int c = 0; c < std::max(1, count); c++) {
            if (reg_lines) {
                auto ls = util::split(reg, '\n');
                ls.pop_back();
                int at = before ? b.cy : b.cy + 1;
                b.L.insert(b.L.begin() + at, ls.begin(), ls.end());
                b.cy = at;
                b.cx = first_nb(at);
            } else {
                int at = before || b.L[b.cy].empty() ? b.cx : b.next(b.cy, b.cx);
                auto ls = util::split(reg, '\n');
                std::string tail = b.L[b.cy].substr(at);
                b.L[b.cy] = b.L[b.cy].substr(0, at) + ls[0];
                for (size_t k = 1; k < ls.size(); k++) b.L.insert(b.L.begin() + b.cy + k, ls[k]);
                int ly = b.cy + (int)ls.size() - 1;
                b.cx = ls.size() == 1 ? at + (int)ls[0].size() - 1 : (int)b.L[ly].size() - 1;
                b.cy = ly;
                b.L[ly] += tail;
                if (b.cx < 0) b.cx = 0;
            }
        }
        b.modified = true;
    }

    // ---- ex commands
    bool write(const std::string &file, bool force, int y0 = -1, int y1 = -1)
    {
        std::string p = file.empty() ? b.path : file;
        if (p.empty()) { set_msg("E32: No file name", true); return false; }
        if (b.readonly && !force && file.empty()) { set_msg("E45: 'readonly' option is set (add ! to override)", true); return false; }
        std::string err;
        if (y0 >= 0) {
            std::string d;
            for (int y = y0; y <= y1 && y < (int)b.L.size(); y++) d += b.L[y] + "\n";
            int e = vfs::write_file(p, d);
            if (e) { set_msg("\"" + p + "\" E212: Can't open file for writing: " + os::errstr(e), true); return false; }
            set_msg("\"" + p + "\" " + std::to_string(y1 - y0 + 1) + "L written");
            return true;
        }
        bool isnew = !vfs::exists(p);
        if (b.save(p, &err)) { set_msg("\"" + p + "\" E212: Can't open file for writing: " + err, true); return false; }
        if (b.path.empty()) b.path = p;
        size_t bytes = b.text().size();
        set_msg("\"" + p + "\" " + (isnew ? "[New] " : "") + std::to_string(b.L.size()) + "L, " + std::to_string(bytes) + "B written");
        return true;
    }

    int parse_addr(const std::string &s, size_t &i)
    {
        int v = -1;
        if (i < s.size() && s[i] == '.') { v = b.cy; i++; }
        else if (i < s.size() && s[i] == '$') { v = (int)b.L.size() - 1; i++; }
        else if (i < s.size() && isdigit((unsigned char)s[i])) {
            int n = 0;
            while (i < s.size() && isdigit((unsigned char)s[i])) n = n * 10 + (s[i++] - '0');
            v = n - 1;
        }
        while (i < s.size() && (s[i] == '+' || s[i] == '-')) {
            char op = s[i++];
            int n = 0;
            bool any = false;
            while (i < s.size() && isdigit((unsigned char)s[i])) { n = n * 10 + (s[i++] - '0'); any = true; }
            if (!any) n = 1;
            if (v < 0) v = b.cy;
            v += op == '+' ? n : -n;
        }
        return v;
    }

    void substitute(const std::string &args, int y0, int y1)
    {
        if (args.empty()) { set_msg("E35: No previous regular expression", true); return; }
        char d = args[0];
        std::vector<std::string> parts;
        std::string cur;
        for (size_t k = 1; k < args.size(); k++) {
            if (args[k] == '\\' && k + 1 < args.size() && args[k + 1] == d) { cur += d; k++; continue; }
            if (args[k] == d) { parts.push_back(cur); cur.clear(); continue; }
            cur += args[k];
        }
        parts.push_back(cur);
        while (parts.size() < 3) parts.push_back("");
        std::string pat = parts[0].empty() ? last_search : parts[0], rep = parts[1], flags = parts[2];
        bool global = flags.find('g') != std::string::npos, icase = flags.find('i') != std::string::npos;
        last_search = pat;
        util::Regex re;
        int rf = icase ? util::RE_ICASE : 0;
        std::string p2 = pat;
        if (util::starts_with(p2, "\\v")) { p2 = p2.substr(2); rf |= util::RE_EXTENDED; }
        if (!re.compile(p2, rf)) { set_msg("E486: Pattern not found: " + pat, true); return; }
        b.snapshot();
        int subs = 0, lines = 0;
        for (int y = y0; y <= y1 && y < (int)b.L.size(); y++) {
            std::string &l = b.L[y];
            std::string o;
            size_t from = 0;
            util::Match m;
            bool any = false;
            while (from <= l.size() && re.search(l.data(), l.size(), from, &m, from > 0)) {
                o += l.substr(from, m.so[0] - from);
                for (size_t k = 0; k < rep.size(); k++) {
                    if (rep[k] == '\\' && k + 1 < rep.size()) {
                        char c = rep[++k];
                        if (c >= '0' && c <= '9') { int g = c - '0'; if (m.so[g] >= 0) o += l.substr(m.so[g], m.eo[g] - m.so[g]); }
                        else if (c == 'n' || c == 'r') o += '\n';
                        else if (c == 't') o += '\t';
                        else o += c;
                    } else if (rep[k] == '&') o += l.substr(m.so[0], m.eo[0] - m.so[0]);
                    else o += rep[k];
                }
                subs++;
                any = true;
                from = m.eo[0] > m.so[0] ? m.eo[0] : m.eo[0] + 1;
                if (m.eo[0] == m.so[0] && (size_t)m.so[0] < l.size()) o += l[m.so[0]];
                if (!global) break;
            }
            if (!any) continue;
            if (from < l.size()) o += l.substr(from);
            lines++;
            // a \n in the replacement splits the line
            auto pieces = util::split(o, '\n');
            l = pieces[0];
            for (size_t k = 1; k < pieces.size(); k++) { b.L.insert(b.L.begin() + y + k, pieces[k]); y1++; }
            y += (int)pieces.size() - 1;
            b.cy = y;
        }
        if (!subs) { b.undo.pop_back(); set_msg("E486: Pattern not found: " + pat, true); return; }
        b.modified = true;
        b.cx = first_nb(b.cy);
        if (subs > 2) set_msg(std::to_string(subs) + " substitution" + (subs == 1 ? "" : "s") + " on " + std::to_string(lines) + " line" + (lines == 1 ? "" : "s"));
    }

    std::string run_cmd_output(const std::string &c)
    {
        os::FileP rd, wr;
        os::make_pipe(&rd, &wr, 2048);
        int pid = os::spawn("bash", c, 20 * 1024, -1, [c]() { return sh::run_shell_command(c); }, [&](os::Proc *p) { p->fd[1] = wr; p->fd[2] = wr; });
        wr.reset();
        std::string o;
        char buf[256];
        long n;
        while ((n = rd->read(buf, sizeof buf)) > 0) o.append(buf, n);
        os::WaitResult r;
        if (pid > 0) os::wait(pid, &r, false, false);
        return o;
    }

    void ex(const std::string &line)
    {
        std::string s = util::trim(line);
        if (s.empty()) return;
        size_t i = 0;
        int y0 = -1, y1 = -1;
        if (s[0] == '%') { y0 = 0; y1 = (int)b.L.size() - 1; i = 1; }
        else {
            y0 = parse_addr(s, i);
            if (i < s.size() && s[i] == ',') { i++; y1 = parse_addr(s, i); }
            else y1 = y0;
        }
        std::string rest = s.substr(i);
        std::string cmd;
        size_t k = 0;
        while (k < rest.size() && isalpha((unsigned char)rest[k])) cmd += rest[k++];
        bool bang = k < rest.size() && rest[k] == '!';
        if (bang) k++;
        std::string arg = util::trim(rest.substr(k));
        if (cmd.empty() && !bang && y0 >= 0 && rest.empty()) { b.cy = std::min((int)b.L.size() - 1, std::max(0, y0)); b.cx = first_nb(b.cy); return; }
        if (cmd.empty() && rest.size() && rest[0] == '!') {
            // :!cmd
            std::string c = util::trim(rest.substr(1));
            os::out("\033[?1049l");
            os::flush();
            Raw *dummy = nullptr;
            (void)dummy;
            os::Termios t = os::tty_getattr();
            os::Termios cooked;
            os::tty_setattr(cooked);
            os::printf("\n");
            sh::run_shell_command(c);
            os::printf("\nPress ENTER or type command to continue");
            os::flush();
            os::tty_setattr(t);
            read_key();
            os::out("\033[?1049h");
            sc.invalidate();
            return;
        }
        if (cmd == "w" || cmd == "write" || cmd == "wq" || cmd == "x" || cmd == "xit" || cmd == "wa") {
            if (cmd == "x" && !b.modified && arg.empty()) { quit = true; return; }
            bool ok = (y0 >= 0 && s.find(',') != std::string::npos) ? write(arg, bang, y0, y1) : write(arg, bang);
            if (ok && (cmd == "wq" || cmd == "x" || cmd == "xit")) quit = true;
            return;
        }
        if (cmd == "q" || cmd == "quit" || cmd == "qa" || cmd == "qall") {
            if (b.modified && !bang) { set_msg("E37: No write since last change (add ! to override)", true); return; }
            quit = true;
            return;
        }
        if (cmd == "e" || cmd == "edit") {
            if (b.modified && !bang) { set_msg("E37: No write since last change (add ! to override)", true); return; }
            std::string p = arg.empty() ? b.path : arg;
            Buffer nb;
            int e = nb.load(p);
            if (e) { set_msg("\"" + p + "\" " + os::errstr(e), true); return; }
            nb.numbers = b.numbers;
            b = nb;
            set_msg("\"" + p + "\" " + (b.isnew ? "[New]" : std::to_string(b.L.size()) + "L"));
            return;
        }
        if (cmd == "r" || cmd == "read") {
            std::string d;
            if (!arg.empty() && arg[0] == '!') d = run_cmd_output(arg.substr(1));
            else {
                int e = vfs::read_file(arg, &d);
                if (e) { set_msg("E484: Can't open file " + arg, true); return; }
            }
            auto ls = util::split(d, '\n');
            if (!d.empty() && d.back() == '\n') ls.pop_back();
            b.snapshot();
            b.L.insert(b.L.begin() + b.cy + 1, ls.begin(), ls.end());
            b.modified = true;
            return;
        }
        if (cmd == "s" || cmd == "substitute") {
            if (y0 < 0) y0 = y1 = b.cy;
            substitute(rest.substr(cmd.size()), y0, y1);
            return;
        }
        if (cmd == "d" || cmd == "delete") {
            if (y0 < 0) y0 = y1 = b.cy;
            apply('d', {y0, 0, y1, 0, true, false});
            return;
        }
        if (cmd == "y" || cmd == "yank") {
            if (y0 < 0) y0 = y1 = b.cy;
            apply('y', {y0, 0, y1, 0, true, false});
            return;
        }
        if (cmd == "set" || cmd == "se") {
            for (auto &o : util::split_ws(arg)) {
                if (o == "nu" || o == "number") b.numbers = true;
                else if (o == "nonu" || o == "nonumber") b.numbers = false;
                else if (o == "hls" || o == "hlsearch") hlsearch = true;
                else if (o == "nohls" || o == "nohlsearch") hlsearch = false;
                else if (o == "ro" || o == "readonly") b.readonly = true;
                else if (o == "noro") b.readonly = false;
                else if (o == "ff=unix") b.crlf = false;
                else if (o == "ff=dos") b.crlf = true;
            }
            sc.invalidate();
            return;
        }
        if (cmd == "noh" || cmd == "nohlsearch") { last_search.clear(); return; }
        if (cmd == "syntax" || cmd == "sy" || cmd == "filetype" || cmd == "colorscheme") return;
        if (cmd == "u" || cmd == "undo") { if (!b.do_undo()) set_msg("Already at oldest change"); return; }
        if (cmd == "red" || cmd == "redo") { if (!b.do_redo()) set_msg("Already at newest change"); return; }
        if (cmd == "f" || cmd == "file") {
            set_msg("\"" + (b.path.empty() ? "[No Name]" : b.path) + "\" " + (b.modified ? "[Modified] " : "") + std::to_string(b.L.size()) + " lines --" + std::to_string(100 * (b.cy + 1) / (int)b.L.size()) + "%--");
            return;
        }
        if (cmd == "h" || cmd == "help") {
            set_msg("i insert  Esc normal  :w save  :q quit  :wq both  dd delete line  yy copy  p paste  u undo  /text search");
            return;
        }
        if (cmd.empty() && s[0] == '!') return;
        set_msg("E492: Not an editor command: " + s, true);
    }

    // ---- insert mode
    void insert_mode()
    {
        mode = INSERT;
        for (;;) {
            draw();
            int k = key();
            if (k == 27 || k == K_EOF || k == 3) {
                mode = NORMAL;
                if (b.cx > 0) b.cx = b.prev(b.cy, b.cx);
                return;
            }
            msg.clear();
            switch (k) {
                case '\n': {
                    std::string rest = b.L[b.cy].substr(b.cx);
                    b.L[b.cy].erase(b.cx);
                    b.L.insert(b.L.begin() + b.cy + 1, rest);
                    b.cy++;
                    b.cx = 0;
                    b.modified = true;
                    break;
                }
                case 8:
                    if (b.cx > 0) { int p = b.prev(b.cy, b.cx); b.L[b.cy].erase(p, b.cx - p); b.cx = p; b.modified = true; }
                    else if (b.cy > 0) { b.cx = (int)b.L[b.cy - 1].size(); b.L[b.cy - 1] += b.L[b.cy]; b.L.erase(b.L.begin() + b.cy); b.cy--; b.modified = true; }
                    break;
                case 23: { int p = b.cx; while (p > 0 && b.L[b.cy][p - 1] == ' ') p--; while (p > 0 && b.L[b.cy][p - 1] != ' ') p--; b.L[b.cy].erase(p, b.cx - p); b.cx = p; break; }
                case K_DEL: if (b.cx < (int)b.L[b.cy].size()) { b.L[b.cy].erase(b.cx, b.next(b.cy, b.cx) - b.cx); b.modified = true; } break;
                case K_LEFT: b.cx = b.prev(b.cy, b.cx); break;
                case K_RIGHT: b.cx = b.next(b.cy, b.cx); break;
                case K_UP: b.vmove(-1); break;
                case K_DOWN: b.vmove(1); break;
                case K_HOME: b.cx = 0; break;
                case K_END: b.cx = (int)b.L[b.cy].size(); break;
                default:
                    if (k == '\t' || (k >= 32 && k < 256)) {
                        std::string ch(1, (char)k);
                        if (mode == REPLACE && b.cx < (int)b.L[b.cy].size()) b.L[b.cy].erase(b.cx, b.next(b.cy, b.cx) - b.cx);
                        b.L[b.cy].insert(b.cx, ch);
                        b.cx += (int)ch.size();
                        b.modified = true;
                    }
            }
            b.clamp();
        }
    }

    void begin_change() { rec.clear(); recording = true; }
    void end_change() { recording = false; dot = rec; }

    void run()
    {
        Raw raw(true, false);
        alt_keys = false;
        {
            std::string info = b.path.empty() ? "" : "\"" + b.path + "\" ";
            if (b.isnew) info += "[New]";
            else info += std::to_string(b.L.size()) + "L, " + std::to_string(b.text().size()) + "B";
            if (b.readonly) info += " [readonly]";
            set_msg(info);
        }
        while (!quit) {
            b.clamp(mode == VISUAL || mode == VLINE ? true : false);
            draw();
            int k = key();
            if (k == K_EOF) break;
            if (k != ':' && k != '/' && k != '?') { msg.clear(); msg_err = false; }
            int count = 0;
            while ((k >= '1' && k <= '9') || (k == '0' && count)) { count = count * 10 + (k - '0'); k = key(); }
            if (mode == VISUAL || mode == VLINE) {
                int y = b.cy, x = b.cx;
                bool ln, inc;
                if (k == 27 || k == 3) { mode = NORMAL; continue; }
                if (k == 'v' || k == 'V') { mode = (mode == VISUAL) == (k == 'v') ? NORMAL : k == 'v' ? VISUAL : VLINE; continue; }
                if (k == 'd' || k == 'x' || k == 'y' || k == 'c' || k == '>' || k == '<' || k == 'D' || k == 'X' || k == 'Y') {
                    int op = k == 'x' || k == 'D' || k == 'X' ? 'd' : k == 'Y' ? 'y' : k;
                    bool lines = mode == VLINE || k == 'D' || k == 'X' || k == 'Y' || op == '>' || op == '<';
                    Range r{vy, vx, b.cy, b.cx, lines, true};
                    if (r.y0 > r.y1 || (r.y0 == r.y1 && r.x0 > r.x1)) { std::swap(r.y0, r.y1); std::swap(r.x0, r.x1); }
                    mode = NORMAL;
                    apply(op, r);
                    if (mode == INSERT) insert_mode();
                    continue;
                }
                if (k == 'o') { std::swap(vy, b.cy); std::swap(vx, b.cx); continue; }
                if (k == ':') {
                    std::string c;
                    int a = std::min(vy, b.cy) + 1, z = std::max(vy, b.cy) + 1;
                    mode = NORMAL;
                    std::string pre = std::to_string(a) + "," + std::to_string(z);
                    if (cmdline(':', &c)) ex(pre + c);
                    continue;
                }
                if (motion(k, count, y, x, &ln, &inc, false)) { b.cy = y; b.cx = x; }
                continue;
            }
            switch (k) {
                case ':': {
                    std::string c;
                    if (cmdline(':', &c)) {
                        if (count) c = std::to_string(b.cy + 1) + ",.+" + std::to_string(count - 1) + c;
                        msg.clear();
                        msg_err = false;
                        ex(c);
                    }
                    break;
                }
                case '/': case '?': {
                    std::string q;
                    if (cmdline((char)k, &q)) {
                        if (!q.empty()) last_search = q;
                        search_back = k == '?';
                        int y = b.cy, x = b.cx;
                        msg.clear();
                        msg_err = false;
                        if (!last_search.empty() && search(last_search, search_back, y, x)) { b.cy = y; b.cx = x; if (!msg_err) set_msg(std::string(1, (char)k) + last_search); }
                    }
                    break;
                }
                case 'i': case 'a': case 'I': case 'A': case 'o': case 'O': {
                    begin_change();
                    rec.push_back(k);
                    b.snapshot();
                    if (k == 'a' && !b.L[b.cy].empty()) b.cx = b.next(b.cy, b.cx);
                    if (k == 'I') b.cx = first_nb(b.cy);
                    if (k == 'A') b.cx = (int)b.L[b.cy].size();
                    if (k == 'o') { b.L.insert(b.L.begin() + b.cy + 1, ""); b.cy++; b.cx = 0; b.modified = true; }
                    if (k == 'O') { b.L.insert(b.L.begin() + b.cy, ""); b.cx = 0; b.modified = true; }
                    insert_mode();
                    end_change();
                    break;
                }
                case 'R': begin_change(); rec.push_back(k); b.snapshot(); mode = REPLACE; insert_mode(); end_change(); break;
                case 'v': mode = VISUAL; vy = b.cy; vx = b.cx; break;
                case 'V': mode = VLINE; vy = b.cy; vx = 0; break;
                case 'x': case K_DEL: {
                    begin_change();
                    rec.push_back('x');
                    if (b.L[b.cy].empty()) { end_change(); break; }
                    int e = b.cx;
                    for (int c = 0; c < std::max(1, count); c++) e = b.next(b.cy, e);
                    apply('d', {b.cy, b.cx, b.cy, e, false, false});
                    end_change();
                    break;
                }
                case 'X': if (b.cx > 0) { int s2 = b.cx; for (int c = 0; c < std::max(1, count) && s2 > 0; c++) s2 = b.prev(b.cy, s2); apply('d', {b.cy, s2, b.cy, b.cx, false, false}); } break;
                case 's': begin_change(); rec.push_back('s'); { int e = b.cx; for (int c = 0; c < std::max(1, count); c++) e = b.next(b.cy, e); apply('c', {b.cy, b.cx, b.cy, e, false, false}); } insert_mode(); end_change(); break;
                case 'S': begin_change(); rec.push_back('S'); apply('c', {b.cy, 0, b.cy + std::max(1, count) - 1 < (int)b.L.size() ? b.cy + std::max(1, count) - 1 : (int)b.L.size() - 1, 0, true, false}); insert_mode(); end_change(); break;
                case 'D': apply('d', {b.cy, b.cx, b.cy, (int)b.L[b.cy].size(), false, false}); break;
                case 'C': begin_change(); rec.push_back('C'); apply('c', {b.cy, b.cx, b.cy, (int)b.L[b.cy].size(), false, false}); insert_mode(); end_change(); break;
                case 'Y': apply('y', {b.cy, 0, std::min((int)b.L.size() - 1, b.cy + std::max(1, count) - 1), 0, true, false}); break;
                case 'p': case 'P': put(k == 'P', count); break;
                case 'J':
                    for (int c = 0; c < std::max(1, count - 1) && b.cy + 1 < (int)b.L.size(); c++) {
                        if (!c) b.snapshot();
                        std::string nx = util::trim(b.L[b.cy + 1]);
                        b.cx = (int)b.L[b.cy].size();
                        b.L[b.cy] += (b.L[b.cy].empty() || nx.empty() ? "" : " ") + nx;
                        b.L.erase(b.L.begin() + b.cy + 1);
                        b.modified = true;
                    }
                    break;
                case 'r': {
                    int ch = key();
                    if (ch == 27 || b.L[b.cy].empty()) break;
                    b.snapshot();
                    for (int c = 0; c < std::max(1, count) && b.cx < (int)b.L[b.cy].size(); c++) {
                        b.L[b.cy].replace(b.cx, b.next(b.cy, b.cx) - b.cx, std::string(1, (char)ch));
                        if (c + 1 < std::max(1, count)) b.cx++;
                    }
                    b.modified = true;
                    break;
                }
                case '~': {
                    if (b.L[b.cy].empty()) break;
                    b.snapshot();
                    for (int c = 0; c < std::max(1, count) && b.cx < (int)b.L[b.cy].size(); c++) {
                        char &ch = b.L[b.cy][b.cx];
                        ch = isupper((unsigned char)ch) ? (char)tolower((unsigned char)ch) : (char)toupper((unsigned char)ch);
                        b.cx++;
                    }
                    b.modified = true;
                    break;
                }
                case 'u': if (!b.do_undo()) set_msg("Already at oldest change"); break;
                case 18: if (!b.do_redo()) set_msg("Already at newest change"); break;
                case '.': if (!dot.empty()) pending = dot; break;
                case 'Z': { int k2 = key(); if (k2 == 'Z') { if (b.modified && !write("", false)) break; quit = true; } else if (k2 == 'Q') quit = true; break; }
                case 7: ex("f"); break;   // ^G
                case 12: sc.invalidate(); break;
                case 6: case K_PGDN: b.cy = std::min((int)b.L.size() - 1, b.cy + height() - 2); b.top = std::min(std::max(0, (int)b.L.size() - 1), b.top + height() - 2); break;
                case 2: case K_PGUP: b.cy = std::max(0, b.cy - (height() - 2)); b.top = std::max(0, b.top - (height() - 2)); break;
                case 4: b.cy = std::min((int)b.L.size() - 1, b.cy + height() / 2); b.top = std::min(std::max(0, (int)b.L.size() - 1), b.top + height() / 2); break;
                case 21: b.cy = std::max(0, b.cy - height() / 2); b.top = std::max(0, b.top - height() / 2); break;
                case 'd': case 'c': case 'y': case '>': case '<': {
                    int op = k;
                    begin_change();
                    rec.push_back(op);
                    int k2 = key();
                    int c2 = 0;
                    while ((k2 >= '1' && k2 <= '9') || (k2 == '0' && c2)) { c2 = c2 * 10 + (k2 - '0'); k2 = key(); }
                    int n = std::max(1, count) * std::max(1, c2);
                    if (k2 == op) {   // dd yy cc >> <<
                        int y1 = std::min((int)b.L.size() - 1, b.cy + n - 1);
                        apply(op, {b.cy, 0, y1, 0, true, false});
                    } else if (k2 == 'i' || k2 == 'a') {
                        int obj = key();
                        if (obj == 'w' || obj == 'W') {
                            const std::string &l = b.L[b.cy];
                            int s2 = b.cx, e = b.cx;
                            int c0 = cls(b.cy, b.cx);
                            while (s2 > 0 && cls(b.cy, s2 - 1) == c0) s2--;
                            while (e < (int)l.size() && cls(b.cy, e) == c0) e++;
                            if (k2 == 'a') while (e < (int)l.size() && l[e] == ' ') e++;
                            apply(op, {b.cy, s2, b.cy, e, false, false});
                        } else if (strchr("\"'`([{<)]}>", obj)) {
                            char open = obj == ')' ? '(' : obj == ']' ? '[' : obj == '}' ? '{' : obj == '>' ? '<' : (char)obj;
                            char close = open == '(' ? ')' : open == '[' ? ']' : open == '{' ? '}' : open == '<' ? '>' : open;
                            const std::string &l = b.L[b.cy];
                            size_t s2 = l.rfind(open, b.cx);
                            size_t e = s2 == std::string::npos ? std::string::npos : l.find(close, std::max((size_t)b.cx, s2 + 1));
                            if (s2 != std::string::npos && e != std::string::npos) {
                                if (k2 == 'i') apply(op, {b.cy, (int)s2 + 1, b.cy, (int)e, false, false});
                                else apply(op, {b.cy, (int)s2, b.cy, (int)e + 1, false, false});
                            }
                        }
                    } else {
                        int y = b.cy, x = b.cx;
                        bool ln, inc;
                        if (k2 == 'w' && op == 'c') k2 = 'e';   // cw acts like ce
                        if (motion(k2, (count || c2) ? n : 0, y, x, &ln, &inc, true)) {
                            if (k2 == 'e' && op == 'c') inc = true;
                            apply(op, {b.cy, b.cx, y, x, ln, inc});
                        }
                    }
                    if (mode == INSERT) insert_mode();
                    end_change();
                    break;
                }
                default: {
                    int y = b.cy, x = b.cx;
                    bool ln, inc;
                    if (motion(k, count, y, x, &ln, &inc, false)) {
                        if (k != 'j' && k != 'k' && k != K_UP && k != K_DOWN && k != 14 && k != 16) b.want = -1;
                        if (k == 'j' || k == 'k' || k == K_UP || k == K_DOWN || k == 14 || k == 16) { b.vmove(y - b.cy); }
                        else { b.cy = y; b.cx = x; }
                    } else if (k != 27 && k != 'n' && k != 'N' && k != '*' && k != '#') {
                        // unknown key: vim beeps
                        os::out("\a");
                    }
                }
            }
        }
    }
};

}  // namespace

DCMD(nano, 24, "Nano's ANOther editor, an enhanced free Pico clone")
{
    Nano n;
    int line = 0;
    std::string file;
    bool numbers = false, view = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a[0] == '+') line = atoi(a.c_str() + 1);
        else if (a == "-l" || a == "--linenumbers") numbers = true;
        else if (a == "-v" || a == "--view") view = true;
        else if (a[0] == '-') continue;
        else file = a;
    }
    if (!os::isatty(0) || !os::isatty(1)) { eprintf("Too many errors from stdin\n"); return 1; }
    if (!file.empty()) {
        int e = n.b.load(file);
        if (e) { eprintf("nano: %s: %s\n", file.c_str(), os::errstr(e)); return 1; }
        if (vfs::isdir(file)) { eprintf("\"%s\" is a directory\n", file.c_str()); return 1; }
    }
    n.b.numbers = numbers;
    if (view) n.b.readonly = true;
    if (line > 0) { n.b.cy = line - 1; n.b.clamp(); }
    n.run();
    return 0;
}

static int vi_main(int argc, char **argv)
{
    Vi v;
    std::string file;
    int line = 0;
    bool readonly = false;
    std::string cmd;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "+") line = -1;
        else if (a[0] == '+' && isdigit((unsigned char)a[1])) line = atoi(a.c_str() + 1);
        else if (a[0] == '+' && a[1] == '/') cmd = a.substr(1);
        else if (a == "-R") readonly = true;
        else if (a == "-c" && i + 1 < argc) cmd = argv[++i];
        else if (a[0] == '-') continue;
        else if (file.empty()) file = a;
    }
    if (!os::isatty(0) || !os::isatty(1)) { eprintf("Vim: Warning: Output is not to a terminal\n"); }
    if (!file.empty()) {
        if (vfs::isdir(file)) { eprintf("\"%s\" is a directory\n", file.c_str()); return 1; }
        int e = v.b.load(file);
        if (e) { eprintf("vi: %s: %s\n", file.c_str(), os::errstr(e)); return 1; }
    }
    if (readonly || !strcmp(vfs::basename(argv[0]).c_str(), "view")) v.b.readonly = true;
    if (line == -1) v.b.cy = (int)v.b.L.size() - 1;
    else if (line > 0) v.b.cy = line - 1;
    v.b.clamp(false);
    if (!cmd.empty()) {
        if (cmd[0] == '/') { v.last_search = cmd.substr(1); int y = 0, x = 0; if (v.search(v.last_search, false, y, x)) { v.b.cy = y; v.b.cx = x; } }
        else v.ex(cmd);
    }
    v.run();
    return 0;
}
DCMD(vi, 24, "Vi IMproved-compatible text editor") { return vi_main(argc, argv); }
DCMD_ALIAS(vim_, "vim", cmd_vi, 24, "Vi IMproved-compatible text editor")
DCMD_ALIAS(view_, "view", cmd_vi, 24, "read-only vi")
