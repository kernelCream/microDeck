// scp and sftp: files to and from another computer. Both speak SFTP, as OpenSSH's do since version 9.
#include "ssh.h"
#include <algorithm>
#include <map>
#include <memory>
#include <stdlib.h>
#include <string.h>

int ssh_option(char c, const char *v, ssh::Options *o, std::string *cfg, const char *cmd);
bool ssh_settle(ssh::Options *o, const std::string &cfg);
using os::eprintf;
using namespace ssh;

namespace {
struct Sftp {
    Conn c;
    LIBSSH2_SFTP *f = nullptr;
    std::string home;
    ~Sftp() { if (f) c.run([&] { return libssh2_sftp_shutdown(f); }, 2000); }
    bool open()
    {
        if (!c.open()) return false;
        c.run([&] { f = libssh2_sftp_init(c.s); return f ? 0 : libssh2_session_last_errno(c.s) == LIBSSH2_ERROR_EAGAIN ? LIBSSH2_ERROR_EAGAIN : -1; }, 30000);
        if (!f) { if (!stop()) eprintf("subsystem request failed on channel 0\n%s offers no files (its SSH server has SFTP switched off)\n", c.o.host.c_str()); return false; }
        real(".", &home);
        return true;
    }
    std::string err()
    {
        if (libssh2_session_last_errno(c.s) != LIBSSH2_ERROR_SFTP_PROTOCOL) return c.why();
        switch (libssh2_sftp_last_error(f)) {
            case LIBSSH2_FX_NO_SUCH_FILE: case LIBSSH2_FX_NO_SUCH_PATH: return "No such file or directory";
            case LIBSSH2_FX_PERMISSION_DENIED: case LIBSSH2_FX_WRITE_PROTECT: return "Permission denied";
            case LIBSSH2_FX_FILE_ALREADY_EXISTS: return "File exists";
            case LIBSSH2_FX_NO_SPACE_ON_FILESYSTEM: case LIBSSH2_FX_QUOTA_EXCEEDED: return "No space left on device";
            case LIBSSH2_FX_DIR_NOT_EMPTY: return "Directory not empty";
            case LIBSSH2_FX_NOT_A_DIRECTORY: return "Not a directory";
            case LIBSSH2_FX_OP_UNSUPPORTED: return "Operation unsupported";
            default: return "Failure";
        }
    }
    bool real(const std::string &p, std::string *out)
    {
        char b[1024];
        const int n = c.run([&] { return libssh2_sftp_symlink_ex(f, p.data(), (unsigned)p.size(), b, sizeof b - 1, LIBSSH2_SFTP_REALPATH); });
        if (n < 0) return false;
        out->assign(b, n);
        return true;
    }
    bool stat(const std::string &p, LIBSSH2_SFTP_ATTRIBUTES *a, bool link = false)
    {
        memset(a, 0, sizeof *a);
        return !c.run([&] { return libssh2_sftp_stat_ex(f, p.data(), (unsigned)p.size(), link ? LIBSSH2_SFTP_LSTAT : LIBSSH2_SFTP_STAT, a); });
    }
    LIBSSH2_SFTP_HANDLE *handle(const std::string &p, unsigned long flags, long mode, int type)
    {
        LIBSSH2_SFTP_HANDLE *h = nullptr;
        c.run([&] { h = libssh2_sftp_open_ex(f, p.data(), (unsigned)p.size(), flags, mode, type); return h ? 0 : libssh2_session_last_errno(c.s) == LIBSSH2_ERROR_EAGAIN ? LIBSSH2_ERROR_EAGAIN : -1; });
        return h;
    }
    int shut(LIBSSH2_SFTP_HANDLE *h) { return c.run([&] { return libssh2_sftp_close_handle(h); }, 30000); }
    struct Entry { std::string name, line; LIBSSH2_SFTP_ATTRIBUTES a; };
    bool list(const std::string &p, std::vector<Entry> *v)
    {
        LIBSSH2_SFTP_HANDLE *h = handle(p, 0, 0, LIBSSH2_SFTP_OPENDIR);
        if (!h) return false;
        auto name = std::make_unique<char[]>(1024);
        for (;;) {
            Entry e;
            char l[512];
            const int n = c.run([&] { return libssh2_sftp_readdir_ex(h, name.get(), 1023, l, sizeof l - 1, &e.a); });
            if (n <= 0) { shut(h); if (n < 0) return false; break; }
            e.name.assign(name.get(), n);
            // a name is one name: a server that says "../x" would have files written anywhere here
            if (e.name == "." || e.name == ".." || e.name.find('/') != std::string::npos) continue;
            l[sizeof l - 1] = 0;
            e.line = l;
            v->push_back(e);
        }
        std::sort(v->begin(), v->end(), [](const Entry &a, const Entry &b) { return a.name < b.name; });
        return true;
    }
    std::string path(std::string p) const   // ~ is where one starts
    {
        if (p.empty() || p == "~") return ".";
        if (p.compare(0, 2, "~/") == 0) p = p.substr(2);
        return p.empty() ? "." : p;
    }
    std::vector<std::string> glob(const std::string &p)
    {
        const size_t s = p.rfind('/');
        const std::string dir = s == std::string::npos ? "" : p.substr(0, s + 1), pat = p.substr(s == std::string::npos ? 0 : s + 1);
        std::vector<std::string> out;
        if (!util::has_glob(pat) || util::has_glob(dir)) return {p};
        std::vector<Entry> v;
        list(dir.empty() ? "." : dir, &v);
        for (auto &e : v) if (util::fnmatch(pat.c_str(), e.name.c_str(), util::FNM_PERIOD_)) out.push_back(dir + e.name);
        return out;
    }
};

bool isdir(const LIBSSH2_SFTP_ATTRIBUTES &a) { return a.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS && LIBSSH2_SFTP_S_ISDIR(a.permissions); }
bool islnk(const LIBSSH2_SFTP_ATTRIBUTES &a) { return a.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS && LIBSSH2_SFTP_S_ISLNK(a.permissions); }
std::string tail(std::string p) { while (p.size() > 1 && p.back() == '/') p.pop_back(); const size_t s = p.rfind('/'); return s == std::string::npos ? p : p.substr(s + 1); }
std::string under(const std::string &d, const std::string &n) { return d.empty() || d == "." ? n : d.back() == '/' ? d + n : d + "/" + n; }

struct Meter {   // "notes.txt     45%  120KB 310KB/s  0:02"
    std::string name;
    uint64_t size, done = 0, from = os::micros(), shown = 0;
    bool on;
    Meter(const std::string &n, uint64_t s, bool quiet) : name(n), size(s), on(!quiet && os::isatty(1)) {}
    void show(bool end)
    {
        if (!on) return;
        const uint64_t now = os::micros();
        if (!end && now - shown < 500000) return;
        shown = now;
        int rows, cols;
        os::tty_winsize(&rows, &cols);
        const double t = (now - from) / 1e6, rate = done / (t > .001 ? t : .001);
        const long left = end ? (long)t : rate > 1 && size > done ? (long)((size - done) / rate) : 0;
        const std::string r = os::format(" %3d%% %6sB %6sB/s %3ld:%02ld", size ? (int)(done * 100 / size) : 100, os::human(done).c_str(), os::human((uint64_t)rate).c_str(), left / 60, left % 60);
        const int w = std::max(8, std::min(cols, 100) - 1 - (int)r.size());
        std::string n = name;
        while (util::utf8_width(n) > w) { n.pop_back(); while (!n.empty() && ((unsigned char)n.back() & 0xC0) == 0x80) n.pop_back(); }
        os::printf("\r%s%*s%s%s", n.c_str(), w - util::utf8_width(n), "", r.c_str(), end ? "\n" : "");
        os::flush(1);
    }
};

struct Copier {
    bool recurse = false, keep = false, quiet = false;
    const char *me = "scp";
    int bad = 0;
    std::string buf;
    static constexpr size_t PIECE = 64 * 1024;   // more than one packet: libssh2 has several on the way at once
    void complain(const std::string &what, const std::string &why) { if (!stop()) eprintf("%s: %s: %s\n", me, what.c_str(), why.c_str()); bad = 1; }

    void get(Sftp &s, const std::string &from, std::string to, int depth = 0)
    {
        LIBSSH2_SFTP_ATTRIBUTES a;
        if (depth > 32 || stop()) return;
        if (!s.stat(from, &a)) return complain(from, s.err());
        if (isdir(a)) {
            if (!recurse) return complain(from, "not a regular file");
            if (!vfs::isdir(to)) { const int e = vfs::mkdir(to); if (e < 0) return complain(to, os::errstr(e)); }
            std::vector<Sftp::Entry> v;
            if (!s.list(from, &v)) return complain(from, s.err());
            for (auto &e : v) if (!islnk(e.a) || depth < 8) get(s, under(from, e.name), under(to, e.name), depth + 1);
            return;
        }
        LIBSSH2_SFTP_HANDLE *h = s.handle(from, LIBSSH2_FXF_READ, 0, LIBSSH2_SFTP_OPENFILE);
        if (!h) return complain(from, s.err());
        os::FileP f;
        int e = vfs::open(to, os::WR | os::CREAT | os::TRUNC, &f, a.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS ? (a.permissions & 0777) | 0600 : 0644);
        if (e < 0) { s.shut(h); return complain(to, os::errstr(e)); }
        buf.resize(PIECE);
        Meter m(tail(from), a.flags & LIBSSH2_SFTP_ATTR_SIZE ? a.filesize : 0, quiet);
        long n;
        while ((n = s.c.run([&] { return (int)libssh2_sftp_read(h, &buf[0], PIECE); }, 60000)) > 0) {
            for (long at = 0; at < n;) { const long k = f->write(buf.data() + at, n - at); if (k <= 0) { e = k ? (int)k : -ENOSPC; break; } at += k; }
            if (e < 0) break;
            m.done += n;
            m.show(false);
        }
        s.shut(h);
        const int c = f->sync();
        f.reset();
        if (stop()) return;
        if (e < 0 || c < 0) return complain(to, os::errstr(e < 0 ? e : c));
        if (n < 0) return complain(from, s.err());
        m.show(true);
        if (keep && a.flags & LIBSSH2_SFTP_ATTR_ACMODTIME) vfs::utime(to, a.mtime);
    }
    void put(Sftp &s, const std::string &from, const std::string &to, int depth = 0)
    {
        vfs::Stat st;
        if (depth > 32 || stop()) return;
        int e = vfs::stat(from, &st);
        if (e < 0) return complain(from, os::errstr(e));
        if (st.isdir()) {
            if (!recurse) return complain(from, "not a regular file");
            LIBSSH2_SFTP_ATTRIBUTES a;
            if (!s.stat(to, &a) && s.c.run([&] { return libssh2_sftp_mkdir_ex(s.f, to.data(), (unsigned)to.size(), 0755); })) return complain(to, s.err());
            std::vector<std::string> v;
            if ((e = vfs::list(from, v)) < 0) return complain(from, os::errstr(e));
            for (auto &n : v) put(s, under(from, n), under(to, n), depth + 1);
            return;
        }
        os::FileP f;
        if ((e = vfs::open(from, os::RD, &f)) < 0) return complain(from, os::errstr(e));
        LIBSSH2_SFTP_HANDLE *h = s.handle(to, LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_TRUNC, st.mode & 0777, LIBSSH2_SFTP_OPENFILE);
        if (!h) return complain(to, s.err());
        buf.resize(PIECE);
        Meter m(tail(from), st.size, quiet);
        long n;
        bool ok = true;
        while (ok && (n = f->read(&buf[0], PIECE)) > 0)
            for (long at = 0; at < n && ok;) {
                const int k = s.c.run([&] { return (int)libssh2_sftp_write(h, buf.data() + at, n - at); }, 60000);
                if (k < 0) { ok = false; break; }
                at += k, m.done += k;
                m.show(false);
            }
        if (keep && ok) {
            LIBSSH2_SFTP_ATTRIBUTES a = {};
            a.flags = LIBSSH2_SFTP_ATTR_ACMODTIME, a.mtime = a.atime = (unsigned long)st.mtime;
            s.c.run([&] { return libssh2_sftp_fstat_ex(h, &a, 1); }, 10000);
        }
        const std::string why = ok ? "" : s.err();
        const bool shut = !s.shut(h);
        if (stop()) return;
        if (!ok) return complain(to, why);
        if (n < 0) return complain(from, os::errstr((int)n));
        if (!shut) return complain(to, s.err());   // a full disk can show only now
        m.show(true);
    }
};

struct Place { bool remote = false; std::string target, path; };
Place place(const std::string &s)
{
    Place p;
    if (s.compare(0, 6, "scp://") == 0) {
        const size_t e = s.find('/', 6);
        p.remote = true, p.target = "ssh://" + s.substr(6, e == std::string::npos ? e : e - 6), p.path = e == std::string::npos ? "" : s.substr(e + 1);
        return p;
    }
    const size_t c = s.find(':'), sl = s.find('/');
    if (c == std::string::npos || !c || (sl != std::string::npos && sl < c)) { p.path = s; return p; }
    p.remote = true, p.target = s.substr(0, c), p.path = s.substr(c + 1);
    return p;
}
}  // namespace

static const char SCP_USAGE[] =
    "usage: scp [-pqrv] [-F ssh_config] [-i identity_file] [-o ssh_option] [-P port] source ... target\n"
    "  scp notes.txt name@laptop.local:         to the other computer's home folder\n"
    "  scp name@laptop.local:Pictures/a.jpg .   from it to here\n"
    "  scp -r name@laptop.local:project .       a whole folder\n";

// the options scp and sftp take; false: *st is what to end with
static bool options(int argc, char **argv, const char *me, const char *use, Options *o, std::string *cfg, Copier *k, std::vector<std::string> *ops, int *st, std::string *batch)
{
    *st = 1;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help")) { os::printf("%s", use); *st = 0; return false; }
        if (a[0] != '-' || !a[1]) { ops->push_back(a); continue; }
        if (!strcmp(a, "--")) { while (++i < argc) ops->push_back(argv[i]); break; }
        for (const char *p = a + 1; *p; p++) {
            const char *v = nullptr;
            if (strchr("iFoPlcSXDJbBRs", *p)) {
                v = p[1] ? p + 1 : i + 1 < argc ? argv[++i] : nullptr;
                if (!v) { eprintf("%s: option requires an argument -- '%c'\n%s", me, *p, use); return false; }
            }
            const int r = ssh_option(*p, v, o, cfg, me);
            if (r < 0) return false;
            if (*p == 'q') k->quiet = true;
            if (!r) switch (*p) {
                case 'r': k->recurse = true; break;
                case 'p': k->keep = true; break;
                case 'P': { std::string err; o->port = 0; if (!o->set(std::string("Port=") + v, &err)) { eprintf("%s: Bad port '%s'\n", me, v); return false; } break; }
                case 'b': *batch = v; break;
                case 'B': case 'a': case 'l': case 's': case 'O': case 'T': case 'R': case 'X': break;
                default: eprintf("%s: unknown option -- %c\n%s", me, *p, use); return false;
            }
            if (v) break;
        }
    }
    return true;
}

DCMD(scp, 40, "OpenSSH-style secure file copy")
{
    Options base;
    std::string cfg, batch;
    std::vector<std::string> ops;
    Copier k;
    int st;
    if (!options(argc, argv, "scp", SCP_USAGE, &base, &cfg, &k, &ops, &st, &batch)) return st;
    if (ops.size() < 2) { eprintf("%s", SCP_USAGE); return 1; }
    const Place to = place(ops.back());
    ops.pop_back();
    std::map<std::string, std::unique_ptr<Sftp>> open;   // one sign-in for each machine, however many files
    auto at = [&](const std::string &target) -> Sftp * {
        auto &p = open[target];
        if (p) return p->f ? p.get() : nullptr;
        p.reset(new Sftp);
        p->c.o = base;
        parse_target(target, &p->c.o);
        if (!ssh_settle(&p->c.o, cfg) || !p->open()) return nullptr;
        return p.get();
    };
    if (to.remote) {
        for (auto &o : ops) if (place(o).remote) { eprintf("scp: from one remote machine to another isn't supported here: copy it here first\n"); return 1; }
        Sftp *s = at(to.target);
        if (!s) return stop() ? 130 : 255;
        std::string dst = s->path(to.path);
        LIBSSH2_SFTP_ATTRIBUTES a;
        const bool dir = s->stat(dst, &a) && isdir(a);
        if (!dir && (ops.size() > 1 || dst.back() == '/')) { eprintf("scp: %s: Not a directory\n", dst.c_str()); return 1; }
        for (auto &o : ops) k.put(*s, o, dir ? under(dst, tail(vfs::abspath(o))) : dst);
    } else {
        const bool dir = vfs::isdir(to.path);
        if (!dir && ops.size() > 1) { eprintf("scp: %s: Not a directory\n", to.path.c_str()); return 1; }
        bool any = false;
        for (auto &o : ops) any = any || place(o).remote;
        if (!any) { eprintf("scp: neither place is another machine (that has a : in it, as in name@laptop.local:file); cp copies here\n"); return 1; }
        for (auto &o : ops) {
            const Place p = place(o);
            if (!p.remote) { k.complain(o, "only files from another machine can be copied here; cp copies the others"); continue; }
            Sftp *s = at(p.target);
            if (!s) return stop() ? 130 : 255;
            const auto v = s->glob(s->path(p.path));
            if (v.empty()) k.complain(p.path, "No such file or directory");
            if (v.size() > 1 && !dir) { k.complain(to.path, "Not a directory"); continue; }
            for (auto &f : v) {
                std::string n = tail(f);
                if (n == "." || n == "..") n = tail(s->home);
                k.get(*s, f, dir ? under(to.path, n) : to.path);
            }
        }
    }
    return stop() ? 130 : k.bad;
}

// ---------------------------------------------------------------- sftp
static const char SFTP_USAGE[] =
    "usage: sftp [-pqrv] [-b batchfile] [-F ssh_config] [-i identity_file] [-o ssh_option] [-P port] destination\n";
static const char SFTP_HELP[] =
    "ls [-la] [path]      what's there        lls   what's here\n"
    "cd path              go there            lcd   go here\n"
    "pwd                  where that is       lpwd  where this is\n"
    "get [-r] file [to]   bring here\n"
    "put [-r] file [to]   send there\n"
    "mkdir, rmdir, rm     folders and files there\n"
    "rename old new       another name\n"
    "chmod mode path      who may read it\n"
    "!command             run it here\n"
    "exit                 the end\n";

static std::vector<std::string> words(const std::string &l)
{
    std::vector<std::string> v;
    std::string w;
    bool in = false;
    char q = 0;
    for (size_t i = 0; i < l.size(); i++) {
        const char c = l[i];
        if (q) { if (c == q) q = 0; else if (c == '\\' && q == '"' && i + 1 < l.size()) w += l[++i]; else w += c; }
        else if (c == '"' || c == '\'') q = c, in = true;
        else if (c == '\\' && i + 1 < l.size()) w += l[++i], in = true;
        else if (c == ' ' || c == '\t') { if (in) v.push_back(w), w.clear(); in = false; }
        else w += c, in = true;
    }
    if (in) v.push_back(w);
    return v;
}

DCMD(sftp, 40, "OpenSSH-style secure file transfer")
{
    Sftp s;
    std::string cfg, batch;
    std::vector<std::string> ops;
    Copier k;
    k.me = "sftp";
    int st;
    if (!options(argc, argv, "sftp", SFTP_USAGE, &s.c.o, &cfg, &k, &ops, &st, &batch)) return st;
    if (ops.empty()) { eprintf("%s", SFTP_USAGE); return 1; }
    const Place p = place(ops[0]);
    parse_target(p.remote ? p.target : ops[0], &s.c.o);
    if (!ssh_settle(&s.c.o, cfg)) return 255;
    os::FileP in = os::get(0);
    if (!batch.empty() && batch != "-") { const int e = vfs::open(batch, os::RD, &in); if (e < 0) { eprintf("sftp: %s: %s\n", batch.c_str(), os::errstr(e)); return 1; } }
    if (!s.open()) return stop() ? 130 : 255;
    std::string cwd = s.home;
    auto full = [&](const std::string &x) { const std::string q = s.path(x); return q[0] == '/' ? q : x.empty() || q == "." ? (x == "~" ? s.home : cwd) : under(x[0] == '~' ? s.home : cwd, q); };
    if (p.remote && !p.path.empty()) {
        LIBSSH2_SFTP_ATTRIBUTES a;
        const std::string f = full(p.path);
        if (s.stat(f, &a) && !isdir(a)) { k.get(s, f, tail(f)); return k.bad; }   // sftp host:file brings it at once
        if (!s.real(f, &cwd)) { eprintf("sftp: %s: %s\n", p.path.c_str(), s.err().c_str()); return 1; }
    }
    const bool talk = batch.empty() && in && in->isatty();
    if (talk) os::printf("Connected to %s.\n", s.c.o.host.c_str());
    os::Reader r(in);
    int bad = 0;
    while (!stop()) {
        std::string l;
        if (talk) { os::printf("sftp> "); os::flush(1); }
        if (!in || !r.getline(l)) { if (talk && !stop()) os::printf("\n"); break; }
        l = util::trim(l);
        if (l.empty() || l[0] == '#') continue;
        bool failed = false, may_fail = false;
        if (!batch.empty() && l[0] == '-') may_fail = true, l = l.substr(1);
        if (l[0] == '!') {
            const std::string c = l.size() > 1 ? l.substr(1) : "bash";
            const os::Cmd *sh = os::find_cmd("bash");
            const int pid = os::spawn("bash", "bash -c " + c, sh->stack_kb * 1024, -1, [c, sh, l] { char a[] = "bash", b[] = "-c"; std::string d = c; char *v[] = {a, b, &d[0], nullptr}; return sh->fn(l.size() > 1 ? 3 : 1, v); });
            os::WaitResult w;
            if (pid > 0) os::wait(pid, &w);
            continue;
        }
        auto w = words(l);
        const std::string c = util::lower(w[0]);
        std::string flags;
        std::vector<std::string> a;
        for (size_t i = 1; i < w.size(); i++) if (w[i].size() > 1 && w[i][0] == '-' && a.empty()) flags += w[i].substr(1); else a.push_back(w[i]);
        auto need = [&](size_t n, const char *use) { if (a.size() >= n) return true; eprintf("usage: %s\n", use); failed = true; return false; };
        auto oops = [&](const std::string &what) { if (!stop()) eprintf("%s: %s\n", what.c_str(), s.err().c_str()); failed = true; };
        if (c == "exit" || c == "quit" || c == "bye") break;
        else if (c == "help" || c == "?") os::printf("%s", SFTP_HELP);
        else if (c == "pwd") os::printf("Remote working directory: %s\n", cwd.c_str());
        else if (c == "lpwd") os::printf("Local working directory: %s\n", os::self()->cwd.c_str());
        else if (c == "lcd") { const int e = vfs::chdir(a.empty() ? expand("~") : a[0]); if (e < 0) { eprintf("%s: %s\n", a.empty() ? "~" : a[0].c_str(), os::errstr(e)); failed = true; } }
        else if (c == "lls") {
            std::vector<std::string> v;
            const int e = vfs::list(a.empty() ? "." : a[0], v);
            if (e < 0) { eprintf("%s: %s\n", a.empty() ? "." : a[0].c_str(), os::errstr(e)); failed = true; }
            for (auto &n : v) if (n[0] != '.') os::printf("%s\n", n.c_str());
        } else if (c == "cd") {
            const std::string to = full(a.empty() ? "~" : a[0]);
            LIBSSH2_SFTP_ATTRIBUTES t;
            std::string q;
            if (!s.stat(to, &t)) oops(to);
            else if (!isdir(t)) { eprintf("%s: Not a directory\n", to.c_str()); failed = true; }
            else if (s.real(to, &q)) cwd = q; else oops(to);
        } else if (c == "ls" || c == "dir") {
            const std::string at = full(a.empty() ? "" : a[0]);
            const bool all = flags.find('a') != std::string::npos, lng = flags.find('l') != std::string::npos;
            std::vector<Sftp::Entry> v;
            LIBSSH2_SFTP_ATTRIBUTES t;
            if (util::has_glob(tail(at))) { for (auto &f : s.glob(at)) { Sftp::Entry e; e.name = tail(f); s.stat(f, &e.a); v.push_back(e); } }
            else if (!s.stat(at, &t)) oops(at);
            else if (!isdir(t)) { Sftp::Entry e; e.name = a[0], e.a = t; v.push_back(e); }
            else if (!s.list(at, &v)) oops(at);
            if (!all) v.erase(std::remove_if(v.begin(), v.end(), [](const Sftp::Entry &e) { return e.name[0] == '.'; }), v.end());
            if (lng) for (auto &e : v) os::printf("%s\n", e.line.empty() ? e.name.c_str() : e.line.c_str());
            else {
                int rows = 24, cols = 80;
                size_t wide = 1;
                if (os::isatty(1)) os::tty_winsize(&rows, &cols); else cols = 1;
                for (auto &e : v) wide = std::max(wide, (size_t)util::utf8_width(e.name) + (isdir(e.a) ? 1 : 0) + 2);
                const size_t n = std::max<size_t>(1, cols / wide), lines = (v.size() + n - 1) / n;
                for (size_t y = 0; y < lines; y++) {
                    std::string o;
                    for (size_t x = 0; x < n && y + x * lines < v.size(); x++) {
                        auto &e = v[y + x * lines];
                        const std::string t2 = e.name + (isdir(e.a) ? "/" : "");
                        o += t2;
                        if (y + (x + 1) * lines < v.size()) o += std::string(wide - util::utf8_width(t2), ' ');
                    }
                    os::printf("%s\n", o.c_str());
                }
            }
        } else if (c == "get" || c == "reget" || c == "mget") {
            if (need(1, "get [-r] file [to]")) {
                Copier g = k;
                g.bad = 0, g.recurse = k.recurse || flags.find('r') != std::string::npos, g.keep = k.keep || flags.find('p') != std::string::npos;
                const auto v = s.glob(full(a[0]));
                const std::string to = a.size() > 1 ? expand(a[1]) : ".";
                if (v.empty()) g.complain(a[0], "No such file or directory");
                const bool dir = vfs::isdir(to);
                if (v.size() > 1 && !dir) g.complain(to, "Not a directory");
                else for (auto &f : v) g.get(s, f, dir ? under(to, tail(f)) : to);
                failed = g.bad;
            }
        } else if (c == "put" || c == "reput" || c == "mput") {
            if (need(1, "put [-r] file [to]")) {
                Copier g = k;
                g.bad = 0, g.recurse = k.recurse || flags.find('r') != std::string::npos, g.keep = k.keep || flags.find('p') != std::string::npos;
                std::vector<std::string> v;
                const std::string f = expand(a[0]), d = vfs::dirname(f), pat = tail(f);
                if (util::has_glob(pat)) { std::vector<std::string> l2; vfs::list(d, l2); for (auto &n : l2) if (util::fnmatch(pat.c_str(), n.c_str(), util::FNM_PERIOD_)) v.push_back(under(d, n)); }
                else v.push_back(f);
                if (v.empty()) g.complain(a[0], "No such file or directory");
                const std::string to = full(a.size() > 1 ? a[1] : "");
                LIBSSH2_SFTP_ATTRIBUTES t;
                const bool dir = s.stat(to, &t) && isdir(t);
                if (v.size() > 1 && !dir) g.complain(to, "Not a directory");
                else for (auto &n : v) g.put(s, n, dir ? under(to, tail(vfs::abspath(n))) : to);
                failed = g.bad;
            }
        } else if (c == "mkdir") { if (need(1, "mkdir path")) { const std::string f = full(a[0]); if (s.c.run([&] { return libssh2_sftp_mkdir_ex(s.f, f.data(), (unsigned)f.size(), 0755); })) oops(f); } }
        else if (c == "rmdir") { if (need(1, "rmdir path")) { const std::string f = full(a[0]); if (s.c.run([&] { return libssh2_sftp_rmdir_ex(s.f, f.data(), (unsigned)f.size()); })) oops(f); } }
        else if (c == "rm" || c == "delete") {
            if (need(1, "rm path")) {
                const auto v = s.glob(full(a[0]));
                if (v.empty()) { eprintf("%s: No such file or directory\n", a[0].c_str()); failed = true; }
                for (auto &f : v) { os::printf("Removing %s\n", f.c_str()); if (s.c.run([&] { return libssh2_sftp_unlink_ex(s.f, f.data(), (unsigned)f.size()); })) oops(f); }
            }
        } else if (c == "rename" || c == "mv") {
            if (need(2, "rename old new")) { const std::string f = full(a[0]), t = full(a[1]); if (s.c.run([&] { return libssh2_sftp_rename_ex(s.f, f.data(), (unsigned)f.size(), t.data(), (unsigned)t.size(), LIBSSH2_SFTP_RENAME_ATOMIC | LIBSSH2_SFTP_RENAME_NATIVE); })) oops(f); }
        } else if (c == "chmod") {
            if (need(2, "chmod mode path")) {
                LIBSSH2_SFTP_ATTRIBUTES t = {};
                t.flags = LIBSSH2_SFTP_ATTR_PERMISSIONS, t.permissions = strtoul(a[0].c_str(), nullptr, 8);
                const std::string f = full(a[1]);
                if (s.c.run([&] { return libssh2_sftp_stat_ex(s.f, f.data(), (unsigned)f.size(), LIBSSH2_SFTP_SETSTAT, &t); })) oops(f);
            }
        } else { eprintf("Invalid command. (help lists them)\n"); failed = true; }
        os::flush();
        if (failed) { bad = 1; if (!batch.empty() && !may_fail) break; }
    }
    return stop() ? 130 : batch.empty() ? 0 : bad;
}
