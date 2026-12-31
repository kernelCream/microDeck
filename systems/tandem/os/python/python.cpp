// The python command, and what its interpreter (MicroPython, third_party/micropython) needs from Tandem: files, programs,
// the network, time. The other half is modtandem.c; bridge.h is between them.
#include "bridge.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <math.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "mbedtls/error.h"
#include "mbedtls/md.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"
#include "../kernel/cmds/common.h"
#include "../kernel/shell/shell.h"
#include "core1.h"
#include "net.h"
#include "port.h"

struct pyf;
namespace {
constexpr size_t MOST = 3 * 1024 * 1024, SPARE = 700 * 1024;   // a script's memory; what it leaves for everybody else
struct Tilt { std::mutex mx; float v[6]; bool any = false; };
struct Interp {
    std::vector<std::pair<void *, size_t>> heaps;
    size_t held = 0;
    std::string in;             // read from standard input, not taken yet
    bool in_end = false, raw = false, keys = false, pictured = false;
    os::Termios tio;
    std::shared_ptr<Tilt> tilt;
    int imu = -1;
    std::vector<pyf *> open;    // what's written shows as soon as somebody looks: a script may count on CPython closing files by itself
    ~Interp()
    {
        if (raw || keys) os::tty_setattr(tio);
        if (pictured) os::tty_picture(nullptr, 0, 0);
        if (imu >= 0) c1::imu_close(imu);
        for (auto &h : heaps) port::big_free(h.first);
    }
};
thread_local Interp *me;

bool woken() { const os::Proc *p = os::self(); return (p->sigpend & p->sigcatch) || os::fatal_pending(); }
}  // namespace

// ---------------------------------------------------------------- memory, time, signals, the terminal
extern "C" void *py_heap(size_t n)
{
    if (me->held + n > MOST || port::mem_free() < n + SPARE) return nullptr;
    void *p = port::big_alloc(n);
    if (p) me->heaps.push_back({p, n}), me->held += n;
    return p;
}
extern "C" void py_heap_free(void *p)
{
    for (auto &h : me->heaps) if (h.first == p) { me->held -= h.second; port::big_free(p); h = me->heaps.back(); me->heaps.pop_back(); return; }
}
extern "C" size_t py_heap_room()
{
    const size_t fr = port::mem_free(), a = fr > SPARE ? fr - SPARE : 0;
    return std::min(a, MOST - me->held);
}
extern "C" int py_signal()
{
    if (os::check()) return -1;
    return os::take_signal() == os::sig::INT ? 2 : 0;
}
extern "C" void py_raw(int on)
{
    if (on) py_keys(0);
    if (!!on == me->raw || !os::isatty(0)) return;
    if (on) {
        me->tio = os::tty_getattr();
        os::Termios t = me->tio;
        t.icanon = t.echo = t.isig = t.icrnl = false;
        os::tty_setattr(t);
    } else os::tty_setattr(me->tio);
    me->raw = on;
}
extern "C" void py_keys(int on)
{
    if (!!on == me->keys || me->raw || !os::isatty(0)) return;
    if (on) {
        me->tio = os::tty_getattr();
        os::Termios t = me->tio;
        t.icanon = t.echo = t.icrnl = false;
        os::tty_setattr(t);
    } else os::tty_setattr(me->tio);
    me->keys = on;
}
extern "C" int py_key(char *b, size_t n, int ms)
{
    if (!os::isatty(0)) return -ENOTTY;
    py_keys(1);
    os::flush();
    std::string &in = me->in;
    for (const uint32_t t0 = os::millis(); in.empty();) {
        if (woken()) return -EINTR;
        if (os::get(0)->readable_now()) {
            char t[64];
            const long k = os::read(0, t, sizeof t);
            if (k == -EINTR) return -EINTR;
            if (k <= 0) return -EPIPE;
            in.assign(t, (size_t)k);
        } else if (ms >= 0 && os::millis() - t0 >= (uint32_t)ms) return 0;
        else os::sleep_ms(8);
    }
    size_t k = 1;
    const uint8_t c = (uint8_t)in[0];
    if (c == 27 && in.size() > 2 && (in[1] == '[' || in[1] == 'O')) { k = 3; while (k < in.size() && k < n && !(in[k - 1] >= '@')) k++; }
    else if (c >= 0xC0) k = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
    k = std::min(k, std::min(n, in.size()));
    memcpy(b, in.data(), k);
    in.erase(0, k);
    return (int)k;
}
extern "C" int py_picture(const uint16_t *px, int w, int h) { const int e = os::tty_picture(px, w, h); if (!e) me->pictured = px; return e; }
extern "C" void py_trouble(const char *file, int line, const char *type, const char *text)
{
    os::TtyP t = os::ctty();
    const char *help = py_explain(type, text);
    std::lock_guard<std::recursive_mutex> lk(t->outmx);
    t->trouble = {file, type, text, help ? help : "", line};
}
// SnakeByte's words for the errors its learners met, with what this deck's Python adds.
extern "C" const char *py_explain(const char *type, const char *text)
{
    static const struct { const char *type, *part, *say; } W[] = {   // the first that fits; part: some of its text
        {"NameError", nullptr, "Python doesn't know that name. Is it spelled right, and made before it's used?"},
        {"UnboundLocalError", nullptr, "The function gives this name a value further down. To use the one outside, say global first."},
        {"IndentationError", nullptr, "The spaces at the start don't match. Lines of one block begin at the same place."},
        {"SyntaxError", nullptr, "Python can't read this. Look for a missing bracket, quote or colon, here or one line up."},
        {"TypeError", "argument", "The function wants more, fewer or other things in its brackets."},
        {"TypeError", nullptr, "The wrong kind of thing, like a number added to text: 5 + 'a'."},
        {"ValueError", "int()", "That text isn't a whole number."},
        {"ValueError", nullptr, "The right kind of thing, but not a value that works here, like int('hello')."},
        {"ZeroDivisionError", nullptr, "Something is divided by zero."},
        {"IndexError", nullptr, "There's nothing at that place. The first one is 0, the last is len() - 1."},
        {"KeyError", nullptr, "The dictionary has no such key. d.get(key) gives None instead of an error."},
        {"AttributeError", nullptr, "This thing has nothing by that name. dir(it) shows what it has."},
        {"ModuleNotFoundError", nullptr, "There's no module by that name. help('modules') lists what there is."},
        {"ImportError", nullptr, "The module is there, but not what you want from it."},
        {"FileNotFoundError", nullptr, "There's no file by that name. Without a / at the start it's looked for in this folder."},
        {"PermissionError", nullptr, "You aren't allowed to do that with this file."},
        {"MemoryError", nullptr, "It needs more memory than there is. Close an app or two, or keep less at once."},
        {"RecursionError", nullptr, "A function calls itself again and again. It needs a case where it stops."},
        {"AssertionError", nullptr, "An assert found something that isn't true."},
        {"StopIteration", nullptr, "There was no next one left."},
        {"EOFError", nullptr, "input() wanted a line, and there was none."},
        {"UnicodeDecodeError", nullptr, "These bytes aren't text in that encoding."},
        {"TimeoutError", nullptr, "Nobody answered in time."},
        {"ConnectionRefusedError", nullptr, "That computer is there, but nothing answers at this port."},
        {"OSError", nullptr, "The system said no: a file, the network or a device."},
    };
    for (auto &w : W) if (!strcmp(type, w.type) && (!w.part || strstr(text, w.part))) return w.say;
    return nullptr;
}
extern "C" uint32_t py_ms() { return os::millis(); }
extern "C" uint64_t py_us() { return os::micros(); }
extern "C" int py_sleep(uint32_t ms) { os::sleep_ms(ms); return woken() ? -EINTR : 0; }
extern "C" void py_random(void *b, size_t n) { port::random_bytes(b, n); }

// ---------------------------------------------------------------- files
struct pyf {
    os::FileP f;
    std::string out;                 // written, not sent on yet
    std::string in;                  // read ahead
    size_t at = 0;
    bool live = false;               // a pipe or a terminal: nothing waits in here
    int flush()
    {
        size_t k = 0;
        while (k < out.size()) {
            const long n = f->write(out.data() + k, out.size() - k);
            if (n <= 0) { out.erase(0, k); return n ? (int)n : -EIO; }
            k += (size_t)n;
        }
        out.clear();
        return 0;
    }
};
static void settle() { for (pyf *f : me->open) if (!f->out.empty()) f->flush(); }
extern "C" int pyf_open(const char *path, int fl, pyf **out)
{
    settle();
    int o = 0;
    if (fl & PYF_R) o |= os::RD;
    if (fl & PYF_W) o |= os::WR;
    if (fl & PYF_A) o |= os::APPEND;
    if (fl & PYF_NEW) o |= os::CREAT;
    if (fl & PYF_CLEAR) o |= os::TRUNC;
    if (fl & PYF_X) o |= os::EXCL;
    if (vfs::isdir(path)) return -EISDIR;
    os::FileP f;
    if (const int e = vfs::open(path, o, &f)) return e;
    *out = new pyf;
    (*out)->live = f->isatty() || f->seek(0, 1) == -ESPIPE;
    (*out)->f = std::move(f);
    if (fl & PYF_W) me->open.push_back(*out);
    return 0;
}
extern "C" int pyf_pipe(pyf **r, pyf **w)
{
    *r = new pyf, *w = new pyf;
    os::make_pipe(&(*r)->f, &(*w)->f, 4096);
    (*r)->live = (*w)->live = true;
    return 0;
}
static long std_in(void *b, size_t n)
{
    if (me->in.empty()) {
        char t[512];
        const long k = os::read(0, t, sizeof t);
        if (k <= 0) return k;
        me->in.assign(t, (size_t)k);
    }
    n = std::min(n, me->in.size());
    memcpy(b, me->in.data(), n);
    me->in.erase(0, n);
    return (long)n;
}
extern "C" int py_line(char **s, size_t *n)
{
    size_t e;
    while ((e = me->in.find('\n')) == std::string::npos) {
        char t[256];
        const long k = os::read(0, t, sizeof t);
        if (k == -EINTR) { if (os::self()->sigpend & os::self()->sigcatch) me->in.clear(); return -EINTR; }
        if (k <= 0) { if (me->in.empty()) return 1; e = me->in.size(); break; }
        me->in.append(t, (size_t)k);
    }
    *n = e && me->in[e - 1] == '\r' ? e - 1 : e;
    *s = (char *)malloc(*n + 1);
    if (!*s) return -ENOMEM;
    memcpy(*s, me->in.data(), *n), (*s)[*n] = 0;
    me->in.erase(0, e + 1);
    return 0;
}
extern "C" long pyf_read(pyf *f, int fd, void *b, size_t n)
{
    if (!f) return fd ? -EBADF : std_in(b, n);
    if (!n) return 0;
    if (!f->out.empty()) if (const int e = f->flush()) return e;
    if (f->at == f->in.size()) {
        f->in.clear(), f->at = 0;
        if (n >= 2048) return f->f->read(b, n);
        f->in.resize(2048);
        const long k = f->f->read(&f->in[0], f->in.size());
        f->in.resize(k > 0 ? (size_t)k : 0);
        if (k <= 0) return k;
    }
    n = std::min(n, f->in.size() - f->at);
    memcpy(b, f->in.data() + f->at, n);
    f->at += n;
    return (long)n;
}
extern "C" long pyf_write(pyf *f, int fd, const void *b, size_t n)
{
    if (!f) {
        if (fd == 1) return os::outn((const char *)b, n) < 0 ? -EPIPE : (long)n;
        os::flush(1);
        return os::write(fd, b, n);
    }
    if (f->at < f->in.size()) { f->f->seek(-(long)(f->in.size() - f->at), 1); }
    f->in.clear(), f->at = 0;
    f->out.append((const char *)b, n);
    if (f->live || f->out.size() >= 4096) if (const int e = f->flush()) return e;
    return (long)n;
}
extern "C" long pyf_seek(pyf *f, long off, int whence)
{
    if (const int e = f->flush()) return e;
    if (whence == 1) off -= (long)(f->in.size() - f->at);
    f->in.clear(), f->at = 0;
    return f->f->seek(off, whence);
}
extern "C" int pyf_flush(pyf *f, int fd) { if (!f) { os::flush(fd); return 0; } return f->flush(); }
extern "C" int pyf_close(pyf *f) { const int e = f->flush(); me->open.erase(std::remove(me->open.begin(), me->open.end(), f), me->open.end()); delete f; return e; }
extern "C" int pyf_ready(pyf *f, int fd)
{
    if (f) return f->at < f->in.size() || f->f->readable_now();
    if (fd == 0 && !me->in.empty()) return 1;
    os::FileP p = os::get(fd);
    return !p || p->readable_now();
}
extern "C" int pyf_isatty(pyf *f, int fd) { return f ? f->f->isatty() : os::isatty(fd); }

extern "C" int py_stat(const char *path, struct py_stat *o, int follow)
{
    settle();
    vfs::Stat s;
    if (const int e = follow ? vfs::stat(path, &s) : vfs::lstat(path, &s)) return e;
    o->mode = s.mode, o->uid = (uint32_t)s.uid, o->gid = (uint32_t)s.gid, o->nlink = (uint32_t)s.nlink, o->size = s.size, o->ino = s.ino, o->mtime = s.mtime;
    return 0;
}
extern "C" int py_list(const char *dir, void (*each)(void *, const char *, size_t), void *arg)
{
    std::vector<std::string> v;
    if (const int e = vfs::list(dir, v)) return e;
    for (auto &s : v) each(arg, s.data(), s.size());
    return 0;
}
extern "C" int py_path(char op, const char *a, const char *b, long n)
{
    settle();
    switch (op) {
        case 'm': return vfs::mkdir(a, (unsigned)n);
        case 'd': return vfs::rmdir(a);
        case 'u': return vfs::unlink(a);
        case 'r': return vfs::rename(a, b);
        case 'c': return vfs::chdir(a);
        case 'p': return vfs::chmod(a, (unsigned)n);
        case 't': return vfs::truncate(a, (uint64_t)n);
        case 's': return vfs::symlink(a, b);
        case 'w': return vfs::utime(a, (time_t)n);
        case 'a': return vfs::access(a, (int)n) ? 0 : 1;
        default: return -EINVAL;
    }
}
extern "C" int py_text(char op, const char *a, char *out, size_t n)
{
    std::string s;
    int e = 0;
    switch (op) {
        case 'c': s = os::self()->cwd; break;
        case 'a': s = vfs::abspath(a); break;
        case 'r': e = vfs::realpath(a, &s); break;
        case 'l': e = vfs::readlink(a, &s); break;
        case 'e': {
            const std::string k = std::string(a) + "=";
            e = PY_NONE;
            for (auto &v : os::self()->env) if (!v.compare(0, k.size(), k)) s = v.substr(k.size()), e = 0;
            break;
        }
        default: e = -EINVAL;
    }
    if (e) return e;
    if (s.size() + 1 > n) return -ENAMETOOLONG;
    memcpy(out, s.c_str(), s.size() + 1);
    return (int)s.size();
}
extern "C" int py_env(char op, const char *name, const char *val) { if (op == 's') os::self()->setenv(name, val); else os::self()->unsetenv(name); return 0; }
extern "C" void py_environ(void (*each)(void *, const char *, size_t), void *arg) { for (auto &v : os::self()->env) each(arg, v.data(), v.size()); }
extern "C" int py_ids(int what)
{
    const os::Proc *p = os::self();
    int rows = 24, cols = 80;
    if (what >= 5) os::tty_winsize(&rows, &cols);
    const int v[] = {p->pid, p->ppid, p->uid, p->gid, p->euid, cols, rows};
    return what >= 0 && what < 7 ? v[what] : -1;
}

// ---------------------------------------------------------------- programs, by the shell
static int start(const std::string &cmd, bool own, std::function<void(os::Proc *)> setup)
{
    settle();
    os::flush();
    return os::spawn("bash", cmd, 20 * 1024, own ? 0 : -1, [cmd]() { const int r = sh::run_shell_command(cmd); return r || !os::fatal_pending() ? r : 1; }, std::move(setup));   // (ended by a signal: not 0)
}
static int left(const os::WaitResult &r) { return r.sig && r.exited == false ? -r.sig : r.status; }
extern "C" int py_run(struct py_run *r)
{
    auto file = [](const char *b, size_t n) { auto m = std::make_shared<os::MemFile>(); if (b) m->data.assign(b, n); else m->writable = true; return m; };
    auto out = file(nullptr, 0), err = file(nullptr, 0);
    os::FileP in = r->in ? os::FileP(file(r->in, r->in_n)) : nullptr;
    const int pid = start(r->cmd, r->timeout_ms > 0, [&](os::Proc *c) {
        if (in) c->fd[0] = in;
        if (r->out) c->fd[1] = out;
        if (r->err == 3) c->fd[2] = c->fd[1]; else if (r->err) c->fd[2] = err;
    });
    if (pid < 0) return pid;
    const uint32_t t0 = os::millis();
    uint32_t hit = 0;
    int e = 0;
    for (;;) {
        os::WaitResult w;
        const int k = os::wait(pid, &w, true, false);
        if (k) { r->status = k > 0 ? left(w) : 0; break; }
        const uint32_t now = os::millis();
        if (!hit && woken()) { hit = now ? now : 1, e = -EINTR; if (r->timeout_ms > 0) os::kill(-pid, os::sig::INT); }   // Ctrl C is for the program too
        if (!hit && r->timeout_ms > 0 && now - t0 > (uint32_t)r->timeout_ms) hit = now ? now : 1, e = -ETIMEDOUT, os::kill(-pid, os::sig::TERM);
        if (hit && now - hit > 1500) os::kill(r->timeout_ms > 0 ? -pid : pid, os::sig::KILL);
        os::wait_change(20);
    }
    auto give = [](const std::string &s, char **p, size_t *n) { *p = (char *)malloc(s.size() + 1); if (*p) memcpy(*p, s.data(), s.size()), *n = s.size(); };
    if (r->out == 1) give(out->data, &r->o, &r->o_n);
    if (r->err == 1) give(err->data, &r->e, &r->e_n);
    return e;
}
extern "C" int py_spawn(const char *cmd, pyf *in, pyf *out, pyf *err, int err_too)
{
    return start(cmd, false, [&](os::Proc *c) {
        if (in) c->fd[0] = in->f;
        if (out) c->fd[1] = out->f;
        if (err_too) c->fd[2] = c->fd[1]; else if (err) c->fd[2] = err->f;
    });
}
extern "C" int py_wait(int pid, int nohang, int *status)
{
    for (;;) {
        os::WaitResult w;
        const int k = os::wait(pid, &w, true, false);
        if (k < 0) return k;
        if (k) { *status = left(w); return 1; }
        if (nohang) return 0;
        if (woken()) return -EINTR;
        os::wait_change(50);
    }
}
extern "C" int py_kill(int pid, int sig)
{
    if (sig <= 0 || pid <= 0 || pid == os::self()->pid) return os::kill(pid, sig);
    // a program of ours has a shell around it here: what that one runs is what's meant
    std::vector<int> all = {pid};
    os::proc_lock();
    const os::Proc *p = os::find(pid);
    if (p && p->ppid == os::self()->pid)
        for (size_t i = 0; i < all.size(); i++) for (int q : os::pids()) { const os::Proc *c = os::find(q); if (c && c->ppid == all[i]) all.push_back(q); }
    os::proc_unlock();
    int e = 0;
    for (size_t i = all.size(); i--;) e = os::kill(all[i], sig);
    return e;
}

// ---------------------------------------------------------------- the network
struct pys {
    int fd = -1, type = 1, wait_ms = -1;
    bool joining = false, tls = false;
    std::string in;
    size_t at = 0;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    void end_tls() { if (tls) { mbedtls_ssl_close_notify(&ssl); mbedtls_ssl_free(&ssl); mbedtls_ssl_config_free(&conf); tls = false; } }
    ~pys() { end_tls(); if (fd >= 0) ::close(fd); }
    // until there's something to read, or room to write
    int wait(bool wr, int ms = -2)
    {
        if (ms == -2) ms = wait_ms;
        if (!ms) return -EAGAIN;
        const uint32_t t0 = os::millis();
        os::flush();
        for (;;) {
            fd_set s;
            FD_ZERO(&s);
            FD_SET(fd, &s);
            const uint32_t gone = os::millis() - t0;
            if (ms > 0 && gone >= (uint32_t)ms) return -ETIMEDOUT;
            const uint32_t t = ms > 0 ? std::min<uint32_t>(50, (uint32_t)ms - gone) : 50;
            struct timeval tv = {0, (long)t * 1000};
            const int k = select(fd + 1, wr ? nullptr : &s, wr ? &s : nullptr, nullptr, &tv);
            if (k > 0) return 0;
            if (woken()) return -EINTR;
        }
    }
};
static int resolve(const char *host, uint32_t *ip)
{
    if (!*host) { *ip = 0; return 0; }
    if (!strcmp(host, "localhost")) { *ip = htonl(0x7F000001); return 0; }
    if (!strcmp(host, "<broadcast>")) { *ip = 0xFFFFFFFF; return 0; }
    if (net::aton(host, ip)) return 0;
    struct addrinfo h = {}, *r = nullptr;
    h.ai_family = AF_INET;
    if (getaddrinfo(host, nullptr, &h, &r) || !r) return -EHOSTUNREACH;
    *ip = ((struct sockaddr_in *)r->ai_addr)->sin_addr.s_addr;
    freeaddrinfo(r);
    return 0;
}
static void ip_text(uint32_t ip, char out[16]) { snprintf(out, 16, "%s", net::ntoa(ip).c_str()); }
static struct sockaddr_in where(uint32_t ip, int port) { struct sockaddr_in a = {}; a.sin_family = AF_INET, a.sin_port = htons((uint16_t)port), a.sin_addr.s_addr = ip; return a; }
static void unblock(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); }

extern "C" int pys_new(int type, pys **out)
{
    if (type != 1 && type != 2) return -EPROTONOSUPPORT;
    const int fd = socket(AF_INET, type == 2 ? SOCK_DGRAM : SOCK_STREAM, 0);
    if (fd < 0) return -errno;
    unblock(fd);
    *out = new pys;
    (*out)->fd = fd, (*out)->type = type;
    return 0;
}
extern "C" void pys_timeout(pys *s, int ms) { s->wait_ms = ms; }
extern "C" int pys_connect(pys *s, const char *host, int port)
{
    if (!s->joining) {
        uint32_t ip;
        if (const int e = resolve(host, &ip)) return e;
        const net::Dial d = net::dial(ip, port);
        const struct sockaddr_in a = where(d.ip, d.port);
        if (!connect(s->fd, (const struct sockaddr *)&a, sizeof a)) return 0;
        if (errno != EINPROGRESS) return -errno;
        if (!s->wait_ms) return -EINPROGRESS;
        s->joining = true;
    }
    const int e = s->wait(true);
    if (e == -EINTR) return e;
    s->joining = false;
    if (e) return e;
    int err = 0;
    socklen_t n = sizeof err;
    getsockopt(s->fd, SOL_SOCKET, SO_ERROR, &err, &n);
    return -err;
}
extern "C" int pys_bind(pys *s, const char *host, int port)
{
    uint32_t ip;
    if (const int e = resolve(host, &ip)) return e;
    const struct sockaddr_in a = where(ip, port);
    return bind(s->fd, (const struct sockaddr *)&a, sizeof a) ? -errno : 0;
}
extern "C" int pys_listen(pys *s, int n) { return listen(s->fd, n < 1 ? 1 : n) ? -errno : 0; }
extern "C" int pys_accept(pys *s, pys **out, char ip[16], int *port)
{
    for (;;) {
        struct sockaddr_in a = {};
        socklen_t n = sizeof a;
        const int fd = accept(s->fd, (struct sockaddr *)&a, &n);
        if (fd >= 0) {
            unblock(fd);
            *out = new pys;
            (*out)->fd = fd;
            ip_text(a.sin_addr.s_addr, ip), *port = ntohs(a.sin_port);
            return 0;
        }
        if (errno != EAGAIN && errno != EWOULDBLOCK) return -errno;
        if (const int e = s->wait(false)) return e;
    }
}
extern "C" long pys_send(pys *s, const void *b, size_t n)
{
    if (!n) return 0;
    for (;;) {
        bool wr = true;
        if (s->tls) {
            const int k = mbedtls_ssl_write(&s->ssl, (const unsigned char *)b, n);
            if (k > 0) return k;
            if (k != MBEDTLS_ERR_SSL_WANT_READ && k != MBEDTLS_ERR_SSL_WANT_WRITE) return -EPIPE;
            wr = k == MBEDTLS_ERR_SSL_WANT_WRITE;
        } else {
            const long k = ::send(s->fd, b, n, MSG_NOSIGNAL);
            if (k >= 0) return k;
            if (errno != EAGAIN && errno != EWOULDBLOCK) return -errno;
        }
        if (const int e = s->wait(wr)) return e;
    }
}
static long take(pys *s, void *b, size_t n)
{
    for (;;) {
        bool wr = false;
        if (s->tls) {
            const int k = mbedtls_ssl_read(&s->ssl, (unsigned char *)b, n);
            if (k >= 0) return k;
            if (k == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
#ifdef MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
            if (k == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
#endif
            if (k != MBEDTLS_ERR_SSL_WANT_READ && k != MBEDTLS_ERR_SSL_WANT_WRITE) return -ECONNRESET;
            wr = k == MBEDTLS_ERR_SSL_WANT_WRITE;
        } else {
            const long k = ::recv(s->fd, b, n, 0);
            if (k >= 0) return k;
            if (errno != EAGAIN && errno != EWOULDBLOCK) return -errno;
        }
        if (const int e = s->wait(wr)) return e;
    }
}
extern "C" long pys_recv(pys *s, void *b, size_t n)
{
    if (!n) return 0;
    if (s->type == 2) return take(s, b, n);
    if (s->at == s->in.size()) {
        s->in.clear(), s->at = 0;
        if (n >= 512) return take(s, b, n);
        s->in.resize(1460);   // a line is read letter by letter
        const long k = take(s, &s->in[0], s->in.size());
        s->in.resize(k > 0 ? (size_t)k : 0);
        if (k <= 0) return k;
    }
    n = std::min(n, s->in.size() - s->at);
    memcpy(b, s->in.data() + s->at, n);
    s->at += n;
    return (long)n;
}
extern "C" long pys_sendto(pys *s, const void *b, size_t n, const char *host, int port)
{
    uint32_t ip;
    if (const int e = resolve(host, &ip)) return e;
    const struct sockaddr_in a = where(ip, port);
    for (;;) {
        const long k = sendto(s->fd, b, n, MSG_NOSIGNAL, (const struct sockaddr *)&a, sizeof a);
        if (k >= 0) return k;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return -errno;
        if (const int e = s->wait(true)) return e;
    }
}
extern "C" long pys_recvfrom(pys *s, void *b, size_t n, char ip[16], int *port)
{
    for (;;) {
        struct sockaddr_in a = {};
        socklen_t l = sizeof a;
        const long k = recvfrom(s->fd, b, n, 0, (struct sockaddr *)&a, &l);
        if (k >= 0) { ip_text(a.sin_addr.s_addr, ip), *port = ntohs(a.sin_port); return k; }
        if (errno != EAGAIN && errno != EWOULDBLOCK) return -errno;
        if (const int e = s->wait(false)) return e;
    }
}
extern "C" int pys_opt(pys *s, int what, int v)
{
    static const int L[] = {0, SOL_SOCKET, SOL_SOCKET, IPPROTO_TCP, SOL_SOCKET}, O[] = {0, SO_REUSEADDR, SO_BROADCAST, TCP_NODELAY, SO_KEEPALIVE};
    if (what < 1 || what > 4) return -EINVAL;
    return setsockopt(s->fd, L[what], O[what], &v, sizeof v) ? -errno : 0;
}
extern "C" int pys_name(pys *s, int peer, char ip[16], int *port)
{
    struct sockaddr_in a = {};
    socklen_t n = sizeof a;
    if ((peer ? getpeername : getsockname)(s->fd, (struct sockaddr *)&a, &n)) return -errno;
    ip_text(a.sin_addr.s_addr, ip), *port = ntohs(a.sin_port);
    return 0;
}
extern "C" int pys_shutdown(pys *s, int how) { return shutdown(s->fd, how) ? -errno : 0; }
extern "C" int pys_fd(pys *s) { return s->fd; }
extern "C" int pys_ready(pys *s, int rd, int wr)
{
    fd_set r, w, x;
    for (fd_set *f : {&r, &w, &x}) { FD_ZERO(f); FD_SET(s->fd, f); }
    struct timeval tv = {0, 0};
    const bool have = s->at < s->in.size() || (s->tls && mbedtls_ssl_get_bytes_avail(&s->ssl) > 0);
    const int k = select(s->fd + 1, rd ? &r : nullptr, wr ? &w : nullptr, &x, &tv);
    if (k < 0) return 4;
    return (rd && (have || (k && FD_ISSET(s->fd, &r))) ? 1 : 0) | (k && wr && FD_ISSET(s->fd, &w) ? 2 : 0) | (k && FD_ISSET(s->fd, &x) ? 4 : 0);
}
extern "C" int pys_tls(pys *s, const char *host, int verify, char *why, size_t wn)
{
    if (!s->tls) {
        psa_crypto_init();
        mbedtls_ssl_init(&s->ssl), mbedtls_ssl_config_init(&s->conf);
        s->tls = true;
        mbedtls_ssl_config_defaults(&s->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
        mbedtls_ssl_conf_rng(&s->conf, [](void *, unsigned char *b, size_t n) { port::random_bytes(b, n); return 0; }, nullptr);
        mbedtls_ssl_conf_authmode(&s->conf, verify ? MBEDTLS_SSL_VERIFY_OPTIONAL : MBEDTLS_SSL_VERIFY_NONE);   // looked at below, to say what's wrong with it
        if (verify) net::tls_trust_roots(&s->conf);
        if (mbedtls_ssl_setup(&s->ssl, &s->conf)) { s->end_tls(); return -ENOMEM; }
        mbedtls_ssl_set_hostname(&s->ssl, host);
        mbedtls_ssl_set_bio(&s->ssl, s,
            [](void *c, const unsigned char *b, size_t n) -> int { const long k = ::send(((pys *)c)->fd, b, n, MSG_NOSIGNAL); return k >= 0 ? (int)k : errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED; },
            [](void *c, unsigned char *b, size_t n) -> int { const long k = ::recv(((pys *)c)->fd, b, n, 0); return k > 0 ? (int)k : !k ? MBEDTLS_ERR_SSL_CONN_EOF : errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_NET_RECV_FAILED; }, nullptr);
    }
    for (;;) {
        const int r = mbedtls_ssl_handshake(&s->ssl);
        if (!r) break;
        if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) {
            char b[100];
            mbedtls_strerror(r, b, sizeof b);
            snprintf(why, wn, "TLS handshake failed: %s", b);
            s->end_tls();
            return -EPROTO;
        }
        const int e = s->wait(r == MBEDTLS_ERR_SSL_WANT_WRITE, s->wait_ms > 0 ? s->wait_ms : 20000);
        if (e == -EINTR) return e;
        if (e) { s->end_tls(); return e; }
    }
    if (const uint32_t v = verify ? mbedtls_ssl_get_verify_result(&s->ssl) : 0) {
        char b[128];
        mbedtls_x509_crt_verify_info(b, sizeof b, "", v);
        snprintf(why, wn, "certificate verify failed: %s", util::trim(b).c_str());
        s->end_tls();
        return -EPROTO;
    }
    return 0;
}
extern "C" int pys_tls_info(pys *s, char *b, size_t n)   // version, cipher, whose, by whom, until when: a line each
{
    if (!s->tls) return -ENOTCONN;
    char a[256] = "", c[256] = "";
    std::string o = std::string(mbedtls_ssl_get_version(&s->ssl)) + "\n" + mbedtls_ssl_get_ciphersuite(&s->ssl) + "\n";
    if (const mbedtls_x509_crt *x = mbedtls_ssl_get_peer_cert(&s->ssl)) {
        mbedtls_x509_dn_gets(a, sizeof a, &x->subject), mbedtls_x509_dn_gets(c, sizeof c, &x->issuer);
        o += std::string(a) + "\n" + c + os::format("\n%04d-%02d-%02d", x->valid_to.year, x->valid_to.mon, x->valid_to.day);
    }
    o.resize(std::min(o.size(), n));
    memcpy(b, o.data(), o.size());
    return (int)o.size();
}
extern "C" void pys_close(pys *s) { delete s; }
extern "C" int py_resolve(const char *host, char ip[16]) { uint32_t a; os::flush(); if (const int e = resolve(host, &a)) return e; ip_text(a, ip); return 0; }
extern "C" int py_ping(const char *host, int ms, int seq, uint32_t *us, int *ttl, char ip[16])
{
    uint32_t a;
    os::flush();
    if (const int e = resolve(host, &a)) return e;
    net::IcmpReply r;
    if (const int e = net::icmp_echo(a, (uint16_t)(os::self()->pid ^ 0x5A00), (uint16_t)seq, 0, 56, ms, &r)) return woken() ? -EINTR : e;
    if (r.type) return -EHOSTUNREACH;
    *us = r.rtt_us, *ttl = r.ttl;
    ip_text(r.from, ip);
    return 0;
}
extern "C" int py_wifi(char *b, size_t n)
{
    std::vector<net::Ap> v;
    os::flush();
    if (const int e = net::wifi_scan(&v); e < 0) return e;
    if (woken()) return -EINTR;
    std::string o;
    for (auto &a : v) {
        const std::string l = (a.hidden ? "" : a.ssid) + "\t" + std::to_string(a.rssi) + "\t" + std::to_string(a.channel) + "\t" + a.security + "\t" + net::mac_str(a.bssid) + "\n";
        if (o.size() + l.size() > n) break;
        o += l;
    }
    memcpy(b, o.data(), o.size());
    return (int)o.size();
}

// ---------------------------------------------------------------- digests
struct pyh { mbedtls_md_context_t c; int n; };
extern "C" pyh *pyh_new(const char *name, int *size)
{
    static const struct { const char *n; mbedtls_md_type_t t; } A[] = {{"md5", MBEDTLS_MD_MD5}, {"sha1", MBEDTLS_MD_SHA1}, {"sha224", MBEDTLS_MD_SHA224}, {"sha256", MBEDTLS_MD_SHA256}, {"sha384", MBEDTLS_MD_SHA384}, {"sha512", MBEDTLS_MD_SHA512}};
    for (auto &a : A) {
        if (strcasecmp(a.n, name)) continue;
        const mbedtls_md_info_t *i = mbedtls_md_info_from_type(a.t);
        if (!i) return nullptr;
        auto *h = new pyh;
        mbedtls_md_init(&h->c);
        if (mbedtls_md_setup(&h->c, i, 0) || mbedtls_md_starts(&h->c)) { pyh_free(h); return nullptr; }
        *size = h->n = mbedtls_md_get_size(i);
        return h;
    }
    return nullptr;
}
extern "C" void pyh_update(pyh *h, const void *b, size_t n) { mbedtls_md_update(&h->c, (const unsigned char *)b, n); }
extern "C" int pyh_digest(const pyh *h, uint8_t out[64])
{
    mbedtls_md_context_t c;
    mbedtls_md_init(&c);
    if (!mbedtls_md_setup(&c, mbedtls_md_info_from_ctx(&h->c), 0) && !mbedtls_md_clone(&c, &h->c)) mbedtls_md_finish(&c, out);
    mbedtls_md_free(&c);
    return h->n;
}
extern "C" void pyh_free(pyh *h) { mbedtls_md_free(&h->c); delete h; }

// ---------------------------------------------------------------- the deck
extern "C" void py_beep(int hz, int ms, int vol) { port::beep(hz, ms, vol); }
extern "C" int py_deck(int what)
{
    switch (what) {
        case 0: return port::battery_pct();
        case 1: return (int)(port::battery_volts() * 1000);
        case 2: { const float t = port::temperature_c(); return isnan(t) ? -100000 : (int)(t * 100); }
        case 3: return (int)port::mem_free();
        default: return -1;
    }
}
extern "C" int py_tilt(float g[6])
{
    if (me->imu < 0) {
        me->tilt = std::make_shared<Tilt>();
        me->imu = c1::imu_open([t = me->tilt](const c1::Imu &i) { std::lock_guard<std::mutex> lk(t->mx); for (int k = 0; k < 3; k++) t->v[k] = i.a[k], t->v[3 + k] = i.g[k]; t->any = true; });
        if (me->imu < 0) return -ENODEV;
    }
    for (const uint32_t t0 = os::millis();;) {
        { std::lock_guard<std::mutex> lk(me->tilt->mx); if (me->tilt->any) { memcpy(g, me->tilt->v, sizeof me->tilt->v); return 0; } }
        if (os::millis() - t0 > 2000) return -ENODEV;
        if (py_sleep(10)) return -EINTR;
    }
}
extern "C" int py_i2c(uint8_t *at, int n) { const auto v = port::i2c_scan(); int k = 0; for (int a : v) if (k < n) at[k++] = (uint8_t)a; return k; }

// ---------------------------------------------------------------- the command
static int python_main(int argc, char **argv)
{
    py_job j = {'r', nullptr, 0, nullptr, ""};
    int i = 1;
    std::string file, dir;
    std::vector<char *> args;
    for (; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "-V" || a == "--version") { os::out("Python 3 (MicroPython 1.29.0)\n"); return 0; }
        if (a == "-h" || a == "--help" || a == "-?") {
            os::out("usage: python [-c command | -m module | file | -] [arguments]\n"
                    "Without a file it waits for lines to run; Ctrl D leaves.\n\n"
                    "This is MicroPython: Python 3's language with a smaller library. In it, help(\"modules\")\n"
                    "lists what can be imported. Modules are looked for beside the script, then in ~/python.\n");
            return 0;
        }
        if (a == "-c" || a == "-m") {
            if (i + 1 >= argc) { os::eprintf("Argument expected for the %s option\n", a.c_str()); return 2; }
            j.how = a[1], j.src = argv[i + 1];
            args.push_back(a == "-m" ? argv[i + 1] : argv[i]);
            i += 2;
            break;
        }
        if (a == "-") { j.how = 'i'; args.push_back(argv[i++]); break; }
        if (a.size() > 1 && a[0] == '-') {
            if (a == "-u" || a == "-B" || a == "-O" || a == "-OO" || a == "-q" || a == "-s" || a == "-E" || a == "-I") continue;   // nothing to do for them here
            os::eprintf("unknown option %s\nTry `python -h' for more information.\n", a.c_str());
            return 2;
        }
        j.how = 'f', j.src = argv[i];
        vfs::Stat st;
        const int e = vfs::stat(a, &st);
        if (e || st.isdir()) { os::eprintf("python: can't open file '%s': [Errno %d] %s\n", argv[i], e ? -e : EISDIR, os::errstr(e ? e : EISDIR)); return 2; }
        dir = vfs::dirname(vfs::abspath(a)), j.dir = dir.c_str();
        break;
    }
    if (j.how == 'r' && !os::isatty(0)) j.how = 'i';
    static char none[] = "";
    if (j.how == 'r' || (j.how == 'i' && args.empty())) args.push_back(none);
    for (; i < argc; i++) args.push_back(argv[i]);
    j.argc = (int)args.size(), j.argv = args.data();

    os::Proc *p = os::self();
    const uint32_t caught = p->sigcatch;
    p->sigcatch |= 1u << os::sig::INT;   // Ctrl C is KeyboardInterrupt
    { os::TtyP t = os::ctty(); std::lock_guard<std::recursive_mutex> lk(t->outmx); t->trouble = {}; }
    int r;
    {
        Interp in;
        me = &in;
#ifdef TANDEM_HOST
        const size_t stack = 190 * 1024;
#else
        const size_t stack = p->stack - 18 * 1024;   // what TLS and the kernel need below the deepest call
#endif
        r = py_main(&j, __builtin_frame_address(0), stack);
        me = nullptr;
    }
    p->sigcatch = caught;
    if (r == -ENOMEM) { os::eprintf("python: not enough memory: close an app or two\n"); return 1; }
    return r;
}
DCMD(python, 96, "run a Python script, or lines as they're typed (MicroPython)") { return python_main(argc, argv); }
DCMD(learn, 96, "a Python course with exercises, in the terminal")
{
    char py[] = "python", c[] = "-c", go[] = "from snakebyte.learn import main; main()";
    std::vector<char *> v = {py, c, go};
    for (int i = 1; i < argc; i++) v.push_back(argv[i]);
    return python_main((int)v.size(), v.data());
}
DCMD_ALIAS(python3, "python3", python_main, 96, "run a Python script, or lines as they're typed (MicroPython)")
DCMD_ALIAS(micropython, "micropython", python_main, 96, "run a Python script, or lines as they're typed (MicroPython)")
