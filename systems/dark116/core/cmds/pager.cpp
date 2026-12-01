// less, more, man.
#include "common.h"
#include "tui.h"
#include <string.h>
#include <stdlib.h>
#include <algorithm>

using namespace cmd;
using namespace tui;

namespace man { const char *page(const char *name); std::vector<std::string> names(); }

// Strip/convert backspace overstrike (man pages: "b\bb" bold, "_\bx" underline) into ANSI.
static std::string overstrike(const std::string &l)
{
    if (l.find('\b') == std::string::npos) return l;
    std::string o;
    for (size_t i = 0; i < l.size(); i++) {
        if (i + 2 < l.size() && l[i + 1] == '\b') {
            if (l[i] == '_') o += "\033[4m" + std::string(1, l[i + 2]) + "\033[24m";
            else o += "\033[1m" + std::string(1, l[i + 2]) + "\033[22m";
            i += 2;
            continue;
        }
        o += l[i];
    }
    return o;
}

static std::string plain_of(const std::string &l)
{
    std::string o;
    for (size_t i = 0; i < l.size(); i++) {
        if (l[i] == '\033' && i + 1 < l.size() && l[i + 1] == '[') {
            i += 2;
            while (i < l.size() && !(l[i] >= 0x40 && l[i] <= 0x7e)) i++;
            continue;
        }
        o += l[i];
    }
    return o;
}

namespace {
struct Pager {
    std::vector<std::string> lines;   // as given (may contain ANSI when raw)
    std::string name, prompt;
    bool raw = true, numbers = false, chop = false, quit_eof = false, quit_one = false;
    int top = 0;
    std::string pattern;
    bool back = false;
    std::string status;

    // wrapped rows of a line (when not chopping)
    std::vector<std::string> rows_of(const std::string &l, int w) const
    {
        std::string v = raw ? l : plain_of(l);
        // expand tabs
        std::string t;
        int col = 0;
        for (size_t i = 0; i < v.size(); i++) {
            if (v[i] == '\t') { int n = 8 - col % 8; t += std::string(n, ' '); col += n; continue; }
            if (v[i] == '\033') { size_t j = i + 1; if (j < v.size() && v[j] == '[') { j++; while (j < v.size() && !(v[j] >= 0x40 && v[j] <= 0x7e)) j++; } t += v.substr(i, j - i + 1); i = j; continue; }
            t += v[i];
            if (((unsigned char)v[i] & 0xC0) != 0x80) col++;
        }
        if (chop) return {t};
        std::vector<std::string> out;
        std::string cur;
        int c = 0;
        for (size_t i = 0; i < t.size(); i++) {
            if (t[i] == '\033') { size_t j = i + 1; if (j < t.size() && t[j] == '[') { j++; while (j < t.size() && !(t[j] >= 0x40 && t[j] <= 0x7e)) j++; } cur += t.substr(i, j - i + 1); i = j; continue; }
            if (((unsigned char)t[i] & 0xC0) != 0x80) {
                if (c == w) { out.push_back(cur); cur.clear(); c = 0; }
                c++;
            }
            cur += t[i];
        }
        out.push_back(cur);
        return out;
    }

    int run()
    {
        if (!os::isatty(1)) {
            for (auto &l : lines) { out(plain_of(l)); out("\n"); }
            return 0;
        }
        Screen sc;
        int H = sc.rows - 1;
        if (quit_one && (int)lines.size() <= H) {
            for (auto &l : lines) { out(l); out("\n"); }
            return 0;
        }
        Raw rawmode(true, true);
        int g = numbers ? 8 : 0;
        for (;;) {
            sc.resize();
            H = sc.rows - 1;
            int w = sc.cols - g;
            // build the screen from top
            int r = 0;
            int y = top;
            std::vector<int> hl;
            util::Regex re;
            bool hlok = !pattern.empty() && re.compile(pattern, util::RE_ICASE * 0);
            while (r < H) {
                if (y >= (int)lines.size()) { sc.put(r++, "\033[1m~\033[22m"); continue; }
                auto rs = rows_of(lines[y], w);
                for (size_t k = 0; k < rs.size() && r < H; k++) {
                    std::string row = rs[k];
                    if (hlok && row.find('\033') == std::string::npos) {
                        std::string o;
                        size_t from = 0;
                        util::Match m;
                        while (from < row.size() && re.search(row.data(), row.size(), from, &m, from > 0) && m.eo[0] > m.so[0]) {
                            o += row.substr(from, m.so[0] - from) + "\033[7m" + row.substr(m.so[0], m.eo[0] - m.so[0]) + "\033[27m";
                            from = m.eo[0];
                        }
                        row = o + row.substr(std::min(from, row.size()));
                    }
                    std::string pre = numbers ? (k == 0 ? os::format("%7d ", y + 1) : std::string(8, ' ')) : "";
                    sc.put(r++, pre + row);
                }
                y++;
            }
            bool at_end = y >= (int)lines.size();
            std::string st = status;
            if (st.empty()) {
                if (!prompt.empty()) st = prompt;
                else if (at_end) st = "(END)";
                else if (top == 0 && !name.empty()) st = name;
                else st = ":";
                if (!prompt.empty() && lines.size()) st += os::format(" line %d/%d (%s)", top + 1, (int)lines.size(), at_end ? "END" : (std::to_string(100 * y / (int)lines.size()) + "%").c_str());
            }
            sc.put(H, "\033[7m" + st + "\033[27m");
            sc.cur_r = H;
            sc.cur_c = std::min(sc.cols - 1, visible_width(st));
            sc.flush();
            status.clear();
            if (at_end && quit_eof) break;
            int k = read_key();
            int maxtop = std::max(0, (int)lines.size() - 1);
            if (k == K_EOF || k == 'q' || k == 'Q' || k == 'Z') break;
            switch (k) {
                case ' ': case 'f': case 6: case 22: case K_PGDN: top = std::min(maxtop, top + H - 1); break;
                case 'b': case 2: case K_ALT | 'v': case K_PGUP: top = std::max(0, top - (H - 1)); break;
                case 'd': case 4: top = std::min(maxtop, top + H / 2); break;
                case 'u': case 21: top = std::max(0, top - H / 2); break;
                case 'j': case 'e': case 5: case 14: case '\n': case K_DOWN: if (!at_end) top = std::min(maxtop, top + 1); break;
                case 'k': case 'y': case 25: case 16: case 11: case K_UP: top = std::max(0, top - 1); break;
                case 'g': case '<': case K_HOME: top = 0; break;
                case 'G': case '>': case K_END: top = std::max(0, (int)lines.size() - H); break;
                case 'h': case 'H':
                    status = "SUMMARY: q quit  space/f/PgDn next page  b/PgUp back  j/k line  g/G top/end  /pat ?pat search  n/N next";
                    break;
                case '-':
                    { int c2 = read_key(); if (c2 == 'N') numbers = !numbers, g = numbers ? 8 : 0; else if (c2 == 'S') chop = !chop; else if (c2 == 'i' || c2 == 'I') {} sc.invalidate(); }
                    break;
                case '/': case '?': {
                    std::string q;
                    for (;;) {
                        sc.put(H, std::string(1, (char)k) + q);
                        sc.cur_r = H;
                        sc.cur_c = 1 + (int)q.size();
                        sc.flush();
                        int c2 = read_key();
                        if (c2 == '\n') break;
                        if (c2 == 27 || c2 == 3 || c2 == K_EOF) { q = "\x01"; break; }
                        if (c2 == 8) { if (q.empty()) { q = "\x01"; break; } q.pop_back(); continue; }
                        if (c2 >= 32 && c2 < 256) q += (char)c2;
                    }
                    if (q == "\x01") break;
                    if (!q.empty()) pattern = q;
                    back = k == '?';
                }
                // fall through to search
                case 'n': case 'N': {
                    if (pattern.empty()) { status = "No previous regular expression"; break; }
                    util::Regex re2;
                    if (!re2.compile(pattern, 0)) { status = "Invalid pattern"; break; }
                    bool bk = (k == 'N') != back;
                    int start = top + (k == '/' || k == '?' ? (bk ? -1 : 1) : (bk ? -1 : 1));
                    if (k == '/' || k == '?') start = bk ? top - 1 : top + 1;
                    bool found = false;
                    for (int i = start; i >= 0 && i < (int)lines.size(); i += bk ? -1 : 1)
                        if (re2.search(plain_of(lines[i]))) { top = i; found = true; break; }
                    if (!found) status = "Pattern not found  (press RETURN)";
                    break;
                }
                case 12: case 'r': sc.invalidate(); break;
            }
        }
        return 0;
    }
};
}  // namespace

static bool load_lines(const char *cmd, const std::string &p, std::vector<std::string> &v)
{
    os::FileP f;
    if (!open_in(cmd, p, &f)) return false;
    os::Reader rd(f);
    std::string l;
    while (rd.getline(l)) {
        v.push_back(overstrike(l));
        if (v.size() > 100000) break;
        if (stop()) break;
    }
    return true;
}

DCMD(less, 16, "opposite of more (a pager)")
{
    Pager pg;
    pg.raw = false;
    std::vector<std::string> files;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-R" || a == "-r" || a == "--RAW-CONTROL-CHARS") pg.raw = true;
        else if (a == "-N" || a == "--LINE-NUMBERS") pg.numbers = true;
        else if (a == "-S" || a == "--chop-long-lines") pg.chop = true;
        else if (a == "-E" || a == "-e") pg.quit_eof = true;
        else if (a == "-F" || a == "--quit-if-one-screen") pg.quit_one = true;
        else if (a == "-X" || a == "-i" || a == "-I" || a == "-M" || a == "-m") {}
        else if (!a.compare(0, 2, "-P")) pg.prompt = a.substr(2);
        else if (a[0] == '-' && a.size() > 1) {
            for (char c : a.substr(1)) { if (c == 'R' || c == 'r') pg.raw = true; else if (c == 'N') pg.numbers = true; else if (c == 'S') pg.chop = true; else if (c == 'F') pg.quit_one = true; }
        } else files.push_back(a);
    }
    if (files.empty()) {
        if (os::isatty(0)) { eprintf("Missing filename (\"less --help\" for help)\n"); return 1; }
        files.push_back("-");
    }
    for (auto &f : files)
        if (!load_lines("less", f, pg.lines)) return 1;
    pg.name = files[0] == "-" ? "" : files[0];
    // the keyboard is the terminal even when the text came from a pipe
    os::FileP saved_in = os::get(0);
    if (!os::isatty(0)) os::set(0, os::tty());
    int r = pg.run();
    os::set(0, saved_in);
    return r;
}

DCMD(more, 12, "file perusal filter for crt viewing")
{
    std::vector<std::string> files = operands(argc, argv, 1);
    files.erase(std::remove_if(files.begin(), files.end(), [](const std::string &s) { return s[0] == '-' && s.size() > 1; }), files.end());
    if (files.empty()) files.push_back("-");
    std::vector<std::string> lines;
    for (auto &f : files)
        if (!load_lines("more", f, lines)) return 1;
    if (!os::isatty(1)) {
        for (auto &l : lines) { out(l); out("\n"); }
        return 0;
    }
    int rows, cols;
    os::tty_winsize(&rows, &cols);
    os::FileP in = os::isatty(0) ? os::get(0) : os::tty();
    os::Termios saved = os::tty_getattr();
    os::Termios t = saved;
    t.icanon = false;
    t.echo = false;
    os::tty_setattr(t);
    size_t i = 0;
    int page = rows - 1;
    while (i < lines.size()) {
        for (int k = 0; k < page && i < lines.size(); k++, i++) { out(lines[i]); out("\n"); }
        if (i >= lines.size()) break;
        os::printf("\033[7m--More--(%d%%)\033[27m", (int)(100 * i / lines.size()));
        os::flush();
        char c = 0;
        if (in->read(&c, 1) <= 0) break;
        out("\r\033[K");
        if (c == 'q' || c == 'Q') break;
        page = (c == '\n' || c == '\r') ? 1 : c == 'd' ? rows / 2 : rows - 1;
        if (c == 'b' && i > (size_t)(2 * (rows - 1))) { i -= 2 * (rows - 1); page = rows - 1; }
    }
    os::tty_setattr(saved);
    return 0;
}

// man page source format: lines; ".SH NAME" headings, ".B text" bold, ".I text" italic, ".TP" tagged
// paragraph, ".IP x" indent; everything else is text. Rendered with ANSI bold/underline.
static std::vector<std::string> render_man(const std::string &src, int width)
{
    std::vector<std::string> out;
    std::string para;
    int indent = 7;
    bool tagged = false;
    std::string tag;
    auto inline_fmt = [](const std::string &s) {
        // \fB..\fR and \fI..\fR
        std::string o;
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] == '\\' && i + 2 < s.size() && s[i + 1] == 'f') {
                char f = s[i + 2];
                o += f == 'B' ? "\033[1m" : f == 'I' ? "\033[4m" : "\033[0m";
                i += 2;
                continue;
            }
            if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == '-') { o += '-'; i++; continue; }
            o += s[i];
        }
        return o;
    };
    auto flush = [&]() {
        if (para.empty() && !tagged) return;
        std::string text = inline_fmt(util::trim(para));
        para.clear();
        int w = std::max(20, width - indent - 1);
        std::vector<std::string> words = util::split_ws(text);
        std::string line;
        bool first = true;
        auto emit = [&](const std::string &l) { out.push_back(std::string(indent, ' ') + l); };
        if (tagged) {
            std::string t = std::string(7, ' ') + inline_fmt(tag);
            int tw = visible_width(t);
            if (tw + 1 < indent && !words.empty()) {
                line = words[0];
                words.erase(words.begin());
                std::string pad(indent - tw, ' ');
                for (auto &wd : words) {
                    if (visible_width(line) + 1 + visible_width(wd) > w) { out.push_back(t + pad + line); t = std::string(indent, ' '); pad.clear(); line = wd; first = false; continue; }
                    line += " " + wd;
                }
                out.push_back(t + pad + line);
                tagged = false;
                return;
            }
            out.push_back(t);
            tagged = false;
        }
        for (auto &wd : words) {
            if (!line.empty() && visible_width(line) + 1 + visible_width(wd) > w) { emit(line); line = wd; continue; }
            line += (line.empty() ? "" : " ") + wd;
        }
        if (!line.empty()) emit(line);
        (void)first;
    };
    for (auto &l : util::split(src, '\n')) {
        if (l.compare(0, 4, ".SH ") == 0) {
            flush();
            if (!out.empty()) out.push_back("");
            out.push_back("\033[1m" + l.substr(4) + "\033[22m");
            indent = 7;
            continue;
        }
        if (l.compare(0, 4, ".SS ") == 0) { flush(); out.push_back("   \033[1m" + l.substr(4) + "\033[22m"); continue; }
        if (l == ".PP" || l == ".P" || l == ".LP") { flush(); out.push_back(""); indent = 7; continue; }
        if (l.compare(0, 3, ".TP") == 0 || l.compare(0, 3, ".IP") == 0) {
            flush();
            out.push_back("");
            indent = 14;
            if (l.compare(0, 3, ".IP") == 0 && l.size() > 4) { tagged = true; tag = l.substr(4); }
            else tagged = true, tag = "\x01";
            continue;
        }
        if (l == ".nf" || l == ".fi" || l == ".br") { flush(); continue; }
        if (l.compare(0, 3, ".B ") == 0) { if (tagged && tag == "\x01") { tag = "\\fB" + l.substr(3) + "\\fR"; continue; } para += " \\fB" + l.substr(3) + "\\fR"; continue; }
        if (l.compare(0, 3, ".I ") == 0) { if (tagged && tag == "\x01") { tag = "\\fI" + l.substr(3) + "\\fR"; continue; } para += " \\fI" + l.substr(3) + "\\fR"; continue; }
        if (!l.empty() && l[0] == ' ') { flush(); out.push_back(std::string(indent, ' ') + inline_fmt(l)); continue; }
        if (tagged && tag == "\x01") { tag = l; continue; }
        para += " " + l;
    }
    flush();
    return out;
}

DCMD(man, 16, "an interface to the system reference manuals")
{
    bool apropos = false, whatis = false;
    std::vector<std::string> names;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-k") apropos = true;
        else if (a == "-f") whatis = true;
        else if (a[0] == '-') continue;
        else if (isdigit((unsigned char)a[0]) && a.size() == 1) continue;   // section number
        else names.push_back(a);
    }
    if (names.empty()) { eprintf("What manual page do you want?\nFor example, try 'man man'.\n"); return 1; }
    if (apropos || whatis) {
        int r = 1;
        for (const os::Cmd *c = os::first_cmd(); c; c = c->next) {
            bool hit = whatis ? names[0] == c->name : (std::string(c->name).find(names[0]) != std::string::npos || util::lower(c->summary).find(util::lower(names[0])) != std::string::npos);
            if (hit) { os::printf("%s (1)%*s- %s\n", c->name, std::max(1, 16 - (int)strlen(c->name)), "", c->summary); r = 0; }
        }
        if (r) eprintf("%s: nothing appropriate.\n", names[0].c_str());
        return r;
    }
    const std::string &n = names[0];
    const char *src = man::page(n.c_str());
    std::string text;
    const os::Cmd *c = os::find_cmd(n.c_str());
    if (src) text = src;
    else if (c) text = ".SH NAME\n" + n + " \\- " + c->summary + "\n.SH DESCRIPTION\nThis program is part of dark116 OS. Its options follow the GNU/Linux program of the same name; run \\fB" + n + " --help\\fR where supported.\n";
    else { eprintf("No manual entry for %s\n", n.c_str()); return 16; }
    int cols = term_cols();
    std::string title = util::upper(n) + "(1)";
    std::string mid = "User Commands";
    int pad = std::max(1, (cols - 2 * (int)title.size() - (int)mid.size()) / 2);
    Pager pg;
    pg.lines.push_back(title + std::string(pad, ' ') + mid + std::string(pad, ' ') + title);
    pg.lines.push_back("");
    for (auto &l : render_man(text, cols)) pg.lines.push_back(l);
    pg.lines.push_back("");
    pg.lines.push_back("dark116 OS 1.0" + std::string(std::max(1, cols - 14 - (int)title.size()), ' ') + title);
    pg.raw = true;
    pg.prompt = " Manual page " + n + "(1)";
    return pg.run();
}

DCMD(apropos, 8, "search the manual page names and descriptions")
{
    std::vector<char *> a = {(char *)"man", (char *)"-k"};
    for (int i = 1; i < argc; i++) a.push_back(argv[i]);
    a.push_back(nullptr);
    return cmd_man((int)a.size() - 1, a.data());
}
DCMD(whatis, 8, "display one-line manual page descriptions")
{
    std::vector<char *> a = {(char *)"man", (char *)"-f"};
    for (int i = 1; i < argc; i++) a.push_back(argv[i]);
    a.push_back(nullptr);
    return cmd_man((int)a.size() - 1, a.data());
}
