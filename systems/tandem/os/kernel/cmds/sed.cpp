// sed: the stream editor (POSIX commands plus the GNU extensions in common use).
#include "common.h"
#include <string.h>
#include <stdlib.h>
#include <map>
#include <memory>

using namespace cmd;

int sed_eval(const std::string &cmd, std::string *res);

namespace {

struct Addr {
    enum T { NONE, LINE, LAST, RE, STEP, ZERO } t = NONE;
    long n = 0, step = 0;
    std::shared_ptr<util::Regex> re;
    bool empty_re = false;
};

struct SCmd {
    Addr a1, a2;
    enum { A2_NONE, A2_ADDR, A2_PLUS, A2_TILDE } a2kind = A2_NONE;
    long a2n = 0;
    bool neg = false;
    char c = 0;
    // s
    std::shared_ptr<util::Regex> re;
    bool re_empty = false;
    std::string rep, text, label, file;
    bool g = false, p = false, print_cnt = false, icase = false, eval = false;
    long nth = 1;
    std::string wfile;
    std::string y_from, y_to;
    int code = 0;
    int jump = -1;   // block end / branch target index
    // range state
    bool in_range = false;
    long range_end = 0;
};

struct Sed {
    std::vector<SCmd> prog;
    bool quiet = false, extended = false, inplace = false, separate = false, zero = false, posix = false;
    std::string suffix;
    std::shared_ptr<util::Regex> last_re;
    std::map<std::string, os::FileP> wfiles;
    std::string err;

    int reflags() const { return extended ? util::RE_EXTENDED : 0; }

    // ---- parsing
    std::string src;
    size_t i = 0;

    bool fail(const std::string &m) { if (err.empty()) err = m; return false; }
    void ws() { while (i < src.size() && (src[i] == ' ' || src[i] == '\t')) i++; }

    bool read_delim(char d, std::string *out, bool is_re)
    {
        out->clear();
        while (i < src.size()) {
            char c = src[i];
            if (c == '\\' && i + 1 < src.size()) {
                char e = src[i + 1];
                if (e == d) { *out += d; i += 2; continue; }
                if (e == 'n' && !is_re) { *out += '\n'; i += 2; continue; }
                if (e == 'n' && is_re) { *out += "\\n"; i += 2; continue; }
                if (e == 't') { *out += is_re ? "\\t" : "\t"; i += 2; continue; }
                *out += c;
                *out += e;
                i += 2;
                continue;
            }
            if (c == '\n' && !is_re) { *out += c; i++; continue; }
            if (c == d) { i++; return true; }
            if (is_re && c == '[') {
                // copy a bracket expression verbatim (the delimiter is literal inside)
                size_t j = i + 1;
                if (j < src.size() && src[j] == '^') j++;
                if (j < src.size() && src[j] == ']') j++;
                while (j < src.size() && src[j] != ']') j++;
                if (j < src.size()) { *out += src.substr(i, j - i + 1); i = j + 1; continue; }
            }
            *out += c;
            i++;
        }
        return fail(std::string("unterminated `") + (is_re ? "s" : "y") + "' command");
    }

    std::shared_ptr<util::Regex> compile(const std::string &pat, bool icase, bool *empty)
    {
        *empty = pat.empty();
        if (pat.empty()) return nullptr;
        auto r = std::make_shared<util::Regex>();
        std::string e;
        if (!r->compile(pat, reflags() | (icase ? util::RE_ICASE : 0) | util::RE_NEWLINE * 0, &e)) { fail(e); return nullptr; }
        return r;
    }

    bool parse_addr(Addr *a)
    {
        ws();
        if (i >= src.size()) return true;
        char c = src[i];
        if (isdigit((unsigned char)c)) {
            long n = 0;
            while (i < src.size() && isdigit((unsigned char)src[i])) n = n * 10 + (src[i++] - '0');
            if (i < src.size() && src[i] == '~') {
                i++;
                long st = 0;
                while (i < src.size() && isdigit((unsigned char)src[i])) st = st * 10 + (src[i++] - '0');
                a->t = Addr::STEP;
                a->n = n;
                a->step = st;
                return true;
            }
            a->t = n == 0 ? Addr::ZERO : Addr::LINE;
            a->n = n;
            return true;
        }
        if (c == '$') { a->t = Addr::LAST; i++; return true; }
        if (c == '/' || c == '\\') {
            char d = '/';
            if (c == '\\') { i++; if (i >= src.size()) return fail("unexpected `,'"); d = src[i]; }
            i++;
            std::string pat;
            if (!read_delim(d, &pat, true)) return false;
            bool ic = false;
            while (i < src.size() && (src[i] == 'I' || src[i] == 'M')) { if (src[i] == 'I') ic = true; i++; }
            a->t = Addr::RE;
            a->re = compile(pat, ic, &a->empty_re);
            return err.empty();
        }
        return true;
    }

    std::string read_label()
    {
        ws();
        std::string l;
        while (i < src.size() && src[i] != ';' && src[i] != '\n' && src[i] != '}') l += src[i++];
        while (!l.empty() && isspace((unsigned char)l.back())) l.pop_back();
        return l;
    }

    std::string read_text()
    {
        // a\ text  or  a text (GNU): up to the end of the line; \ at end continues
        ws();
        if (i < src.size() && src[i] == '\\') { i++; if (i < src.size() && src[i] == '\n') i++; }
        std::string t;
        while (i < src.size() && src[i] != '\n') {
            if (src[i] == '\\' && i + 1 < src.size()) {
                if (src[i + 1] == '\n') { t += '\n'; i += 2; continue; }
                t += src[i + 1];
                i += 2;
                continue;
            }
            t += src[i++];
        }
        return t;
    }

    bool parse(const std::string &script)
    {
        src = script;
        i = 0;
        std::vector<int> blocks;
        for (;;) {
            while (i < src.size() && (isspace((unsigned char)src[i]) || src[i] == ';')) i++;
            if (i >= src.size()) break;
            if (src[i] == '#') { while (i < src.size() && src[i] != '\n') i++; continue; }
            SCmd c;
            if (!parse_addr(&c.a1)) return false;
            ws();
            if (c.a1.t != Addr::NONE && i < src.size() && src[i] == ',') {
                i++;
                ws();
                if (i < src.size() && src[i] == '+') { i++; c.a2kind = SCmd::A2_PLUS; c.a2n = strtol(src.c_str() + i, nullptr, 10); while (i < src.size() && isdigit((unsigned char)src[i])) i++; }
                else if (i < src.size() && src[i] == '~') { i++; c.a2kind = SCmd::A2_TILDE; c.a2n = strtol(src.c_str() + i, nullptr, 10); while (i < src.size() && isdigit((unsigned char)src[i])) i++; }
                else { c.a2kind = SCmd::A2_ADDR; if (!parse_addr(&c.a2)) return false; if (c.a2.t == Addr::NONE) return fail("unexpected `,'"); }
            }
            ws();
            while (i < src.size() && src[i] == '!') { c.neg = true; i++; ws(); }
            if (i >= src.size()) return fail("missing command");
            c.c = src[i++];
            switch (c.c) {
                case '{': blocks.push_back((int)prog.size()); prog.push_back(c); continue;
                case '}':
                    if (blocks.empty()) return fail("unexpected `}'");
                    prog[blocks.back()].jump = (int)prog.size();
                    blocks.pop_back();
                    break;
                case 's': {
                    if (i >= src.size()) return fail("unterminated `s' command");
                    char d = src[i++];
                    std::string pat;
                    if (!read_delim(d, &pat, true) || !read_delim(d, &c.rep, false)) return false;
                    // flags
                    for (;;) {
                        if (i >= src.size()) break;
                        char f = src[i];
                        if (f == 'g') { c.g = true; i++; }
                        else if (f == 'p') { c.p = true; i++; }
                        else if (f == 'i' || f == 'I') { c.icase = true; i++; }
                        else if (f == 'e') { c.eval = true; i++; }
                        else if (f == 'm' || f == 'M') i++;
                        else if (isdigit((unsigned char)f)) { c.nth = strtol(src.c_str() + i, nullptr, 10); while (i < src.size() && isdigit((unsigned char)src[i])) i++; }
                        else if (f == 'w') { i++; c.wfile = read_label(); break; }
                        else break;
                    }
                    c.re = compile(pat, c.icase, &c.re_empty);
                    if (!err.empty()) return false;
                    break;
                }
                case 'y': {
                    if (i >= src.size()) return fail("unterminated `y' command");
                    char d = src[i++];
                    if (!read_delim(d, &c.y_from, false) || !read_delim(d, &c.y_to, false)) return false;
                    if (util::utf8_len(c.y_from) != util::utf8_len(c.y_to)) return fail("strings for `y' command are different lengths");
                    break;
                }
                case 'a': case 'i': case 'c': c.text = read_text(); break;
                case ':': c.label = read_label(); if (c.label.empty()) return fail("\":\" lacks a label"); break;
                case 'b': case 't': case 'T': c.label = read_label(); break;
                case 'r': case 'R': case 'w': case 'W': c.file = read_label(); break;
                case 'q': case 'Q': case 'l': case 'L': {
                    ws();
                    c.code = (int)strtol(src.c_str() + i, nullptr, 10);
                    while (i < src.size() && isdigit((unsigned char)src[i])) i++;
                    break;
                }
                case 'e': c.text = read_label(); break;
                case 'v': read_label(); c.c = '#'; break;
                case 'd': case 'D': case 'p': case 'P': case 'n': case 'N': case 'g': case 'G': case 'h': case 'H': case 'x': case '=': case 'z': case 'F': break;
                default: return fail(std::string("unknown command: `") + c.c + "'");
            }
            prog.push_back(c);
            ws();
            if (i < src.size() && src[i] == '}') continue;
            if (i < src.size() && src[i] != ';' && src[i] != '\n' && src[i] != '#') return fail(std::string("extra characters after command"));
        }
        if (!blocks.empty()) return fail("unmatched `{'");
        // resolve branch labels
        for (auto &c : prog) {
            if (c.c != 'b' && c.c != 't' && c.c != 'T') continue;
            if (c.label.empty()) { c.jump = (int)prog.size(); continue; }
            bool found = false;
            for (size_t k = 0; k < prog.size(); k++)
                if (prog[k].c == ':' && prog[k].label == c.label) { c.jump = (int)k; found = true; }
            if (!found) return fail("can't find label for jump to `" + c.label + "'");
        }
        return true;
    }

    // ---- execution
    std::string ps, hs;
    long line = 0;
    bool last_line = false;
    std::string append_q;   // text queued by a, r
    bool quit_now = false;
    int exit_code = 0;
    std::string *out = nullptr;

    bool re_match(const std::shared_ptr<util::Regex> &r, bool empty, const std::string &s, util::Match *m = nullptr)
    {
        std::shared_ptr<util::Regex> use = empty ? last_re : r;
        if (!use) return false;
        if (!empty) last_re = r;
        return use->search(s.data(), s.size(), 0, m);
    }

    bool addr_hit(const Addr &a, const std::string &s)
    {
        switch (a.t) {
            case Addr::NONE: return true;
            case Addr::LINE: return line == a.n;
            case Addr::ZERO: return false;
            case Addr::LAST: return last_line;
            case Addr::STEP: return a.step <= 0 ? line == a.n : (line >= a.n && (line - a.n) % a.step == 0);
            case Addr::RE: return re_match(a.re, a.empty_re, s);
        }
        return false;
    }

    bool selected(SCmd &c)
    {
        bool r;
        if (c.a1.t == Addr::NONE) r = true;
        else if (c.a2kind == SCmd::A2_NONE) r = addr_hit(c.a1, ps);
        else if (c.in_range) {
            r = true;
            bool end;
            if (c.a2kind == SCmd::A2_PLUS) end = line >= c.range_end;
            else if (c.a2kind == SCmd::A2_TILDE) end = c.a2n <= 0 || line % c.a2n == 0;
            else if (c.a2.t == Addr::LINE) end = line >= c.a2.n;
            else end = addr_hit(c.a2, ps);
            if (end) c.in_range = false;
        } else {
            bool start = c.a1.t == Addr::ZERO ? (line == 1) : addr_hit(c.a1, ps);
            if (c.a1.t == Addr::ZERO && c.a2kind == SCmd::A2_ADDR && c.a2.t == Addr::RE && addr_hit(c.a2, ps)) return !c.neg;
            if (start) {
                r = true;
                if (c.a2kind == SCmd::A2_PLUS) { c.range_end = line + c.a2n; c.in_range = c.a2n > 0; }
                else if (c.a2kind == SCmd::A2_TILDE) c.in_range = !(c.a2n <= 0 || line % c.a2n == 0);
                else if (c.a2.t == Addr::LINE) c.in_range = c.a2.n > line;
                else c.in_range = true;
            } else r = false;
        }
        return r != c.neg;
    }

    std::string subst_rep(const SCmd &c, const std::string &s, const util::Match &m)
    {
        std::string o;
        int caseconv = 0, one = 0;   // 1 lower, 2 upper
        auto add = [&](const std::string &t) {
            for (char ch : t) {
                char x = ch;
                if (one == 1) { x = (char)tolower((unsigned char)x); one = 0; }
                else if (one == 2) { x = (char)toupper((unsigned char)x); one = 0; }
                else if (caseconv == 1) x = (char)tolower((unsigned char)x);
                else if (caseconv == 2) x = (char)toupper((unsigned char)x);
                o += x;
            }
        };
        for (size_t k = 0; k < c.rep.size(); k++) {
            char ch = c.rep[k];
            if (ch == '\\' && k + 1 < c.rep.size()) {
                char e = c.rep[++k];
                if (e >= '0' && e <= '9') { int g = e - '0'; if (m.so[g] >= 0) add(s.substr(m.so[g], m.eo[g] - m.so[g])); }
                else if (e == 'n') o += '\n';
                else if (e == 't') o += '\t';
                else if (e == 'L') caseconv = 1;
                else if (e == 'U') caseconv = 2;
                else if (e == 'E') caseconv = 0;
                else if (e == 'l') one = 1;
                else if (e == 'u') one = 2;
                else if (e == '&') o += '&';
                else add(std::string(1, e));
            } else if (ch == '&') add(s.substr(m.so[0], m.eo[0] - m.so[0]));
            else add(std::string(1, ch));
        }
        return o;
    }

    bool do_subst(SCmd &c)
    {
        std::shared_ptr<util::Regex> r = c.re_empty ? last_re : c.re;
        if (!r) { err = "no previous regular expression"; return false; }
        if (!c.re_empty) last_re = c.re;
        std::string o;
        size_t from = 0;
        long count = 0;
        bool did = false;
        util::Match m;
        while (from <= ps.size() && r->search(ps.data(), ps.size(), from, &m, from > 0)) {
            count++;
            bool take = c.g ? count >= c.nth : count == c.nth;
            o += ps.substr(from, m.so[0] - from);
            if (take) { o += subst_rep(c, ps, m); did = true; }
            else o += ps.substr(m.so[0], m.eo[0] - m.so[0]);
            if (m.eo[0] == m.so[0]) {
                if ((size_t)m.so[0] < ps.size()) o += ps[m.so[0]];
                from = m.eo[0] + 1;
            } else from = m.eo[0];
            if (did && !c.g) break;
        }
        if (!did) return false;
        if (from < ps.size()) o += ps.substr(from);
        ps = o;
        if (c.eval) {
            std::string res;
            sed_eval(ps, &res);
            while (!res.empty() && res.back() == '\n') res.pop_back();
            ps = res;
        }
        if (c.p) *out += ps + (zero ? std::string(1, '\0') : "\n");
        if (!c.wfile.empty()) wr(c.wfile, ps + "\n");
        return true;
    }

    void wr(const std::string &f, const std::string &data)
    {
        if (f == "/dev/stdout") { *out += data; return; }
        if (f == "/dev/stderr") { os::eprintf("%s", data.c_str()); return; }
        auto it = wfiles.find(f);
        if (it == wfiles.end()) {
            os::FileP fp;
            if (vfs::open(f, os::WR | os::CREAT | os::TRUNC, &fp)) return;
            it = wfiles.emplace(f, fp).first;
        }
        it->second->write(data.data(), data.size());
    }

    std::string escape_l(const std::string &s, int width)
    {
        std::string o;
        int col = 0;
        auto put = [&](const std::string &t) {
            if (width > 1 && col + (int)t.size() > width - 1) { o += "\\\n"; col = 0; }
            o += t;
            col += (int)t.size();
        };
        for (unsigned char ch : s) {
            if (ch == '\\') put("\\\\");
            else if (ch == '\a') put("\\a");
            else if (ch == '\b') put("\\b");
            else if (ch == '\f') put("\\f");
            else if (ch == '\n') put("\\n");
            else if (ch == '\r') put("\\r");
            else if (ch == '\t') put("\\t");
            else if (ch == '\v') put("\\v");
            else if (ch < 32 || ch >= 127) put(os::format("\\%03o", ch));
            else put(std::string(1, (char)ch));
        }
        return o + "$\n";
    }

    // runs the script on the pattern space; returns false to end the cycle without autoprint
    // (D restarts). Input reading for n/N via the callback.
    std::function<bool(std::string *)> next_line;

    int cycle()
    {
        bool subst_flag = false;
        size_t pc = 0;
        bool autoprint = !quiet;
        for (;;) {
            if (pc >= prog.size()) break;
            SCmd &c = prog[pc];
            if (c.c == '}' || c.c == ':' || c.c == '#') { pc++; continue; }
            if (!selected(c)) {
                pc = c.c == '{' ? (size_t)c.jump + 1 : pc + 1;
                continue;
            }
            switch (c.c) {
                case '{': break;
                case 's': if (do_subst(c)) subst_flag = true; if (!err.empty()) return -1; break;
                case 'y': {
                    std::string r;
                    for (size_t k = 0; k < ps.size(); k++) {
                        size_t p = c.y_from.find(ps[k]);
                        r += p == std::string::npos ? ps[k] : c.y_to[p];
                    }
                    ps = r;
                    break;
                }
                case 'p': *out += ps + (zero ? std::string(1, '\0') : "\n"); break;
                case 'P': *out += ps.substr(0, ps.find('\n')) + "\n"; break;
                case 'd': return 0;
                case 'D': {
                    size_t nl = ps.find('\n');
                    if (nl == std::string::npos) return 0;
                    ps.erase(0, nl + 1);
                    flush_append();
                    pc = 0;
                    subst_flag = false;
                    continue;
                }
                case 'n': {
                    if (autoprint) *out += ps + "\n";
                    flush_append();
                    std::string l;
                    if (!next_line(&l)) { return 2; }
                    ps = l;
                    break;
                }
                case 'N': {
                    flush_append();
                    std::string l;
                    if (!next_line(&l)) { if (posix) return 0; return 1; }
                    ps += "\n" + l;
                    break;
                }
                case 'g': ps = hs; break;
                case 'G': ps += "\n" + hs; break;
                case 'h': hs = ps; break;
                case 'H': hs += "\n" + ps; break;
                case 'x': std::swap(ps, hs); break;
                case '=': *out += std::to_string(line) + "\n"; break;
                case 'l': *out += escape_l(ps, c.code ? c.code : 70); break;
                case 'a': append_q += c.text + "\n"; break;
                case 'i': *out += c.text + "\n"; break;
                case 'c':
                    if (c.a2kind == SCmd::A2_NONE || !c.in_range || c.neg) *out += c.text + "\n";
                    return 0;
                case 'r': { std::string d; if (vfs::read_file(c.file, &d) == 0) { append_q += d; if (!d.empty() && d.back() != '\n') append_q += "\n"; } break; }
                case 'R': break;
                case 'w': wr(c.file, ps + "\n"); break;
                case 'W': wr(c.file, ps.substr(0, ps.find('\n')) + "\n"); break;
                case 'z': ps.clear(); break;
                case 'F': *out += "-\n"; break;
                case 'e': {
                            std::string res;
                    sed_eval(c.text.empty() ? ps : c.text, &res);
                    if (c.text.empty()) { while (!res.empty() && res.back() == '\n') res.pop_back(); ps = res; }
                    else *out += res;
                    break;
                }
                case 'b': pc = c.jump; continue;
                case 't': if (subst_flag) { subst_flag = false; pc = c.jump; continue; } break;
                case 'T': if (!subst_flag) { pc = c.jump; continue; } subst_flag = false; break;
                case 'q': exit_code = c.code; quit_now = true; return 1;
                case 'Q': exit_code = c.code; quit_now = true; return 3;
            }
            pc++;
        }
        return 1;
    }

    void flush_append()
    {
        *out += append_q;
        append_q.clear();
    }
};

}  // namespace

int sed_eval(const std::string &cmd, std::string *res)
{
    extern int sed_run_shell(const std::string &, std::string *);
    return sed_run_shell(cmd, res);
}

#include "../shell/shell.h"
int sed_run_shell(const std::string &c, std::string *res)
{
    os::FileP rd, wr;
    os::make_pipe(&rd, &wr, 2048);
    int pid = os::spawn("bash", c, 20 * 1024, -1, [c]() { return sh::run_shell_command(c); }, [&](os::Proc *p) { p->fd[1] = wr; });
    wr.reset();
    char b[256];
    long n;
    while ((n = rd->read(b, sizeof b)) > 0) res->append(b, n);
    os::WaitResult r;
    if (pid > 0) os::wait(pid, &r, false, false);
    return r.status;
}

DCMD(sed, 16, "stream editor for filtering and transforming text")
{
    Sed s;
    std::string script;
    bool have_script = false;
    int i = 1;
    std::vector<std::string> files;
    for (; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--") { i++; break; }
        if (a == "-n" || a == "--quiet" || a == "--silent") s.quiet = true;
        else if (a == "-E" || a == "-r" || a == "--regexp-extended") s.extended = true;
        else if (a == "-s" || a == "--separate") s.separate = true;
        else if (a == "-z" || a == "--null-data") s.zero = true;
        else if (a == "--posix") s.posix = true;
        else if (a == "-u" || a == "--unbuffered") {}
        else if ((a == "-e" || a == "--expression") && i + 1 < argc) { script += std::string(argv[++i]) + "\n"; have_script = true; }
        else if (!a.compare(0, 13, "--expression=")) { script += a.substr(13) + "\n"; have_script = true; }
        else if ((a == "-f" || a == "--file") && i + 1 < argc) {
            std::string d;
            if (!slurp("sed", argv[++i], &d)) return 1;
            if (!d.compare(0, 2, "#n") && (d.size() == 2 || d[2] == '\n')) s.quiet = true;
            script += d + "\n";
            have_script = true;
        } else if (!a.compare(0, 2, "-i") || !a.compare(0, 9, "--in-place")) {
            s.inplace = true;
            s.separate = true;
            size_t eq = a.find('=');
            s.suffix = a.size() > 2 && a[1] == 'i' ? a.substr(2) : eq != std::string::npos ? a.substr(eq + 1) : "";
        } else if (a.size() > 1 && a[0] == '-' && a.find_first_not_of("nErsuz", 1) == std::string::npos) {
            for (char c : a.substr(1)) {
                if (c == 'n') s.quiet = true;
                else if (c == 'E' || c == 'r') s.extended = true;
                else if (c == 's') s.separate = true;
                else if (c == 'z') s.zero = true;
            }
        } else if (a.size() > 1 && a[0] == '-') { eprintf("sed: invalid option -- '%s'\n", a.c_str() + 1); eprintf("Usage: sed [OPTION]... {script-only-if-no-other-script} [input-file]...\n"); return 1; }
        else if (!have_script) { script = a; have_script = true; }
        else files.push_back(a);
    }
    for (; i < argc; i++) {
        if (!have_script) { script = argv[i]; have_script = true; }
        else files.push_back(argv[i]);
    }
    if (!have_script) { eprintf("Usage: sed [OPTION]... {script-only-if-no-other-script} [input-file]...\n"); return 1; }
    if (!s.parse(script)) { eprintf("sed: -e expression #1, char %zu: %s\n", s.i, s.err.c_str()); return 1; }
    if (files.empty()) {
        if (s.inplace) { eprintf("sed: no input files\n"); return 1; }
        files.push_back("-");
    }
    int r = 0;
    char eol = s.zero ? '\0' : '\n';
    auto run_stream = [&](std::vector<std::string> &names, std::string &outbuf, bool flush_live) -> bool {
        size_t fi = 0;
        std::shared_ptr<os::Reader> rd;
        std::string pending;
        bool have_pending = false;
        auto open_next = [&]() -> bool {
            while (fi < names.size()) {
                os::FileP f;
                if (!open_in("sed", names[fi++], &f)) { r = 2; continue; }
                rd = std::make_shared<os::Reader>(f);
                return true;
            }
            rd.reset();
            return false;
        };
        auto raw_next = [&](std::string *l) -> bool {
            for (;;) {
                if (!rd && !open_next()) return false;
                if (s.zero) {
                    std::string cur;
                    int c;
                    bool got = false;
                    while ((c = rd->getc()) >= 0) { got = true; if (c == 0) break; cur += (char)c; }
                    if (got) { *l = cur; return true; }
                } else if (rd->getline(*l)) return true;
                rd.reset();
            }
        };
        auto fetch = [&](std::string *l) -> bool {
            if (have_pending) { *l = pending; have_pending = false; }
            else if (!raw_next(l)) return false;
            s.line++;
            // look ahead to know if this is the last line
            have_pending = raw_next(&pending);
            s.last_line = !have_pending;
            return true;
        };
        s.next_line = fetch;
        s.out = &outbuf;
        std::string l;
        while (!s.quit_now && fetch(&l)) {
            s.ps = l;
            int res = s.cycle();
            if (res < 0) { eprintf("sed: %s\n", s.err.c_str()); return false; }
            if (res == 1 && !s.quiet) outbuf += s.ps + eol;
            if (res == 2 && !s.quiet) {}
            s.flush_append();
            if (flush_live && outbuf.size() > 1024) { out(outbuf); outbuf.clear(); }
            if (stop()) return false;
        }
        return true;
    };
    if (s.separate || s.inplace) {
        for (auto &f : files) {
            std::vector<std::string> one = {f};
            std::string o;
            s.line = 0;
            s.quit_now = false;
            if (!run_stream(one, o, !s.inplace)) return r ? r : 1;
            if (s.inplace) {
                if (!s.suffix.empty()) {
                    std::string bak = s.suffix.find('*') != std::string::npos ? s.suffix : f + s.suffix;
                    size_t star = bak.find('*');
                    if (star != std::string::npos) bak.replace(star, 1, vfs::basename(f));
                    std::string d;
                    vfs::read_file(f, &d);
                    vfs::write_file(bak, d);
                }
                int e = vfs::write_file(f, o);
                if (e) { eprintf("sed: couldn't open file %s: %s\n", f.c_str(), os::errstr(e)); r = 4; }
            } else out(o);
            if (s.quit_now) break;
        }
        return s.exit_code ? s.exit_code : r;
    }
    std::string o;
    if (!run_stream(files, o, true)) { out(o); return r ? r : 1; }
    out(o);
    return s.exit_code ? s.exit_code : r;
}
