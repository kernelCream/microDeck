#include "procfs.h"
#include "vfs.h"
#include "port.h"
#include "users.h"
#include <mutex>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <map>

namespace disp { std::string about(); }   // the panel's (cyd/main/panel.cpp)
namespace procfs {

static std::vector<std::pair<std::string, Provider>> g_prov;
void add_provider(const std::string &prefix, Provider p) { g_prov.push_back({prefix, p}); }

static bool under(const std::string &p, const char *pre)
{
    size_t n = strlen(pre);
    return p.compare(0, n, pre) == 0 && (p.size() == n || p[n] == '/');
}

bool is_virtual(const std::string &p)
{
    return under(p, "/proc") || under(p, "/sys") || under(p, "/dev") || under(p, "/usr/bin") || p == "/usr/sbin" || p == "/bin" ||
           p == "/sbin" || p == "/etc/resolv.conf" || p == "/etc/mtab";
}

void inject(const std::string &dir, std::vector<std::string> &names)
{
    if (dir == "/") {
        for (const char *n : {"bin", "sbin", "dev", "proc", "sys"}) names.push_back(n);
    } else if (dir == "/usr") {
        names.push_back("bin");
        names.push_back("sbin");
    } else if (dir == "/etc") {
        names.push_back("resolv.conf");
        names.push_back("mtab");
    }
}

// ---------------------------------------------------------------- text generators
static std::string g_host;
static std::mutex g_hmx;

std::string hostname()
{
    std::lock_guard<std::mutex> lk(g_hmx);
    if (g_host.empty()) {
        std::string d;
        {
            users::AsRoot r;
            vfs::read_file("/etc/hostname", &d);
        }
        while (!d.empty() && (d.back() == '\n' || d.back() == ' ' || d.back() == '\r')) d.pop_back();
        g_host = d.empty() ? "microdeck" : d;
    }
    return g_host;
}

int set_hostname(const std::string &h)
{
    if (h.empty() || h.size() > 64) return -EINVAL;
    for (char c : h)
        if (!(isalnum((unsigned char)c) || c == '-' || c == '.')) return -EINVAL;
    std::lock_guard<std::mutex> lk(g_hmx);
    g_host = h;
    return 0;
}

std::string cpuinfo()
{
    port::ChipInfo c = port::chip();
    std::string s;
    for (int i = 0; i < c.cores; i++) {
        s += os::format("processor\t: %d\nvendor_id\t: Espressif Systems\nmodel name\t: %s rev v%d.%d (Xtensa LX%s)\n"
                        "cpu MHz\t\t: %d.000\ncore id\t\t: %d\ncpu cores\t: %d\nflags\t\t: %s\nbogomips\t: %d.00\n\n",
                        i, c.model.c_str(), c.revision / 100, c.revision % 100, c.model.find("S3") != std::string::npos ? "7" : "6",
                        c.mhz, i, c.cores, c.features.c_str(), c.mhz * 2);
    }
    s += os::format("Hardware\t: %s\nSerial\t\t: %02x%02x%02x%02x%02x%02x\n", port::board().c_str(), c.mac[0], c.mac[1], c.mac[2],
                    c.mac[3], c.mac[4], c.mac[5]);
    return s;
}

std::string meminfo()
{
    port::MemInfo m = port::mem();
    return os::format("MemTotal:       %8u kB\nMemFree:        %8u kB\nMemAvailable:   %8u kB\nBuffers:               0 kB\n"
                      "Cached:                0 kB\nSwapTotal:             0 kB\nSwapFree:              0 kB\n"
                      "HeapLowWater:   %8u kB\nHeapLargest:    %8u kB\n",
                      (unsigned)(m.total / 1024), (unsigned)(m.free / 1024), (unsigned)(m.free / 1024), (unsigned)(m.min_free / 1024),
                      (unsigned)(m.largest / 1024));
}

static uint64_t idle_us()
{
    uint64_t total = 0, idle = 0;
    for (auto &t : port::tasks(&total))
        if (!t.name.compare(0, 4, "IDLE")) idle += t.run_us;
    return idle;
}

std::string uptime_text()
{
    uint64_t us = os::micros();
    uint64_t id = idle_us();
    return os::format("%u.%02u %u.%02u\n", (unsigned)(us / 1000000), (unsigned)(us / 10000 % 100), (unsigned)(id / 1000000),
                      (unsigned)(id / 10000 % 100));
}

static double g_load[3];
static std::mutex g_lmx;
void loadavg_tick()
{
    int n = 0;
    os::proc_lock();
    for (int pid : os::pids()) {
        os::Proc *p = os::find(pid);
        if (p && p->state == os::St::RUN && pid != 1) n++;
    }
    os::proc_unlock();
    static const double e[3] = {exp(-5.0 / 60), exp(-5.0 / 300), exp(-5.0 / 900)};
    std::lock_guard<std::mutex> lk(g_lmx);
    for (int i = 0; i < 3; i++) g_load[i] = g_load[i] * e[i] + n * (1 - e[i]);
}
void loadavg(double out[3])
{
    std::lock_guard<std::mutex> lk(g_lmx);
    for (int i = 0; i < 3; i++) out[i] = g_load[i];
}

static std::string mounts_text()
{
    std::string s;
    for (auto &m : vfs::mounts()) s += m.dev + " " + m.dir + " " + m.type + " " + m.opts + " 0 0\n";
    return s;
}

static std::string uuid()
{
    uint8_t b[16];
    port::random_bytes(b, 16);
    b[6] = (b[6] & 0x0f) | 0x40;
    b[8] = (b[8] & 0x3f) | 0x80;
    return os::format("%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x\n", b[0], b[1], b[2], b[3], b[4], b[5], b[6],
                      b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

static std::string g_boot_id;

// ---------------------------------------------------------------- devices
struct NullDev : os::File {
    long read(void *, size_t) override { return 0; }
    long write(const void *, size_t n) override { return (long)n; }
};
struct ZeroDev : os::File {
    bool full = false;
    long read(void *b, size_t n) override
    {
        if (os::fatal_pending()) return -EINTR;
        memset(b, 0, n);
        return (long)n;
    }
    long write(const void *, size_t n) override { return full ? -ENOSPC : (long)n; }
};
struct RandDev : os::File {
    long read(void *b, size_t n) override
    {
        if (os::fatal_pending()) return -EINTR;
        port::random_bytes(b, n);
        return (long)n;
    }
    long write(const void *, size_t n) override { return (long)n; }
};

// /usr/bin/tandem: the real firmware image, read straight from flash.
struct ImageFile : os::File {
    size_t pos = 0;
    long read(void *b, size_t n) override
    {
        size_t sz = port::image_size();
        if (pos >= sz) return 0;
        if (n > sz - pos) n = sz - pos;
        long k = port::image_read(pos, b, n);
        if (k > 0) pos += k;
        return k;
    }
    long seek(long off, int wh) override
    {
        long np = wh == 0 ? off : wh == 1 ? (long)pos + off : (long)port::image_size() + off;
        if (np < 0) return -EINVAL;
        pos = np;
        return np;
    }
};

static std::string fd_target(os::Proc *p, int i)
{
    os::FileP f = p->fd[i];
    if (!f) return "";
    if (f->isatty()) return f->path.empty() ? os::tty_name() : f->path;
    return f->path.empty() ? "anon_inode:[file]" : f->path;
}

// ---------------------------------------------------------------- lookup
static Node dir(std::vector<std::string> kids, unsigned perm = 0555)
{
    Node n;
    n.kind = DIR;
    n.perm = perm;
    n.children = std::move(kids);
    return n;
}
static Node file(std::function<std::string()> rd, unsigned perm = 0444)
{
    Node n;
    n.kind = FILE;
    n.perm = perm;
    n.read = std::move(rd);
    return n;
}
static Node lnk(const std::string &t)
{
    Node n;
    n.kind = LINK;
    n.link = t;
    return n;
}
static Node chr(std::function<os::FileP(int)> op, unsigned perm = 0666)
{
    Node n;
    n.kind = CHR;
    n.perm = perm;
    n.open = std::move(op);
    return n;
}

static bool proc_pid(int pid, const std::string &rest, Node *n)
{
    os::proc_lock();
    os::Proc *p = os::find(pid);
    if (!p) { os::proc_unlock(); return false; }
    // snapshot what we need under the lock
    int uid = p->uid, gid = p->gid, ppid = p->ppid, pgid = p->pgid, euid = p->euid, egid = p->egid;
    char st = (char)p->state;
    std::string comm = p->comm, cmdline = p->cmdline, cwd = p->cwd;
    std::vector<std::string> env = p->env;
    std::vector<int> groups = p->groups;
    std::vector<std::pair<int, std::string>> fds;
    for (int i = 0; i < 16; i++)
        if (p->fd[i]) fds.push_back({i, fd_target(p, i)});
    size_t stack = p->stack;
    uint32_t start = p->start_ms;
    uint32_t sigpend = p->sigpend, sigign = p->sigignore, sigcat = p->sigcatch;
    os::proc_unlock();

    if (rest.empty()) {
        *n = dir({"cmdline", "comm", "cwd", "environ", "exe", "fd", "stat", "status"});
    } else if (rest == "status") {
        const char *names[] = {"R (running)", "S (sleeping)", "T (stopped)", "Z (zombie)"};
        const char *sn = st == 'R' ? names[0] : st == 'S' ? names[1] : st == 'T' ? names[2] : names[3];
        std::string gl;
        for (int g : groups) gl += std::to_string(g) + " ";
        std::string text = os::format("Name:\t%s\nState:\t%s\nTgid:\t%d\nPid:\t%d\nPPid:\t%d\nUid:\t%d\t%d\t%d\t%d\nGid:\t%d\t%d\t%d\t%d\n"
                                      "Groups:\t%s\nVmStk:\t%8u kB\nSigPnd:\t%016x\nSigIgn:\t%016x\nSigCgt:\t%016x\nThreads:\t1\n",
                                      comm.c_str(), sn, pid, pid, ppid, uid, euid, euid, euid, gid, egid, egid, egid, gl.c_str(),
                                      (unsigned)(stack / 1024), (unsigned)sigpend, (unsigned)sigign, (unsigned)sigcat);
        *n = file([text] { return text; });
    } else if (rest == "stat") {
        std::string text = os::format("%d (%s) %c %d %d %d 0 -1 0 0 0 0 0 0 0 0 0 20 0 1 0 %u 0 0\n", pid, comm.c_str(), st, ppid, pgid, pgid,
                                      (unsigned)(start / 10));
        *n = file([text] { return text; });
    } else if (rest == "cmdline") {
        std::string c = cmdline;
        for (auto &ch : c)
            if (ch == ' ') ch = 0;
        c += '\0';
        *n = file([c] { return c; });
    } else if (rest == "comm") {
        *n = file([comm] { return comm + "\n"; });
    } else if (rest == "environ") {
        std::string e;
        for (auto &x : env) { e += x; e += '\0'; }
        *n = file([e] { return e; }, 0400);
    } else if (rest == "cwd") {
        *n = lnk(cwd);
    } else if (rest == "exe") {
        *n = lnk("/usr/bin/tandem");
    } else if (rest == "fd") {
        std::vector<std::string> k;
        for (auto &f : fds) k.push_back(std::to_string(f.first));
        *n = dir(k, 0500);
    } else if (!rest.compare(0, 3, "fd/")) {
        int fd = atoi(rest.c_str() + 3);
        for (auto &f : fds)
            if (f.first == fd) {
                *n = lnk(f.second);
                n->uid = uid, n->gid = gid;
                return true;
            }
        return false;
    } else return false;
    n->uid = uid;
    n->gid = gid;
    return true;
}

static bool proc_node(const std::string &p, Node *n)
{
    if (p == "/proc") {
        std::vector<std::string> k = {"cmdline", "cpuinfo", "filesystems", "loadavg", "meminfo", "mounts", "mtd", "net", "panel", "partitions",
                                      "self", "stat", "swaps", "sys", "uptime", "version"};
        os::proc_lock();
        for (int pid : os::pids()) k.push_back(std::to_string(pid));
        os::proc_unlock();
        *n = dir(k);
        return true;
    }
    std::string r = p.substr(6);
    if (r == "self") { *n = lnk(std::to_string(os::self()->pid)); return true; }
    if (r == "cpuinfo") { *n = file(cpuinfo); return true; }
    if (r == "meminfo") { *n = file(meminfo); return true; }
    if (r == "panel") { *n = file([] { return disp::about() + "\n"; }); return true; }
    if (r == "uptime") { *n = file(uptime_text); return true; }
    if (r == "version") {
        *n = file([] { return os::format("tandem version %s (xtensa-esp-elf-gcc %s) %s\n", os::KERNEL_RELEASE, __VERSION__, os::KERNEL_VERSION); });
        return true;
    }
    if (r == "cmdline") { *n = file([] { return "console=" + os::console_tty()->name + " root=/dev/mtdblock4 rootfstype=littlefs\n"; }); return true; }
    if (r == "loadavg") {
        *n = file([] {
            double l[3];
            loadavg(l);
            int run = 0, tot = 0, last = 0;
            os::proc_lock();
            for (int pid : os::pids()) {
                os::Proc *q = os::find(pid);
                tot++;
                if (q && q->state == os::St::RUN) run++;
                if (pid > last) last = pid;
            }
            os::proc_unlock();
            return os::format("%.2f %.2f %.2f %d/%d %d\n", l[0], l[1], l[2], run, tot, last);
        });
        return true;
    }
    if (r == "mounts") { *n = file(mounts_text); return true; }
    if (r == "filesystems") { *n = file([] { return std::string("nodev\tsysfs\nnodev\tproc\nnodev\tdevtmpfs\n\tlittlefs\n\tvfat\n"); }); return true; }
    if (r == "swaps") { *n = file([] { return std::string("Filename\t\t\t\tType\t\tSize\t\tUsed\t\tPriority\n"); }); return true; }
    if (r == "stat") {
        *n = file([] {
            uint64_t total = 0;
            auto ts = port::tasks(&total);
            uint64_t idle = 0;
            for (auto &t : ts)
                if (!t.name.compare(0, 4, "IDLE")) idle += t.run_us;
            uint64_t busy = total > idle ? total - idle : 0;
            return os::format("cpu  %llu 0 0 %llu 0 0 0 0 0 0\nprocesses %d\nprocs_running 1\n", (unsigned long long)(busy / 10000),
                              (unsigned long long)(idle / 10000), (int)os::pids().size());
        });
        return true;
    }
    if (r == "mtd" || r == "partitions") {
        bool mtd = r == "mtd";
        *n = file([mtd] {
            std::string s = mtd ? "dev:    size   erasesize  name\n" : "major minor  #blocks  name\n\n";
            int i = 0;
            for (auto &pt : port::partitions()) {
                if (mtd) s += os::format("mtd%d: %08x 00001000 \"%s\"\n", i, (unsigned)pt.size, pt.name.c_str());
                else s += os::format(" 31 %8d %8u mtdblock%d\n", i, (unsigned)(pt.size / 1024), i);
                i++;
            }
            if (!mtd && port::sd_dir()) {
                port::FsInfo fi;
                port::fs_info(port::sd_dir(), &fi);
                s += os::format(" 179        0 %8llu mmcblk0\n 179        1 %8llu mmcblk0p1\n", (unsigned long long)(fi.total / 1024),
                                (unsigned long long)(fi.total / 1024));
            }
            return s;
        });
        return true;
    }
    if (r == "sys") { *n = dir({"kernel"}); return true; }
    if (r == "sys/kernel") { *n = dir({"hostname", "osrelease", "ostype", "random", "version"}); return true; }
    if (r == "sys/kernel/hostname") {
        *n = file([] { return hostname() + "\n"; }, 0644);
        n->write = [](const std::string &d) {
            if (os::self()->euid != 0) return -EACCES;
            std::string h = d;
            while (!h.empty() && (h.back() == '\n' || h.back() == ' ')) h.pop_back();
            return set_hostname(h);
        };
        return true;
    }
    if (r == "sys/kernel/osrelease") { *n = file([] { return std::string(os::KERNEL_RELEASE) + "\n"; }); return true; }
    if (r == "sys/kernel/ostype") { *n = file([] { return std::string("Tandem\n"); }); return true; }
    if (r == "sys/kernel/version") { *n = file([] { return std::string(os::KERNEL_VERSION) + "\n"; }); return true; }
    if (r == "sys/kernel/random") { *n = dir({"boot_id", "entropy_avail", "uuid"}); return true; }
    if (r == "sys/kernel/random/uuid") { *n = file(uuid); return true; }
    if (r == "sys/kernel/random/boot_id") {
        *n = file([] {
            if (g_boot_id.empty()) g_boot_id = uuid();
            return g_boot_id;
        });
        return true;
    }
    if (r == "sys/kernel/random/entropy_avail") { *n = file([] { return std::string("256\n"); }); return true; }
    // /proc/<pid>/...
    size_t sl = r.find('/');
    std::string first = r.substr(0, sl);
    if (!first.empty() && first.find_first_not_of("0123456789") == std::string::npos)
        return proc_pid(atoi(first.c_str()), sl == std::string::npos ? "" : r.substr(sl + 1), n);
    return false;
}

static bool sys_node(const std::string &p, Node *n)
{
    if (p == "/sys") { *n = dir({"class", "kernel"}); return true; }
    std::string r = p.substr(5);
    if (r == "kernel") { *n = dir({"hostname"}); return true; }
    if (r == "kernel/hostname") { *n = file([] { return hostname() + "\n"; }); return true; }
    if (r == "class") { *n = dir({"backlight", "net", "power_supply", "thermal"}); return true; }
    if (r == "class/backlight") { *n = dir({"lcd"}); return true; }
    if (r == "class/backlight/lcd") { *n = dir({"actual_brightness", "brightness", "max_brightness"}, 0755); return true; }
    if (r == "class/backlight/lcd/max_brightness") { *n = file([] { return std::string("100\n"); }); return true; }
    if (r == "class/backlight/lcd/brightness" || r == "class/backlight/lcd/actual_brightness") {
        *n = file([] { return std::to_string(port::backlight()) + "\n"; }, r.back() == 's' && r.find("actual") == std::string::npos ? 0644 : 0444);
        if (r.find("actual") == std::string::npos)
            n->write = [](const std::string &d) {
                if (os::self()->euid != 0) return -EACCES;
                char *e;
                long v = strtol(d.c_str(), &e, 10);
                if (e == d.c_str() || v < 0 || v > 100) return -EINVAL;
                port::set_backlight((int)v);
                return 0;
            };
        return true;
    }
    if (r == "class/thermal") { *n = dir({"thermal_zone0"}); return true; }
    if (r == "class/thermal/thermal_zone0") { *n = dir({"temp", "type"}, 0755); return true; }
    if (r == "class/thermal/thermal_zone0/type") { *n = file([] { return std::string("cpu-thermal\n"); }); return true; }
    if (r == "class/thermal/thermal_zone0/temp") {
        *n = file([] {
            float t = port::temperature_c();
            return isnan(t) ? std::string("") : std::to_string((int)(t * 1000)) + "\n";
        });
        return true;
    }
    if (r == "class/power_supply") { *n = dir({"BAT0"}); return true; }
    if (r == "class/power_supply/BAT0") { *n = dir({"capacity", "present", "status", "type", "voltage_now"}, 0755); return true; }
    if (r == "class/power_supply/BAT0/type") { *n = file([] { return std::string("Battery\n"); }); return true; }
    if (r == "class/power_supply/BAT0/present") { *n = file([] { return std::string(port::battery_pct() >= 0 ? "1\n" : "0\n"); }); return true; }
    if (r == "class/power_supply/BAT0/capacity") {
        *n = file([] { int b = port::battery_pct(); return b < 0 ? std::string("") : std::to_string(b) + "\n"; });
        return true;
    }
    if (r == "class/power_supply/BAT0/voltage_now") {
        *n = file([] { return std::to_string((long)(port::battery_volts() * 1000000)) + "\n"; });
        return true;
    }
    if (r == "class/power_supply/BAT0/status") {
        *n = file([] {
            float v = port::battery_volts();
            return std::string(v > 4.15f ? "Full\n" : v > 0 ? "Discharging\n" : "Unknown\n");
        });
        return true;
    }
    return false;
}

static bool dev_node(const std::string &p, Node *n)
{
    if (p == "/dev") {
        std::vector<std::string> k = {"console", "fd", "full", "null", "random", "stderr", "pts", "stdin", "stdout", "tty", os::console_tty()->name, "urandom", "zero"};
        for (auto &pr : g_prov)
            if (pr.first == "/dev") {
                Node t;
                if (pr.second("", &t)) k.insert(k.end(), t.children.begin(), t.children.end());
            }
        *n = dir(k, 0755);
        return true;
    }
    std::string r = p.substr(5);
    if (r == "null") { *n = chr([](int) { return std::make_shared<NullDev>(); }); return true; }
    if (r == "zero") { *n = chr([](int) { return std::make_shared<ZeroDev>(); }); return true; }
    if (r == "full") { *n = chr([](int) { auto z = std::make_shared<ZeroDev>(); z->full = true; return z; }); return true; }
    if (r == "random" || r == "urandom") { *n = chr([](int) { return std::make_shared<RandDev>(); }); return true; }
    if (r == "tty" || r == os::console_tty()->name || r == "console") {
        *n = chr([](int) { return os::tty(); }, r == "console" ? 0600 : 0620);
        if (r != "tty") n->gid = 5, n->uid = 1000;
        return true;
    }
    if (r == "pts") {
        std::vector<std::string> k;
        os::proc_lock();
        for (int pid : os::pids()) {
            os::Proc *q = os::find(pid);
            if (!q || !q->ctty || q->ctty->name.compare(0, 4, "pts/")) continue;
            std::string nm = q->ctty->name.substr(4);
            if (std::find(k.begin(), k.end(), nm) == k.end()) k.push_back(nm);
        }
        os::proc_unlock();
        *n = dir(k, 0755);
        return true;
    }
    if (!r.compare(0, 4, "pts/")) {
        os::TtyP t;
        os::proc_lock();
        for (int pid : os::pids()) { os::Proc *q = os::find(pid); if (q && q->ctty && q->ctty->name == r) t = q->ctty; }
        os::proc_unlock();
        if (!t) return false;
        *n = chr([t](int) { return os::tty_file(t); }, 0620);
        n->gid = 5, n->uid = 1000;
        return true;
    }
    if (r == "stdin") { *n = lnk("/proc/self/fd/0"); return true; }
    if (r == "stdout") { *n = lnk("/proc/self/fd/1"); return true; }
    if (r == "stderr") { *n = lnk("/proc/self/fd/2"); return true; }
    if (r == "fd") { *n = lnk("/proc/self/fd"); return true; }
    return false;
}

static bool bin_node(const std::string &p, Node *n)
{
    if (p == "/bin" || p == "/sbin") { *n = lnk("usr/bin"); return true; }
    if (p == "/usr/sbin") { *n = lnk("bin"); return true; }
    if (p == "/usr/bin") {
        std::vector<std::string> k = {"tandem"};
        for (const os::Cmd *c = os::first_cmd(); c; c = c->next) k.push_back(c->name);
        *n = dir(k, 0755);
        return true;
    }
    std::string name = p.substr(9);
    if (name == "tandem") {
        n->kind = FILE;
        n->perm = 0755;
        n->size = port::image_size();
        n->open = [](int fl) -> os::FileP {
            if (fl & os::WR) return nullptr;
            auto f = std::make_shared<ImageFile>();
            f->path = "/usr/bin/tandem";
            return f;
        };
        return true;
    }
    const os::Cmd *c = os::find_cmd(name.c_str());
    if (!c) return false;
    *n = lnk("tandem");
    return true;
}

bool lookup(const std::string &p, Node *n)
{
    *n = Node();
    // registered providers first (network, audio): longest prefix wins
    const Provider *best = nullptr;
    size_t bl = 0;
    for (auto &pr : g_prov)
        if (under(p, pr.first.c_str()) && pr.first.size() >= bl && !(pr.first == "/dev" && p == "/dev")) {
            best = &pr.second;
            bl = pr.first.size();
        }
    if (best && (*best)(p.size() > bl ? p.substr(bl + 1) : "", n)) return true;
    if (under(p, "/proc")) return proc_node(p, n);
    if (under(p, "/sys")) return sys_node(p, n);
    if (under(p, "/dev")) return dev_node(p, n);
    if (p == "/etc/mtab") { *n = lnk("../proc/mounts"); return true; }
    return bin_node(p, n);
}

}  // namespace procfs
