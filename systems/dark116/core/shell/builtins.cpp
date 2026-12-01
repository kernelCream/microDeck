// Shell builtins.
#include "shell.h"
#include "../vfs.h"
#include "../util.h"
#include "../users.h"
#include "../procfs.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>
#include <algorithm>

namespace sh {

using Args = std::vector<std::string>;

static int berr(Shell &sh, const std::string &cmd, const std::string &msg, int code = 1)
{
    os::eprintf("%s: %s: %s\n", sh.arg0.c_str(), cmd.c_str(), msg.c_str());
    return code;
}

// ---------------------------------------------------------------- echo / printf / test (also /usr/bin)
int do_echo(const Args &a)
{
    size_t i = 1;
    bool nl = true, esc = false;
    for (; i < a.size(); i++) {
        const std::string &s = a[i];
        if (s.size() < 2 || s[0] != '-' || s.find_first_not_of("neE", 1) != std::string::npos) break;
        for (size_t k = 1; k < s.size(); k++) {
            if (s[k] == 'n') nl = false;
            else if (s[k] == 'e') esc = true;
            else esc = false;
        }
    }
    std::string out;
    for (size_t k = i; k < a.size(); k++) {
        if (k > i) out += ' ';
        if (esc) {
            bool stop;
            out += util::unescape(a[k], &stop);
            if (stop) { os::out(out); return 0; }
        } else out += a[k];
    }
    if (nl) out += '\n';
    os::out(out);
    return 0;
}

static std::string q_quote(const std::string &s)
{
    if (s.empty()) return "''";
    bool plain = true;
    for (unsigned char c : s)
        if (!(isalnum(c) || strchr("@%+=:,./-_", c))) plain = false;
    if (plain) return s;
    bool ctl = false;
    for (unsigned char c : s)
        if (c < 32 || c == 127) ctl = true;
    if (ctl) {
        std::string o = "$'";
        for (unsigned char c : s) {
            if (c == '\n') o += "\\n";
            else if (c == '\t') o += "\\t";
            else if (c == '\r') o += "\\r";
            else if (c == 27) o += "\\E";
            else if (c < 32 || c == 127) o += os::format("\\%03o", c);
            else if (c == '\'' || c == '\\') { o += '\\'; o += (char)c; }
            else o += (char)c;
        }
        return o + "'";
    }
    std::string o;
    for (unsigned char c : s) {
        if (!(isalnum(c) || strchr("@%+=:,./-_", c))) o += '\\';
        o += (char)c;
    }
    return o;
}

int do_printf(const Args &a, std::string *outp)
{
    if (a.size() < 2) {
        os::eprintf("printf: usage: printf [-v var] format [arguments]\n");
        return 2;
    }
    std::string fmt = a[1];
    size_t ai = 2;
    std::string out;
    int ret = 0;
    auto next_arg = [&](bool *had) -> std::string {
        if (ai < a.size()) { *had = true; return a[ai++]; }
        *had = false;
        return "";
    };
    auto num_arg = [&](const std::string &s, long long *v) -> bool {
        if (s.empty()) { *v = 0; return true; }
        if ((s[0] == '\'' || s[0] == '"') && s.size() >= 2) { *v = (unsigned char)s[1]; return true; }
        char *e;
        errno = 0;
        long long r = strtoll(s.c_str(), &e, 0);
        if (*e || errno) {
            os::eprintf("printf: %s: invalid number\n", s.c_str());
            ret = 1;
            *v = r;
            return false;
        }
        *v = r;
        return true;
    };
    do {
        size_t start_ai = ai;
        for (size_t i = 0; i < fmt.size(); i++) {
            char c = fmt[i];
            if (c == '\\') {
                // one escape
                size_t j = i + 1;
                if (j < fmt.size() && fmt[j] == 'c') { os::out(out); if (outp) *outp = out; return ret; }
                std::string seq = "\\";
                if (j < fmt.size()) {
                    seq += fmt[j];
                    if (fmt[j] == 'x') { size_t k = j + 1; while (k < fmt.size() && k < j + 3 && isxdigit((unsigned char)fmt[k])) seq += fmt[k++]; j = k - 1; }
                    else if (fmt[j] == 'u' || fmt[j] == 'U') { size_t m = fmt[j] == 'u' ? 4 : 8, k = j + 1; while (k < fmt.size() && k < j + 1 + m && isxdigit((unsigned char)fmt[k])) seq += fmt[k++]; j = k - 1; }
                    else if (fmt[j] >= '0' && fmt[j] <= '7') { size_t k = j + 1; while (k < fmt.size() && k < j + 3 && fmt[k] >= '0' && fmt[k] <= '7') seq += fmt[k++]; j = k - 1; }
                }
                out += util::unescape(seq, nullptr, true);
                i = j;
                continue;
            }
            if (c != '%') { out += c; continue; }
            if (i + 1 < fmt.size() && fmt[i + 1] == '%') { out += '%'; i++; continue; }
            // %[flags][width][.prec]conv
            size_t j = i + 1;
            std::string spec = "%";
            while (j < fmt.size() && strchr("-+ #0", fmt[j])) spec += fmt[j++];
            bool had;
            if (j < fmt.size() && fmt[j] == '*') {
                long long w;
                num_arg(next_arg(&had), &w);
                spec += std::to_string(w);
                j++;
            } else while (j < fmt.size() && isdigit((unsigned char)fmt[j])) spec += fmt[j++];
            if (j < fmt.size() && fmt[j] == '.') {
                spec += fmt[j++];
                if (j < fmt.size() && fmt[j] == '*') {
                    long long p;
                    num_arg(next_arg(&had), &p);
                    spec += std::to_string(p);
                    j++;
                } else while (j < fmt.size() && isdigit((unsigned char)fmt[j])) spec += fmt[j++];
            }
            while (j < fmt.size() && strchr("hlLqjzt", fmt[j]) && fmt[j] != 'q') j++;
            if (j >= fmt.size()) { out += spec; break; }
            char conv = fmt[j];
            i = j;
            std::string arg = next_arg(&had);
            char buf[512];
            switch (conv) {
                case 's': snprintf(buf, sizeof buf, (spec + "s").c_str(), arg.c_str()); out += buf; break;
                case 'b': {
                    bool stop;
                    std::string e = util::unescape(arg, &stop);
                    snprintf(buf, sizeof buf, (spec + "s").c_str(), e.c_str());
                    out += buf;
                    if (stop) { os::out(out); if (outp) *outp = out; return ret; }
                    break;
                }
                case 'q': snprintf(buf, sizeof buf, (spec + "s").c_str(), q_quote(arg).c_str()); out += buf; break;
                case 'c': snprintf(buf, sizeof buf, (spec + "c").c_str(), arg.empty() ? 0 : arg[0]); out += arg.empty() && !had ? "" : buf; break;
                case 'd': case 'i': {
                    long long v;
                    num_arg(arg, &v);
                    snprintf(buf, sizeof buf, (spec + "lld").c_str(), v);
                    out += buf;
                    break;
                }
                case 'u': case 'o': case 'x': case 'X': {
                    long long v;
                    num_arg(arg, &v);
                    snprintf(buf, sizeof buf, (spec + "ll" + conv).c_str(), (unsigned long long)v);
                    out += buf;
                    break;
                }
                case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': {
                    double v = 0;
                    if (!arg.empty()) {
                        char *e;
                        v = strtod(arg.c_str(), &e);
                        if (*e) { os::eprintf("printf: %s: invalid number\n", arg.c_str()); ret = 1; }
                    }
                    snprintf(buf, sizeof buf, (spec + conv).c_str(), v);
                    out += buf;
                    break;
                }
                default:
                    os::eprintf("printf: %%%c: invalid directive\n", conv);
                    if (outp) *outp = out;
                    else os::out(out);
                    return 1;
            }
        }
        if (ai == start_ai) break;   // the format used no arguments
    } while (ai < a.size());
    if (outp) *outp = out;
    else os::out(out);
    return ret;
}

bool file_test(char op, const std::string &path, Shell *sh)
{
    (void)sh;
    if (op == 't') {
        long long fd;
        return util::to_long(path, &fd) && os::isatty((int)fd);
    }
    vfs::Stat st;
    if (op == 'L' || op == 'h') return vfs::lstat(path, &st) == 0 && st.islnk();
    if (vfs::stat(path, &st) != 0) return false;
    os::Proc *p = os::self();
    switch (op) {
        case 'e': case 'a': return true;
        case 'f': return st.isreg();
        case 'd': return st.isdir();
        case 'c': return (st.mode & vfs::T_MASK) == vfs::T_CHR;
        case 'b': case 'S': return false;
        case 'p': return (st.mode & vfs::T_MASK) == vfs::T_FIFO;
        case 's': return st.size > 0;
        case 'u': return st.mode & 04000;
        case 'g': return st.mode & 02000;
        case 'k': return st.mode & 01000;
        case 'O': return st.uid == p->euid;
        case 'G': return st.gid == p->egid;
        case 'N': return false;
        case 'r': case 'w': case 'x': {
            int save = p->uid;
            p->uid = p->euid;
            int r = vfs::access(path, op == 'r' ? vfs::R_OK_ : op == 'w' ? vfs::W_OK_ : vfs::X_OK_);
            p->uid = save;
            return r == 0;
        }
    }
    return false;
}

namespace {
struct Test {
    std::vector<std::string> &a;
    size_t i = 0;
    bool err = false;
    std::string errmsg;
    explicit Test(std::vector<std::string> &v) : a(v) {}
    static bool unary(const std::string &s) { return s.size() == 2 && s[0] == '-' && strchr("abcdefghknoprstuwxzGLNOSv", s[1]); }
    static bool binary(const std::string &s)
    {
        static const char *const B[] = {"=", "==", "!=", "<", ">", "-eq", "-ne", "-lt", "-le", "-gt", "-ge", "-nt", "-ot", "-ef", nullptr};
        for (int k = 0; B[k]; k++)
            if (s == B[k]) return true;
        return false;
    }
    bool integer(const std::string &s, long long *v)
    {
        if (!util::to_long(s, v)) {
            err = true;
            errmsg = s + ": integer expression expected";
            return false;
        }
        return true;
    }
    bool bin(const std::string &l, const std::string &op, const std::string &r)
    {
        if (op == "=" || op == "==") return l == r;
        if (op == "!=") return l != r;
        if (op == "<") return l < r;
        if (op == ">") return l > r;
        if (op == "-nt" || op == "-ot" || op == "-ef") {
            vfs::Stat x, y;
            bool ex = vfs::stat(l, &x) == 0, ey = vfs::stat(r, &y) == 0;
            if (op == "-ef") return ex && ey && x.ino == y.ino;
            if (op == "-nt") return ex && (!ey || x.mtime > y.mtime);
            return ey && (!ex || x.mtime < y.mtime);
        }
        long long x, y;
        if (!integer(l, &x) || !integer(r, &y)) return false;
        if (op == "-eq") return x == y;
        if (op == "-ne") return x != y;
        if (op == "-lt") return x < y;
        if (op == "-le") return x <= y;
        if (op == "-gt") return x > y;
        return x >= y;
    }
    bool un(const std::string &op, const std::string &v)
    {
        if (op == "-z") return v.empty();
        if (op == "-n") return !v.empty();
        if (op == "-v") return false;
        return file_test(op[1], v, nullptr);
    }
    // general grammar: or := and (-o and)*, and := not (-a not)*, not := ! not | prim
    bool orx()
    {
        bool v = andx();
        while (i < a.size() && a[i] == "-o") { i++; bool r = andx(); v = v || r; }
        return v;
    }
    bool andx()
    {
        bool v = notx();
        while (i < a.size() && a[i] == "-a") { i++; bool r = notx(); v = v && r; }
        return v;
    }
    bool notx()
    {
        if (i < a.size() && a[i] == "!" && i + 1 < a.size()) { i++; return !notx(); }
        return prim();
    }
    bool prim()
    {
        if (i >= a.size()) { err = true; errmsg = "argument expected"; return false; }
        if (a[i] == "(" ) {
            i++;
            bool v = orx();
            if (i >= a.size() || a[i] != ")") { err = true; errmsg = "`)' expected"; return false; }
            i++;
            return v;
        }
        if (i + 2 < a.size() + 0 && i + 2 <= a.size() - 1 + 1 && i + 1 < a.size() && binary(a[i + 1]) && i + 2 < a.size()) {
            bool v = bin(a[i], a[i + 1], a[i + 2]);
            i += 3;
            return v;
        }
        if (unary(a[i]) && i + 1 < a.size()) {
            bool v = un(a[i], a[i + 1]);
            i += 2;
            return v;
        }
        return !a[i++].empty();
    }
    bool eval()
    {
        size_t n = a.size();
        // POSIX rules for up to 4 arguments
        if (n == 0) return false;
        if (n == 1) return !a[0].empty();
        if (n == 2) {
            if (a[0] == "!") return a[1].empty();
            if (unary(a[0])) return un(a[0], a[1]);
            err = true;
            errmsg = a[0] + ": unary operator expected";
            return false;
        }
        if (n == 3) {
            if (binary(a[1])) return bin(a[0], a[1], a[2]);
            if (a[0] == "!") { std::vector<std::string> r(a.begin() + 1, a.end()); Test t(r); bool v = !t.eval(); err = t.err; errmsg = t.errmsg; return v; }
            if (a[0] == "(" && a[2] == ")") return !a[1].empty();
            if (a[1] == "-a" || a[1] == "-o") { bool l = !a[0].empty(), r = !a[2].empty(); return a[1] == "-a" ? l && r : l || r; }
            err = true;
            errmsg = a[1] + ": binary operator expected";
            return false;
        }
        if (n == 4 && a[0] == "!") {
            std::vector<std::string> r(a.begin() + 1, a.end());
            Test t(r);
            bool v = !t.eval();
            err = t.err;
            errmsg = t.errmsg;
            return v;
        }
        bool v = orx();
        if (!err && i < a.size()) { err = true; errmsg = "too many arguments"; }
        return v;
    }
};
}  // namespace

int do_test(std::vector<std::string> args, bool bracket)
{
    std::string name = args.empty() ? "test" : args[0];
    args.erase(args.begin());
    if (bracket) {
        if (args.empty() || args.back() != "]") {
            os::eprintf("%s: missing `]'\n", name.c_str());
            return 2;
        }
        args.pop_back();
    }
    Test t(args);
    bool v = t.eval();
    if (t.err) {
        os::eprintf("%s: %s\n", name.c_str(), t.errmsg.c_str());
        return 2;
    }
    return v ? 0 : 1;
}

// ---------------------------------------------------------------- builtins
static int b_colon(Shell &, Args &) { return 0; }
static int b_false(Shell &, Args &) { return 1; }
static int b_echo(Shell &, Args &a) { return do_echo(a); }
static int b_test(Shell &, Args &a) { return do_test(a, a[0] == "["); }

static int b_printf(Shell &sh, Args &a)
{
    if (a.size() >= 3 && a[1] == "-v") {
        std::string var = a[2];
        Args rest = {"printf"};
        rest.insert(rest.end(), a.begin() + 3, a.end());
        std::string out;
        int r = do_printf(rest, &out);
        if (!valid_name(var.substr(0, var.find('[')))) return berr(sh, "printf", "`" + var + "': not a valid identifier");
        sh.set(var, out);
        return r;
    }
    if (a.size() >= 2 && a[1] == "--") a.erase(a.begin() + 1);
    return do_printf(a);
}

static int b_cd(Shell &sh, Args &a)
{
    size_t i = 1;
    bool physical = false;
    while (i < a.size() && a[i].size() > 1 && a[i][0] == '-' && a[i] != "-") {
        if (a[i] == "--") { i++; break; }
        if (a[i] == "-P") physical = true;
        else if (a[i] == "-L") physical = false;
        else return berr(sh, "cd", a[i] + ": invalid option", 2);
        i++;
    }
    if (a.size() > i + 1) return berr(sh, "cd", "too many arguments");
    std::string dir;
    bool print = false;
    if (i >= a.size()) {
        dir = sh.get("HOME");
        if (dir.empty()) return berr(sh, "cd", "HOME not set");
    } else if (a[i] == "-") {
        dir = sh.get("OLDPWD");
        if (dir.empty()) return berr(sh, "cd", "OLDPWD not set");
        print = true;
    } else dir = a[i];
    // CDPATH for relative names
    if (dir[0] != '/' && dir[0] != '.' && sh.isset("CDPATH")) {
        for (auto &p : util::split(sh.get("CDPATH"), ':')) {
            if (p.empty()) continue;
            std::string c = vfs::join(p, dir);
            if (vfs::isdir(c)) { dir = c; print = true; break; }
        }
    }
    std::string old = os::self()->cwd;
    int e = vfs::chdir(dir);
    if (e) return berr(sh, "cd", dir + ": " + os::errstr(e));
    if (physical) {
        std::string rp;
        if (vfs::realpath(os::self()->cwd, &rp) == 0) os::self()->cwd = rp;
    }
    sh.set("OLDPWD", old);
    sh.set("PWD", os::self()->cwd);
    if (print) os::printf("%s\n", os::self()->cwd.c_str());
    return 0;
}

static int b_pwd(Shell &sh, Args &a)
{
    bool phys = a.size() > 1 && a[1] == "-P";
    std::string cwd = os::self()->cwd;
    if (phys) {
        std::string rp;
        if (vfs::realpath(cwd, &rp) == 0) cwd = rp;
    }
    if (!vfs::isdir(cwd)) return berr(sh, "pwd", "error retrieving current directory: No such file or directory");
    os::printf("%s\n", cwd.c_str());
    return 0;
}

static void print_var_decl(Shell &sh, const std::string &n, const Var &v)
{
    std::string f = "-";
    if (v.is_assoc) f += 'A';
    else if (v.array) f += 'a';
    if (v.integer) f += 'i';
    if (v.lower) f += 'l';
    if (v.readonly) f += 'r';
    if (v.upper) f += 'u';
    if (v.exported) f += 'x';
    if (f == "-") f = "--";
    std::string val;
    if (!v.set) { os::printf("declare %s %s\n", f.c_str(), n.c_str()); return; }
    if (v.is_assoc) {
        val = "(";
        for (auto &kv : v.assoc) val += "[" + util::shell_quote(kv.first) + "]=\"" + kv.second + "\" ";
        val += ")";
    } else if (v.array) {
        val = "(";
        for (size_t k = 0; k < v.v.size(); k++) val += "[" + std::to_string(k) + "]=\"" + v.v[k] + "\"" + (k + 1 < v.v.size() ? " " : "");
        val += ")";
    } else {
        std::string s = v.v.empty() ? "" : v.v[0];
        std::string q = "\"";
        for (char c : s) {
            if (c == '"' || c == '\\' || c == '$' || c == '`') q += '\\';
            q += c;
        }
        val = q + "\"";
    }
    (void)sh;
    os::printf("declare %s %s=%s\n", f.c_str(), n.c_str(), val.c_str());
}

static int declare_impl(Shell &sh, Args &a, bool local, const char *cmd)
{
    bool fa = false, fA = false, fi = false, fr = false, fx = false, fp = false, ff = false, fF = false, fl = false, fu = false, fg = false;
    bool ux = false, ur = false, ui = false;
    size_t i = 1;
    for (; i < a.size(); i++) {
        const std::string &s = a[i];
        if (s == "--") { i++; break; }
        if (s.size() < 2 || (s[0] != '-' && s[0] != '+')) break;
        bool on = s[0] == '-';
        for (size_t k = 1; k < s.size(); k++) {
            switch (s[k]) {
                case 'a': fa = on; break;
                case 'A': fA = on; break;
                case 'i': if (on) fi = true; else ui = true; break;
                case 'r': fr = on; ur = !on; break;
                case 'x': if (on) fx = true; else ux = true; break;
                case 'p': fp = true; break;
                case 'f': ff = true; break;
                case 'F': fF = true; break;
                case 'l': fl = on; break;
                case 'u': fu = on; break;
                case 'g': fg = true; break;
                case 'n': break;
                default: return berr(sh, cmd, std::string("-") + s[k] + ": invalid option", 2);
            }
        }
    }
    if (ff || fF) {
        int r = 0;
        if (i >= a.size()) {
            for (auto &kv : sh.funcs) {
                if (fF) os::printf("declare -f %s\n", kv.first.c_str());
                else os::printf("%s\n", sh.get("\x01fsrc_" + kv.first).c_str());
            }
            return 0;
        }
        for (; i < a.size(); i++) {
            if (!sh.funcs.count(a[i])) { r = 1; continue; }
            if (fF) os::printf("%s\n", a[i].c_str());
            else {
                auto it = sh.vars.find("\x01fsrc_" + a[i]);
                os::printf("%s\n", it != sh.vars.end() ? it->second.v[0].c_str() : a[i].c_str());
            }
        }
        return r;
    }
    if (i >= a.size()) {
        for (auto &kv : sh.vars) {
            if (kv.first[0] == '\x01') continue;
            const Var &v = kv.second;
            if ((fx && !v.exported) || (fr && !v.readonly) || (fa && !v.array) || (fA && !v.is_assoc) || (fi && !v.integer)) continue;
            if (fp || fx || fr || fa || fA || fi) print_var_decl(sh, kv.first, v);
            else if (v.set) {
                if (v.array || v.is_assoc) print_var_decl(sh, kv.first, v);
                else os::printf("%s=%s\n", kv.first.c_str(), util::shell_quote(v.v.empty() ? "" : v.v[0]).c_str());
            }
        }
        return 0;
    }
    int r = 0;
    for (; i < a.size(); i++) {
        std::string arg = a[i];
        size_t eq = arg.find('=');
        std::string name = arg.substr(0, eq);
        if (!name.empty() && name.back() == '+') name.pop_back();
        std::string base = name.substr(0, name.find('['));
        if (!valid_name(base)) { r = berr(sh, cmd, "`" + arg + "': not a valid identifier"); continue; }
        if (fp) {
            auto it = sh.vars.find(name);
            if (it == sh.vars.end()) { r = berr(sh, cmd, name + ": not found"); continue; }
            print_var_decl(sh, name, it->second);
            continue;
        }
        bool inside_func = !sh.locals.empty();
        if ((local || (inside_func && !fg)) && sh.locals.size()) sh.declare_local(base);
        Var &v = sh.vars[base];
        if (v.readonly && (eq != std::string::npos || ur)) { r = berr(sh, cmd, base + ": readonly variable"); continue; }
        if (fa && !v.array) { v.array = true; if (!v.set) { v.v.clear(); } }
        if (fA) { v.is_assoc = true; v.array = false; }
        if (fi) v.integer = true;
        if (ui) v.integer = false;
        if (fl) { v.lower = true; v.upper = false; }
        if (fu) { v.upper = true; v.lower = false; }
        if (eq != std::string::npos) {
            std::string val = arg.substr(eq + 1);
            // re-run as an assignment so arrays/appends behave the same
            std::string assign = arg;
            NodeP n = std::make_shared<Node>(SIMPLE);
            n->assigns.push_back(assign);
            bool save = sh.o_xtrace;
            sh.o_xtrace = false;
            int st = sh.run_simple(n);
            sh.o_xtrace = save;
            if (st) r = st;
            (void)val;
        } else if (!v.set && (fa || fA)) {
            v.set = true;
        }
        Var &v2 = sh.vars[base];
        if (fx) sh.export_var(base, true);
        if (ux) sh.export_var(base, false);
        if (fr) v2.readonly = true;
    }
    return r;
}

static int b_declare(Shell &sh, Args &a) { return declare_impl(sh, a, false, a[0].c_str()); }
static int b_local(Shell &sh, Args &a)
{
    if (sh.locals.empty()) return berr(sh, "local", "can only be used in a function");
    return declare_impl(sh, a, true, "local");
}

static int b_export(Shell &sh, Args &a)
{
    bool unexport = false, print = false, func = false;
    size_t i = 1;
    for (; i < a.size() && a[i][0] == '-' && a[i].size() > 1; i++) {
        if (a[i] == "--") { i++; break; }
        for (size_t k = 1; k < a[i].size(); k++) {
            if (a[i][k] == 'n') unexport = true;
            else if (a[i][k] == 'p') print = true;
            else if (a[i][k] == 'f') func = true;
            else return berr(sh, "export", a[i] + ": invalid option", 2);
        }
    }
    (void)func;
    if (i >= a.size() || print) {
        for (auto &kv : sh.vars)
            if (kv.second.exported && kv.first[0] != '\x01') {
                if (kv.second.set) os::printf("declare -x %s=\"%s\"\n", kv.first.c_str(), kv.second.v.empty() ? "" : kv.second.v[0].c_str());
                else os::printf("declare -x %s\n", kv.first.c_str());
            }
        return 0;
    }
    int r = 0;
    for (; i < a.size(); i++) {
        size_t eq = a[i].find('=');
        std::string n = a[i].substr(0, eq);
        if (!n.empty() && n.back() == '+') n.pop_back();
        if (!valid_name(n)) { r = berr(sh, "export", "`" + a[i] + "': not a valid identifier"); continue; }
        if (eq != std::string::npos) {
            NodeP nd = std::make_shared<Node>(SIMPLE);
            nd->assigns.push_back(a[i]);
            bool save = sh.o_xtrace;
            sh.o_xtrace = false;
            sh.run_simple(nd);
            sh.o_xtrace = save;
        }
        sh.export_var(n, !unexport);
    }
    return r;
}

static int b_readonly(Shell &sh, Args &a)
{
    size_t i = 1;
    bool print = false;
    while (i < a.size() && a[i][0] == '-') {
        if (a[i] == "-p") print = true;
        else if (a[i] == "--") { i++; break; }
        i++;
    }
    if (i >= a.size() || print) {
        for (auto &kv : sh.vars)
            if (kv.second.readonly) print_var_decl(sh, kv.first, kv.second);
        return 0;
    }
    for (; i < a.size(); i++) {
        size_t eq = a[i].find('=');
        std::string n = a[i].substr(0, eq);
        if (!valid_name(n)) return berr(sh, "readonly", "`" + a[i] + "': not a valid identifier");
        if (eq != std::string::npos) {
            if (sh.find_var(n) && sh.find_var(n)->readonly) return berr(sh, "readonly", n + ": readonly variable");
            sh.set(n, sh.expand_str(a[i].substr(eq + 1)));
        } else sh.vars[n];
        sh.vars[n].readonly = true;
        if (!sh.vars[n].set && eq == std::string::npos) sh.vars[n].set = sh.isset(n);
    }
    return 0;
}

static int b_unset(Shell &sh, Args &a)
{
    bool funcs = false, vars = false;
    size_t i = 1;
    while (i < a.size() && a[i][0] == '-' && a[i].size() > 1) {
        if (a[i] == "-f") funcs = true;
        else if (a[i] == "-v") vars = true;
        else if (a[i] == "--") { i++; break; }
        else if (a[i] == "-n") {}
        else return berr(sh, "unset", a[i] + ": invalid option", 2);
        i++;
    }
    int r = 0;
    for (; i < a.size(); i++) {
        const std::string &n = a[i];
        if (funcs) { sh.funcs.erase(n); continue; }
        size_t br = n.find('[');
        if (br != std::string::npos && n.back() == ']') {
            Var *v = sh.find_var(n.substr(0, br));
            if (v) {
                std::string idx = n.substr(br + 1, n.size() - br - 2);
                if (v->is_assoc) v->assoc.erase(sh.expand_str(idx));
                else {
                    long long k = sh.arith(idx);
                    if (k >= 0 && k < (long long)v->v.size()) v->v.erase(v->v.begin() + k);
                }
            }
            continue;
        }
        Var *v = sh.find_var(n);
        if (v && v->readonly) { r = berr(sh, "unset", n + ": cannot unset: readonly variable"); continue; }
        if (v || vars) sh.unset(n);
        else if (sh.funcs.count(n)) sh.funcs.erase(n);
    }
    return r;
}

static bool *opt_flag(Shell &sh, const std::string &name)
{
    struct { const char *n; bool Shell::*f; } T[] = {
        {"errexit", &Shell::o_errexit}, {"xtrace", &Shell::o_xtrace}, {"nounset", &Shell::o_nounset}, {"noglob", &Shell::o_noglob},
        {"pipefail", &Shell::o_pipefail}, {"noclobber", &Shell::o_noclobber}, {"verbose", &Shell::o_verbose}, {"monitor", &Shell::o_monitor},
        {"allexport", &Shell::o_allexport}, {"noexec", &Shell::o_noexec}, {"hashall", &Shell::o_hashall}, {"ignoreeof", &Shell::o_ignoreeof},
        {"notify", &Shell::o_notify},
    };
    for (auto &t : T)
        if (name == t.n) return &(sh.*(t.f));
    return nullptr;
}

static int b_set(Shell &sh, Args &a)
{
    if (a.size() == 1) {
        for (auto &kv : sh.vars) {
            if (kv.first[0] == '\x01' || !kv.second.set) continue;
            if (kv.second.array || kv.second.is_assoc) print_var_decl(sh, kv.first, kv.second);
            else os::printf("%s=%s\n", kv.first.c_str(), util::shell_quote(kv.second.v.empty() ? "" : kv.second.v[0]).c_str());
        }
        return 0;
    }
    size_t i = 1;
    for (; i < a.size(); i++) {
        const std::string &s = a[i];
        if (s == "--") {
            i++;
            sh.pos.assign(a.begin() + i, a.end());
            return 0;
        }
        if (s == "-") { i++; sh.o_xtrace = sh.o_verbose = false; break; }
        if (s.size() < 2 || (s[0] != '-' && s[0] != '+')) break;
        bool on = s[0] == '-';
        if (s[1] == 'o') {
            if (i + 1 >= a.size()) {
                const char *names[] = {"allexport", "errexit", "hashall", "ignoreeof", "monitor", "noclobber", "noexec", "noglob", "notify", "nounset", "pipefail", "verbose", "xtrace"};
                for (const char *n : names) {
                    bool *f = opt_flag(sh, n);
                    if (on) os::printf("%-15s\t%s\n", n, *f ? "on" : "off");
                    else os::printf("set %co %s\n", *f ? '-' : '+', n);
                }
                return 0;
            }
            bool *f = opt_flag(sh, a[++i]);
            if (f) *f = on;
            else if (a[i] == "vi" || a[i] == "emacs" || a[i] == "history" || a[i] == "braceexpand" || a[i] == "posix" || a[i] == "interactive-comments") {}
            else return berr(sh, "set", a[i] + ": invalid option name", 2);
            continue;
        }
        for (size_t k = 1; k < s.size(); k++) {
            switch (s[k]) {
                case 'e': sh.o_errexit = on; break;
                case 'x': sh.o_xtrace = on; break;
                case 'u': sh.o_nounset = on; break;
                case 'f': sh.o_noglob = on; break;
                case 'C': sh.o_noclobber = on; break;
                case 'v': sh.o_verbose = on; break;
                case 'm': sh.o_monitor = on; break;
                case 'a': sh.o_allexport = on; break;
                case 'n': sh.o_noexec = on; break;
                case 'h': sh.o_hashall = on; break;
                case 'b': sh.o_notify = on; break;
                case 'B': case 'H': case 'T': case 'E': case 'P': break;
                default: return berr(sh, "set", std::string(1, s[0]) + s[k] + ": invalid option", 2);
            }
        }
    }
    if (i < a.size()) sh.pos.assign(a.begin() + i, a.end());
    return 0;
}

static int b_shopt(Shell &sh, Args &a)
{
    struct { const char *n; bool Shell::*f; } T[] = {
        {"dotglob", &Shell::s_dotglob}, {"expand_aliases", &Shell::s_expand_aliases}, {"extglob", &Shell::s_extglob},
        {"failglob", &Shell::s_failglob}, {"globstar", &Shell::s_globstar}, {"lastpipe", &Shell::s_lastpipe},
        {"nocaseglob", &Shell::s_nocaseglob}, {"nocasematch", &Shell::s_nocasematch}, {"nullglob", &Shell::s_nullglob},
    };
    int mode = 0;   // 0 print, 1 set, 2 unset
    bool quiet = false, print = false;
    size_t i = 1;
    for (; i < a.size() && a[i][0] == '-'; i++) {
        if (a[i] == "-s") mode = 1;
        else if (a[i] == "-u") mode = 2;
        else if (a[i] == "-q") quiet = true;
        else if (a[i] == "-p") print = true;
        else if (a[i] == "-o") {}
    }
    int r = 0;
    if (i >= a.size()) {
        for (auto &t : T) {
            bool v = sh.*(t.f);
            if (mode == 1 && !v) continue;
            if (mode == 2 && v) continue;
            if (print) os::printf("shopt %s %s\n", v ? "-s" : "-u", t.n);
            else os::printf("%-15s\t%s\n", t.n, v ? "on" : "off");
        }
        return 0;
    }
    for (; i < a.size(); i++) {
        bool found = false;
        for (auto &t : T)
            if (a[i] == t.n) {
                found = true;
                if (mode == 1) sh.*(t.f) = true;
                else if (mode == 2) sh.*(t.f) = false;
                else {
                    if (!(sh.*(t.f))) r = 1;
                    if (!quiet) os::printf("%-15s\t%s\n", t.n, sh.*(t.f) ? "on" : "off");
                }
            }
        if (!found) r = berr(sh, "shopt", a[i] + ": invalid shell option name");
    }
    return r;
}

static int b_shift(Shell &sh, Args &a)
{
    long long n = 1;
    if (a.size() > 1 && !util::to_long(a[1], &n)) return berr(sh, "shift", a[1] + ": numeric argument required");
    if (n < 0 || n > (long long)sh.pos.size()) return 1;
    sh.pos.erase(sh.pos.begin(), sh.pos.begin() + n);
    return 0;
}

static int b_exit(Shell &sh, Args &a)
{
    int code = sh.status;
    if (a.size() > 1) {
        long long v;
        if (!util::to_long(a[1], &v)) { berr(sh, "exit", a[1] + ": numeric argument required"); code = 2; }
        else code = (int)(v & 255);
    }
    if (sh.interactive_ && a[0] != "logout") {
        bool stopped = false;
        for (auto &j : sh.jobs) if (j->state == Job::STOPPED) stopped = true;
        static int warned = 0;
        if (stopped && !warned) {
            os::eprintf("There are stopped jobs.\n");
            warned = 1;
            return 1;
        }
    }
    if (sh.interactive_) os::eprintf("%s\n", a[0] == "logout" ? "logout" : "exit");
    sh.exiting = true;
    sh.exit_code = code;
    return code;
}

static int b_logout(Shell &sh, Args &a)
{
    if (!sh.login) return berr(sh, "logout", "not login shell: use `exit'");
    return b_exit(sh, a);
}

static int b_return(Shell &sh, Args &a)
{
    if (sh.func_depth == 0 && sh.funcname.empty()) {
        // allowed in a sourced file
        if (!sh.vars.count("\x01sourcing")) return berr(sh, "return", "can only `return' from a function or sourced script");
    }
    long long v = sh.status;
    if (a.size() > 1 && !util::to_long(a[1], &v)) { berr(sh, "return", a[1] + ": numeric argument required"); v = 2; }
    sh.returning = true;
    return (int)(v & 255);
}

static int b_break(Shell &sh, Args &a)
{
    long long n = 1;
    if (a.size() > 1 && (!util::to_long(a[1], &n) || n < 1)) return berr(sh, a[0], a[1] + ": loop count out of range");
    if (sh.loop_depth == 0) {
        os::eprintf("%s: %s: only meaningful in a `for', `while', or `until' loop\n", sh.arg0.c_str(), a[0].c_str());
        return 0;
    }
    if (n > sh.loop_depth) n = sh.loop_depth;
    if (a[0] == "break") sh.breaking = (int)n;
    else { sh.continuing = (int)n; }
    return 0;
}

static int b_alias(Shell &sh, Args &a)
{
    size_t i = 1;
    if (i < a.size() && a[i] == "-p") i++;
    if (i >= a.size()) {
        for (auto &kv : sh.aliases) os::printf("alias %s=%s\n", kv.first.c_str(), util::shell_quote(kv.second).c_str());
        return 0;
    }
    int r = 0;
    for (; i < a.size(); i++) {
        size_t eq = a[i].find('=');
        if (eq == std::string::npos) {
            auto it = sh.aliases.find(a[i]);
            if (it == sh.aliases.end()) { r = berr(sh, "alias", a[i] + ": not found"); continue; }
            os::printf("alias %s=%s\n", it->first.c_str(), util::shell_quote(it->second).c_str());
        } else sh.aliases[a[i].substr(0, eq)] = a[i].substr(eq + 1);
    }
    return r;
}

static int b_unalias(Shell &sh, Args &a)
{
    if (a.size() > 1 && a[1] == "-a") { sh.aliases.clear(); return 0; }
    int r = 0;
    for (size_t i = 1; i < a.size(); i++)
        if (!sh.aliases.erase(a[i])) r = berr(sh, "unalias", a[i] + ": not found");
    return r;
}

static int b_source(Shell &sh, Args &a)
{
    if (a.size() < 2) {
        os::eprintf("%s: %s: filename argument required\n%s: usage: %s filename [arguments]\n", sh.arg0.c_str(), a[0].c_str(), a[0].c_str(), a[0].c_str());
        return 2;
    }
    std::string path = a[1];
    if (path.find('/') == std::string::npos && !vfs::exists(path)) {
        for (auto &d : util::split(sh.get("PATH"), ':')) {
            std::string c = vfs::join(d.empty() ? "." : d, path);
            vfs::Stat st;
            if (vfs::stat(c, &st) == 0 && st.isreg()) { path = c; break; }
        }
    }
    std::vector<std::string> args(a.begin() + 2, a.end());
    return sh.run_file(path, args, true);
}

static int b_eval(Shell &sh, Args &a)
{
    std::vector<std::string> parts(a.begin() + 1, a.end());
    std::string src = util::join(parts, " ");
    if (src.empty()) return 0;
    return sh.run_source_text(src, sh.arg0);
}

static int b_exec(Shell &sh, Args &a)
{
    if (a.size() < 2) return 0;
    std::vector<std::string> argv(a.begin() + 1, a.end());
    size_t k = 0;
    while (k < argv.size() && argv[k][0] == '-') {
        if (argv[k] == "--") { k++; break; }
        k++;   // -c -l -a: accepted
    }
    argv.erase(argv.begin(), argv.begin() + k);
    if (argv.empty()) return 0;
    // the shell is replaced: run it here and leave with its status
    int st;
    Shell::Builtin b = Shell::builtin(argv[0]);
    if (b && argv[0] != "exec") st = b(sh, argv);
    else st = sh.exec_external(argv, {}, true);
    sh.exiting = true;
    sh.exit_code = st;
    return st;
}

static std::string describe_cmd(Shell &sh, const std::string &n, int mode, bool all, bool *found)
{
    // mode 0 = type, 1 = type -t, 2 = type -p / command -v, 3 = command -V
    *found = true;
    std::string r;
    auto line = [&](const std::string &s) { r += s + "\n"; if (!all) return true; return false; };
    if (sh.aliases.count(n)) {
        if (mode == 1) { if (line("alias")) return r; }
        else if (mode == 2) { if (line("alias " + n + "=" + util::shell_quote(sh.aliases[n]))) return r; }
        else if (line(n + " is aliased to `" + sh.aliases[n] + "'")) return r;
    }
    static const char *const KW[] = {"if", "then", "else", "elif", "fi", "case", "esac", "for", "while", "until", "do", "done", "in", "function", "time", "{", "}", "!", "[[", "]]", nullptr};
    for (int k = 0; KW[k]; k++)
        if (n == KW[k]) {
            if (mode == 1) { if (line("keyword")) return r; }
            else if (mode == 2) { if (line(n)) return r; }
            else if (line(n + " is a shell keyword")) return r;
        }
    if (sh.funcs.count(n)) {
        if (mode == 1) { if (line("function")) return r; }
        else if (mode == 2) { if (line(n)) return r; }
        else {
            auto it = sh.vars.find("\x01fsrc_" + n);
            if (line(n + " is a function\n" + (it != sh.vars.end() ? it->second.v[0] : ""))) return r;
        }
    }
    if (Shell::builtin(n)) {
        if (mode == 1) { if (line("builtin")) return r; }
        else if (mode == 2) { if (line(n)) return r; }
        else if (line(n + " is a shell builtin")) return r;
    }
    std::string p = n.find('/') != std::string::npos ? (vfs::exists(n) ? n : "") : sh.find_in_path(n);
    if (!p.empty()) {
        if (mode == 1) line("file");
        else if (mode == 2) line(p);
        else if (sh.hash.count(n) && mode == 0) line(n + " is hashed (" + p + ")");
        else line(n + " is " + p);
        return r;
    }
    if (r.empty()) *found = false;
    return r;
}

static int b_type(Shell &sh, Args &a)
{
    int mode = 0;
    bool all = false;
    size_t i = 1;
    for (; i < a.size() && a[i][0] == '-' && a[i].size() > 1; i++) {
        for (size_t k = 1; k < a[i].size(); k++) {
            if (a[i][k] == 't') mode = 1;
            else if (a[i][k] == 'p' || a[i][k] == 'P') mode = 2;
            else if (a[i][k] == 'a') all = true;
        }
    }
    int r = 0;
    for (; i < a.size(); i++) {
        bool f;
        std::string d = describe_cmd(sh, a[i], mode, all, &f);
        if (!f) {
            r = 1;
            if (mode == 0) os::eprintf("%s: type: %s: not found\n", sh.arg0.c_str(), a[i].c_str());
            continue;
        }
        os::out(d);
    }
    return r;
}

static int b_command(Shell &sh, Args &a)
{
    size_t i = 1;
    int mode = -1;
    for (; i < a.size() && a[i][0] == '-' && a[i].size() > 1; i++) {
        if (a[i] == "--") { i++; break; }
        if (a[i] == "-v") mode = 2;
        else if (a[i] == "-V") mode = 0;
        else if (a[i] == "-p") {}
        else return berr(sh, "command", a[i] + ": invalid option", 2);
    }
    if (i >= a.size()) return 0;
    if (mode >= 0) {
        int r = 0;
        for (; i < a.size(); i++) {
            bool f;
            std::string d = describe_cmd(sh, a[i], mode, false, &f);
            if (!f) { r = 1; if (mode == 0) os::eprintf("%s: command: %s: not found\n", sh.arg0.c_str(), a[i].c_str()); continue; }
            os::out(d);
        }
        return r;
    }
    std::vector<std::string> argv(a.begin() + i, a.end());
    Shell::Builtin b = Shell::builtin(argv[0]);
    if (b) return b(sh, argv);
    return sh.exec_external(argv, {}, false);
}

static int b_builtin(Shell &sh, Args &a)
{
    if (a.size() < 2) return 0;
    std::vector<std::string> argv(a.begin() + 1, a.end());
    Shell::Builtin b = Shell::builtin(argv[0]);
    if (!b) return berr(sh, "builtin", argv[0] + ": not a shell builtin");
    return b(sh, argv);
}

static int b_hash(Shell &sh, Args &a)
{
    if (a.size() > 1 && a[1] == "-r") { sh.hash.clear(); return 0; }
    if (a.size() == 1) {
        if (sh.hash.empty()) { os::printf("hash: hash table empty\n"); return 0; }
        os::printf("hits\tcommand\n");
        for (auto &kv : sh.hash) os::printf("   1\t%s\n", kv.second.c_str());
        return 0;
    }
    int r = 0;
    for (size_t i = 1; i < a.size(); i++)
        if (sh.find_in_path(a[i]).empty()) r = berr(sh, "hash", a[i] + ": not found");
    return r;
}

static int b_history(Shell &sh, Args &a)
{
    size_t i = 1;
    if (i < a.size() && a[i] == "-c") { sh.history.clear(); return 0; }
    if (i < a.size() && a[i] == "-w") { sh.save_history(); return 0; }
    if (i < a.size() && a[i] == "-r") { sh.load_history(); return 0; }
    if (i + 1 < a.size() && a[i] == "-d") {
        long long n;
        if (!util::to_long(a[i + 1], &n) || n < sh.hist_base || n >= sh.hist_base + (long long)sh.history.size())
            return berr(sh, "history", a[i + 1] + ": history position out of range");
        sh.history.erase(sh.history.begin() + (n - sh.hist_base));
        return 0;
    }
    long long count = (long long)sh.history.size();
    if (i < a.size() && !util::to_long(a[i], &count)) return berr(sh, "history", a[i] + ": numeric argument required");
    size_t start = sh.history.size() > (size_t)count ? sh.history.size() - count : 0;
    for (size_t k = start; k < sh.history.size(); k++) os::printf("%5d  %s\n", (int)(k + sh.hist_base), sh.history[k].c_str());
    return 0;
}

static int b_jobs(Shell &sh, Args &a)
{
    bool l = false, p = false;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i] == "-l") l = true;
        if (a[i] == "-p") p = true;
    }
    sh.reap_jobs(false);
    for (size_t k = 0; k < sh.jobs.size(); k++) {
        auto &j = sh.jobs[k];
        char mark = k + 1 == sh.jobs.size() ? '+' : k + 2 == sh.jobs.size() ? '-' : ' ';
        if (p) { os::printf("%d\n", j->pids.empty() ? 0 : j->pids[0]); continue; }
        const char *st = j->state == Job::STOPPED ? "Stopped" : j->state == Job::DONE ? "Done" : "Running";
        if (l) os::printf("[%d]%c %5d %-24s%s\n", j->id, mark, j->pids.empty() ? 0 : j->pids[0], st, j->cmd.c_str());
        else os::printf("[%d]%c  %-24s%s%s\n", j->id, mark, st, j->cmd.c_str(), j->state == Job::RUNNING ? " &" : "");
    }
    return 0;
}

static int b_fg(Shell &sh, Args &a)
{
    sh.reap_jobs(false);
    auto j = sh.job_spec(a.size() > 1 ? a[1] : "");
    if (!j) return berr(sh, a[0], (a.size() > 1 ? a[1] : "current") + std::string(": no such job"));
    bool fg = a[0] == "fg";
    if (fg) os::printf("%s\n", j->cmd.c_str());
    else os::printf("[%d]+ %s &\n", j->id, j->cmd.c_str());
    os::flush();
    j->state = Job::RUNNING;
    for (size_t k = 0; k < j->pids.size(); k++) j->status[k] = j->status[k] >= 0 ? j->status[k] : -1;
    if (j->pgid != os::self()->pgid) os::kill(-j->pgid, os::sig::CONT);
    else for (int pid : j->pids) os::kill(pid, os::sig::CONT);
    if (!fg) return 0;
    // mark stop notifications as new
    for (int pid : j->pids) {
        os::proc_lock();
        os::Proc *p = os::find(pid);
        if (p) p->stop_reported = false;
        os::proc_unlock();
    }
    return sh.wait_job(j);
}

static int b_wait(Shell &sh, Args &a)
{
    int st = 0;
    if (a.size() == 1) {
        for (;;) {
            sh.reap_jobs(false);
            bool any = false;
            for (auto &j : sh.jobs)
                if (j->state == Job::RUNNING) any = true;
            if (!any) break;
            if (os::fatal_pending() || (sh.interactive_ && (os::self()->sigpend & (1u << os::sig::INT)))) return 130;
            os::wait_change(100);
        }
        return 0;
    }
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i] == "-n") {
            for (;;) {
                for (auto &j : sh.jobs)
                    for (size_t k = 0; k < j->pids.size(); k++)
                        if (j->status[k] < 0) {
                            os::WaitResult r;
                            if (os::wait(j->pids[k], &r, true, false) > 0) { j->status[k] = r.status; sh.reap_jobs(false); return r.status; }
                        }
                if (sh.jobs.empty()) return 127;
                if (os::fatal_pending()) return 130;
                os::wait_change(100);
            }
        }
        auto j = sh.job_spec(a[i]);
        if (!j) {
            long long pid;
            if (util::to_long(a[i], &pid)) {
                os::WaitResult r;
                int w = os::wait((int)pid, &r, false, false);
                if (w < 0) { st = 127; berr(sh, "wait", "pid " + a[i] + " is not a child of this shell"); }
                else st = r.status;
                continue;
            }
            st = 127;
            berr(sh, "wait", a[i] + ": no such job");
            continue;
        }
        bool save = sh.o_monitor;
        sh.o_monitor = false;
        st = sh.wait_job(j);
        sh.o_monitor = save;
    }
    return st;
}

static int b_kill(Shell &sh, Args &a)
{
    int s = os::sig::TERM;
    size_t i = 1;
    if (i < a.size() && (a[i] == "-l" || a[i] == "-L")) {
        if (i + 1 < a.size()) {
            for (size_t k = i + 1; k < a.size(); k++) {
                long long n;
                if (util::to_long(a[k], &n)) os::printf("%s\n", os::sig::name((int)(n > 128 ? n - 128 : n)));
                else os::printf("%d\n", os::sig::number(a[k].c_str()));
            }
            return 0;
        }
        for (int k = 1; k < 32; k++) os::printf("%2d) SIG%-8s%s", k, os::sig::name(k), k % 5 == 0 ? "\n" : "\t");
        os::printf("\n");
        return 0;
    }
    if (i < a.size() && a[i] == "-s" && i + 1 < a.size()) {
        s = os::sig::number(a[i + 1].c_str());
        i += 2;
    } else if (i < a.size() && a[i] == "-n" && i + 1 < a.size()) {
        s = atoi(a[i + 1].c_str());
        i += 2;
    } else if (i < a.size() && a[i].size() > 1 && a[i][0] == '-' && a[i] != "--") {
        s = os::sig::number(a[i].c_str() + 1);
        i++;
    }
    if (i < a.size() && a[i] == "--") i++;
    if (s < 0) return berr(sh, "kill", a[i - 1] + ": invalid signal specification");
    if (i >= a.size()) {
        os::eprintf("kill: usage: kill [-s sigspec | -n signum | -sigspec] pid | jobspec ... or kill -l [sigspec]\n");
        return 2;
    }
    int r = 0;
    for (; i < a.size(); i++) {
        int e;
        if (a[i][0] == '%') {
            auto j = sh.job_spec(a[i]);
            if (!j) { r = berr(sh, "kill", a[i] + ": no such job"); continue; }
            // without job control the job shares the shell's group: signal its processes one by one
            bool own = j->pgid != os::self()->pgid;
            e = own ? os::kill(-j->pgid, s) : 0;
            if (!own)
                for (int pid : j->pids) {
                    int e2 = os::kill(pid, s);
                    if (e2 && e2 != -ESRCH) e = e2;
                }
            if (j->state == Job::STOPPED && s != os::sig::CONT) {
                if (own) os::kill(-j->pgid, os::sig::CONT);
                else for (int pid : j->pids) os::kill(pid, os::sig::CONT);
            }
        } else {
            long long pid;
            if (!util::to_long(a[i], &pid)) { r = berr(sh, "kill", a[i] + ": arguments must be process or job IDs"); continue; }
            e = os::kill((int)pid, s);
        }
        if (e) r = berr(sh, "kill", "(" + a[i] + ") - " + os::errstr(e));
    }
    return r;
}

static int b_trap(Shell &sh, Args &a)
{
    if (a.size() == 1 || (a.size() == 2 && a[1] == "-p")) {
        for (auto &kv : sh.traps)
            os::printf("trap -- %s %s\n", util::shell_quote(kv.second).c_str(), kv.first == 0 ? "EXIT" : (std::string("SIG") + os::sig::name(kv.first)).c_str());
        return 0;
    }
    if (a[1] == "-l") {
        for (int k = 1; k < 32; k++) os::printf("%2d) SIG%-8s%s", k, os::sig::name(k), k % 5 == 0 ? "\n" : "\t");
        os::printf("\n");
        return 0;
    }
    size_t i = 1;
    if (a[i] == "--") i++;
    std::string action = a[i];
    bool reset = action == "-";
    long long tmp;
    if (util::to_long(action, &tmp) && a.size() == i + 1) { reset = true; }
    else i++;
    int r = 0;
    os::Proc *me = os::self();
    for (; i < a.size(); i++) {
        std::string nm = a[i];
        int s = (nm == "EXIT" || nm == "0") ? 0 : os::sig::number(nm.c_str());
        if (nm == "ERR" || nm == "DEBUG" || nm == "RETURN") { sh.traps[100 + (nm == "ERR" ? 0 : nm == "DEBUG" ? 1 : 2)] = reset ? "" : action; continue; }
        if (s < 0) { r = berr(sh, "trap", nm + ": invalid signal specification"); continue; }
        uint32_t bit = s ? 1u << s : 0;
        if (reset) {
            sh.traps.erase(s);
            me->sigcatch &= ~bit;
            me->sigignore &= ~bit;
            sh.ign_inherit &= ~bit;
            if (sh.interactive_ && s == os::sig::INT) me->sigcatch |= bit;
        } else if (action.empty()) {
            sh.traps[s] = "";
            me->sigignore |= bit;
            me->sigcatch &= ~bit;
            sh.ign_inherit |= bit;
        } else {
            sh.traps[s] = action;
            if (s == os::sig::KILL || s == os::sig::STOP) continue;
            me->sigcatch |= bit;
            me->sigignore &= ~bit;
        }
    }
    return r;
}

static int b_umask(Shell &sh, Args &a)
{
    os::Proc *p = os::self();
    bool sym = false;
    size_t i = 1;
    if (i < a.size() && a[i] == "-S") { sym = true; i++; }
    if (i >= a.size()) {
        if (sym) {
            unsigned m = ~p->umask & 0777;
            auto part = [&](int sh2) {
                std::string s;
                if (m & (4 << sh2)) s += 'r';
                if (m & (2 << sh2)) s += 'w';
                if (m & (1 << sh2)) s += 'x';
                return s;
            };
            os::printf("u=%s,g=%s,o=%s\n", part(6).c_str(), part(3).c_str(), part(0).c_str());
        } else os::printf("%04o\n", p->umask);
        return 0;
    }
    char *e;
    long v = strtol(a[i].c_str(), &e, 8);
    if (*e || v < 0 || v > 0777) return berr(sh, "umask", a[i] + ": octal number out of range");
    p->umask = (int)v;
    return 0;
}

static int b_read(Shell &sh, Args &a)
{
    bool raw = false, silent = false;
    int nchars = -1;
    bool exact = false;
    std::string delim = "\n", prompt, arrname;
    double timeout = -1;
    int fd = 0;
    size_t i = 1;
    for (; i < a.size() && a[i].size() > 1 && a[i][0] == '-'; i++) {
        const std::string &s = a[i];
        if (s == "--") { i++; break; }
        for (size_t k = 1; k < s.size(); k++) {
            char c = s[k];
            auto val = [&]() -> std::string {
                if (k + 1 < s.size()) { std::string v = s.substr(k + 1); k = s.size(); return v; }
                if (i + 1 < a.size()) { k = s.size(); return a[++i]; }
                return "";
            };
            switch (c) {
                case 'r': raw = true; break;
                case 's': silent = true; break;
                case 'e': break;
                case 'p': prompt = val(); break;
                case 'n': nchars = atoi(val().c_str()); break;
                case 'N': nchars = atoi(val().c_str()); exact = true; break;
                case 'd': { std::string d = val(); delim = d.empty() ? std::string(1, '\0') : d.substr(0, 1); break; }
                case 't': timeout = atof(val().c_str()); break;
                case 'a': arrname = val(); break;
                case 'u': fd = atoi(val().c_str()); break;
                default: return berr(sh, "read", std::string("-") + c + ": invalid option", 2);
            }
        }
    }
    std::vector<std::string> names(a.begin() + i, a.end());
    if (names.empty() && arrname.empty()) names.push_back("REPLY");
    os::FileP f = os::get(fd);
    if (!f) return berr(sh, "read", std::to_string(fd) + ": invalid file descriptor: Bad file descriptor");
    bool tty = f->isatty();
    os::Termios saved = os::tty_getattr();
    bool changed = false;
    if (tty && (silent || nchars >= 0 || delim != "\n")) {
        os::Termios t = saved;
        if (silent) t.echo = false;
        if (nchars >= 0 || delim != "\n") t.icanon = false;
        os::tty_setattr(t);
        changed = true;
    }
    if (!prompt.empty() && tty) { os::eprintf("%s", prompt.c_str()); }
    std::string line;
    bool got_delim = false, eof = false;
    uint64_t deadline = timeout >= 0 ? os::micros() + (uint64_t)(timeout * 1e6) : 0;
    bool timed_out = false;
    for (;;) {
        if (nchars >= 0 && (int)util::utf8_len(line) >= nchars) break;
        if (timeout >= 0) {
            while (!f->readable_now()) {
                if (os::micros() >= deadline) { timed_out = true; break; }
                if (os::fatal_pending()) break;
                os::wait_change(20);
            }
            if (timed_out) break;
        }
        char c;
        long k = f->read(&c, 1);
        if (k <= 0) { eof = true; break; }
        if (!exact && c == delim[0]) { got_delim = true; break; }
        if (!raw && c == '\\' && !exact) {
            char d;
            if (f->read(&d, 1) <= 0) { eof = true; break; }
            if (d == '\n') continue;
            line += '\x01';   // marks an escaped char (not a separator)
            line += d;
            continue;
        }
        if (changed && !silent && !saved.icanon == false && tty) {
            // non-canonical echo handled by the tty
        }
        line += c;
    }
    if (changed) os::tty_setattr(saved);
    if (silent && tty && got_delim) os::eprintf("\n");
    if (timed_out) return 142;
    // split by IFS
    std::string ifs = sh.isset("IFS") ? sh.get("IFS") : " \t\n";
    auto is_ifs = [&](char c) { return ifs.find(c) != std::string::npos; };
    auto is_ws = [&](char c) { return (c == ' ' || c == '\t' || c == '\n') && is_ifs(c); };
    std::vector<std::string> fields;
    std::string cur;
    size_t p = 0;
    bool to_array = !arrname.empty();
    size_t want = to_array ? (size_t)-1 : names.size();
    while (p < line.size() && is_ws(line[p])) p++;
    if (exact || nchars >= 0 ? false : false) {}
    if (exact) { fields.push_back(line); p = line.size(); }
    while (p < line.size()) {
        if (fields.size() + 1 == want) {
            // the last name gets the rest, minus trailing IFS whitespace
            std::string rest;
            for (size_t q = p; q < line.size(); q++) {
                if (line[q] == '\x01') { rest += '\x01'; rest += line[++q]; continue; }
                rest += line[q];
            }
            size_t e = rest.size();
            while (e > 0 && is_ws(rest[e - 1]) && !(e >= 2 && rest[e - 2] == '\x01')) e--;
            rest.resize(e);
            std::string clean;
            for (size_t q = 0; q < rest.size(); q++) {
                if (rest[q] == '\x01') { clean += rest[++q]; continue; }
                clean += rest[q];
            }
            fields.push_back(clean);
            p = line.size();
            break;
        }
        char c = line[p];
        if (c == '\x01') { cur += line[p + 1]; p += 2; continue; }
        if (is_ifs(c)) {
            fields.push_back(cur);
            cur.clear();
            if (is_ws(c)) while (p < line.size() && is_ws(line[p])) p++;
            else p++;
            if (p < line.size() && is_ifs(line[p]) && !is_ws(line[p]) && is_ws(c)) p++;
            while (p < line.size() && is_ws(line[p])) p++;
            continue;
        }
        cur += c;
        p++;
        if (p >= line.size()) fields.push_back(cur);
    }
    if (to_array) {
        sh.set_array(arrname, fields);
    } else {
        for (size_t k = 0; k < names.size(); k++) {
            if (!valid_name(names[k])) return berr(sh, "read", "`" + names[k] + "': not a valid identifier");
            sh.set(names[k], k < fields.size() ? fields[k] : "");
        }
    }
    return (eof && !got_delim) ? 1 : 0;
}

static int b_mapfile(Shell &sh, Args &a)
{
    bool strip = false;
    long long count = 0, skip = 0;
    char delim = '\n';
    int fd = 0;
    size_t i = 1;
    for (; i < a.size() && a[i][0] == '-' && a[i].size() > 1; i++) {
        if (a[i] == "-t") strip = true;
        else if (a[i] == "-n" && i + 1 < a.size()) util::to_long(a[++i], &count);
        else if (a[i] == "-s" && i + 1 < a.size()) util::to_long(a[++i], &skip);
        else if (a[i] == "-d" && i + 1 < a.size()) { delim = a[++i].empty() ? 0 : a[i][0]; }
        else if (a[i] == "-u" && i + 1 < a.size()) fd = atoi(a[++i].c_str());
    }
    std::string name = i < a.size() ? a[i] : "MAPFILE";
    std::vector<std::string> v;
    os::Reader rd(fd);
    std::string cur;
    long long n = 0;
    for (;;) {
        int c = rd.getc();
        if (c < 0) break;
        cur += (char)c;
        if ((char)c == delim) {
            if (strip) cur.pop_back();
            if (n++ >= skip) v.push_back(cur);
            cur.clear();
            if (count && (long long)v.size() >= count) break;
        }
    }
    if (!cur.empty() && (!count || (long long)v.size() < count)) v.push_back(cur);
    sh.set_array(name, v);
    return 0;
}

static int b_let(Shell &sh, Args &a)
{
    if (a.size() < 2) return berr(sh, "let", "expression expected");
    long long v = 0;
    for (size_t i = 1; i < a.size(); i++) {
        bool ok;
        v = sh.arith(a[i], &ok);
        if (!ok) return 1;
    }
    return v ? 0 : 1;
}

static int b_getopts(Shell &sh, Args &a)
{
    if (a.size() < 3) {
        os::eprintf("getopts: usage: getopts optstring name [arg ...]\n");
        return 2;
    }
    std::string spec = a[1], name = a[2];
    std::vector<std::string> args = a.size() > 3 ? std::vector<std::string>(a.begin() + 3, a.end()) : sh.pos;
    bool silent = !spec.empty() && spec[0] == ':';
    long long ind = 1;
    util::to_long(sh.get("OPTIND"), &ind);
    if (ind < 1) ind = 1;
    long long sub = 0;
    util::to_long(sh.get("\x01optsub"), &sub);
    if (ind > (long long)args.size()) { sh.set(name, "?"); return 1; }
    const std::string &cur = args[ind - 1];
    if (sub == 0) {
        if (cur.size() < 2 || cur[0] != '-') { sh.set(name, "?"); return 1; }
        if (cur == "--") { sh.set("OPTIND", std::to_string(ind + 1)); sh.set(name, "?"); return 1; }
        sub = 1;
    }
    char c = cur[sub];
    sub++;
    auto advance = [&]() {
        if (sub >= (long long)cur.size()) { ind++; sub = 0; }
    };
    size_t p = spec.find(c);
    sh.unset("OPTARG");
    if (p == std::string::npos || c == ':') {
        advance();
        if (silent) { sh.set("OPTARG", std::string(1, c)); }
        else os::eprintf("%s: illegal option -- %c\n", sh.arg0.c_str(), c);
        sh.set(name, "?");
    } else if (p + 1 < spec.size() && spec[p + 1] == ':') {
        if (sub < (long long)cur.size()) { sh.set("OPTARG", cur.substr(sub)); ind++; sub = 0; }
        else if (ind < (long long)args.size()) { sh.set("OPTARG", args[ind]); ind += 2; sub = 0; }
        else {
            ind++;
            sub = 0;
            if (silent) { sh.set(name, ":"); sh.set("OPTARG", std::string(1, c)); }
            else { os::eprintf("%s: option requires an argument -- %c\n", sh.arg0.c_str(), c); sh.set(name, "?"); }
            sh.set("OPTIND", std::to_string(ind));
            sh.vars["\x01optsub"].v = {std::to_string(sub)};
            return 0;
        }
        sh.set(name, std::string(1, c));
    } else {
        advance();
        sh.set(name, std::string(1, c));
    }
    sh.set("OPTIND", std::to_string(ind));
    sh.vars["\x01optsub"].v = {std::to_string(sub)};
    return 0;
}

static int b_dirs(Shell &sh, Args &a)
{
    auto show = [&]() {
        std::string home = sh.get("HOME");
        auto t = [&](const std::string &d) { return !home.empty() && util::starts_with(d, home) ? "~" + d.substr(home.size()) : d; };
        std::string l = t(os::self()->cwd);
        for (auto it = sh.dirstack.rbegin(); it != sh.dirstack.rend(); ++it) l += " " + t(*it);
        os::printf("%s\n", l.c_str());
    };
    if (a[0] == "dirs") {
        if (a.size() > 1 && a[1] == "-c") sh.dirstack.clear();
        else show();
        return 0;
    }
    if (a[0] == "pushd") {
        std::string old = os::self()->cwd;
        if (a.size() < 2) {
            if (sh.dirstack.empty()) return berr(sh, "pushd", "no other directory");
            std::string top = sh.dirstack.back();
            sh.dirstack.back() = old;
            Args c = {"cd", top};
            if (b_cd(sh, c)) return 1;
        } else {
            Args c = {"cd", a[1]};
            if (b_cd(sh, c)) return 1;
            sh.dirstack.push_back(old);
        }
        show();
        return 0;
    }
    if (sh.dirstack.empty()) return berr(sh, "popd", "directory stack empty");
    std::string d = sh.dirstack.back();
    sh.dirstack.pop_back();
    Args c = {"cd", d};
    if (b_cd(sh, c)) return 1;
    show();
    return 0;
}

static int b_disown(Shell &sh, Args &a)
{
    auto j = sh.job_spec(a.size() > 1 ? a[1] : "");
    if (!j) return berr(sh, "disown", "current: no such job");
    sh.jobs.erase(std::remove(sh.jobs.begin(), sh.jobs.end(), j), sh.jobs.end());
    return 0;
}

static int b_suspend(Shell &sh, Args &)
{
    if (sh.login) return berr(sh, "suspend", "cannot suspend a login shell");
    os::kill(os::self()->pid, os::sig::STOP);
    os::check();
    return 0;
}

static int b_ulimit(Shell &sh, Args &a)
{
    // There are no resource limits on this system except these real ones.
    size_t i = 1;
    char what = 'f';
    bool all = false;
    for (; i < a.size() && a[i][0] == '-'; i++) {
        if (a[i] == "-a") all = true;
        else if (a[i].size() > 1) what = a[i].back();
    }
    if (i < a.size()) return berr(sh, "ulimit", "cannot modify limit: Operation not permitted");
    auto val = [&](char c) -> std::string {
        if (c == 's') return std::to_string(os::self()->stack / 1024 ? os::self()->stack / 1024 : 20);
        if (c == 'n') return "16";
        if (c == 'u') return "unlimited";
        return "unlimited";
    };
    if (all) {
        os::printf("file size               (blocks, -f) %s\nopen files                      (-n) %s\nstack size              (kbytes, -s) %s\n",
                   val('f').c_str(), val('n').c_str(), val('s').c_str());
        return 0;
    }
    os::printf("%s\n", val(what).c_str());
    return 0;
}

static int b_compgen(Shell &sh, Args &a)
{
    std::string kinds, word;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i][0] == '-' && a[i].size() > 1) {
            if (a[i] == "-A" && i + 1 < a.size()) {
                std::string k = a[++i];
                kinds += k == "command" ? "c" : k == "file" ? "f" : k == "directory" ? "d" : k == "variable" ? "v" : k == "alias" ? "a" : k == "builtin" ? "b" : k == "function" ? "F" : "";
            } else kinds += a[i].substr(1);
        } else word = a[i];
    }
    std::vector<std::string> out;
    for (char k : kinds) {
        if (k == 'b' || k == 'c') for (auto &b : Shell::builtin_names()) out.push_back(b);
        if (k == 'a' || k == 'c') for (auto &kv : sh.aliases) out.push_back(kv.first);
        if (k == 'F' || k == 'c') for (auto &kv : sh.funcs) out.push_back(kv.first);
        if (k == 'c') for (const os::Cmd *c = os::first_cmd(); c; c = c->next) out.push_back(c->name);
        if (k == 'v') for (auto &kv : sh.vars) if (kv.first[0] != '\x01') out.push_back(kv.first);
        if (k == 'u') for (auto &u : users::all_users()) out.push_back(u.name);
        if (k == 'g') for (auto &g : users::all_groups()) out.push_back(g.name);
        if (k == 'f' || k == 'd') {
            std::string dir = word.find('/') != std::string::npos ? word.substr(0, word.rfind('/') + 1) : "";
            std::vector<std::string> names;
            vfs::list(dir.empty() ? "." : dir, names);
            for (auto &n : names) {
                std::string p = dir + n;
                if (k == 'd' && !vfs::isdir(p)) continue;
                out.push_back(p);
            }
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    int r = 1;
    for (auto &o : out)
        if (util::starts_with(o, word)) { os::printf("%s\n", o.c_str()); r = 0; }
    return r;
}

static int b_help(Shell &sh, Args &a);

struct BI { const char *name; Shell::Builtin fn; bool special; const char *usage; };
static const BI BUILTINS[] = {
    {":", b_colon, true, ": [arguments]"},
    {".", b_source, true, ". filename [arguments]"},
    {"[", b_test, false, "[ arg... ]"},
    {"alias", b_alias, false, "alias [-p] [name[=value] ... ]"},
    {"bg", b_fg, false, "bg [job_spec ...]"},
    {"break", b_break, true, "break [n]"},
    {"builtin", b_builtin, false, "builtin [shell-builtin [arg ...]]"},
    {"cd", b_cd, false, "cd [-L|-P] [dir]"},
    {"command", b_command, false, "command [-pVv] command [arg ...]"},
    {"compgen", b_compgen, false, "compgen [-abcdfguv] [-A action] [word]"},
    {"continue", b_break, true, "continue [n]"},
    {"declare", b_declare, false, "declare [-aAfFgilprux] [name[=value] ...]"},
    {"dirs", b_dirs, false, "dirs [-c]"},
    {"disown", b_disown, false, "disown [jobspec]"},
    {"echo", b_echo, false, "echo [-neE] [arg ...]"},
    {"eval", b_eval, true, "eval [arg ...]"},
    {"exec", b_exec, true, "exec [command [argument ...]] [redirection ...]"},
    {"exit", b_exit, true, "exit [n]"},
    {"export", b_export, true, "export [-fn] [name[=value] ...] or export -p"},
    {"false", b_false, false, "false"},
    {"fg", b_fg, false, "fg [job_spec]"},
    {"getopts", b_getopts, false, "getopts optstring name [arg ...]"},
    {"hash", b_hash, false, "hash [-r] [name ...]"},
    {"help", b_help, false, "help [pattern ...]"},
    {"history", b_history, false, "history [-c] [-d offset] [n] or history -rw"},
    {"jobs", b_jobs, false, "jobs [-lp]"},
    {"kill", b_kill, false, "kill [-s sigspec | -n signum | -sigspec] pid | jobspec ... or kill -l [sigspec]"},
    {"let", b_let, false, "let arg [arg ...]"},
    {"local", b_local, false, "local [option] name[=value] ..."},
    {"logout", b_logout, false, "logout [n]"},
    {"mapfile", b_mapfile, false, "mapfile [-d delim] [-n count] [-s count] [-t] [-u fd] [array]"},
    {"popd", b_dirs, false, "popd"},
    {"printf", b_printf, false, "printf [-v var] format [arguments]"},
    {"pushd", b_dirs, false, "pushd [dir]"},
    {"pwd", b_pwd, false, "pwd [-LP]"},
    {"read", b_read, false, "read [-rs] [-a array] [-d delim] [-n nchars] [-N nchars] [-p prompt] [-t timeout] [-u fd] [name ...]"},
    {"readarray", b_mapfile, false, "readarray [-d delim] [-n count] [-s count] [-t] [-u fd] [array]"},
    {"readonly", b_readonly, true, "readonly [-p] [name[=value] ...]"},
    {"return", b_return, true, "return [n]"},
    {"set", b_set, true, "set [-abefhmnuvxBCHP] [-o option-name] [--] [arg ...]"},
    {"shift", b_shift, true, "shift [n]"},
    {"shopt", b_shopt, false, "shopt [-pqsu] [optname ...]"},
    {"source", b_source, true, "source filename [arguments]"},
    {"suspend", b_suspend, false, "suspend"},
    {"test", b_test, false, "test [expr]"},
    {"trap", b_trap, true, "trap [-lp] [[arg] signal_spec ...]"},
    {"true", b_colon, false, "true"},
    {"type", b_type, false, "type [-afptP] name [name ...]"},
    {"typeset", b_declare, false, "typeset [-aAfFgilprux] name[=value] ..."},
    {"ulimit", b_ulimit, false, "ulimit [-a] [-sn]"},
    {"umask", b_umask, false, "umask [-S] [mode]"},
    {"unalias", b_unalias, false, "unalias [-a] name [name ...]"},
    {"unset", b_unset, true, "unset [-f] [-v] [name ...]"},
    {"wait", b_wait, false, "wait [-n] [id ...]"},
};

static int b_help(Shell &sh, Args &a)
{
    (void)sh;
    if (a.size() > 1) {
        int r = 1;
        for (size_t i = 1; i < a.size(); i++)
            for (auto &b : BUILTINS)
                if (util::fnmatch((a[i] + "*").c_str(), b.name)) { os::printf("%s: %s\n", b.name, b.usage); r = 0; }
        if (r) os::eprintf("bash: help: no help topics match `%s'.  Try `man -k %s' or `info %s'.\n", a[1].c_str(), a[1].c_str(), a[1].c_str());
        return r;
    }
    os::printf("GNU bash-compatible dsh, version 5.2 (dark116 OS)\n"
               "These shell commands are defined internally.  Type `help' to see this list.\n"
               "Type `help name' to find out more about the function `name'.\n"
               "Use `man -k' or `info' to find out more about commands not in this list.\n"
               "Every other command is a program in /bin: `ls /bin' lists them, `man <cmd>' explains one.\n\n");
    int cols, rows;
    os::tty_winsize(&rows, &cols);
    int w = cols >= 80 ? 39 : cols - 1;
    int per = cols >= 80 ? 2 : 1;
    int k = 0;
    for (auto &b : BUILTINS) {
        std::string u = b.usage;
        if ((int)u.size() > w - 1) u = u.substr(0, w - 2) + ">";
        os::printf("%-*s%s", w, u.c_str(), ++k % per == 0 ? "\n" : " ");
    }
    os::printf("\n job_spec [&]                          (( expression ))\n [[ expression ]]                      for NAME [in WORDS ... ] ; do COMMANDS; done\n"
               " case WORD in [PATTERN [| PATTERN]...) COMMANDS ;;]... esac\n if COMMANDS; then COMMANDS; [ elif COMMANDS; then COMMANDS; ]... [ else COMMANDS; ] fi\n"
               " while COMMANDS; do COMMANDS; done     until COMMANDS; do COMMANDS; done\n function name { COMMANDS ; } or name () { COMMANDS ; }\n"
               " time pipeline                         { COMMANDS ; }\n");
    return 0;
}

Shell::Builtin Shell::builtin(const std::string &name)
{
    for (auto &b : BUILTINS)
        if (name == b.name) return b.fn;
    return nullptr;
}
bool Shell::special_builtin(const std::string &name)
{
    for (auto &b : BUILTINS)
        if (name == b.name) return b.special;
    return false;
}
std::vector<std::string> Shell::builtin_names()
{
    std::vector<std::string> v;
    for (auto &b : BUILTINS) v.push_back(b.name);
    return v;
}

}  // namespace sh
