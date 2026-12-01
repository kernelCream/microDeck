// Core utilities: echo printf test env which seq expr date cal uname id who stty tput xargs tee ...
#include "common.h"
#include <sys/time.h>
#include "../shell/shell.h"
#include "../procfs.h"
#include "../port.h"
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include <algorithm>

using namespace cmd;

static std::vector<std::string> args_of(int argc, char **argv) { return std::vector<std::string>(argv, argv + argc); }

DCMD(echo, 6, "display a line of text") { return sh::do_echo(args_of(argc, argv)); }
DCMD(printf, 8, "format and print data")
{
    auto a = args_of(argc, argv);
    if (a.size() > 1 && a[1] == "--") a.erase(a.begin() + 1);
    return sh::do_printf(a);
}
DCMD(test, 6, "check file types and compare values") { return sh::do_test(args_of(argc, argv), false); }
DCMD_ALIAS(bracket_, "[", cmd_test, 6, "check file types and compare values")
DCMD(true, 4, "do nothing, successfully") { return 0; }
DCMD(false, 4, "do nothing, unsuccessfully") { return 1; }

DCMD(yes, 6, "output a string repeatedly until killed")
{
    std::string s;
    for (int i = 1; i < argc; i++) s += (i > 1 ? " " : "") + std::string(argv[i]);
    if (argc < 2) s = "y";
    s += "\n";
    std::string block;
    while (block.size() < 512) block += s;
    for (;;) {
        if (os::write(1, block.data(), block.size()) < 0) return 0;
        if (stop()) return 130;
    }
}

static bool parse_duration(const std::string &s, double *sec)
{
    if (s == "infinity" || s == "inf") { *sec = 1e12; return true; }
    char *e;
    double v = strtod(s.c_str(), &e);
    if (e == s.c_str() || v < 0) return false;
    std::string u = e;
    if (u.empty() || u == "s") *sec = v;
    else if (u == "m") *sec = v * 60;
    else if (u == "h") *sec = v * 3600;
    else if (u == "d") *sec = v * 86400;
    else return false;
    return true;
}

DCMD(sleep, 6, "delay for a specified amount of time")
{
    if (argc < 2) { eprintf("sleep: missing operand\nTry 'sleep --help' for more information.\n"); return 1; }
    double total = 0;
    for (int i = 1; i < argc; i++) {
        double s;
        if (!parse_duration(argv[i], &s)) { eprintf("sleep: invalid time interval '%s'\n", argv[i]); return 1; }
        total += s;
    }
    uint64_t end = os::micros() + (uint64_t)(total * 1e6);
    while (os::micros() < end) {
        uint64_t left = (end - os::micros()) / 1000;
        os::sleep_ms(left > 1000 ? 1000 : (uint32_t)left + 1);
        if (stop()) return 130;
    }
    return 0;
}

DCMD(env, 8, "run a program in a modified environment")
{
    os::Proc *p = os::self();
    int i = 1;
    for (; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-i" || a == "-" || a == "--ignore-environment") { p->env.clear(); continue; }
        if ((a == "-u" || a == "--unset") && i + 1 < argc) { p->unsetenv(argv[++i]); continue; }
        if (a == "-C" && i + 1 < argc) {
            int e = vfs::chdir(argv[++i]);
            if (e) { eprintf("env: cannot change directory to '%s': %s\n", argv[i], os::errstr(e)); return 125; }
            continue;
        }
        if (a == "--") { i++; break; }
        if (a.size() > 1 && a[0] == '-' && a.find('=') == std::string::npos) { eprintf("env: invalid option -- '%s'\n", a.c_str() + 1); return 125; }
        break;
    }
    for (; i < argc && strchr(argv[i], '='); i++) {
        std::string a = argv[i];
        size_t eq = a.find('=');
        p->setenv(a.substr(0, eq), a.substr(eq + 1));
    }
    if (i >= argc) {
        for (auto &e : p->env) os::printf("%s\n", e.c_str());
        return 0;
    }
    int r = sh::run_program(operands(argc, argv, i), true);
    return r == 127 ? 127 : r;
}

DCMD(printenv, 6, "print all or part of environment")
{
    os::Proc *p = os::self();
    if (argc < 2) {
        for (auto &e : p->env) os::printf("%s\n", e.c_str());
        return 0;
    }
    int r = 0;
    for (int i = 1; i < argc; i++) {
        bool f = false;
        size_t n = strlen(argv[i]);
        for (auto &e : p->env)
            if (e.size() > n && e[n] == '=' && !e.compare(0, n, argv[i])) { os::printf("%s\n", e.c_str() + n + 1); f = true; }
        if (!f) r = 1;
    }
    return r;
}

DCMD(which, 6, "locate a command")
{
    bool all = false;
    int i = 1;
    if (i < argc && !strcmp(argv[i], "-a")) { all = true; i++; }
    std::string path = os::self()->getenv("PATH");
    int r = 0;
    for (; i < argc; i++) {
        bool found = false;
        std::string name = argv[i];
        if (name.find('/') != std::string::npos) {
            if (vfs::access(name, vfs::X_OK_) == 0) { os::printf("%s\n", name.c_str()); continue; }
            r = 1;
            continue;
        }
        for (auto &d : util::split(path, ':')) {
            std::string c = vfs::join(d.empty() ? "." : d, name);
            std::string app;
            vfs::Stat st;
            if (vfs::is_cmd_path(c, &app) || (vfs::stat(c, &st) == 0 && st.isreg() && vfs::access(c, vfs::X_OK_) == 0)) {
                os::printf("%s\n", c.c_str());
                found = true;
                if (!all) break;
            }
        }
        if (!found) r = 1;
    }
    return r;
}

DCMD(whereis, 6, "locate the binary and manual page for a command")
{
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-') continue;
        std::string l = std::string(argv[i]) + ":";
        if (os::find_cmd(argv[i])) l += std::string(" /usr/bin/") + argv[i] + " /usr/share/man/man1/" + argv[i] + ".1";
        else {
            std::string c = std::string("/usr/local/bin/") + argv[i];
            if (vfs::exists(c)) l += " " + c;
        }
        os::printf("%s\n", l.c_str());
    }
    return 0;
}

DCMD(basename, 6, "strip directory and suffix from filenames")
{
    bool multi = false, zero = false;
    std::string suffix;
    os::Getopt g(argc, argv, "as:z", "multiple=a,suffix:=s,zero=z");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'a') multi = true;
        else if (c == 's') { suffix = g.arg; multi = true; }
        else if (c == 'z') zero = true;
        else return 1;
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) { eprintf("basename: missing operand\nTry 'basename --help' for more information.\n"); return 1; }
    if (!multi && ops.size() == 2) { suffix = ops[1]; ops.pop_back(); }
    else if (!multi && ops.size() > 2) { eprintf("basename: extra operand '%s'\n", ops[2].c_str()); return 1; }
    for (auto &o : ops) {
        std::string b = vfs::basename(o);
        if (!suffix.empty() && b.size() > suffix.size() && util::ends_with(b, suffix)) b.resize(b.size() - suffix.size());
        os::printf("%s%c", b.c_str(), zero ? 0 : '\n');
    }
    return 0;
}

DCMD(dirname, 6, "strip last component from file name")
{
    if (argc < 2) { eprintf("dirname: missing operand\n"); return 1; }
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-z")) continue;
        std::string p = argv[i];
        while (p.size() > 1 && p.back() == '/') p.pop_back();
        size_t s = p.rfind('/');
        std::string d = s == std::string::npos ? "." : s == 0 ? "/" : p.substr(0, s);
        while (d.size() > 1 && d.back() == '/') d.pop_back();
        os::printf("%s\n", d.c_str());
    }
    return 0;
}

DCMD(realpath, 6, "print the resolved path")
{
    bool missing_ok = false, quiet = false, no_symlinks = false;
    os::Getopt g(argc, argv, "emqsLP", "canonicalize-existing=e,canonicalize-missing=m,quiet=q,strip=s,no-symlinks=s");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'm') missing_ok = true;
        else if (c == 'q') quiet = true;
        else if (c == 's') no_symlinks = true;
        else if (c == '?') return 1;
    }
    int r = 0;
    for (int i = g.ind; i < argc; i++) {
        std::string out;
        if (no_symlinks) { os::printf("%s\n", vfs::abspath(argv[i]).c_str()); continue; }
        int e = vfs::realpath(argv[i], &out);
        if (e && missing_ok) { os::printf("%s\n", vfs::abspath(argv[i]).c_str()); continue; }
        if (e) { if (!quiet) eprintf("realpath: %s: %s\n", argv[i], os::errstr(e)); r = 1; continue; }
        os::printf("%s\n", out.c_str());
    }
    return r;
}

DCMD(readlink, 6, "print resolved symbolic links or canonical file names")
{
    bool canon = false, nonl = false, quiet = false;
    os::Getopt g(argc, argv, "femnqsvz", "canonicalize=f,canonicalize-existing=e,canonicalize-missing=m,no-newline=n,quiet=q,silent=s");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'f' || c == 'e' || c == 'm') canon = true;
        else if (c == 'n') nonl = true;
        else if (c == 'q' || c == 's') quiet = true;
        else if (c == '?') return 1;
    }
    int r = 0;
    for (int i = g.ind; i < argc; i++) {
        std::string t;
        int e = canon ? vfs::realpath(argv[i], &t) : vfs::readlink(argv[i], &t);
        if (e) { if (!quiet && canon) eprintf("readlink: %s: %s\n", argv[i], os::errstr(e)); r = 1; continue; }
        os::printf("%s%s", t.c_str(), nonl ? "" : "\n");
    }
    return r;
}

DCMD(pwd, 6, "print name of current/working directory")
{
    std::string cwd = os::self()->cwd;
    if (argc > 1 && !strcmp(argv[1], "-P")) {
        std::string rp;
        if (vfs::realpath(cwd, &rp) == 0) cwd = rp;
    }
    os::printf("%s\n", cwd.c_str());
    return 0;
}

DCMD(seq, 8, "print a sequence of numbers")
{
    std::string sep = "\n", fmt;
    bool width = false;
    int i = 1;
    for (; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-w" || a == "--equal-width") width = true;
        else if ((a == "-s" || a == "--separator") && i + 1 < argc) sep = argv[++i];
        else if (!a.compare(0, 2, "-s") && a.size() > 2) sep = a.substr(2);
        else if ((a == "-f" || a == "--format") && i + 1 < argc) fmt = argv[++i];
        else if (a == "--") { i++; break; }
        else if (a.size() > 1 && a[0] == '-' && !isdigit((unsigned char)a[1]) && a[1] != '.') { eprintf("seq: invalid option -- '%s'\n", a.c_str() + 1); return 1; }
        else break;
    }
    auto ops = operands(argc, argv, i);
    if (ops.empty() || ops.size() > 3) { eprintf("seq: missing operand\nTry 'seq --help' for more information.\n"); return 1; }
    double first = 1, inc = 1, last;
    std::vector<double> v;
    int prec = 0;
    for (auto &o : ops) {
        double d;
        if (!util::to_double(o, &d)) { eprintf("seq: invalid floating point argument: '%s'\n", o.c_str()); return 1; }
        v.push_back(d);
        size_t dot = o.find('.');
        if (dot != std::string::npos) prec = std::max(prec, (int)(o.size() - dot - 1));
    }
    if (v.size() == 1) last = v[0];
    else if (v.size() == 2) { first = v[0]; last = v[1]; }
    else { first = v[0]; inc = v[1]; last = v[2]; }
    if (inc == 0) { eprintf("seq: invalid Zero increment value: '0'\n"); return 1; }
    int w = 0;
    if (width) {
        char b[64];
        snprintf(b, sizeof b, "%.*f", prec, first);
        w = (int)strlen(b);
        snprintf(b, sizeof b, "%.*f", prec, last);
        w = std::max(w, (int)strlen(b));
    }
    std::string o;
    bool firstout = true;
    for (long long k = 0;; k++) {
        double x = first + k * inc;
        if ((inc > 0 && x > last + 1e-9) || (inc < 0 && x < last - 1e-9)) break;
        char b[128];
        if (!fmt.empty()) snprintf(b, sizeof b, fmt.c_str(), x);
        else if (width) snprintf(b, sizeof b, "%0*.*f", w, prec, x);
        else snprintf(b, sizeof b, "%.*f", prec, x);
        if (!firstout) o += sep;
        o += b;
        firstout = false;
        if (o.size() > 1024) { out(o); o.clear(); if (stop()) return 130; }
    }
    if (!firstout) o += "\n";
    out(o);
    return 0;
}

// ---------------------------------------------------------------- expr
namespace {
struct Expr {
    std::vector<std::string> a;
    size_t i = 0;
    bool err = false;
    std::string msg;
    static bool isnum(const std::string &s, long long *v) { return util::to_long(s, v); }
    std::string orx()
    {
        std::string l = andx();
        while (i < a.size() && a[i] == "|") {
            i++;
            std::string r = andx();
            long long n;
            bool lnull = l.empty() || (isnum(l, &n) && n == 0);
            l = !lnull ? l : (r.empty() || (isnum(r, &n) && n == 0)) ? "0" : r;
        }
        return l;
    }
    std::string andx()
    {
        std::string l = cmp();
        while (i < a.size() && a[i] == "&") {
            i++;
            std::string r = cmp();
            long long n;
            bool ln = l.empty() || (isnum(l, &n) && n == 0), rn = r.empty() || (isnum(r, &n) && n == 0);
            l = (ln || rn) ? "0" : l;
        }
        return l;
    }
    std::string cmp()
    {
        std::string l = add();
        while (i < a.size() && (a[i] == "=" || a[i] == "!=" || a[i] == "<" || a[i] == "<=" || a[i] == ">" || a[i] == ">=")) {
            std::string op = a[i++];
            std::string r = add();
            long long x, y;
            int c;
            if (isnum(l, &x) && isnum(r, &y)) c = x < y ? -1 : x > y;
            else c = l < r ? -1 : l > r;
            bool v = op == "=" ? c == 0 : op == "!=" ? c != 0 : op == "<" ? c < 0 : op == "<=" ? c <= 0 : op == ">" ? c > 0 : c >= 0;
            l = v ? "1" : "0";
        }
        return l;
    }
    std::string add()
    {
        std::string l = mul();
        while (i < a.size() && (a[i] == "+" || a[i] == "-")) {
            std::string op = a[i++];
            std::string r = mul();
            long long x, y;
            if (!isnum(l, &x) || !isnum(r, &y)) { err = true; msg = "non-integer argument"; return "0"; }
            l = std::to_string(op == "+" ? x + y : x - y);
        }
        return l;
    }
    std::string mul()
    {
        std::string l = match();
        while (i < a.size() && (a[i] == "*" || a[i] == "/" || a[i] == "%")) {
            std::string op = a[i++];
            std::string r = match();
            long long x, y;
            if (!isnum(l, &x) || !isnum(r, &y)) { err = true; msg = "non-integer argument"; return "0"; }
            if (op != "*" && y == 0) { err = true; msg = "division by zero"; return "0"; }
            l = std::to_string(op == "*" ? x * y : op == "/" ? x / y : x % y);
        }
        return l;
    }
    std::string match()
    {
        std::string l = prim();
        while (i < a.size() && a[i] == ":") {
            i++;
            std::string re = prim();
            l = do_match(l, re);
        }
        return l;
    }
    static std::string do_match(const std::string &s, const std::string &re)
    {
        util::Regex r;
        if (!r.compile("^\\(" + re + "\\)", 0)) return "0";
        util::Match m;
        if (!r.search(s, &m)) return r.groups() > 1 ? "" : "0";
        if (r.groups() > 1) return m.so[2] >= 0 ? s.substr(m.so[2], m.eo[2] - m.so[2]) : "";
        return std::to_string(m.eo[0]);
    }
    std::string prim()
    {
        if (i >= a.size()) { err = true; msg = "syntax error: missing argument after '" + (i ? a[i - 1] : std::string()) + "'"; return ""; }
        std::string t = a[i++];
        if (t == "(") {
            std::string v = orx();
            if (i >= a.size() || a[i] != ")") { err = true; msg = "syntax error: expecting ')'"; return ""; }
            i++;
            return v;
        }
        if (t == "match" && i + 1 < a.size()) { std::string s = prim(), re = prim(); return do_match(s, re); }
        if (t == "length" && i < a.size()) return std::to_string(util::utf8_len(prim()));
        if (t == "substr" && i + 2 < a.size()) {
            std::string s = prim();
            long long p, n;
            util::to_long(prim(), &p);
            util::to_long(prim(), &n);
            if (p < 1 || n < 1 || p > (long long)s.size()) return "";
            return s.substr(p - 1, n);
        }
        if (t == "index" && i + 1 < a.size()) {
            std::string s = prim(), c = prim();
            size_t k = s.find_first_of(c);
            return std::to_string(k == std::string::npos ? 0 : k + 1);
        }
        if (t == "+" && i < a.size()) return a[i++];
        return t;
    }
};
}  // namespace

DCMD(expr, 8, "evaluate expressions")
{
    Expr e;
    for (int i = 1; i < argc; i++) e.a.push_back(argv[i]);
    if (e.a.empty()) { eprintf("expr: missing operand\n"); return 2; }
    std::string v = e.orx();
    if (!e.err && e.i < e.a.size()) { e.err = true; e.msg = "syntax error: unexpected argument '" + e.a[e.i] + "'"; }
    if (e.err) { eprintf("expr: %s\n", e.msg.c_str()); return 2; }
    os::printf("%s\n", v.c_str());
    long long n;
    return (v.empty() || (util::to_long(v, &n) && n == 0)) ? 1 : 0;
}

// ---------------------------------------------------------------- date / cal
static bool parse_date(const std::string &s, time_t *out)
{
    std::string t = util::trim(s);
    time_t now = time(nullptr);
    if (t.empty() || t == "now" || t == "today") { *out = now; return true; }
    if (t[0] == '@') { long long v; if (!util::to_long(t.substr(1), &v)) return false; *out = (time_t)v; return true; }
    if (t == "yesterday") { *out = now - 86400; return true; }
    if (t == "tomorrow") { *out = now + 86400; return true; }
    // "N unit(s) ago" / "+N unit" / "N unit"
    {
        long long n;
        char unit[16] = "", ago[8] = "";
        if (sscanf(t.c_str(), "%lld %15s %7s", &n, unit, ago) >= 2) {
            std::string u = unit;
            if (!u.empty() && u.back() == 's') u.pop_back();
            long long sec = u == "second" || u == "sec" ? 1 : u == "minute" || u == "min" ? 60 : u == "hour" ? 3600 : u == "day" ? 86400 : u == "week" ? 604800 : u == "month" ? 2592000 : u == "year" ? 31536000 : 0;
            if (sec) {
                if (!strcmp(ago, "ago")) n = -n;
                *out = now + (time_t)(n * sec);
                return true;
            }
        }
    }
    struct tm tm = {};
    int Y, M, D, h = 0, m = 0, sec = 0;
    int k = sscanf(t.c_str(), "%d-%d-%d%*[ T]%d:%d:%d", &Y, &M, &D, &h, &m, &sec);
    if (k >= 3) {
        tm.tm_year = Y - 1900;
        tm.tm_mon = M - 1;
        tm.tm_mday = D;
        tm.tm_hour = h, tm.tm_min = m, tm.tm_sec = sec;
        tm.tm_isdst = -1;
        bool utc = t.back() == 'Z';
        if (utc) {
            // timegm
            std::string saved = getenv("TZ") ? getenv("TZ") : "";
            setenv("TZ", "UTC0", 1);
            tzset();
            *out = mktime(&tm);
            if (saved.empty()) unsetenv("TZ"); else setenv("TZ", saved.c_str(), 1);
            tzset();
        } else *out = mktime(&tm);
        return true;
    }
    k = sscanf(t.c_str(), "%d:%d:%d", &h, &m, &sec);
    if (k >= 2) {
        localtime_r(&now, &tm);
        tm.tm_hour = h, tm.tm_min = m, tm.tm_sec = k == 3 ? sec : 0;
        *out = mktime(&tm);
        return true;
    }
    return false;
}

DCMD(date, 8, "print or set the system date and time")
{
    bool utc = false;
    std::string fmt, when, setv, ref;
    bool iso = false, rfc = false;
    std::string iso_spec;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-u" || a == "--utc" || a == "--universal") utc = true;
        else if ((a == "-d" || a == "--date") && i + 1 < argc) when = argv[++i];
        else if (!a.compare(0, 7, "--date=")) when = a.substr(7);
        else if ((a == "-s" || a == "--set") && i + 1 < argc) setv = argv[++i];
        else if ((a == "-r" || a == "--reference") && i + 1 < argc) ref = argv[++i];
        else if (a == "-R" || a == "--rfc-email") rfc = true;
        else if (a == "-I" || !a.compare(0, 2, "-I") || !a.compare(0, 10, "--iso-8601")) { iso = true; size_t eq = a.find('='); iso_spec = eq != std::string::npos ? a.substr(eq + 1) : a.size() > 2 && a[1] == 'I' ? a.substr(2) : "date"; }
        else if (a[0] == '+') fmt = a.substr(1);
        else if (a[0] != '-') setv = a;
        else { eprintf("date: invalid option -- '%s'\n", a.c_str() + 1); return 1; }
    }
    if (utc) { setenv("TZ", "UTC0", 1); tzset(); }
    time_t t = time(nullptr);
    if (!setv.empty()) {
        if (os::self()->euid != 0) { eprintf("date: cannot set date: Operation not permitted\n"); return 1; }
        time_t nt;
        if (!parse_date(setv, &nt)) { eprintf("date: invalid date '%s'\n", setv.c_str()); return 1; }
        struct timeval tv = {nt, 0};
        settimeofday(&tv, nullptr);
        t = nt;
    }
    if (!when.empty() && !parse_date(when, &t)) { eprintf("date: invalid date '%s'\n", when.c_str()); return 1; }
    if (!ref.empty()) {
        vfs::Stat st;
        int e = vfs::stat(ref, &st);
        if (e) { eprintf("date: %s: %s\n", ref.c_str(), os::errstr(e)); return 1; }
        t = st.mtime;
    }
    struct tm tm;
    localtime_r(&t, &tm);
    if (fmt.empty()) {
        if (rfc) fmt = "%a, %d %b %Y %H:%M:%S %z";
        else if (iso) fmt = iso_spec == "seconds" ? "%Y-%m-%dT%H:%M:%S%z" : iso_spec == "minutes" ? "%Y-%m-%dT%H:%M%z" : iso_spec == "hours" ? "%Y-%m-%dT%H%z" : "%Y-%m-%d";
        else fmt = "%a %b %e %H:%M:%S %Z %Y";
    }
    // %N (nanoseconds) and %s are not in every strftime
    std::string f2;
    for (size_t i = 0; i < fmt.size(); i++) {
        if (fmt[i] == '%' && i + 1 < fmt.size()) {
            if (fmt[i + 1] == 'N') { f2 += os::format("%09u", (unsigned)(os::micros() % 1000000) * 1000); i++; continue; }
            if (fmt[i + 1] == 's') { f2 += std::to_string((long long)t); i++; continue; }
            if (fmt[i + 1] == 'P') { f2 += tm.tm_hour < 12 ? "am" : "pm"; i++; continue; }
            if (fmt[i + 1] == ':' && i + 2 < fmt.size() && fmt[i + 2] == 'z') {
                char z[8];
                strftime(z, sizeof z, "%z", &tm);
                f2 += std::string(z, 3) + ":" + std::string(z + 3);
                i += 2;
                continue;
            }
        }
        f2 += fmt[i];
    }
    char b[512];
    size_t n = strftime(b, sizeof b, f2.c_str(), &tm);
    std::string s(b, n);
    if (iso && iso_spec != "date") {
        size_t k = s.size();
        if (k >= 5 && (s[k - 5] == '+' || s[k - 5] == '-')) s.insert(k - 2, ":");
    }
    os::printf("%s\n", s.c_str());
    if (time(nullptr) < 1600000000 && os::isatty(2) && setv.empty() && when.empty())
        eprintf("date: note: the clock is not set yet (it syncs over Wi-Fi: nmcli dev wifi connect ...)\n");
    return 0;
}

static int days_in(int y, int m)
{
    static const int d[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 1 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return d[m];
}
static int weekday(int y, int m, int d)   // 0 = Sunday
{
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 2) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m] + d) % 7;
}

static std::vector<std::string> month_lines(int y, int m, int today, bool year_in_title, bool monday)
{
    static const char *names[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    std::vector<std::string> L;
    std::string title = std::string(names[m]) + (year_in_title ? " " + std::to_string(y) : "");
    int pad = (20 - (int)title.size()) / 2;
    L.push_back(std::string(pad, ' ') + title + std::string(20 - pad - title.size(), ' '));
    L.push_back(monday ? "Mo Tu We Th Fr Sa Su" : "Su Mo Tu We Th Fr Sa");
    int wd = weekday(y, m, 1);
    if (monday) wd = (wd + 6) % 7;
    std::string row(wd * 3, ' ');
    for (int d = 1; d <= days_in(y, m); d++) {
        char b[16];
        if (d == today) snprintf(b, sizeof b, "\033[7m%2d\033[0m", d);
        else snprintf(b, sizeof b, "%2d", d);
        row += b;
        if (++wd == 7) { L.push_back(row); row.clear(); wd = 0; }
        else row += ' ';
    }
    if (!row.empty()) L.push_back(row);
    while (L.size() < 8) L.push_back("");
    for (auto &l : L) {
        int vis = (int)l.size() - (l.find("\033[7m") != std::string::npos ? 8 : 0);
        if (vis < 20) l += std::string(20 - vis, ' ');
    }
    return L;
}

DCMD(cal, 8, "display a calendar")
{
    time_t now = time(nullptr);
    struct tm tm;
    localtime_r(&now, &tm);
    int y = tm.tm_year + 1900, m = tm.tm_mon;
    bool year = false, monday = false;
    std::vector<std::string> ops;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-y")) year = true;
        else if (!strcmp(argv[i], "-m") || !strcmp(argv[i], "-M")) monday = true;
        else if (argv[i][0] != '-') ops.push_back(argv[i]);
    }
    if (ops.size() == 1) { y = atoi(ops[0].c_str()); year = true; }
    else if (ops.size() >= 2) { m = atoi(ops[0].c_str()) - 1; y = atoi(ops[1].c_str()); }
    if (m < 0 || m > 11 || y < 1 || y > 9999) { eprintf("cal: illegal month value: use 1-12\n"); return 1; }
    bool hl = os::isatty(1);
    if (!year) {
        int today = (hl && y == tm.tm_year + 1900 && m == tm.tm_mon) ? tm.tm_mday : 0;
        for (auto &l : month_lines(y, m, today, true, monday)) os::printf("%s\n", l.c_str());
        return 0;
    }
    os::printf("%s%d\n", std::string(29, ' ').c_str(), y);
    int per = term_cols() >= 66 ? 3 : 1;
    for (int r = 0; r < 12; r += per) {
        std::vector<std::vector<std::string>> blocks;
        for (int k = 0; k < per; k++) {
            int today = (hl && y == tm.tm_year + 1900 && r + k == tm.tm_mon) ? tm.tm_mday : 0;
            blocks.push_back(month_lines(y, r + k, today, false, monday));
        }
        for (size_t l = 0; l < 8; l++) {
            std::string line;
            for (int k = 0; k < per; k++) line += blocks[k][l] + (k + 1 < per ? "  " : "");
            os::printf("%s\n", util::trim(line).empty() ? "" : line.c_str());
        }
    }
    return 0;
}

// ---------------------------------------------------------------- system identity
DCMD(uname, 6, "print system information")
{
    bool s = false, n = false, r = false, v = false, m = false, p = false, i = false, o = false;
    os::Getopt g(argc, argv, "asnrvmpio", "all=a,kernel-name=s,nodename=n,kernel-release=r,kernel-version=v,machine=m,processor=p,hardware-platform=i,operating-system=o");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'a': s = n = r = v = m = p = i = o = true; break;
            case 's': s = true; break;
            case 'n': n = true; break;
            case 'r': r = true; break;
            case 'v': v = true; break;
            case 'm': m = true; break;
            case 'p': p = true; break;
            case 'i': i = true; break;
            case 'o': o = true; break;
            default: return 1;
        }
    }
    if (!(s || n || r || v || m || p || i || o)) s = true;
    std::vector<std::string> f;
    if (s) f.push_back("dark116");
    if (n) f.push_back(procfs::hostname());
    if (r) f.push_back(os::KERNEL_RELEASE);
    if (v) f.push_back(os::KERNEL_VERSION);
    if (m) f.push_back("xtensa");
    if (p) f.push_back(util::lower(port::chip().model));
    if (i) f.push_back(port::board().find("Cardputer") != std::string::npos ? "cardputer-adv" : "unknown");
    if (o) f.push_back("dark116 OS");
    os::printf("%s\n", util::join(f, " ").c_str());
    return 0;
}

DCMD(arch, 4, "print machine hardware name") { os::printf("xtensa\n"); return 0; }
DCMD(nproc, 4, "print the number of processing units available") { os::printf("%d\n", port::chip().cores); return 0; }

DCMD(hostname, 6, "show or set the system's host name")
{
    bool ips = false, shortn = false;
    std::string newname;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-I" || a == "--all-ip-addresses" || a == "-i") ips = true;
        else if (a == "-s" || a == "--short") shortn = true;
        else if (a == "-f" || a == "--fqdn" || a == "-A") {}
        else if (a[0] != '-') newname = a;
    }
    if (ips) {
        extern std::string net_ip_list();
        std::string l = net_ip_list();
        os::printf("%s\n", l.c_str());
        return 0;
    }
    if (!newname.empty()) {
        if (os::self()->euid != 0) { eprintf("hostname: you must be root to change the host name\n"); return 1; }
        int e = procfs::set_hostname(newname);
        if (e) { eprintf("hostname: %s\n", os::errstr(e)); return 1; }
        return 0;
    }
    std::string h = procfs::hostname();
    if (shortn) h = h.substr(0, h.find('.'));
    os::printf("%s\n", h.c_str());
    return 0;
}

static std::string machine_id()
{
    std::string id;
    users::AsRoot r;
    if (vfs::read_file("/etc/machine-id", &id) == 0 && id.size() >= 32) return util::trim(id);
    uint8_t b[16];
    port::random_bytes(b, 16);
    id.clear();
    for (int i = 0; i < 16; i++) id += os::format("%02x", b[i]);
    vfs::write_file("/etc/machine-id", id + "\n", false, 0444);
    return id;
}

DCMD(hostnamectl, 8, "control the system hostname")
{
    std::string verb = argc > 1 ? argv[1] : "status";
    if (verb == "set-hostname" || verb == "hostname") {
        if (argc < 3) { os::printf("%s\n", procfs::hostname().c_str()); return 0; }
        if (os::self()->euid != 0) { eprintf("Could not set hostname: Access denied\n"); return 1; }
        int e = procfs::set_hostname(argv[2]);
        if (e) { eprintf("Invalid hostname '%s'\n", argv[2]); return 1; }
        vfs::write_file("/etc/hostname", std::string(argv[2]) + "\n");
        return 0;
    }
    port::ChipInfo c = port::chip();
    std::string boot;
    vfs::read_file("/proc/sys/kernel/random/boot_id", &boot);
    os::printf(" Static hostname: %s\n       Icon name: computer-handset\n         Chassis: handset\n      Machine ID: %s\n         Boot ID: %s\n"
           "Operating System: dark116 OS 1.0\n          Kernel: dark116 %s\n    Architecture: xtensa\n Hardware Vendor: M5Stack\n  Hardware Model: %s\n",
           procfs::hostname().c_str(), machine_id().c_str(), util::trim(boot).c_str(), os::KERNEL_RELEASE, port::board().c_str());
    (void)c;
    return 0;
}

static std::string uptime_str(bool pretty)
{
    uint64_t s = os::micros() / 1000000;
    unsigned d = (unsigned)(s / 86400), h = (unsigned)(s / 3600 % 24), m = (unsigned)(s / 60 % 60);
    if (pretty) {
        std::string o = "up ";
        if (d) o += std::to_string(d) + (d == 1 ? " day, " : " days, ");
        if (h) o += std::to_string(h) + (h == 1 ? " hour, " : " hours, ");
        o += std::to_string(m) + (m == 1 ? " minute" : " minutes");
        return o;
    }
    std::string o = "up ";
    if (d) o += std::to_string(d) + (d == 1 ? " day, " : " days, ");
    if (h) o += os::format("%2u:%02u", h, m);
    else o += std::to_string(m) + " min";
    return o;
}

static int count_sessions()
{
    int n = 0;
    os::proc_lock();
    for (int pid : os::pids()) {
        os::Proc *p = os::find(pid);
        if (p && p->sid == pid && pid != 1) n++;
    }
    os::proc_unlock();
    return n;
}

DCMD(uptime, 6, "tell how long the system has been running")
{
    bool pretty = false, since = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-p") || !strcmp(argv[i], "--pretty")) pretty = true;
        if (!strcmp(argv[i], "-s") || !strcmp(argv[i], "--since")) since = true;
    }
    if (pretty) { os::printf("%s\n", uptime_str(true).c_str()); return 0; }
    time_t now = time(nullptr);
    if (since) {
        time_t b = now - (time_t)(os::micros() / 1000000);
        struct tm tm;
        localtime_r(&b, &tm);
        char buf[32];
        strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &tm);
        os::printf("%s\n", buf);
        return 0;
    }
    struct tm tm;
    localtime_r(&now, &tm);
    char buf[16];
    strftime(buf, sizeof buf, "%H:%M:%S", &tm);
    double l[3];
    procfs::loadavg(l);
    int u = count_sessions();
    os::printf(" %s %s,  %d user%s,  load average: %.2f, %.2f, %.2f\n", buf, uptime_str(false).c_str(), u, u == 1 ? "" : "s", l[0], l[1], l[2]);
    return 0;
}

// ---------------------------------------------------------------- users
static std::string ids_line(os::Proc *p, const users::User *u, bool real)
{
    int uid = u ? u->uid : (real ? p->uid : p->euid);
    int gid = u ? u->gid : (real ? p->gid : p->egid);
    std::vector<int> gs = u ? users::groups_of(u->name, u->gid) : p->groups;
    if (gs.empty()) gs.push_back(gid);
    std::string s = os::format("uid=%d(%s) gid=%d(%s)", uid, users::uname(uid).c_str(), gid, users::gname(gid).c_str());
    if (!u && p->euid != p->uid) s += os::format(" euid=%d(%s)", p->euid, users::uname(p->euid).c_str());
    s += " groups=";
    for (size_t i = 0; i < gs.size(); i++) s += (i ? "," : "") + os::format("%d(%s)", gs[i], users::gname(gs[i]).c_str());
    return s;
}

DCMD(id, 8, "print real and effective user and group IDs")
{
    bool u = false, g = false, G = false, n = false, r = false;
    os::Getopt opt(argc, argv, "ugGnr", "user=u,group=g,groups=G,name=n,real=r");
    int c;
    while ((c = opt.next()) != -1) {
        if (c == 'u') u = true;
        else if (c == 'g') g = true;
        else if (c == 'G') G = true;
        else if (c == 'n') n = true;
        else if (c == 'r') r = true;
        else return 1;
    }
    os::Proc *p = os::self();
    users::User who;
    users::User *wp = nullptr;
    if (opt.ind < argc) {
        if (!users::by_name(argv[opt.ind], &who)) {
            int uid = users::parse_uid(argv[opt.ind]);
            if (uid < 0 || !users::by_uid(uid, &who)) { eprintf("id: '%s': no such user\n", argv[opt.ind]); return 1; }
        }
        wp = &who;
    }
    int uid = wp ? wp->uid : r ? p->uid : p->euid;
    int gid = wp ? wp->gid : r ? p->gid : p->egid;
    if (u) { os::printf("%s\n", n ? users::uname(uid).c_str() : std::to_string(uid).c_str()); return 0; }
    if (g) { os::printf("%s\n", n ? users::gname(gid).c_str() : std::to_string(gid).c_str()); return 0; }
    if (G) {
        std::vector<int> gs = wp ? users::groups_of(wp->name, wp->gid) : p->groups;
        if (gs.empty()) gs.push_back(gid);
        std::string l;
        for (size_t i = 0; i < gs.size(); i++) l += (i ? " " : "") + (n ? users::gname(gs[i]) : std::to_string(gs[i]));
        os::printf("%s\n", l.c_str());
        return 0;
    }
    os::printf("%s\n", ids_line(p, wp, r).c_str());
    return 0;
}

DCMD(whoami, 4, "print effective user name") { os::printf("%s\n", users::uname(os::self()->euid).c_str()); return 0; }
DCMD(logname, 4, "print user's login name")
{
    std::string n = os::self()->getenv("LOGNAME");
    os::printf("%s\n", n.empty() ? users::uname(os::self()->uid).c_str() : n.c_str());
    return 0;
}

DCMD(groups, 6, "print the groups a user is in")
{
    if (argc > 1) {
        int r = 0;
        for (int i = 1; i < argc; i++) {
            users::User u;
            if (!users::by_name(argv[i], &u)) { eprintf("groups: '%s': no such user\n", argv[i]); r = 1; continue; }
            std::string l;
            for (int g : users::groups_of(u.name, u.gid)) l += (l.empty() ? "" : " ") + users::gname(g);
            os::printf("%s : %s\n", argv[i], l.c_str());
        }
        return r;
    }
    os::Proc *p = os::self();
    std::vector<int> gs = p->groups;
    if (gs.empty()) gs.push_back(p->egid);
    std::string l;
    for (int g : gs) l += (l.empty() ? "" : " ") + users::gname(g);
    os::printf("%s\n", l.c_str());
    return 0;
}

struct Session { int pid, uid; std::string tty, what; uint32_t start; };
static std::vector<Session> sessions()
{
    std::vector<Session> v;
    os::proc_lock();
    for (int pid : os::pids()) {
        os::Proc *p = os::find(pid);
        if (!p || p->sid != pid || pid == 1) continue;
        Session s{pid, p->uid, "tty1", p->cmdline, p->start_ms};
        // the foreground command of the session
        for (int q : os::pids()) {
            os::Proc *c = os::find(q);
            if (c && c->sid == pid && c->pgid == os::tty_fg()) s.what = c->cmdline;
        }
        v.push_back(s);
    }
    os::proc_unlock();
    return v;
}

static std::string login_time(uint32_t start_ms)
{
    time_t t = time(nullptr) - (time_t)((os::millis() - start_ms) / 1000);
    struct tm tm;
    localtime_r(&t, &tm);
    char b[32];
    strftime(b, sizeof b, "%Y-%m-%d %H:%M", &tm);
    return b;
}

DCMD(who, 6, "show who is logged on")
{
    bool hdr = false, me = false, boot = false, count = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-H" || a == "--heading") hdr = true;
        else if (a == "-m" || (a == "am" && i + 1 < argc)) { me = true; if (a == "am") i++; }
        else if (a == "-b" || a == "--boot") boot = true;
        else if (a == "-q" || a == "--count") count = true;
        else if (a == "-a") hdr = true;
    }
    if (boot) {
        time_t t = time(nullptr) - (time_t)(os::micros() / 1000000);
        struct tm tm;
        localtime_r(&t, &tm);
        char b[32];
        strftime(b, sizeof b, "%Y-%m-%d %H:%M", &tm);
        os::printf("         system boot  %s\n", b);
        return 0;
    }
    auto ss = sessions();
    if (count) {
        std::string l;
        for (auto &s : ss) l += users::uname(s.uid) + " ";
        os::printf("%s\n# users=%d\n", l.c_str(), (int)ss.size());
        return 0;
    }
    if (hdr) os::printf("%-9s%-13s%-17s%s\n", "NAME", "LINE", "TIME", "COMMENT");
    for (auto &s : ss) {
        if (me && s.pid != os::self()->sid) continue;
        os::printf("%-9s%-13s%s\n", users::uname(s.uid).c_str(), s.tty.c_str(), login_time(s.start).c_str());
    }
    return 0;
}

DCMD(users, 4, "print the user names of users currently logged in")
{
    std::vector<std::string> n;
    for (auto &s : sessions()) n.push_back(users::uname(s.uid));
    std::sort(n.begin(), n.end());
    os::printf("%s\n", util::join(n, " ").c_str());
    return 0;
}

DCMD(w, 8, "show who is logged on and what they are doing")
{
    bool nohdr = argc > 1 && !strcmp(argv[1], "-h");
    if (!nohdr) {
        time_t now = time(nullptr);
        struct tm tm;
        localtime_r(&now, &tm);
        char buf[16];
        strftime(buf, sizeof buf, "%H:%M:%S", &tm);
        double l[3];
        procfs::loadavg(l);
        auto ss = sessions();
        os::printf(" %s %s,  %d user%s,  load average: %.2f, %.2f, %.2f\n", buf, uptime_str(false).c_str(), (int)ss.size(), ss.size() == 1 ? "" : "s", l[0], l[1], l[2]);
        os::printf("%-9s%-9s%-17s%-8s%s\n", "USER", "TTY", "FROM", "LOGIN@", "WHAT");
    }
    for (auto &s : sessions()) {
        std::string lt = login_time(s.start).substr(11);
        os::printf("%-9s%-9s%-17s%-8s%s\n", users::uname(s.uid).c_str(), s.tty.c_str(), "-", lt.c_str(), s.what.c_str());
    }
    return 0;
}

DCMD(last, 8, "show a listing of last logged in users")
{
    std::string d;
    {
        users::AsRoot r;
        vfs::read_file("/var/log/wtmp", &d);
    }
    long long max = -1;
    std::string only;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && isdigit((unsigned char)argv[i][1])) max = atoll(argv[i] + 1);
        else if (!strcmp(argv[i], "-n") && i + 1 < argc) max = atoll(argv[++i]);
        else if (argv[i][0] != '-') only = argv[i];
    }
    struct Rec { std::string user, tty; time_t t; bool out; };
    std::vector<Rec> rs;
    for (auto &l : util::split(d, '\n')) {
        auto f = util::split(l, ' ');
        if (f.size() < 5) continue;
        rs.push_back({f[0], f[1], (time_t)atoll(f[3].c_str()), f[4] == "1"});
    }
    auto ss = sessions();
    int shown = 0;
    for (size_t i = rs.size(); i-- > 0;) {
        if (rs[i].out) continue;
        if (!only.empty() && rs[i].user != only) continue;
        if (max >= 0 && shown >= max) break;
        // find its logout
        std::string end = "still logged in";
        bool closed = false;
        for (size_t k = i + 1; k < rs.size(); k++)
            if (rs[k].out && rs[k].user == rs[i].user) {
                struct tm tm;
                localtime_r(&rs[k].t, &tm);
                char b[16];
                strftime(b, sizeof b, "%H:%M", &tm);
                long dur = (long)(rs[k].t - rs[i].t);
                end = os::format("- %s  (%02ld:%02ld)", b, dur / 3600, dur / 60 % 60);
                closed = true;
                break;
            }
        if (!closed) {
            bool active = false;
            for (auto &s : ss) if (users::uname(s.uid) == rs[i].user) active = true;
            if (!active) end = "- down";
        }
        struct tm tm;
        localtime_r(&rs[i].t, &tm);
        char b[32];
        strftime(b, sizeof b, "%a %b %e %H:%M", &tm);
        os::printf("%-8s %-12s %-16s %s   %s\n", rs[i].user.c_str(), rs[i].tty.c_str(), "", b, end.c_str());
        shown++;
    }
    time_t first = rs.empty() ? time(nullptr) : rs[0].t;
    struct tm tm;
    localtime_r(&first, &tm);
    char b[40];
    strftime(b, sizeof b, "%a %b %e %H:%M:%S %Y", &tm);
    os::printf("\nwtmp begins %s\n", b);
    return 0;
}

// ---------------------------------------------------------------- terminal
DCMD(tty, 4, "print the file name of the terminal connected to standard input")
{
    bool silent = argc > 1 && (!strcmp(argv[1], "-s") || !strcmp(argv[1], "--silent"));
    if (!os::isatty(0)) { if (!silent) os::printf("not a tty\n"); return 1; }
    if (!silent) os::printf("%s\n", os::tty_name());
    return 0;
}

DCMD(stty, 8, "change and print terminal line settings")
{
    os::Termios t = os::tty_getattr();
    int rows, cols;
    os::tty_winsize(&rows, &cols);
    if (argc == 1 || !strcmp(argv[1], "-a") || !strcmp(argv[1], "--all")) {
        auto cc = [](uint8_t v) -> std::string { return v == 0x7f ? "^?" : v < 32 ? std::string("^") + (char)(v + 64) : std::string(1, (char)v); };
        os::printf("speed 2000000 baud; rows %d; columns %d; line = 0;\n", rows, cols);
        os::printf("intr = %s; quit = %s; erase = %s; kill = %s; eof = %s; susp = %s; werase = %s;\n", cc(t.vintr).c_str(), cc(t.vquit).c_str(),
               cc(t.verase).c_str(), cc(t.vkill).c_str(), cc(t.veof).c_str(), cc(t.vsusp).c_str(), cc(t.vwerase).c_str());
        os::printf("%sicrnl %sixon\n%sopost %sonlcr\n%sisig %sicanon %secho %sechoctl\n", t.icrnl ? "" : "-", t.ixon ? "" : "-", "", t.onlcr ? "" : "-",
               t.isig ? "" : "-", t.icanon ? "" : "-", t.echo ? "" : "-", t.echoctl ? "" : "-");
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        bool off = a[0] == '-';
        std::string n = off ? a.substr(1) : a;
        if (a == "size") { os::printf("%d %d\n", rows, cols); continue; }
        if (a == "speed") { os::printf("2000000\n"); continue; }
        if ((a == "rows" || a == "cols" || a == "columns") && i + 1 < argc) {
            int v = atoi(argv[++i]);
            if (a == "rows") rows = v; else cols = v;
            os::tty_set_winsize(rows, cols);
            continue;
        }
        if (a == "sane") { t = os::Termios(); continue; }
        if (a == "raw") { t.icanon = t.isig = t.icrnl = false; t.echo = false; continue; }
        if (a == "-raw" || a == "cooked") { t.icanon = t.isig = t.icrnl = true; continue; }
        if (n == "echo") t.echo = !off;
        else if (n == "icanon") t.icanon = !off;
        else if (n == "isig") t.isig = !off;
        else if (n == "onlcr") t.onlcr = !off;
        else if (n == "icrnl") t.icrnl = !off;
        else if (n == "echoctl" || n == "ctlecho") t.echoctl = !off;
        else if (n == "ixon") t.ixon = !off;
        else if ((a == "intr" || a == "quit" || a == "erase" || a == "kill" || a == "eof" || a == "susp" || a == "werase") && i + 1 < argc) {
            std::string v = argv[++i];
            uint8_t ch = v.size() == 2 && v[0] == '^' ? (v[1] == '?' ? 0x7f : (uint8_t)(toupper((unsigned char)v[1]) - 64)) : (uint8_t)v[0];
            if (a == "intr") t.vintr = ch;
            else if (a == "quit") t.vquit = ch;
            else if (a == "erase") t.verase = ch;
            else if (a == "kill") t.vkill = ch;
            else if (a == "eof") t.veof = ch;
            else if (a == "susp") t.vsusp = ch;
            else t.vwerase = ch;
        } else { eprintf("stty: invalid argument '%s'\nTry 'stty --help' for more information.\n", a.c_str()); return 1; }
    }
    os::tty_setattr(t);
    return 0;
}

DCMD(clear, 4, "clear the terminal screen") { out("\033[H\033[2J\033[3J"); return 0; }
DCMD(reset, 4, "terminal initialization")
{
    os::tty_setattr(os::Termios());
    out("\033c\033[!p\033[?25h\033[0m\033[H\033[2J");
    return 0;
}

DCMD(tput, 6, "initialize a terminal or query terminfo database")
{
    if (argc < 2) { eprintf("usage: tput [-T term] capname [args]\n"); return 2; }
    int i = 1;
    if (!strcmp(argv[i], "-T") && i + 2 < argc) i += 2;
    std::string c = argv[i];
    int rows, cols;
    os::tty_winsize(&rows, &cols);
    auto a = [&](int k) { return i + k < argc ? atoi(argv[i + k]) : 0; };
    if (c == "cols") os::printf("%d\n", cols);
    else if (c == "lines") os::printf("%d\n", rows);
    else if (c == "colors") os::printf("256\n");
    else if (c == "clear") out("\033[H\033[2J");
    else if (c == "cup") os::printf("\033[%d;%dH", a(1) + 1, a(2) + 1);
    else if (c == "setaf") os::printf("\033[%sm", a(1) < 8 ? std::to_string(30 + a(1)).c_str() : a(1) < 16 ? std::to_string(82 + a(1)).c_str() : ("38;5;" + std::to_string(a(1))).c_str());
    else if (c == "setab") os::printf("\033[%sm", a(1) < 8 ? std::to_string(40 + a(1)).c_str() : a(1) < 16 ? std::to_string(92 + a(1)).c_str() : ("48;5;" + std::to_string(a(1))).c_str());
    else if (c == "sgr0") out("\033(B\033[m");
    else if (c == "bold") out("\033[1m");
    else if (c == "dim") out("\033[2m");
    else if (c == "smul") out("\033[4m");
    else if (c == "rmul") out("\033[24m");
    else if (c == "rev") out("\033[7m");
    else if (c == "smso") out("\033[7m");
    else if (c == "rmso") out("\033[27m");
    else if (c == "civis") out("\033[?25l");
    else if (c == "cnorm") out("\033[?12l\033[?25h");
    else if (c == "el") out("\033[K");
    else if (c == "el1") out("\033[1K");
    else if (c == "ed") out("\033[J");
    else if (c == "smcup") out("\033[?1049h");
    else if (c == "rmcup") out("\033[?1049l");
    else if (c == "sc") out("\0337");
    else if (c == "rc") out("\0338");
    else if (c == "home") out("\033[H");
    else if (c == "bel") out("\a");
    else if (c == "cuu1") out("\033[A");
    else if (c == "cud1") out("\n");
    else if (c == "cub1") out("\b");
    else if (c == "cuf1") out("\033[C");
    else if (c == "longname") os::printf("xterm with 256 colors\n");
    else if (c == "reset" || c == "init") out("\033c");
    else { eprintf("tput: unknown terminfo capability '%s'\n", c.c_str()); return 4; }
    return 0;
}

// ---------------------------------------------------------------- running things
DCMD(nohup, 8, "run a command immune to hangups")
{
    if (argc < 2) { eprintf("nohup: missing operand\n"); return 125; }
    os::Proc *p = os::self();
    p->sigignore |= 1u << os::sig::HUP;
    if (os::isatty(1)) {
        os::FileP f;
        std::string path = "nohup.out";
        if (vfs::open(path, os::WR | os::CREAT | os::APPEND, &f, 0600)) {
            path = p->getenv("HOME") + "/nohup.out";
            if (vfs::open(path, os::WR | os::CREAT | os::APPEND, &f, 0600)) { eprintf("nohup: failed to open 'nohup.out'\n"); return 125; }
        }
        eprintf("nohup: ignoring input and appending output to '%s'\n", path.c_str());
        os::set(1, f);
        if (os::isatty(2)) os::set(2, f);
    }
    if (os::isatty(0)) {
        os::FileP n;
        if (vfs::open("/dev/null", os::RD, &n) == 0) os::set(0, n);
    }
    int r = sh::run_program(operands(argc, argv, 1), true);
    return r == 127 ? 127 : r;
}

DCMD(timeout, 10, "run a command with a time limit")
{
    int sig = os::sig::TERM;
    double kill_after = -1;
    bool preserve = false;
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        std::string a = argv[i];
        if ((a == "-s" || a == "--signal") && i + 1 < argc) sig = os::sig::number(argv[++i]);
        else if ((a == "-k" || a == "--kill-after") && i + 1 < argc) parse_duration(argv[++i], &kill_after);
        else if (a == "--preserve-status") preserve = true;
        else if (a == "--foreground" || a == "-f") {}
        else break;
    }
    if (i + 1 >= argc) { eprintf("timeout: missing operand\nTry 'timeout --help' for more information.\n"); return 125; }
    double dur;
    if (!parse_duration(argv[i], &dur)) { eprintf("timeout: invalid time interval '%s'\n", argv[i]); return 125; }
    std::vector<std::string> cmdv = operands(argc, argv, i + 1);
    int pid = os::spawn(vfs::basename(cmdv[0]), util::join(cmdv, " "), 10 * 1024, -1, [cmdv]() { return sh::run_program(cmdv, true); });
    if (pid < 0) return 125;
    uint64_t deadline = os::micros() + (uint64_t)(dur * 1e6);
    bool timed = false;
    uint64_t kill_at = 0;
    for (;;) {
        os::WaitResult r;
        int w = os::wait(pid, &r, true, false);
        if (w == pid) {
            if (timed && !preserve) return 124;
            return r.status;
        }
        if (w < 0) return 125;
        if (!timed && os::micros() >= deadline) {
            timed = true;
            os::kill(pid, sig);
            // the command's children too
            os::proc_lock();
            std::vector<int> kids;
            for (int q : os::pids()) { os::Proc *c = os::find(q); if (c && c->ppid == pid) kids.push_back(q); }
            os::proc_unlock();
            for (int q : kids) os::kill(q, sig);
            if (kill_after >= 0) kill_at = os::micros() + (uint64_t)(kill_after * 1e6);
        }
        if (kill_at && os::micros() >= kill_at) { os::kill(pid, os::sig::KILL); kill_at = 0; }
        if (os::fatal_pending()) { os::kill(pid, os::sig::TERM); }
        os::wait_change(50);
    }
}

DCMD(time, 10, "run programs and summarize system resource usage")
{
    int i = 1;
    bool posix = false;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-p")) posix = true;
        else if (!strcmp(argv[i], "--")) { i++; break; }
    }
    if (i >= argc) { eprintf("Usage: time [-p] command [arg...]\n"); return 2; }
    uint64_t t0 = os::micros();
    int r = sh::run_program(operands(argc, argv, i));
    double s = (os::micros() - t0) / 1e6;
    if (posix) eprintf("real %.2f\n", s);
    else eprintf("%d:%05.2felapsed (command exit status %d)\n", (int)(s / 60), fmod(s, 60), r);
    return r;
}

DCMD(watch, 12, "execute a program periodically, showing output fullscreen")
{
    double interval = 2;
    bool title = true, diff = false, beep = false, exit_on_err = false;
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        std::string a = argv[i];
        if ((a == "-n" || a == "--interval") && i + 1 < argc) interval = atof(argv[++i]);
        else if (!a.compare(0, 2, "-n") && a.size() > 2) interval = atof(a.c_str() + 2);
        else if (a == "-t" || a == "--no-title") title = false;
        else if (a == "-d" || a == "--differences") diff = true;
        else if (a == "-b" || a == "--beep") beep = true;
        else if (a == "-e" || a == "--errexit") exit_on_err = true;
        else if (a == "--") { i++; break; }
    }
    if (i >= argc) { eprintf("Usage:\n watch [options] command\n"); return 1; }
    if (interval < 0.1) interval = 0.1;
    std::string cmdline = util::join(operands(argc, argv, i), " ");
    out("\033[?1049h\033[?25l");
    std::string prev;
    int ret = 0;
    while (!stop()) {
        os::FileP rd, wr;
        os::make_pipe(&rd, &wr, 2048);
        int pid = os::spawn("bash", cmdline, 20 * 1024, -1, [cmdline]() { return sh::run_shell_command(cmdline); }, [&](os::Proc *c) {
            c->fd[1] = wr;
            c->fd[2] = wr;
        });
        wr.reset();
        std::string o;
        char b[256];
        for (;;) {
            long k = rd->read(b, sizeof b);
            if (k <= 0) break;
            o.append(b, k);
            if (o.size() > 64 * 1024) break;
        }
        rd.reset();
        os::WaitResult r;
        int st = 0;
        if (pid > 0 && os::wait(pid, &r, false, false) > 0) st = r.status;
        int rows, cols;
        os::tty_winsize(&rows, &cols);
        std::string screen = "\033[H\033[2J";
        if (title) {
            time_t now = time(nullptr);
            struct tm tm;
            localtime_r(&now, &tm);
            char tb[64];
            strftime(tb, sizeof tb, "%a %b %e %H:%M:%S %Y", &tm);
            std::string left = os::format("Every %.1fs: %s", interval, cmdline.c_str());
            std::string right = procfs::hostname() + ": " + tb;
            int pad = cols - (int)left.size() - (int)right.size();
            if (pad < 1) { left = left.substr(0, std::max(0, cols - (int)right.size() - 1)); pad = 1; }
            screen += left + std::string(pad, ' ') + right + "\r\n\r\n";
        }
        // the output, clipped to the screen
        int line = title ? 2 : 0;
        std::string cur;
        size_t k = 0;
        while (k < o.size() && line < rows) {
            size_t e = o.find('\n', k);
            std::string l = o.substr(k, e == std::string::npos ? std::string::npos : e - k);
            if (diff && !prev.empty()) {
                // highlight lines that changed since the last run
                size_t pk = 0;
                int ln = 0, target = line - (title ? 2 : 0);
                std::string pl;
                while (ln <= target && pk <= prev.size()) {
                    size_t pe = prev.find('\n', pk);
                    pl = prev.substr(pk, pe == std::string::npos ? std::string::npos : pe - pk);
                    if (pe == std::string::npos) { pk = prev.size() + 1; }
                    else pk = pe + 1;
                    ln++;
                }
                if (pl != l) l = "\033[7m" + l + "\033[0m";
            }
            screen += l + "\r\n";
            line++;
            if (e == std::string::npos) break;
            k = e + 1;
        }
        os::write(1, screen.data(), screen.size());
        if (beep && st) out("\a");
        if (exit_on_err && st) { ret = 8; break; }
        prev = o;
        uint64_t until = os::micros() + (uint64_t)(interval * 1e6);
        while (os::micros() < until && !stop()) os::sleep_ms(50);
    }
    out("\033[?25h\033[?1049l");
    return ret;
}

DCMD(xargs, 12, "build and execute command lines from standard input")
{
    long long maxargs = 0;
    std::string repl, delim;
    bool zero = false, norun = false, trace = false, interactive = false;
    int maxlines = 0;
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        std::string a = argv[i];
        if (a == "--") { i++; break; }
        if (a == "-0" || a == "--null") zero = true;
        else if (a == "-r" || a == "--no-run-if-empty") norun = true;
        else if (a == "-t" || a == "--verbose") trace = true;
        else if (a == "-p") interactive = true;
        else if (a == "-n" && i + 1 < argc) util::to_long(argv[++i], &maxargs);
        else if (!a.compare(0, 2, "-n")) util::to_long(a.substr(2), &maxargs);
        else if (a == "-L" && i + 1 < argc) maxlines = atoi(argv[++i]);
        else if (a == "-I" && i + 1 < argc) repl = argv[++i];
        else if (!a.compare(0, 2, "-I")) repl = a.substr(2);
        else if (a == "-i") repl = "{}";
        else if (a == "-d" && i + 1 < argc) delim = util::unescape(argv[++i]);
        else if (a == "-P" && i + 1 < argc) i++;   // runs them one at a time
        else if (a == "-a" && i + 1 < argc) i++;
        else if (a == "-s" && i + 1 < argc) i++;
        else if (a == "-x" || a == "-E" || a == "-e") { if (a != "-x" && i + 1 < argc) i++; }
        else { eprintf("xargs: invalid option -- '%s'\n", a.c_str() + 1); return 1; }
    }
    std::vector<std::string> base = operands(argc, argv, i);
    if (base.empty()) base.push_back("echo");
    // read the items
    std::string all = os::read_all(0, 4 * 1024 * 1024);
    std::vector<std::string> items;
    std::vector<int> item_line;
    if (zero || !delim.empty()) {
        char d = zero ? 0 : delim[0];
        for (auto &s : util::split(all, d)) items.push_back(s);
        if (!items.empty() && items.back().empty()) items.pop_back();
    } else if (!repl.empty()) {
        for (auto &l : util::split(all, '\n')) {
            std::string t = util::trim(l);
            if (!t.empty()) items.push_back(t);
        }
    } else {
        // blanks separate; quotes and backslashes protect
        std::string cur;
        bool have = false;
        int line = 0;
        for (size_t k = 0; k < all.size(); k++) {
            char c = all[k];
            if (c == '\\' && k + 1 < all.size()) { cur += all[++k]; have = true; continue; }
            if (c == '\'' || c == '"') {
                size_t e = all.find(c, k + 1);
                if (e == std::string::npos) { eprintf("xargs: unmatched %s quote; by default quotes are special to xargs unless you use the -0 option\n", c == '"' ? "double" : "single"); return 1; }
                cur += all.substr(k + 1, e - k - 1);
                have = true;
                k = e;
                continue;
            }
            if (isspace((unsigned char)c)) {
                if (have) { items.push_back(cur); item_line.push_back(line); cur.clear(); have = false; }
                if (c == '\n') line++;
                continue;
            }
            cur += c;
            have = true;
        }
        if (have) { items.push_back(cur); item_line.push_back(line); }
    }
    if (items.empty() && (norun || !repl.empty())) return 0;
    int ret = 0;
    auto run = [&](std::vector<std::string> argvv) -> bool {
        if (trace || interactive) {
            eprintf("%s%s", util::join(argvv, " ").c_str(), interactive ? " ?..." : "\n");
            if (interactive) {
                os::FileP t = os::tty();
                char c = 0, x;
                t->read(&c, 1);
                while (c != '\n' && t->read(&x, 1) == 1 && x != '\n') {}
                if (c != 'y' && c != 'Y') return true;
            }
        }
        int r = sh::run_program(argvv);
        if (r == 255) { eprintf("xargs: %s: exited with status 255; aborting\n", argvv[0].c_str()); ret = 124; return false; }
        if (r == 127) { ret = 127; return false; }
        if (r == 126) { ret = 126; return false; }
        if (r > 128) { ret = 125; return false; }
        if (r) ret = 123;
        return !stop();
    };
    if (!repl.empty()) {
        for (auto &it : items) {
            std::vector<std::string> v;
            for (auto &b : base) {
                std::string s = b;
                size_t p = 0;
                while ((p = s.find(repl, p)) != std::string::npos) { s.replace(p, repl.size(), it); p += it.size(); }
                v.push_back(s);
            }
            if (!run(v)) break;
        }
        return ret;
    }
    if (maxlines > 0) {
        size_t k = 0;
        while (k < items.size()) {
            std::vector<std::string> v = base;
            int start = item_line.empty() ? 0 : item_line[k];
            while (k < items.size() && (item_line.empty() || item_line[k] < start + maxlines)) v.push_back(items[k++]);
            if (!run(v)) break;
        }
        return ret;
    }
    size_t per = maxargs > 0 ? (size_t)maxargs : 5000;
    if (items.empty()) { run(base); return ret; }
    for (size_t k = 0; k < items.size(); k += per) {
        std::vector<std::string> v = base;
        for (size_t m = k; m < items.size() && m < k + per; m++) v.push_back(items[m]);
        if (!run(v)) break;
    }
    return ret;
}

DCMD(tee, 8, "read from standard input and write to standard output and files")
{
    bool append = false;
    os::Getopt g(argc, argv, "aip", "append=a,ignore-interrupts=i");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'a') append = true;
        else if (c == 'i') os::self()->sigignore |= 1u << os::sig::INT;
        else if (c == '?') return 1;
    }
    std::vector<os::FileP> files;
    int r = 0;
    for (int i = g.ind; i < argc; i++) {
        os::FileP f;
        int e = vfs::open(argv[i], os::WR | os::CREAT | (append ? os::APPEND : os::TRUNC), &f);
        if (e) { eprintf("tee: %s: %s\n", argv[i], os::errstr(e)); r = 1; continue; }
        files.push_back(f);
    }
    char b[512];
    for (;;) {
        long k = os::read(0, b, sizeof b);
        if (k <= 0) break;
        os::write(1, b, k);
        for (auto &f : files) f->write(b, k);
    }
    return r;
}

DCMD(kill, 6, "send a signal to a process")
{
    std::vector<std::string> a(argv, argv + argc);
    sh::Shell s;
    sh::Shell::Builtin b = sh::Shell::builtin("kill");
    return b(s, a);
}

DCMD(sync, 4, "synchronize cached writes to persistent storage")
{
    vfs::save_meta();
    return 0;
}

DCMD(factor, 6, "factor numbers")
{
    auto f = [](unsigned long long n) {
        std::string o = std::to_string(n) + ":";
        if (n < 2) return o;
        for (unsigned long long p = 2; p * p <= n; p += (p == 2 ? 1 : 2)) {
            while (n % p == 0) { o += " " + std::to_string(p); n /= p; }
            if (stop()) break;
        }
        if (n > 1) o += " " + std::to_string(n);
        return o;
    };
    int r = 0;
    if (argc < 2) {
        std::string l;
        os::Reader rd(0);
        while (rd.getline(l))
            for (auto &w : util::split_ws(l)) {
                long long v;
                if (!util::to_long(w, &v) || v < 0) { eprintf("factor: '%s' is not a valid positive integer\n", w.c_str()); r = 1; continue; }
                os::printf("%s\n", f((unsigned long long)v).c_str());
            }
        return r;
    }
    for (int i = 1; i < argc; i++) {
        long long v;
        if (!util::to_long(argv[i], &v) || v < 0) { eprintf("factor: '%s' is not a valid positive integer\n", argv[i]); r = 1; continue; }
        os::printf("%s\n", f((unsigned long long)v).c_str());
    }
    return r;
}

DCMD(mkfifo, 4, "make FIFOs (named pipes)")
{
    for (int i = 1; i < argc; i++)
        if (argv[i][0] != '-') eprintf("mkfifo: cannot create fifo '%s': Operation not supported (the flash filesystems have no named pipes)\n", argv[i]);
    return 1;
}
