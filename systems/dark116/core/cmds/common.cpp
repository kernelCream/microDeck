#include "common.h"
#include <string.h>
#include <time.h>
#include <stdlib.h>

namespace cmd {

bool open_in(const char *cmd, const std::string &path, os::FileP *f)
{
    if (path == "-") {
        *f = os::get(0);
        if (!*f) { eprintf("%s: -: Bad file descriptor\n", cmd); return false; }
        return true;
    }
    int e = vfs::open(path, os::RD, f);
    if (e == 0) {
        vfs::Stat st;
        if (vfs::stat(path, &st) == 0 && st.isdir()) {
            eprintf("%s: %s: Is a directory\n", cmd, path.c_str());
            return false;
        }
        return true;
    }
    eprintf("%s: %s: %s\n", cmd, path.c_str(), os::errstr(e));
    return false;
}

int each_line(const char *cmd, const std::vector<std::string> &files, const std::function<bool(const std::string &, bool, const std::string &)> &fn)
{
    std::vector<std::string> fl = files.empty() ? std::vector<std::string>{"-"} : files;
    int r = 0;
    for (auto &p : fl) {
        os::FileP f;
        if (!open_in(cmd, p, &f)) { r = 1; continue; }
        os::Reader rd(f);
        std::string line;
        bool nl;
        while (rd.getline_nl(line, &nl)) {
            if (!fn(line, nl, p)) return r;
            if (stop()) return 130;
        }
    }
    return r;
}

bool slurp(const char *cmd, const std::string &path, std::string *data)
{
    os::FileP f;
    if (!open_in(cmd, path, &f)) return false;
    data->clear();
    char b[512];
    for (;;) {
        long k = f->read(b, sizeof b);
        if (k < 0) { eprintf("%s: %s: %s\n", cmd, path.c_str(), os::errstr((int)k)); return false; }
        if (k == 0) break;
        data->append(b, k);
        if (data->size() > 4 * 1024 * 1024) { eprintf("%s: %s: File too large\n", cmd, path.c_str()); return false; }
    }
    return true;
}

std::vector<std::string> operands(int argc, char **argv, int from)
{
    std::vector<std::string> v;
    for (int i = from; i < argc; i++) v.push_back(argv[i]);
    return v;
}

bool stop() { return os::check(); }

int term_cols()
{
    std::string c = os::self()->getenv("COLUMNS");
    if (!c.empty() && atoi(c.c_str()) > 0) return atoi(c.c_str());
    int r, cl;
    os::tty_winsize(&r, &cl);
    return cl > 0 ? cl : 80;
}

bool color_ok(const char *when)
{
    if (!when || !strcmp(when, "never") || !strcmp(when, "no") || !strcmp(when, "none")) return false;
    if (!strcmp(when, "always") || !strcmp(when, "yes") || !strcmp(when, "force")) return true;
    return os::isatty(1) && os::self()->getenv("TERM") != "dumb";
}

bool parse_size(const std::string &s, long long *v)
{
    if (s.empty()) return false;
    char *e;
    double d = strtod(s.c_str(), &e);
    if (e == s.c_str()) return false;
    std::string suf = e;
    long long mul = 1;
    if (suf.empty()) mul = 1;
    else if (suf == "b") mul = 512;
    else if (suf == "c") mul = 1;
    else if (suf == "w") mul = 2;
    else {
        char u = (char)toupper((unsigned char)suf[0]);
        const char *units = "KMGTPE";
        const char *p = strchr(units, u);
        if (!p) return false;
        bool si = suf.size() == 2 && suf[1] == 'B';
        if (suf.size() > 2 || (suf.size() == 2 && suf[1] != 'B' && suf[1] != 'i')) return false;
        long long base = si ? 1000 : 1024;
        for (int i = 0; i <= p - units; i++) mul *= base;
    }
    *v = (long long)(d * mul);
    return true;
}

bool parse_mode(const std::string &s, unsigned old, bool isdir, unsigned *out, int umask)
{
    if (!s.empty() && isdigit((unsigned char)s[0])) {
        char *e;
        unsigned long v = strtoul(s.c_str(), &e, 8);
        if (*e || v > 07777) return false;
        // like GNU: a short octal mode keeps a directory's setuid/setgid bits
        if (isdir && s.size() <= 3) v |= old & 06000;
        *out = (unsigned)v;
        return true;
    }
    unsigned m = old & 07777;
    for (auto &clause : util::split(s, ',')) {
        size_t i = 0;
        unsigned who = 0;
        while (i < clause.size() && strchr("ugoa", clause[i])) {
            char c = clause[i++];
            who |= c == 'u' ? 04700 : c == 'g' ? 02070 : c == 'o' ? 01007 : 07777;
        }
        bool nowho = who == 0;
        if (nowho) who = 07777;
        if (i >= clause.size()) return false;
        while (i < clause.size()) {
            char op = clause[i++];
            if (op != '+' && op != '-' && op != '=') return false;
            unsigned bits = 0;
            while (i < clause.size() && !strchr("+-=", clause[i])) {
                char c = clause[i++];
                switch (c) {
                    case 'r': bits |= 0444; break;
                    case 'w': bits |= 0222; break;
                    case 'x': bits |= 0111; break;
                    case 'X': if (isdir || (old & 0111)) bits |= 0111; break;
                    case 's': bits |= 06000; break;
                    case 't': bits |= 01000; break;
                    case 'u': bits |= ((m >> 6) & 7) * 0111; break;
                    case 'g': bits |= ((m >> 3) & 7) * 0111; break;
                    case 'o': bits |= (m & 7) * 0111; break;
                    default: return false;
                }
            }
            unsigned mask = who & bits;
            if (nowho && op != '=') mask &= ~(unsigned)umask | 07000;
            if (op == '+') m |= mask;
            else if (op == '-') m &= ~mask;
            else {
                unsigned clear = who & 0777;
                if (who & 04000) clear |= 04000;
                if (who & 02000) clear |= 02000;
                m = (m & ~clear) | mask;
            }
        }
    }
    *out = m;
    return true;
}

std::string fmt_time(time_t t, bool recent)
{
    struct tm tm;
    localtime_r(&t, &tm);
    char b[32];
    time_t now = time(nullptr);
    bool near = t <= now + 3600 && now - t < 182 * 86400;
    strftime(b, sizeof b, (recent && near) ? "%b %e %H:%M" : "%b %e  %Y", &tm);
    return b;
}

void walk(const std::string &path, const std::function<bool(const std::string &, const vfs::Stat &, int)> &fn, int depth, bool follow)
{
    vfs::Stat st;
    int e = follow || depth == 0 ? vfs::stat(path, &st) : vfs::lstat(path, &st);
    if (e && depth == 0) e = vfs::lstat(path, &st);
    if (e) return;
    if (!fn(path, st, depth)) return;
    if (!st.isdir() || stop()) return;
    std::vector<std::string> names;
    if (vfs::list(path, names)) return;
    for (auto &n : names) {
        walk(path == "/" ? "/" + n : path + "/" + n, fn, depth + 1, follow);
        if (stop()) return;
    }
}

}  // namespace cmd
