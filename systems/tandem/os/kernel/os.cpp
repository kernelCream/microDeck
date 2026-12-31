// The process table, signals, pipes, the tty line discipline and the fd helpers.
#include "os.h"
#include "port.h"
#include <mutex>
#include <condition_variable>
#include <map>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

namespace os {

const char *const KERNEL_RELEASE = "1.0.0-tandem";
const char *const KERNEL_VERSION = "#1 SMP PREEMPT " __DATE__ " " __TIME__;

// ---------------------------------------------------------------- signals
static const char *const SIGNAMES[32] = {
    "0", "HUP", "INT", "QUIT", "ILL", "TRAP", "ABRT", "BUS", "FPE", "KILL", "USR1", "SEGV", "USR2", "PIPE", "ALRM", "TERM",
    "STKFLT", "CHLD", "CONT", "STOP", "TSTP", "TTIN", "TTOU", "URG", "XCPU", "XFSZ", "VTALRM", "PROF", "WINCH", "IO", "PWR", "SYS"};

const char *sig::name(int s) { return s >= 0 && s < 32 ? SIGNAMES[s] : "?"; }

int sig::number(const char *n)
{
    if (!n || !*n) return -1;
    if (n[0] >= '0' && n[0] <= '9') {
        int v = atoi(n);
        return v >= 0 && v < 32 ? v : -1;
    }
    if (!strncasecmp(n, "SIG", 3)) n += 3;
    for (int i = 1; i < 32; i++)
        if (!strcasecmp(n, SIGNAMES[i])) return i;
    return -1;
}

static const uint32_t STOP_MASK = 1u << sig::STOP | 1u << sig::TSTP | 1u << sig::TTIN | 1u << sig::TTOU;
static const uint32_t IGN_DEFAULT = 1u << sig::CHLD | 1u << sig::WINCH | 1u << sig::CONT | 1u << 23 /*URG*/;

// ---------------------------------------------------------------- the big lock
static std::mutex g_mx;
static std::condition_variable g_cv;
static std::map<int, Proc *> g_procs;
static int g_next_pid = 1;
static thread_local Proc *t_cur = nullptr;
static Proc g_kernel;   // pid 0: threads that are not processes (input, drivers)

uint32_t millis() { return (uint32_t)(port::micros() / 1000); }
uint64_t micros() { return port::micros(); }

void proc_lock() { g_mx.lock(); }
void proc_unlock() { g_mx.unlock(); }
void notify_all() { g_cv.notify_all(); }
void wait_change(uint32_t ms)
{
    std::unique_lock<std::mutex> lk(g_mx);
    g_cv.wait_for(lk, std::chrono::milliseconds(ms));
}

Proc *self() { return t_cur ? t_cur : &g_kernel; }

Proc *find(int pid)
{
    auto it = g_procs.find(pid);
    return it == g_procs.end() ? nullptr : it->second;
}

std::vector<int> pids()
{
    std::vector<int> v;
    for (auto &kv : g_procs)
        if (kv.second->state != St::ZOMBIE || true) v.push_back(kv.first);
    return v;
}

std::string Proc::getenv(const char *name) const
{
    size_t n = strlen(name);
    for (auto &e : env)
        if (e.size() > n && e[n] == '=' && !e.compare(0, n, name)) return e.substr(n + 1);
    return "";
}
void Proc::setenv(const std::string &name, const std::string &val)
{
    for (auto &e : env)
        if (e.size() > name.size() && e[name.size()] == '=' && !e.compare(0, name.size(), name)) { e = name + "=" + val; return; }
    env.push_back(name + "=" + val);
}
void Proc::unsetenv(const std::string &name)
{
    for (size_t i = 0; i < env.size(); i++)
        if (env[i].size() > name.size() && env[i][name.size()] == '=' && !env[i].compare(0, name.size(), name)) {
            env.erase(env.begin() + i);
            return;
        }
}

static bool fatal_nolock(Proc *p)
{
    uint32_t pend = p->sigpend & ~p->sigcatch & ~STOP_MASK & ~IGN_DEFAULT;
    if (p->sigpend & (1u << sig::KILL)) return true;
    return pend != 0;
}

bool fatal_pending() { return fatal_nolock(self()); }

// Signal delivery with g_mx held.
static void deliver_nolock(Proc *p, int s)
{
    if (s <= 0 || s >= 32 || p->state == St::ZOMBIE) return;
    uint32_t bit = 1u << s;
    if (s == sig::KILL) {
        p->sigpend |= bit;
        if (p->state == St::STOP) p->state = St::RUN;
    } else if (s == sig::CONT) {
        p->sigpend &= ~STOP_MASK;
        if (p->state == St::STOP) p->state = St::RUN;
        if (p->sigcatch & bit) p->sigpend |= bit;
    } else if (bit & STOP_MASK) {
        if (s != sig::STOP && (p->sigignore & bit)) return;
        p->sigpend |= bit;
    } else {
        if (p->sigignore & bit) return;
        if ((IGN_DEFAULT & bit) && !(p->sigcatch & bit)) return;
        p->sigpend |= bit;
    }
}

int kill(int pid, int s)
{
    if (s < 0 || s >= 32) return -EINVAL;
    std::lock_guard<std::mutex> lk(g_mx);
    Proc *me = self();
    int n = 0;
    bool perm_fail = false;
    for (auto &kv : g_procs) {
        Proc *p = kv.second;
        bool match = pid > 0 ? p->pid == pid : pid == 0 ? p->pgid == me->pgid : pid == -1 ? p->pid > 1 : p->pgid == -pid;
        if (!match || p->state == St::ZOMBIE) continue;
        if (me->euid != 0 && me->uid != p->uid && me->euid != p->uid) { perm_fail = true; continue; }
        if (s) deliver_nolock(p, s);
        n++;
    }
    g_cv.notify_all();
    if (n) return 0;
    return perm_fail ? -EPERM : -ESRCH;
}

int signal_group(int pgid, int s)
{
    std::lock_guard<std::mutex> lk(g_mx);
    int n = 0;
    for (auto &kv : g_procs)
        if (kv.second->pgid == pgid) { deliver_nolock(kv.second, s); n++; }
    g_cv.notify_all();
    return n;
}

bool check()
{
    Proc *p = self();
    if (p == &g_kernel) return false;
    // a busy loop must not starve the rest of the system (on the device the idle task frees memory)
    static thread_local uint64_t last_yield = 0;
    uint64_t now = micros();
    if (now - last_yield > 50000) {
        last_yield = now;
        port::yield_ms(1);
    }
    std::unique_lock<std::mutex> lk(g_mx);
    uint32_t st = p->sigpend & STOP_MASK;
    if (st) {
        int s = __builtin_ctz(st);
        p->sigpend &= ~STOP_MASK;
        if (!(p->sigpend & (1u << sig::KILL))) {
            p->state = St::STOP;
            p->stopsig = s;
            p->stop_reported = false;
            g_cv.notify_all();
            while (p->state == St::STOP && !(p->sigpend & (1u << sig::KILL))) g_cv.wait_for(lk, std::chrono::milliseconds(200));
            p->state = St::RUN;
        }
    }
    return fatal_nolock(p);
}

int take_signal()
{
    Proc *p = self();
    std::lock_guard<std::mutex> lk(g_mx);
    uint32_t c = p->sigpend & p->sigcatch;
    if (!c) return 0;
    int s = __builtin_ctz(c);
    p->sigpend &= ~(1u << s);
    return s;
}

// Wait on g_cv inside a blocking object. Handles stops; false when a fatal signal is pending.
static bool block_wait(std::unique_lock<std::mutex> &lk, uint32_t ms = 100)
{
    Proc *p = self();
    if (p != &g_kernel) {
        if (p->sigpend & STOP_MASK) {
            lk.unlock();
            check();
            lk.lock();
        }
        if (fatal_nolock(p)) return false;
        if (p->sigpend & p->sigcatch) return false;   // the shell's trap wants to run
        p->state = St::SLEEP;
    }
    g_cv.wait_for(lk, std::chrono::milliseconds(ms));
    if (p->state == St::SLEEP) p->state = St::RUN;
    return true;
}

void sleep_ms(uint32_t ms)
{
    flush();
    uint64_t end = micros() + (uint64_t)ms * 1000;
    std::unique_lock<std::mutex> lk(g_mx);
    for (;;) {
        uint64_t now = micros();
        if (now >= end) return;
        uint64_t left = (end - now) / 1000 + 1;
        if (!block_wait(lk, left > 100 ? 100 : (uint32_t)left)) return;
    }
}

// ---------------------------------------------------------------- processes
struct Start { Proc *p; std::function<int()> fn; };

static bool s_init_waits = true;
void init_waits(bool on) { s_init_waits = on; }

// True when nobody will wait for it: the caller deletes it. Otherwise it may be gone as soon as this returns.
static bool exit_proc(Proc *p, int code)
{
    flush(-1);
    FileP keep[16];
    {
        std::lock_guard<std::mutex> lk(g_mx);
        for (int i = 0; i < 16; i++) keep[i].swap(p->fd[i]);
    }
    for (auto &f : keep) f.reset();   // pipe ends close outside the lock
    std::lock_guard<std::mutex> lk(g_mx);
    uint32_t fatal = p->sigpend & ~p->sigcatch & ~STOP_MASK & ~IGN_DEFAULT;
    if (p->sigpend & (1u << sig::KILL)) fatal = 1u << sig::KILL;
    if (fatal && code != 0) p->exit_status = 128 + __builtin_ctz(fatal), p->stopsig = -__builtin_ctz(fatal);
    else if (fatal && code == 0 && (p->sigpend & (1u << sig::KILL))) p->exit_status = 128 + sig::KILL, p->stopsig = -sig::KILL;
    else p->exit_status = code & 0xFF, p->stopsig = 0;
    if (p->thread) p->cpu_us = port::thread_cpu_us(p->thread);
    p->thread = nullptr;
    // Orphans go to init. It waits for its own sessions (a login on the console), never for the rest: they're reaped here.
    auto nobodys = [](Proc *q) { return q->ppid == 1 && (!s_init_waits || q->sid != q->pid); };
    for (auto &kv : g_procs)
        if (kv.second->ppid == p->pid) kv.second->ppid = 1;
    std::vector<int> dead;
    for (auto &kv : g_procs)
        if (nobodys(kv.second) && kv.second->state == St::ZOMBIE && kv.second->pid != 1 && kv.first != p->pid)
            dead.push_back(kv.first);
    p->state = St::ZOMBIE;
    Proc *parent = find(p->ppid);
    const bool mine = !parent || nobodys(p);
    if (mine) dead.push_back(p->pid);
    else deliver_nolock(parent, sig::CHLD);
    for (int pid : dead) {
        Proc *q = find(pid);
        g_procs.erase(pid);
        if (q != p) delete q;
    }
    g_cv.notify_all();
    return mine;
}

static void thread_main(void *arg)
{
    Start *s = (Start *)arg;
    Proc *p = s->p;
    t_cur = p;
    int code = s->fn();
    delete s;
    const bool del = exit_proc(p, code);
    t_cur = nullptr;
    if (del) delete p;
}

int spawn(const std::string &comm, const std::string &cmdline, size_t stack, int pgid, std::function<int()> fn,
          std::function<void(Proc *)> setup)
{
    if (port::mem_free() < stack + 300 * 1024) return -ENOMEM;   // what's running needs some too
    Proc *par = self();
    Proc *p = new Proc;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        for (int i = 0; i < 16; i++) p->fd[i] = par->fd[i];
        p->ppid = par->pid;
        p->uid = par->uid, p->gid = par->gid, p->euid = par->euid, p->egid = par->egid;
        p->groups = par->groups;
        p->cwd = par->cwd;
        p->env = par->env;
        p->umask = par->umask;
        p->sid = par->sid;
        p->sigignore = par->sigignore;
        p->ctty = par->ctty;
        do {
            p->pid = g_next_pid++;
            if (g_next_pid > 32767) g_next_pid = 300;
        } while (g_procs.count(p->pid));
        p->pgid = pgid == 0 ? p->pid : pgid < 0 ? par->pgid : pgid;
        p->comm = comm.substr(0, 15);
        p->cmdline = cmdline;
        p->start_ms = millis();
        p->stack = stack;
    }
    if (setup) setup(p);
    { std::lock_guard<std::mutex> lk(g_mx); g_procs[p->pid] = p; }   // only now can others see it
    Start *s = new Start{p, std::move(fn)};
    const int id = p->pid;
    void *h = port::thread_start(thread_main, s, stack, p->comm.c_str());
    if (!h) {
        std::lock_guard<std::mutex> lk(g_mx);
        g_procs.erase(p->pid);
        delete s;
        delete p;
        return -EAGAIN;
    }
    std::lock_guard<std::mutex> lk(g_mx);   // it may have finished, and be gone, already
    auto it = g_procs.find(id);
    if (it != g_procs.end() && it->second == p && p->state != St::ZOMBIE) p->thread = h;
    return id;
}

int wait(int pid, WaitResult *r, bool nohang, bool untraced)
{
    Proc *me = self();
    std::unique_lock<std::mutex> lk(g_mx);
    for (;;) {
        bool any = false;
        for (auto &kv : g_procs) {
            Proc *c = kv.second;
            if (c->ppid != me->pid) continue;
            if (pid > 0 && c->pid != pid) continue;
            if (pid < -1 && c->pgid != -pid) continue;
            any = true;
            if (c->state == St::ZOMBIE) {
                r->pid = c->pid;
                r->exited = c->stopsig >= 0;
                r->stopped = false;
                r->status = c->exit_status;
                r->sig = c->stopsig < 0 ? -c->stopsig : 0;
                g_procs.erase(kv.first);
                delete c;
                return r->pid;
            }
            if (untraced && c->state == St::STOP && !c->stop_reported) {
                c->stop_reported = true;
                r->pid = c->pid;
                r->exited = false;
                r->stopped = true;
                r->sig = c->stopsig;
                r->status = 128 + c->stopsig;
                return r->pid;
            }
        }
        if (!any) return -ECHILD;
        if (nohang) return 0;
        if (me->sigpend & (1u << sig::KILL)) return -EINTR;
        if (me->state == St::RUN) me->state = St::SLEEP;
        g_cv.wait_for(lk, std::chrono::milliseconds(100));
        if (me->state == St::SLEEP) me->state = St::RUN;
    }
}

void kernel_init()
{
    g_kernel.pid = 0;
    g_kernel.comm = "kernel";
    Proc *init = new Proc;
    init->pid = 1;
    init->pgid = 1;
    init->sid = 1;
    init->comm = "init";
    init->cmdline = "/sbin/init";
    init->start_ms = millis();
    init->env = {"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", "HOME=/root", "TERM=xterm-256color"};
    init->ctty = console_tty();
    init->fd[0] = init->fd[1] = init->fd[2] = tty_file(init->ctty);
    g_procs[1] = init;
    g_next_pid = 2;
    t_cur = init;
    tty_set_fg(1);
}

// ---------------------------------------------------------------- memory files
MemFile::~MemFile()
{
    if (on_close && writable) on_close(data);
}
long MemFile::read(void *b, size_t n)
{
    if (pos >= data.size()) return 0;
    size_t k = data.size() - pos < n ? data.size() - pos : n;
    memcpy(b, data.data() + pos, k);
    pos += k;
    return (long)k;
}
long MemFile::write(const void *b, size_t n)
{
    if (!writable) return -EBADF;
    if (oflags & APPEND) pos = data.size();
    if (pos > data.size()) data.resize(pos);
    data.replace(pos, n < data.size() - pos ? n : data.size() - pos, (const char *)b, n);
    pos += n;
    return (long)n;
}
long MemFile::seek(long off, int whence)
{
    long np = whence == 0 ? off : whence == 1 ? (long)pos + off : (long)data.size() + off;
    if (np < 0) return -EINVAL;
    pos = (size_t)np;
    return np;
}

// ---------------------------------------------------------------- pipes
struct PipeBuf {
    std::vector<char> b;
    size_t r = 0, n = 0;
    int readers = 1, writers = 1;
};

struct PipeR : File {
    std::shared_ptr<PipeBuf> p;
    ~PipeR() override
    {
        std::lock_guard<std::mutex> lk(g_mx);
        p->readers--;
        g_cv.notify_all();
    }
    bool readable_now() override
    {
        std::lock_guard<std::mutex> lk(g_mx);
        return p->n > 0 || p->writers == 0;
    }
    long read(void *buf, size_t want) override
    {
        if (!want) return 0;
        std::unique_lock<std::mutex> lk(g_mx);
        while (p->n == 0) {
            if (p->writers == 0) return 0;
            if (!block_wait(lk)) return -EINTR;
        }
        size_t cap = p->b.size(), k = 0;
        char *o = (char *)buf;
        while (k < want && p->n > 0) {
            o[k++] = p->b[p->r];
            p->r = (p->r + 1) % cap;
            p->n--;
        }
        g_cv.notify_all();
        return (long)k;
    }
};

struct PipeW : File {
    std::shared_ptr<PipeBuf> p;
    ~PipeW() override
    {
        std::lock_guard<std::mutex> lk(g_mx);
        p->writers--;
        g_cv.notify_all();
    }
    long write(const void *buf, size_t len) override
    {
        const char *s = (const char *)buf;
        size_t done = 0;
        std::unique_lock<std::mutex> lk(g_mx);
        while (done < len) {
            if (p->readers == 0) {
                deliver_nolock(self(), sig::PIPE);
                return done ? (long)done : -EPIPE;
            }
            size_t cap = p->b.size();
            if (p->n == cap) {
                if (!block_wait(lk)) return done ? (long)done : -EINTR;
                continue;
            }
            while (done < len && p->n < cap) {
                p->b[(p->r + p->n) % cap] = s[done++];
                p->n++;
            }
            g_cv.notify_all();
        }
        return (long)done;
    }
};

void make_pipe(FileP *rd, FileP *wr, size_t cap)
{
    auto b = std::make_shared<PipeBuf>();
    b->b.resize(cap);
    auto r = std::make_shared<PipeR>();
    auto w = std::make_shared<PipeW>();
    r->p = b, w->p = b;
    r->oflags = RD, w->oflags = WR;
    r->path = w->path = "pipe:[" + std::to_string((uintptr_t)b.get() & 0xFFFFF) + "]";
    *rd = r;
    *wr = w;
}

// ---------------------------------------------------------------- tty
static TtyP g_console;
static void (*g_out)(const char *, size_t) = nullptr;
static int g_next_pts = 0;

void tty_set_output(void (*fn)(const char *, size_t)) { g_out = fn; }

TtyP console_tty()
{
    if (!g_console) { g_console = std::make_shared<TtyDev>(); g_console->name = "tty1"; }
    return g_console;
}
TtyP ctty() { Proc *p = self(); return p->ctty ? p->ctty : console_tty(); }

TtyP tty_new(std::function<void(const char *, size_t)> out)
{
    auto t = std::make_shared<TtyDev>();
    std::lock_guard<std::mutex> lk(g_mx);
    t->name = "pts/" + std::to_string(g_next_pts++);
    t->out = std::move(out);
    return t;
}

static void raw_out(TtyDev *t, const char *s, size_t n)
{
    if (t->out) t->out(s, n);
    else if (t->gone) return;
    else if (g_out) g_out(s, n);
    else port::console_write(s, n);
}

static void tty_out(TtyDev *t, const char *s, size_t n, bool onlcr)
{
    std::lock_guard<std::recursive_mutex> lk(t->outmx);
    if (!onlcr) { raw_out(t, s, n); return; }
    char tmp[256];
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        if (k >= sizeof tmp - 2) { raw_out(t, tmp, k); k = 0; }
        if (s[i] == '\n') tmp[k++] = '\r';
        tmp[k++] = s[i];
    }
    if (k) raw_out(t, tmp, k);
}

static void echo_char(TtyDev *t, char c, std::string *o)
{
    if (!t->tio.echo) return;
    unsigned char u = (unsigned char)c;
    if (u < 32 && c != '\n' && c != '\t' && t->tio.echoctl) { *o += '^'; *o += (char)(u + 64); }
    else if (u == 0x7f && t->tio.echoctl) *o += "^?";
    else if (c == '\n' && t->tio.onlcr) *o += "\r\n";
    else *o += c;
}

struct Tty : File {
    TtyP t;
    explicit Tty(TtyP d) : t(d) {}
    bool isatty() const override { return true; }
    bool readable_now() override
    {
        std::lock_guard<std::mutex> lk(g_mx);
        return !t->ready.empty() || t->eofs > 0 || t->gone;
    }
    long read(void *buf, size_t n) override
    {
        Proc *me = self();
        bool behind;
        { std::lock_guard<std::mutex> lk(g_mx); behind = me != &g_kernel && me->pgid != t->fg && me->pid != 1 && !t->gone; }
        if (behind) {
            // A background job read the terminal: it stops (SIGTTIN), like on Linux.
            kill(-me->pgid, sig::TTIN);
            if (check()) return -EINTR;
        }
        std::unique_lock<std::mutex> lk(g_mx);
        for (;;) {
            if (!t->ready.empty()) break;
            if (t->gone) return 0;
            if (t->eofs > 0 && t->tio.icanon) { t->eofs--; return 0; }
            if (!block_wait(lk)) return -EINTR;
        }
        size_t k = 0;
        char *o = (char *)buf;
        while (k < n && k < t->ready.size()) {
            o[k] = t->ready[k];
            k++;
            if (t->tio.icanon && o[k - 1] == '\n') break;
        }
        t->ready.erase(0, k);
        return (long)k;
    }
    long write(const void *b, size_t n) override
    {
        if (t->gone) return -EIO;
        tty_out(t.get(), (const char *)b, n, t->tio.onlcr);
        return (long)n;
    }
};

FileP tty_file(TtyP t)
{
    auto f = std::make_shared<Tty>(t);
    f->path = "/dev/" + t->name;
    return f;
}
FileP tty() { return tty_file(ctty()); }
std::string tty_name() { return "/dev/" + ctty()->name; }
std::string tty_name_of(int pid)   // (the caller holds no lock)
{
    std::lock_guard<std::mutex> lk(g_mx);
    Proc *p = find(pid);
    return p && p->ctty ? p->ctty->name : pid == 1 && g_console ? g_console->name : "?";
}

void tty_input(const char *bytes, size_t n, TtyP t)
{
    if (!t) t = console_tty();
    std::vector<std::pair<int, int>> sigs;   // (pgid, sig), sent after the lock
    std::string echo;                        // and the echo too: drawing it may take a while
    {
        std::lock_guard<std::mutex> lk(g_mx);
        Termios &tio = t->tio;
        auto rub = [&] { if (tio.echo) echo += "\b \b"; };
        for (size_t i = 0; i < n; i++) {
            char c = bytes[i];
            if (tio.icrnl && c == '\r') c = '\n';
            if (tio.isig) {
                int s = c == (char)tio.vintr ? sig::INT : c == (char)tio.vquit ? sig::QUIT : c == (char)tio.vsusp ? sig::TSTP : 0;
                if (s) {
                    t->line.clear();
                    t->ready.clear();
                    echo_char(t.get(), c, &echo);
                    if (tio.echo && tio.icanon) echo += tio.onlcr ? "\r\n" : "\n";
                    sigs.push_back({t->fg, s});
                    continue;
                }
            }
            if (!tio.icanon) { t->ready.push_back(c); continue; }
            if (c == (char)tio.verase || c == '\b') {
                if (!t->line.empty()) {
                    // erase a whole UTF-8 character
                    size_t k = t->line.size() - 1;
                    while (k > 0 && ((unsigned char)t->line[k] & 0xC0) == 0x80) k--;
                    t->line.erase(k);
                    rub();
                }
            } else if (c == (char)tio.vkill) {
                while (!t->line.empty()) { t->line.pop_back(); rub(); }
            } else if (c == (char)tio.vwerase) {
                while (!t->line.empty() && t->line.back() == ' ') { t->line.pop_back(); rub(); }
                while (!t->line.empty() && t->line.back() != ' ') { t->line.pop_back(); rub(); }
            } else if (c == (char)tio.veof) {
                if (t->line.empty()) t->eofs++;
                else { t->ready += t->line; t->line.clear(); }
            } else if (c == '\n') {
                t->line.push_back('\n');
                t->ready += t->line;
                t->line.clear();
                if (tio.echo) echo += tio.onlcr ? "\r\n" : "\n";
            } else {
                t->line.push_back(c);
                echo_char(t.get(), c, &echo);
            }
        }
        g_cv.notify_all();
    }
    if (!echo.empty()) tty_out(t.get(), echo.data(), echo.size(), false);
    for (auto &s : sigs) signal_group(s.first, s.second);
}

int tty_picture(const uint16_t *px, int w, int h)
{
    TtyP t = ctty();
    std::lock_guard<std::recursive_mutex> lo(t->outmx);
    if (!t->picture) return -ENOTTY;
    t->picture(px, w, h);
    return 0;
}

void tty_hangup(TtyP t)
{
    std::vector<int> who;
    {
        std::lock_guard<std::recursive_mutex> lo(t->outmx);
        t->out = nullptr, t->picture = nullptr;
    }
    {
        std::lock_guard<std::mutex> lk(g_mx);
        t->gone = true;
        for (auto &kv : g_procs) if (kv.second->ctty == t && kv.second != self()) who.push_back(kv.first);
        g_cv.notify_all();
    }
    for (int p : who) { kill(p, sig::HUP); kill(p, sig::CONT); }
}

Termios tty_getattr()
{
    TtyP t = ctty();
    std::lock_guard<std::mutex> lk(g_mx);
    return t->tio;
}
void tty_setattr(const Termios &n)
{
    TtyP t = ctty();
    std::lock_guard<std::mutex> lk(g_mx);
    if (t->tio.icanon && !n.icanon) { t->ready += t->line; t->line.clear(); }
    t->tio = n;
}
void tty_winsize(int *r, int *c)
{
    TtyP t = ctty();
    *r = t->rows;
    *c = t->cols;
}
void tty_set_winsize(int r, int c, TtyP t)
{
    if (!t) t = ctty();
    bool ch = r != t->rows || c != t->cols;
    t->rows = r, t->cols = c;
    if (ch) signal_group(t->fg, sig::WINCH);
}
int tty_fg() { return ctty()->fg; }
void tty_set_fg(int pgid)
{
    TtyP t = ctty();
    std::lock_guard<std::mutex> lk(g_mx);
    t->fg = pgid;
}

// ---------------------------------------------------------------- fd helpers
FileP get(int fd)
{
    if (fd < 0 || fd >= 16) return nullptr;
    return self()->fd[fd];
}
void set(int fd, FileP f)
{
    if (fd < 0 || fd >= 16) return;
    if (fd == 1 || fd == 2) flush(fd);
    FileP old;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        old.swap(self()->fd[fd]);
        self()->fd[fd] = f;
    }
}
int close(int fd)
{
    if (fd < 0 || fd >= 16 || !self()->fd[fd]) return -EBADF;
    set(fd, nullptr);
    return 0;
}
int dup2(int from, int to)
{
    FileP f = get(from);
    if (!f) return -EBADF;
    set(to, f);
    return to;
}
bool isatty(int fd)
{
    FileP f = get(fd);
    return f && f->isatty();
}

static long raw_write(int fd, const void *buf, size_t n)
{
    FileP f = get(fd);
    if (!f) return -EBADF;
    size_t done = 0;
    while (done < n) {
        long k = f->write((const char *)buf + done, n - done);
        if (k <= 0) return done ? (long)done : (k ? k : -EIO);
        done += k;
    }
    return (long)done;
}

void flush(int fd)
{
    Proc *p = self();
    for (int i = 1; i <= 2; i++) {
        if (fd != -1 && fd != i) continue;
        if (p->obuf[i].empty()) continue;
        std::string s;
        s.swap(p->obuf[i]);
        raw_write(i, s.data(), s.size());
    }
}

long write(int fd, const void *buf, size_t n)
{
    if (fd == 1 || fd == 2) {
        flush(fd == 1 ? 2 : 1);
        flush(fd);
    }
    return raw_write(fd, buf, n);
}

long read(int fd, void *buf, size_t n)
{
    FileP f = get(fd);
    if (!f) return -EBADF;
    if (f->isatty()) flush(-1);
    long k = f->read(buf, n);
    if (k == -EINTR) check();
    return k;
}

int outn(const char *s, size_t n)
{
    Proc *p = self();
    std::string &b = p->obuf[1];
    if (!p->obuf[2].empty()) flush(2);
    b.append(s, n);
    FileP f = p->fd[1];
    bool tty = f && f->isatty();
    if (b.size() >= 1024 || (tty && memchr(s, '\n', n))) {
        std::string t;
        t.swap(b);
        if (raw_write(1, t.data(), t.size()) < 0) return -1;
    }
    return (int)n;
}
int out(const char *s) { return outn(s, strlen(s)); }
int out(const std::string &s) { return outn(s.data(), s.size()); }
int outc(char c) { return outn(&c, 1); }

std::string vformat(const char *fmt, va_list ap)
{
    char tmp[256];
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    if (n < (int)sizeof tmp) { va_end(ap2); return std::string(tmp, n < 0 ? 0 : n); }
    std::string s(n + 1, 0);
    vsnprintf(&s[0], n + 1, fmt, ap2);
    va_end(ap2);
    s.resize(n);
    return s;
}
std::string format(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    std::string s = vformat(fmt, ap);
    va_end(ap);
    return s;
}
int printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    std::string s = vformat(fmt, ap);
    va_end(ap);
    return outn(s.data(), s.size());
}
int eprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    std::string s = vformat(fmt, ap);
    va_end(ap);
    flush(1);
    raw_write(2, s.data(), s.size());
    return (int)s.size();
}

Reader::Reader(int fd) : f(get(fd)) {}
int Reader::getc()
{
    if (pos >= len) {
        if (eof || !f) return -1;
        if (f->isatty()) flush(-1);
        long k = f->read(buf, sizeof buf);
        if (k <= 0) { eof = true; if (k == -EINTR) check(); return -1; }
        pos = 0, len = (int)k;
    }
    return (unsigned char)buf[pos++];
}
bool Reader::getline_nl(std::string &line, bool *had_nl)
{
    line.clear();
    *had_nl = false;
    for (;;) {
        if (pos >= len) {
            if (getc() < 0) return !line.empty();
            pos--;
        }
        char *s = buf + pos;
        char *nl = (char *)memchr(s, '\n', len - pos);
        if (nl) {
            line.append(s, nl - s);
            pos += (int)(nl - s) + 1;
            *had_nl = true;
            return true;
        }
        line.append(s, len - pos);
        pos = len;
    }
}
bool Reader::getline(std::string &line)
{
    bool nl;
    return getline_nl(line, &nl);
}
long Reader::read(void *b, size_t n)
{
    if (pos < len) {
        size_t k = (size_t)(len - pos) < n ? (size_t)(len - pos) : n;
        memcpy(b, buf + pos, k);
        pos += (int)k;
        return (long)k;
    }
    if (eof || !f) return 0;
    if (f->isatty()) flush(-1);
    long k = f->read(b, n);
    if (k <= 0) eof = true;
    return k < 0 ? k : k;
}

std::string read_all(int fd, size_t limit)
{
    std::string s;
    char b[512];
    for (;;) {
        long k = read(fd, b, sizeof b);
        if (k <= 0) break;
        s.append(b, k);
        if (s.size() >= limit) break;
    }
    return s;
}

// ---------------------------------------------------------------- commands
static Cmd *g_cmds = nullptr;
CmdReg::CmdReg(Cmd *c)
{
    // keep the list sorted by name (static constructors run in any order)
    Cmd **pp = &g_cmds;
    while (*pp && strcmp((*pp)->name, c->name) < 0) pp = &(*pp)->next;
    c->next = *pp;
    *pp = c;
}
const Cmd *find_cmd(const char *name)
{
    for (Cmd *c = g_cmds; c; c = c->next)
        if (!strcmp(c->name, name)) return c;
    return nullptr;
}
const Cmd *first_cmd() { return g_cmds; }

int Getopt::next()
{
    arg = nullptr;
    for (;;) {
        if (sub) {
            const char *a = argv[ind];
            char c = a[sub];
            const char *s = strchr(spec, c);
            if (!s || c == ':') {
                if (!quiet) eprintf("%s: invalid option -- '%c'\n", argv[0], c);
                if (!a[++sub]) { sub = 0; ind++; }
                opt = c;
                return '?';
            }
            if (s[1] == ':') {
                if (a[sub + 1]) arg = a + sub + 1;
                else if (ind + 1 < argc) arg = argv[++ind];
                else {
                    if (!quiet) eprintf("%s: option requires an argument -- '%c'\n", argv[0], c);
                    sub = 0;
                    ind++;
                    opt = c;
                    return '?';
                }
                sub = 0;
                ind++;
                return opt = c;
            }
            if (!a[++sub]) { sub = 0; ind++; }
            return opt = c;
        }
        if (ind >= argc) return -1;
        const char *a = argv[ind];
        if (a[0] != '-' || !a[1]) {
            // GNU-style permutation: move this operand to the end and keep looking for options
            int j = ind + 1;
            while (j < argc && (argv[j][0] != '-' || !argv[j][1])) j++;
            if (j >= argc) return -1;
            if (!strcmp(argv[j], "--")) {
                // operands up to "--", then everything after it: drop the "--"
                char *dd = argv[j];
                for (int k = j; k > ind; k--) argv[k] = argv[k - 1];
                argv[ind] = dd;
                continue;
            }
            // rotate argv[ind..j] so argv[j] comes first
            char *o = argv[j];
            for (int k = j; k > ind; k--) argv[k] = argv[k - 1];
            argv[ind] = o;
            continue;
        }
        if (!strcmp(a, "--")) { ind++; return -1; }
        if (a[1] == '-') {
            const char *name = a + 2;
            const char *eq = strchr(name, '=');
            size_t nl = eq ? (size_t)(eq - name) : strlen(name);
            longname.assign(name, nl);
            ind++;
            // longs: "all=a,lines:=n,color:=#300"
            const char *l = longs;
            const char *hit = nullptr;
            bool takes = false;
            int code = 0, nhits = 0;
            while (l && *l) {
                const char *e = strchr(l, ',');
                size_t len = e ? (size_t)(e - l) : strlen(l);
                const char *q = (const char *)memchr(l, '=', len);
                if (q) {
                    size_t namelen = q - l;
                    bool tk = namelen && l[namelen - 1] == ':';
                    if (tk) namelen--;
                    if (namelen >= nl && !strncmp(l, name, nl)) {
                        int cd = q[1] == '#' ? atoi(q + 2) : q[1];
                        if (namelen == nl) { hit = l; takes = tk; code = cd; nhits = 1; break; }
                        hit = l, takes = tk, code = cd, nhits++;
                    }
                }
                if (!e) break;
                l = e + 1;
            }
            if (!hit || nhits > 1) {
                if (!quiet) eprintf("%s: %s option '--%s'\n", argv[0], nhits > 1 ? "ambiguous" : "unrecognized", longname.c_str());
                return opt = '?';
            }
            if (takes) {
                if (eq) arg = eq + 1;
                else if (ind < argc) arg = argv[ind++];
                else {
                    if (!quiet) eprintf("%s: option '--%s' requires an argument\n", argv[0], longname.c_str());
                    return opt = '?';
                }
            } else if (eq) {
                if (!quiet) eprintf("%s: option '--%s' doesn't allow an argument\n", argv[0], longname.c_str());
                return opt = '?';
            }
            return opt = code;
        }
        sub = 1;
    }
}

int usage(const char *cmd, const char *text)
{
    eprintf("Usage: %s %s\n", cmd, text);
    return 2;
}

int errmsg(const char *cmd, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    std::string s = vformat(fmt, ap);
    va_end(ap);
    eprintf("%s: %s\n", cmd, s.c_str());
    return 1;
}

std::string human(uint64_t b)
{
    const char *u = "BKMGTPE";
    if (b < 1024) return std::to_string(b);
    double v = (double)b;
    int i = 0;
    while (v >= 1024 && i < 6) { v /= 1024; i++; }
    char t[32];
    if (v < 10) snprintf(t, sizeof t, "%.1f%c", (double)((uint64_t)(v * 10 + 0.999) / 10.0), u[i]);
    else snprintf(t, sizeof t, "%.0f%c", v + 0.499, u[i]);
    return t;
}

const char *errstr(int e)
{
    if (e < 0) e = -e;
    switch (e) {
        case ENOENT: return "No such file or directory";
        case EACCES: return "Permission denied";
        case EEXIST: return "File exists";
        case ENOTDIR: return "Not a directory";
        case EISDIR: return "Is a directory";
        case ENOTEMPTY: return "Directory not empty";
        case EPERM: return "Operation not permitted";
        case ENOSPC: return "No space left on device";
        case EROFS: return "Read-only file system";
        case EINVAL: return "Invalid argument";
        case EBADF: return "Bad file descriptor";
        case EPIPE: return "Broken pipe";
        case EINTR: return "Interrupted system call";
        case ENOMEM: return "Cannot allocate memory";
        case ELOOP: return "Too many levels of symbolic links";
        case ENAMETOOLONG: return "File name too long";
        case EXDEV: return "Invalid cross-device link";
        case EBUSY: return "Device or resource busy";
        case ESRCH: return "No such process";
        case ECHILD: return "No child processes";
        case ENOSYS: return "Function not implemented";
        case ENOTSUP: return "Operation not supported";
        case ETIMEDOUT: return "Connection timed out";
        case ECONNREFUSED: return "Connection refused";
        case EHOSTUNREACH: return "No route to host";
        case ENETUNREACH: return "Network is unreachable";
        case ECONNRESET: return "Connection reset by peer";
        case EAGAIN: return "Resource temporarily unavailable";
        case EIO: return "Input/output error";
        case ENODEV: return "No such device";
        case EFBIG: return "File too large";
        case ESPIPE: return "Illegal seek";
        case EADDRINUSE: return "Address already in use";
        case ENOEXEC: return "Exec format error";
        case E2BIG: return "Argument list too long";
        default: return strerror(e);
    }
}

// ---------------------------------------------------------------- dmesg
static std::mutex g_dmx;
static std::string g_dmesg;
void dmesg_log(const char *line)
{
    char ts[24];
    uint64_t us = micros();
    snprintf(ts, sizeof ts, "[%5u.%06u] ", (unsigned)(us / 1000000), (unsigned)(us % 1000000));
    std::lock_guard<std::mutex> lk(g_dmx);
    g_dmesg += ts;
    g_dmesg += line;
    if (g_dmesg.empty() || g_dmesg.back() != '\n') g_dmesg += '\n';
    if (g_dmesg.size() > 12000) {
        size_t cut = g_dmesg.find('\n', g_dmesg.size() - 9000);
        g_dmesg.erase(0, cut == std::string::npos ? 0 : cut + 1);
    }
}
std::string dmesg_text()
{
    std::lock_guard<std::mutex> lk(g_dmx);
    return g_dmesg;
}

}  // namespace os
