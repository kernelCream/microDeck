// System tools: ps top htop pgrep pkill killall pidof free dmesg lscpu sensors acpi reboot poweroff
// shutdown i2cdetect beep setfont logger; accounts: su sudo passwd login useradd userdel usermod
// groupadd groupdel adduser deluser gpasswd chpasswd chsh lastb.
#include "common.h"
#include "../shell/shell.h"
#include "../port.h"
#include "../core1.h"
#include "../procfs.h"
#include "../init.h"
#include "../hash.h"
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include <algorithm>
#include <map>
#include <mutex>

using namespace cmd;

// ---------------------------------------------------------------- process snapshots
namespace {
struct PInfo {
    int pid, ppid, pgid, sid, uid, euid;
    char st;
    std::string comm, cmd;
    uint32_t start_ms;
    size_t stack;
    uint64_t cpu_us;
    uint32_t stack_free;
    bool kthread = false;
    std::string tty = "?";
    bool fg = false;
};

std::vector<PInfo> snapshot(bool kernel)
{
    std::vector<PInfo> v;
    os::proc_lock();
    for (int pid : os::pids()) {
        os::Proc *p = os::find(pid);
        if (!p) continue;
        PInfo i;
        i.pid = p->pid, i.ppid = p->ppid, i.pgid = p->pgid, i.sid = p->sid, i.uid = p->uid, i.euid = p->euid;
        i.st = (char)p->state;
        i.comm = p->comm;
        i.cmd = p->cmdline.empty() ? p->comm : p->cmdline;
        i.start_ms = p->start_ms;
        i.stack = p->stack;
        i.cpu_us = p->thread ? port::thread_cpu_us(p->thread) : 0;
        i.stack_free = p->thread ? port::thread_stack_free(p->thread) : 0;
        i.fg = p->ctty && p->pgid == p->ctty->fg;
        i.tty = p->ctty ? p->ctty->name : "?";
        v.push_back(i);
    }
    os::proc_unlock();
    if (kernel) {
        // the kernel's own threads (FreeRTOS tasks that are not processes), shown like kthreads
        uint64_t total;
        int k = 0;
        std::vector<std::string> names;
        for (auto &pi : v) names.push_back(pi.comm);
        for (auto &t : port::tasks(&total)) {
            if (std::find(names.begin(), names.end(), t.name.substr(0, 15)) != names.end()) continue;
            PInfo i;
            i.pid = 0x8000 + k++;
            i.ppid = 0;
            i.pgid = i.sid = 0;
            i.uid = i.euid = 0;
            i.st = t.state == 'R' || t.state == 'X' ? 'R' : t.state == 'S' ? 'T' : 'S';
            i.comm = "[" + t.name + "]";
            i.cmd = i.comm;
            i.start_ms = 0;
            i.stack = 0;
            i.cpu_us = t.run_us;
            i.stack_free = t.stack_free;
            i.kthread = true;
            v.push_back(i);
        }
    }
    return v;
}

std::string fmt_cpu_time(uint64_t us, bool hundredths)
{
    uint64_t s = us / 1000000;
    if (hundredths) return os::format("%llu:%02llu.%02llu", (unsigned long long)(s / 60), (unsigned long long)(s % 60), (unsigned long long)(us / 10000 % 100));
    return os::format("%02llu:%02llu:%02llu", (unsigned long long)(s / 3600), (unsigned long long)(s / 60 % 60), (unsigned long long)(s % 60));
}

std::string start_str(uint32_t start_ms)
{
    time_t t = time(nullptr) - (time_t)((os::millis() - start_ms) / 1000);
    struct tm tm;
    localtime_r(&t, &tm);
    char b[16];
    strftime(b, sizeof b, (os::millis() - start_ms) > 86400000u ? "%b%d" : "%H:%M", &tm);
    return b;
}

std::string etime(uint32_t start_ms)
{
    uint32_t s = (os::millis() - start_ms) / 1000;
    if (s >= 86400) return os::format("%u-%02u:%02u:%02u", s / 86400, s / 3600 % 24, s / 60 % 60, s % 60);
    if (s >= 3600) return os::format("%02u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
    return os::format("%02u:%02u", s / 60, s % 60);
}

size_t rss_kb(const PInfo &p)
{
    if (!p.stack) return 0;
    size_t used = p.stack_free && p.stack_free < p.stack ? p.stack - p.stack_free : p.stack / 2;
    return (used + 1023) / 1024;
}
}  // namespace

DCMD(ps, 12, "report a snapshot of the current processes")
{
    bool all = false, full = false, longf = false, bsd = false, kern = false, forest = false, noheader = false;
    std::string user, fields;
    std::vector<int> pidsel;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a[0] != '-') {
            // BSD style: aux, ax, u, x
            for (char c : a) {
                if (c == 'a' || c == 'x') { all = true; kern = true; }
                else if (c == 'u') bsd = true;
                else if (c == 'f') forest = true;
                else if (c == 'w') {}
            }
            continue;
        }
        if (a == "--forest") { forest = true; continue; }
        if (a == "--no-headers") { noheader = true; continue; }
        if ((a == "-o" || a == "--format") && i + 1 < argc) { fields += (fields.empty() ? "" : ",") + std::string(argv[++i]); continue; }
        if ((a == "-u" || a == "-U" || a == "--user") && i + 1 < argc) { user = argv[++i]; continue; }
        if ((a == "-p" || a == "--pid") && i + 1 < argc) { for (auto &x : util::split(argv[++i], ',')) pidsel.push_back(atoi(x.c_str())); continue; }
        if (a == "-C" && i + 1 < argc) { user = std::string("\x01") + argv[++i]; continue; }
        for (size_t k = 1; k < a.size(); k++) {
            char c = a[k];
            if (c == 'e' || c == 'A') { all = true; kern = true; }
            else if (c == 'f') full = true;
            else if (c == 'F') full = true;
            else if (c == 'l') longf = true;
            else if (c == 'H') forest = true;
            else if (c == 'a' || c == 'x' || c == 'w') all = true;
        }
    }
    os::Proc *me = os::self();
    auto ps = snapshot(kern);
    std::vector<PInfo> sel;
    for (auto &p : ps) {
        if (!pidsel.empty()) { if (std::find(pidsel.begin(), pidsel.end(), p.pid) != pidsel.end()) sel.push_back(p); continue; }
        if (!user.empty() && user[0] == '\x01') { if (p.comm == user.substr(1)) sel.push_back(p); continue; }
        if (!user.empty()) { if (p.uid == users::parse_uid(user)) sel.push_back(p); continue; }
        if (!all && (p.kthread || p.sid != me->sid || p.pid == 1)) continue;
        sel.push_back(p);
    }
    if (forest) {
        // parent before children, indented
        std::vector<PInfo> ordered;
        std::function<void(int, int)> add = [&](int parent, int depth) {
            for (auto &p : sel)
                if (p.ppid == parent && !p.kthread) {
                    PInfo q = p;
                    q.cmd = std::string(depth * 4, ' ') + (depth ? "\\_ " : "") + q.cmd;
                    ordered.push_back(q);
                    add(p.pid, depth + 1);
                }
        };
        for (auto &p : sel) if (p.kthread) ordered.push_back(p);
        std::vector<int> roots;
        for (auto &p : sel) {
            bool has_parent = false;
            for (auto &q : sel) if (q.pid == p.ppid) has_parent = true;
            if (!has_parent && !p.kthread) roots.push_back(p.pid);
        }
        for (int r : roots) {
            for (auto &p : sel)
                if (p.pid == r) { ordered.push_back(p); add(p.pid, 1); }
        }
        sel = ordered;
    }
    port::MemInfo mi = port::mem();
    uint64_t now_us = os::micros();
    auto pcpu = [&](const PInfo &p) {
        uint64_t life = p.kthread ? now_us : (uint64_t)(os::millis() - p.start_ms) * 1000;
        return life ? 100.0 * p.cpu_us / life : 0.0;
    };
    auto pid_str = [](const PInfo &p) { return p.kthread ? std::string("-") : std::to_string(p.pid); };
    std::string o;
    if (!fields.empty()) {
        auto fs = util::split(fields, ',');
        std::vector<std::string> hdr;
        for (auto &f : fs) {
            std::string h = f, name = f;
            size_t eq = f.find('=');
            if (eq != std::string::npos) { name = f.substr(0, eq); h = f.substr(eq + 1); }
            else h = util::upper(f == "args" || f == "command" ? "COMMAND" : f == "comm" ? "COMMAND" : f == "pcpu" ? "%CPU" : f == "pmem" ? "%MEM" : f);
            if (name == "%cpu") h = "%CPU";
            if (name == "%mem") h = "%MEM";
            hdr.push_back(h);
        }
        if (!noheader) {
            std::string l;
            for (auto &h : hdr) l += (l.empty() ? "" : " ") + os::format("%8s", h.c_str());
            o += l + "\n";
        }
        for (auto &p : sel) {
            std::string l;
            for (auto &f0 : fs) {
                std::string f = f0.substr(0, f0.find('='));
                std::string v;
                if (f == "pid") v = pid_str(p);
                else if (f == "ppid") v = std::to_string(p.ppid);
                else if (f == "pgid" || f == "pgrp") v = std::to_string(p.pgid);
                else if (f == "sid" || f == "sess") v = std::to_string(p.sid);
                else if (f == "uid" || f == "euid") v = std::to_string(f == "uid" ? p.uid : p.euid);
                else if (f == "user" || f == "euser" || f == "uname") v = users::uname(p.euid);
                else if (f == "ruser") v = users::uname(p.uid);
                else if (f == "comm" || f == "ucmd") v = p.comm;
                else if (f == "args" || f == "cmd" || f == "command") v = p.cmd;
                else if (f == "stat" || f == "s" || f == "state") v = std::string(1, p.st);
                else if (f == "etime") v = etime(p.start_ms);
                else if (f == "etimes") v = std::to_string((os::millis() - p.start_ms) / 1000);
                else if (f == "time" || f == "cputime") v = fmt_cpu_time(p.cpu_us, false);
                else if (f == "%cpu" || f == "pcpu") v = os::format("%.1f", pcpu(p));
                else if (f == "%mem" || f == "pmem") v = os::format("%.1f", mi.total ? 100.0 * rss_kb(p) * 1024 / mi.total : 0);
                else if (f == "rss" || f == "rsz") v = std::to_string(rss_kb(p));
                else if (f == "vsz" || f == "vsize") v = std::to_string(p.stack / 1024);
                else if (f == "tty" || f == "tt") v = p.tty;
                else if (f == "start" || f == "stime") v = start_str(p.start_ms);
                else if (f == "ni" || f == "nice") v = "0";
                else if (f == "pri") v = "19";
                else if (f == "nlwp") v = "1";
                else v = "-";
                bool last = &f0 == &fs.back();
                l += (l.empty() ? "" : " ") + (last ? v : os::format("%8s", v.c_str()));
            }
            o += l + "\n";
        }
        out(o);
        return 0;
    }
    if (bsd) {
        o += "USER         PID %CPU %MEM    VSZ   RSS TTY      STAT START   TIME COMMAND\n";
        for (auto &p : sel) {
            std::string stat(1, p.st);
            if (!p.kthread && p.sid == p.pid) stat += 's';
            if (p.fg && !p.kthread) stat += '+';
            o += os::format("%-10s %5s %4.1f %4.1f %6zu %5zu %-8s %-4s %5s %6s %s\n", users::uname(p.euid).c_str(), pid_str(p).c_str(), pcpu(p),
                            mi.total ? 100.0 * rss_kb(p) * 1024 / mi.total : 0.0, p.stack / 1024, rss_kb(p), p.tty.c_str(), stat.c_str(),
                            p.kthread ? "00:00" : start_str(p.start_ms).c_str(), fmt_cpu_time(p.cpu_us, true).c_str(), p.cmd.c_str());
        }
    } else if (full || longf) {
        if (longf) o += "F S   UID     PID    PPID  C PRI  NI ADDR SZ WCHAN  TTY          TIME CMD\n";
        else o += "UID          PID    PPID  C STIME TTY          TIME CMD\n";
        for (auto &p : sel) {
            if (longf)
                o += os::format("0 %c %5d %7s %7d %2d  80   0 - %5zu -      %-8s %8s %s\n", p.st, p.euid, pid_str(p).c_str(), p.ppid, (int)pcpu(p), p.stack / 4096,
                                p.tty.c_str(), fmt_cpu_time(p.cpu_us, false).c_str(), p.comm.c_str());
            else
                o += os::format("%-8s %7s %7d %2d %5s %-8s %8s %s\n", users::uname(p.euid).c_str(), pid_str(p).c_str(), p.ppid, (int)pcpu(p),
                                p.kthread ? "00:00" : start_str(p.start_ms).c_str(), p.tty.c_str(), fmt_cpu_time(p.cpu_us, false).c_str(), p.cmd.c_str());
        }
    } else {
        o += "    PID TTY          TIME CMD\n";
        for (auto &p : sel) o += os::format("%7s %-8s %8s %s\n", pid_str(p).c_str(), p.tty.c_str(), fmt_cpu_time(p.cpu_us, false).c_str(), p.comm.c_str());
    }
    out(o);
    return 0;
}

// ---------------------------------------------------------------- top / htop
namespace {
struct TopState {
    std::map<int, uint64_t> prev_cpu;
    std::map<std::string, uint64_t> prev_task;
    uint64_t prev_total = 0, prev_idle[2] = {0, 0}, prev_t = 0;
    double core_busy[2] = {0, 0};
    char sort = 'P';
    bool show_kernel = true;
    std::map<int, double> pcpu;
};

void sample(TopState &s, std::vector<PInfo> &ps)
{
    uint64_t total;
    auto ts = port::tasks(&total);
    uint64_t now = os::micros();
    uint64_t dt = s.prev_t ? now - s.prev_t : 0;
    uint64_t idle[2] = {0, 0};
    for (auto &t : ts) {
        if (t.name == "IDLE0" || t.name == "IDLE") idle[0] = t.run_us;
        if (t.name == "IDLE1") idle[1] = t.run_us;
    }
    if (dt) {
        for (int c = 0; c < 2; c++) {
            double busy = 100.0 - 100.0 * (double)(idle[c] - s.prev_idle[c]) / (double)dt;
            s.core_busy[c] = busy < 0 ? 0 : busy > 100 ? 100 : busy;
        }
    }
    s.prev_idle[0] = idle[0], s.prev_idle[1] = idle[1];
    s.pcpu.clear();
    for (auto &p : ps) {
        uint64_t prev = p.kthread ? s.prev_task[p.comm] : s.prev_cpu[p.pid];
        double v = dt && p.cpu_us >= prev && prev ? 100.0 * (double)(p.cpu_us - prev) / (double)dt : 0;
        if (p.comm == "[IDLE0]" || p.comm == "[IDLE1]" || p.comm == "[IDLE]") v = 0;
        s.pcpu[p.pid] = v;
        if (p.kthread) s.prev_task[p.comm] = p.cpu_us;
        else s.prev_cpu[p.pid] = p.cpu_us;
    }
    s.prev_t = now;
}

std::string bar(double pct, int width, const char *color)
{
    int n = (int)(pct / 100.0 * width + 0.5);
    if (n > width) n = width;
    std::string label = os::format("%.1f%%", pct);
    std::string b = std::string(color) + std::string(n, '|') + "\033[0m" + std::string(width - n, ' ');
    return b;
}
}  // namespace

static int top_main(int argc, char **argv, bool htop)
{
    double delay = htop ? 1.5 : 3.0;
    long long iterations = -1;
    bool batch = false;
    std::string only_user;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-d" && i + 1 < argc) delay = atof(argv[++i]);
        else if (!a.compare(0, 2, "-d") && a.size() > 2) delay = atof(a.c_str() + 2);
        else if (a == "-n" && i + 1 < argc) iterations = atoll(argv[++i]);
        else if (a == "-b") batch = true;
        else if ((a == "-u" || a == "-U") && i + 1 < argc) only_user = argv[++i];
    }
    if (delay < 0.5) delay = 0.5;
    bool tty = os::isatty(0) && os::isatty(1) && !batch;
    os::Termios saved = os::tty_getattr();
    if (tty) {
        os::Termios t = saved;
        t.icanon = false;
        t.echo = false;
        t.isig = true;
        os::tty_setattr(t);
        out("\033[?1049h\033[?25l");
    }
    TopState s;
    int selected = 0;
    std::string message;
    {
        auto ps = snapshot(true);
        sample(s, ps);
    }
    os::sleep_ms(300);
    for (long long it = 0; iterations < 0 || it < iterations; it++) {
        auto ps = snapshot(s.show_kernel);
        sample(s, ps);
        if (!only_user.empty()) {
            int uid = users::parse_uid(only_user);
            ps.erase(std::remove_if(ps.begin(), ps.end(), [&](const PInfo &p) { return p.euid != uid || p.kthread; }), ps.end());
        }
        port::MemInfo mi = port::mem();
        std::sort(ps.begin(), ps.end(), [&](const PInfo &a, const PInfo &b) {
            if (s.sort == 'M') return rss_kb(a) > rss_kb(b);
            if (s.sort == 'N') return a.pid > b.pid;
            if (s.sort == 'T') return a.cpu_us > b.cpu_us;
            double x = s.pcpu[a.pid], y = s.pcpu[b.pid];
            if (x != y) return x > y;
            return a.cpu_us > b.cpu_us;
        });
        int rows, cols;
        os::tty_winsize(&rows, &cols);
        if (!tty) rows = 1000;
        std::string o = tty ? "\033[H" : "";
        int running = 0, sleeping = 0, stopped = 0, zombie = 0;
        for (auto &p : ps) {
            if (p.st == 'R') running++;
            else if (p.st == 'T') stopped++;
            else if (p.st == 'Z') zombie++;
            else sleeping++;
        }
        double l[3];
        procfs::loadavg(l);
        time_t now = time(nullptr);
        struct tm tm;
        localtime_r(&now, &tm);
        char tb[16];
        strftime(tb, sizeof tb, "%H:%M:%S", &tm);
        uint64_t up = os::micros() / 1000000;
        std::string upstr = up >= 86400 ? os::format("%llu days, %2llu:%02llu", (unsigned long long)(up / 86400), (unsigned long long)(up / 3600 % 24), (unsigned long long)(up / 60 % 60))
                            : up >= 3600 ? os::format("%2llu:%02llu", (unsigned long long)(up / 3600), (unsigned long long)(up / 60 % 60))
                                         : os::format("%llu min", (unsigned long long)(up / 60));
        double cpu = (s.core_busy[0] + s.core_busy[1]) / 2;
        double used = (double)(mi.total - mi.free) / 1024, total = (double)mi.total / 1024, freek = (double)mi.free / 1024;
        int lines = 0;
        auto line = [&](const std::string &x) { o += x + (tty ? "\033[K\r\n" : "\n"); lines++; };
        if (htop) {
            int bw = std::max(10, cols / 2 - 10);
            line(os::format("  \033[1m0\033[0m[%s%5.1f%%]   Tasks: \033[1m%d\033[0m; \033[1m%d\033[0m running", bar(s.core_busy[0], bw, "\033[32m").c_str(), s.core_busy[0], (int)ps.size(), running));
            line(os::format("  \033[1m1\033[0m[%s%5.1f%%]   Load average: \033[1m%.2f %.2f %.2f\033[0m", bar(s.core_busy[1], bw, "\033[32m").c_str(), s.core_busy[1], l[0], l[1], l[2]));
            line(os::format("  \033[1mMem\033[0m[%s%.0fK/%.0fK]   Uptime: \033[1m%s\033[0m", bar(100.0 * used / total, bw - 6, "\033[32m").c_str(), used, total, upstr.c_str()));
            line(os::format("  \033[1mSwp\033[0m[%s0K/0K]", std::string(bw - 6, ' ').c_str()));
            line("");
            line(os::format("\033[30;42m%7s %-9s %3s %3s %6s %5s %c %5s %5s %9s  %-*s\033[0m", "PID", "USER", "PRI", "NI", "VIRT", "RES", 'S', "CPU%", "MEM%", "TIME+", std::max(0, cols - 64), "Command"));
        } else {
            line(os::format("top - %s up %s,  %d user,  load average: %.2f, %.2f, %.2f", tb, upstr.c_str(), 1, l[0], l[1], l[2]));
            line(os::format("Tasks: %3d total, %3d running, %3d sleeping, %3d stopped, %3d zombie", (int)ps.size(), running, sleeping, stopped, zombie));
            line(os::format("%%Cpu(s): %4.1f us,  0.0 sy,  0.0 ni, %4.1f id,  0.0 wa,  0.0 hi,  0.0 si,  0.0 st", cpu, 100 - cpu));
            line(os::format("KiB Mem : %8.1f total, %8.1f free, %8.1f used,      0.0 buff/cache", total, freek, used));
            line(os::format("KiB Swap:      0.0 total,      0.0 free,      0.0 used. %8.1f avail Mem", freek));
            line(message);
            line(os::format("\033[7m%7s %-8s %3s %3s %7s %6s %6s %c %5s %5s %9s %-*s\033[0m", "PID", "USER", "PR", "NI", "VIRT", "RES", "SHR", 'S', "%CPU", "%MEM", "TIME+",
                            std::max(7, cols - 70), "COMMAND"));
        }
        if (selected >= (int)ps.size()) selected = (int)ps.size() - 1;
        if (selected < 0) selected = 0;
        for (size_t k = 0; k < ps.size() && lines < rows - (htop ? 1 : 0); k++) {
            auto &p = ps[k];
            double pc = s.pcpu[p.pid];
            double pm = mi.total ? 100.0 * rss_kb(p) * 1024 / mi.total : 0;
            std::string pid = p.kthread ? "-" : std::to_string(p.pid);
            std::string row;
            if (htop) {
                std::string cmdc = p.kthread ? "\033[32m" + p.comm + "\033[0m" : p.cmd;
                row = os::format("%7s %-9s %3d %3d %5zuK %4zuK %c %5.1f %5.1f %9s  ", pid.c_str(), users::uname(p.euid).substr(0, 9).c_str(), 20, 0, p.stack / 1024,
                                 rss_kb(p), p.st, pc, pm, fmt_cpu_time(p.cpu_us, true).c_str());
                if ((int)k == selected && tty) row = "\033[30;46m" + row + p.cmd.substr(0, std::max(0, cols - 64)) + "\033[0m";
                else row += cmdc;
            } else {
                row = os::format("%7s %-8s %3d %3d %7zu %6zu %6d %c %5.1f %5.1f %9s %s", pid.c_str(), users::uname(p.euid).substr(0, 8).c_str(), 20, 0, p.stack / 1024,
                                 rss_kb(p), 0, p.st, pc, pm, fmt_cpu_time(p.cpu_us, true).c_str(), p.comm.c_str());
                if (pc > 0.5 && tty) row = "\033[1m" + row + "\033[0m";
            }
            line(row);
        }
        if (tty) {
            while (lines < rows - (htop ? 1 : 0)) line("");
            if (htop) o += "\033[30;46mF1\033[0mHelp  \033[30;46mF6\033[0mSortBy\033[30;46mF9\033[0mKill  \033[30;46mF10\033[0mQuit  \033[30;46mk\033[0mKill  \033[30;46mq\033[0mQuit\033[K";
            o += "\033[J";
        } else o += "\n";
        os::write(1, o.data(), o.size());
        if (!tty) {
            if (iterations < 0 && batch) {}
            os::sleep_ms((uint32_t)(delay * 1000));
            if (stop()) break;
            continue;
        }
        // keys until the next refresh
        uint64_t until = os::micros() + (uint64_t)(delay * 1e6);
        bool quit = false, redraw = false;
        os::FileP in = os::get(0);
        while (os::micros() < until && !quit && !redraw) {
            if (stop()) { quit = true; break; }
            if (!in->readable_now()) { os::wait_change(50); continue; }
            char c;
            if (in->read(&c, 1) <= 0) { quit = true; break; }
            message.clear();
            if (c == 'q' || c == 'Q') quit = true;
            else if (c == 'P' || c == 'M' || c == 'N' || c == 'T') { s.sort = c; redraw = true; }
            else if (c == 'K') { s.show_kernel = !s.show_kernel; redraw = true; }
            else if (c == 27) {
                char seq[8] = {0};
                int n = 0;
                while (n < 7 && in->readable_now() && in->read(&seq[n], 1) == 1) { n++; if (isalpha((unsigned char)seq[n - 1]) || seq[n - 1] == '~') break; }
                std::string sq(seq, n);
                if (sq == "[A") selected--;
                else if (sq == "[B") selected++;
                else if (sq == "[21~") quit = true;   // F10
                else if (sq == "[20~" || sq == "OS" || sq == "[14~") {}
                redraw = true;
            } else if (c == 'k' || (htop && c == '9')) {
                int pid = 0;
                if (htop && selected < (int)ps.size() && !ps[selected].kthread) pid = ps[selected].pid;
                std::string prompt = htop ? os::format("Send SIGTERM to %d? [y/N] ", pid) : "PID to signal/kill [default pid = " + std::to_string(ps.empty() ? 0 : ps[0].pid) + "] ";
                std::string ans;
                out("\033[" + std::to_string(htop ? rows : 6) + ";1H\033[K" + prompt);
                os::flush();
                os::Termios t = os::tty_getattr();
                os::Termios c2 = t;
                c2.icanon = true;
                c2.echo = true;
                os::tty_setattr(c2);
                os::Reader rd(in);
                rd.getline(ans);
                os::tty_setattr(t);
                ans = util::trim(ans);
                if (!htop) pid = ans.empty() ? (ps.empty() ? 0 : ps[0].pid) : atoi(ans.c_str());
                else if (ans != "y" && ans != "Y") pid = 0;
                if (pid > 0) {
                    int e = os::kill(pid, os::sig::TERM);
                    message = e ? os::format("Failed signal pid '%d' with '15': %s", pid, os::errstr(e)) : "";
                }
                redraw = true;
            } else if (c == 'h' || c == '?') {
                out("\033[H\033[2J");
                out(htop ? "htop keys:\r\n  Up/Down  select a process\r\n  k or F9  kill the selected process (SIGTERM)\r\n  P M N T  sort by CPU, memory, PID, time\r\n  K        show/hide kernel threads\r\n  q or F10 quit\r\n\r\nPress any key."
                         : "Help for top:\r\n  P M N T  sort by %CPU, memory, PID, time\r\n  K        toggle kernel threads\r\n  k        kill a task\r\n  q        quit\r\n\r\nPress any key.");
                os::flush();
                char x;
                in->read(&x, 1);
                redraw = true;
            }
        }
        if (quit) break;
    }
    if (tty) {
        out("\033[?25h\033[?1049l");
        os::flush();
        os::tty_setattr(saved);
    }
    return 0;
}
DCMD(top, 14, "display processes") { return top_main(argc, argv, false); }
DCMD(htop, 14, "interactive process viewer") { return top_main(argc, argv, true); }

// ---------------------------------------------------------------- finding and signalling processes
static int pgrep_main(int argc, char **argv, bool kill_mode)
{
    const char *name = kill_mode ? "pkill" : "pgrep";
    int sig = os::sig::TERM;
    bool full = false, list = false, listfull = false, exact = false, newest = false, oldest = false, count = false, invert = false, icase = false;
    std::string user, delim = "\n";
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        std::string a = argv[i];
        if (kill_mode && os::sig::number(a.c_str() + 1) > 0 && !isalpha((unsigned char)a[1] == 'f' && a.size() == 2)) {
            int s2 = os::sig::number(a.c_str() + 1);
            if (a != "-f" && a != "-u" && a != "-x" && a != "-n" && a != "-o" && a != "-c" && a != "-i") { sig = s2; continue; }
        }
        if (a == "--signal" && i + 1 < argc) { sig = os::sig::number(argv[++i]); continue; }
        if ((a == "-u" || a == "-U") && i + 1 < argc) { user = argv[++i]; continue; }
        if (a == "-d" && i + 1 < argc) { delim = argv[++i]; continue; }
        for (size_t k = 1; k < a.size(); k++) {
            switch (a[k]) {
                case 'f': full = true; break;
                case 'l': list = true; break;
                case 'a': listfull = true; break;
                case 'x': exact = true; break;
                case 'n': newest = true; break;
                case 'o': oldest = true; break;
                case 'c': count = true; break;
                case 'v': invert = true; break;
                case 'i': icase = true; break;
                default: eprintf("%s: invalid option -- '%c'\n", name, a[k]); return 2;
            }
        }
    }
    if (i >= argc && user.empty()) { eprintf("%s: no matching criteria specified\nTry `%s --help' for more information.\n", name, name); return 2; }
    std::string pat = i < argc ? argv[i] : "";
    util::Regex re;
    if (!pat.empty() && !re.compile(exact ? "^(" + pat + ")$" : pat, util::RE_EXTENDED | (icase ? util::RE_ICASE : 0))) { eprintf("%s: invalid regular expression\n", name); return 2; }
    int me = os::self()->pid;
    std::vector<PInfo> hits;
    for (auto &p : snapshot(false)) {
        if (p.pid == me || p.pid == 1) continue;
        bool m = true;
        if (!pat.empty()) m = re.search(full ? p.cmd : p.comm);
        if (!user.empty() && p.euid != users::parse_uid(user)) m = false;
        if (m != invert) hits.push_back(p);
    }
    if ((newest || oldest) && !hits.empty()) {
        auto it = std::max_element(hits.begin(), hits.end(), [&](const PInfo &a, const PInfo &b) { return newest ? a.start_ms < b.start_ms : a.start_ms > b.start_ms; });
        PInfo one = *it;
        hits = {one};
    }
    if (count) { os::printf("%d\n", (int)hits.size()); return hits.empty() ? 1 : 0; }
    int r = hits.empty() ? 1 : 0;
    std::string o;
    for (auto &p : hits) {
        if (kill_mode) {
            int e = os::kill(p.pid, sig);
            if (e) { eprintf("pkill: killing pid %d failed: %s\n", p.pid, os::errstr(e)); r = 1; }
            else if (list) o += os::format("%s killed (pid %d)\n", p.comm.c_str(), p.pid);
            continue;
        }
        if (listfull) o += std::to_string(p.pid) + " " + p.cmd + delim;
        else if (list) o += std::to_string(p.pid) + " " + p.comm + delim;
        else o += std::to_string(p.pid) + delim;
    }
    if (!o.empty() && delim != "\n") o.back() = '\n';
    out(o);
    return r;
}
DCMD(pgrep, 8, "look up processes based on name and other attributes") { return pgrep_main(argc, argv, false); }
DCMD(pkill, 8, "signal processes based on name and other attributes") { return pgrep_main(argc, argv, true); }

DCMD(killall, 8, "kill processes by name")
{
    int sig = os::sig::TERM;
    bool verbose = false, quiet = false, inter = false, wait_ = false;
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        std::string a = argv[i];
        if ((a == "-s" || a == "--signal") && i + 1 < argc) { sig = os::sig::number(argv[++i]); continue; }
        if (a == "-l" || a == "--list") {
            for (int k = 1; k < 32; k++) os::printf("%s%s", os::sig::name(k), k % 16 ? " " : "\n");
            os::printf("\n");
            return 0;
        }
        if (a == "-v") { verbose = true; continue; }
        if (a == "-q") { quiet = true; continue; }
        if (a == "-i") { inter = true; continue; }
        if (a == "-w") { wait_ = true; continue; }
        int s2 = os::sig::number(a.c_str() + 1);
        if (s2 > 0) { sig = s2; continue; }
        eprintf("killall: unknown option %s\n", a.c_str());
        return 1;
    }
    if (i >= argc) { eprintf("Usage: killall [OPTION]... [--] NAME...\n"); return 1; }
    int r = 0;
    for (; i < argc; i++) {
        bool found = false;
        std::vector<int> killed;
        for (auto &p : snapshot(false)) {
            if (p.comm != argv[i] || p.pid == os::self()->pid) continue;
            found = true;
            if (inter && !(eprintf("Kill %s(%d) ? (y/N) ", p.comm.c_str(), p.pid), true)) continue;
            if (inter) {
                char c = 0, x;
                os::tty()->read(&c, 1);
                while (c != '\n' && os::tty()->read(&x, 1) == 1 && x != '\n') {}
                if (c != 'y' && c != 'Y') continue;
            }
            int e = os::kill(p.pid, sig);
            if (e) { if (!quiet) eprintf("%s(%d): %s\n", argv[i], p.pid, os::errstr(e)); r = 1; continue; }
            killed.push_back(p.pid);
            if (verbose) eprintf("Killed %s(%d) with signal %d\n", p.comm.c_str(), p.pid, sig);
        }
        if (!found) { if (!quiet) eprintf("%s: no process found\n", argv[i]); r = 1; }
        if (wait_)
            for (int pid : killed)
                while (true) {
                    os::proc_lock();
                    bool alive = os::find(pid) != nullptr;
                    os::proc_unlock();
                    if (!alive || stop()) break;
                    os::sleep_ms(100);
                }
    }
    return r;
}

DCMD(pidof, 6, "find the process ID of a running program")
{
    bool single = false;
    std::vector<std::string> names;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-s")) single = true;
        else if (argv[i][0] != '-') names.push_back(argv[i]);
    }
    std::vector<int> found;
    auto ps = snapshot(false);
    std::sort(ps.begin(), ps.end(), [](const PInfo &a, const PInfo &b) { return a.pid > b.pid; });
    for (auto &n : names)
        for (auto &p : ps)
            if (p.comm == n || vfs::basename(util::split_ws(p.cmd).empty() ? "" : util::split_ws(p.cmd)[0]) == n) {
                found.push_back(p.pid);
                if (single) break;
            }
    if (found.empty()) return 1;
    std::string o;
    for (size_t k = 0; k < found.size(); k++) o += (k ? " " : "") + std::to_string(found[k]);
    os::printf("%s\n", o.c_str());
    return 0;
}

// ---------------------------------------------------------------- memory, cpu, sensors
DCMD(free, 6, "display amount of free and used memory in the system")
{
    char unit = 'k';
    bool human = false, total = false, wide = false;
    long long secs = 0, count = 1;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-b" || a == "--bytes") unit = 'b';
        else if (a == "-k" || a == "--kibi") unit = 'k';
        else if (a == "-m" || a == "--mebi") unit = 'm';
        else if (a == "-g" || a == "--gibi") unit = 'g';
        else if (a == "-h" || a == "--human") human = true;
        else if (a == "-t" || a == "--total") total = true;
        else if (a == "-w" || a == "--wide") wide = true;
        else if ((a == "-s" || a == "--seconds") && i + 1 < argc) { secs = atoll(argv[++i]); count = -1; }
        else if ((a == "-c" || a == "--count") && i + 1 < argc) count = atoll(argv[++i]);
    }
    (void)wide;
    for (long long n = 0; count < 0 || n < count; n++) {
        port::MemInfo m = port::mem();
        auto f = [&](uint64_t b) -> std::string {
            if (human) return os::human(b) + (b >= 1024 ? "i" : "B");
            uint64_t v = unit == 'b' ? b : unit == 'k' ? b / 1024 : unit == 'm' ? b >> 20 : b >> 30;
            return std::to_string(v);
        };
        uint64_t used = m.total - m.free;
        os::printf("%15s %11s %11s %11s %11s %11s\n", "total", "used", "free", "shared", "buff/cache", "available");
        os::printf("Mem:   %11s %11s %11s %11s %11s %11s\n", f(m.total).c_str(), f(used).c_str(), f(m.free).c_str(), f(0).c_str(), f(0).c_str(), f(m.free).c_str());
        os::printf("Swap:  %11s %11s %11s\n", f(0).c_str(), f(0).c_str(), f(0).c_str());
        if (total) os::printf("Total: %11s %11s %11s\n", f(m.total).c_str(), f(used).c_str(), f(m.free).c_str());
        if (secs <= 0 || (count > 0 && n + 1 >= count)) break;
        os::printf("\n");
        os::sleep_ms((uint32_t)(secs * 1000));
        if (stop()) break;
    }
    return 0;
}

DCMD(dmesg, 8, "print or control the kernel ring buffer")
{
    bool human = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-H") || !strcmp(argv[i], "-T") || !strcmp(argv[i], "--human")) human = true;
        if (!strcmp(argv[i], "-c") || !strcmp(argv[i], "-C")) {
            if (os::self()->euid) { eprintf("dmesg: klogctl failed: Operation not permitted\n"); return 1; }
        }
    }
    (void)human;
    out(os::dmesg_text());
    return 0;
}

DCMD(lscpu, 8, "display information about the CPU architecture")
{
    port::ChipInfo c = port::chip();
    os::printf("Architecture:            xtensa\n  CPU op-mode(s):        32-bit\n  Byte Order:            Little Endian\nCPU(s):                  %d\n  On-line CPU(s) list:   0%s\n"
               "Vendor ID:               Espressif Systems\n  Model name:            %s (Xtensa LX%s)\n    Thread(s) per core:  1\n    Core(s) per socket:  %d\n"
               "    Socket(s):           1\n    Stepping:            %d.%d\n    CPU max MHz:         %d.0000\n    CPU min MHz:         %d.0000\n    Flags:               %s\n"
               "Caches (sum of all):\n  L1i:                   32 KiB (shared flash/PSRAM cache)\nMemory:\n  SRAM:                  512 KiB\n  Flash:                 %u MiB\n",
               c.cores, c.cores > 1 ? "-1" : "", c.model.c_str(), c.model.find("S3") != std::string::npos ? "7" : "6", c.cores, c.revision / 100, c.revision % 100, c.mhz,
               c.mhz, c.features.c_str(), (unsigned)(c.flash >> 20));
    return 0;
}

DCMD(sensors, 6, "print sensors information")
{
    float t = port::temperature_c();
    if (!isnan(t)) os::printf("cpu_thermal-virtual-0\nAdapter: Virtual device\ntemp1:        %+.1f°C\n\n", t);
    float v = port::battery_volts();
    if (v > 0) os::printf("BAT0-isa-0000\nAdapter: ISA adapter\nin0:           %.2f V\ncapacity:      %d%%\n\n", v, port::battery_pct());
    return 0;
}

DCMD(acpi, 6, "shows battery status and other ACPI information")
{
    int p = port::battery_pct();
    float v = port::battery_volts();
    bool temp = false;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "-t") || !strcmp(argv[i], "-V")) temp = true;
    if (p < 0) os::printf("No support for device type: power_supply\n");
    else os::printf("Battery 0: %s, %d%% (%.2f V)\n", v > 4.15f ? "Full" : "Discharging", p, v);
    if (temp) { float t = port::temperature_c(); if (!isnan(t)) os::printf("Thermal 0: ok, %.1f degrees C\n", t); }
    return 0;
}

// ---------------------------------------------------------------- power
static int need_root(const char *cmd)
{
    if (os::self()->euid == 0) return 0;
    eprintf("%s: must be superuser.\n", cmd);
    return 1;
}

static void going_down(const char *what)
{
    users::syslog("/var/log/syslog", "systemd-logind", std::string("System is ") + what);
    os::printf("\nBroadcast message from root@%s on %s:\n\nThe system is going down for %s NOW!\n\n", procfs::hostname().c_str(), os::ctty()->name.c_str(), what);
    os::flush();
    vfs::save_meta(), vfs::settle(true);
    os::sleep_ms(500);
}

DCMD(reboot, 6, "reboot the machine")
{
    if (need_root("reboot")) return 1;
    going_down("reboot");
    c1::restart();   // both cores
    return 0;
}
DCMD(poweroff, 6, "power off the machine")
{
    if (need_root("poweroff")) return 1;
    going_down("poweroff");
    c1::power_off();
    return 0;
}
DCMD_ALIAS(halt_, "halt", cmd_poweroff, 6, "halt the machine")
DCMD(shutdown, 6, "halt, power off or reboot the machine")
{
    if (need_root("shutdown")) return 1;
    bool reboot = false;
    std::string when = "+1";
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-r" || a == "--reboot") reboot = true;
        else if (a == "-h" || a == "-P" || a == "--poweroff" || a == "-H") {}
        else if (a == "-c") { os::printf("Shutdown cancelled.\n"); return 0; }
        else if (a[0] != '-') { when = a; break; }
    }
    long long mins = 1;
    if (when == "now") mins = 0;
    else if (when[0] == '+') mins = atoll(when.c_str() + 1);
    if (mins > 0) {
        os::printf("Shutdown scheduled in %lld minute%s, use 'shutdown -c' to cancel.\n", mins, mins == 1 ? "" : "s");
        os::sleep_ms((uint32_t)(mins * 60000));
        if (stop()) { os::printf("Shutdown cancelled.\n"); return 1; }
    }
    going_down(reboot ? "reboot" : "poweroff");
    if (reboot) c1::restart();
    else c1::power_off();
    return 0;
}

// ---------------------------------------------------------------- hardware
DCMD(i2cdetect, 8, "detect I2C chips")
{
    bool yes = false, list = false;
    std::string bus;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-y")) yes = true;
        else if (!strcmp(argv[i], "-l")) list = true;
        else if (argv[i][0] != '-') bus = argv[i];
    }
    if (list) { os::printf("i2c-0\ti2c       \tESP32-S3 I2C0 (keyboard, audio codec, IMU)\tI2C adapter\n"); return 0; }
    if (bus.empty()) { eprintf("Error: No i2c-bus specified!\nUsage: i2cdetect [-y] I2CBUS\n"); return 1; }
    if (bus != "0" && bus != "i2c-0") { eprintf("Error: Could not open file `/dev/i2c-%s': No such file or directory\n", bus.c_str()); return 1; }
    if (need_root("i2cdetect")) return 1;
    if (!yes) {
        os::printf("WARNING! This program can confuse your I2C bus, cause data loss and worse!\nI will probe file /dev/i2c-0.\nContinue? [Y/n] ");
        os::flush();
        char c = 'y', x;
        os::tty()->read(&c, 1);
        while (c != '\n' && os::tty()->read(&x, 1) == 1 && x != '\n') {}
        if (c == 'n' || c == 'N') { os::printf("Aborting on user request.\n"); return 1; }
    }
    auto found = port::i2c_scan();
    os::printf("     0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f\n");
    for (int row = 0; row < 8; row++) {
        std::string l = os::format("%02x:", row * 16);
        for (int c = 0; c < 16; c++) {
            int a = row * 16 + c;
            if (a < 3 || a > 0x77) { l += "   "; continue; }
            l += std::find(found.begin(), found.end(), a) != found.end() ? os::format(" %02x", a) : " --";
        }
        os::printf("%s\n", l.c_str());
    }
    return 0;
}

DCMD(beep, 6, "beep the speaker")
{
    int f = 440, l = 200, r = 1, d = 100, vol = 50;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-f" && i + 1 < argc) f = (int)atof(argv[++i]);
        else if (a == "-l" && i + 1 < argc) l = atoi(argv[++i]);
        else if (a == "-r" && i + 1 < argc) r = atoi(argv[++i]);
        else if (a == "-d" && i + 1 < argc) d = atoi(argv[++i]);
        else if (a == "-v" && i + 1 < argc) vol = atoi(argv[++i]);
    }
    for (int k = 0; k < r; k++) {
        port::beep(f, l, vol);
        if (k + 1 < r) os::sleep_ms(d);
        if (stop()) break;
    }
    return 0;
}

DCMD(setfont, 6, "load a console font (sets the terminal size)")
{
    if (argc < 2) {
        int rows, cols;
        os::tty_winsize(&rows, &cols);
        os::printf("current font: %s (%dx%d)\navailable: 4x6 (80x40)  4x8 (80x30)  5x8 (64x30)  6x10 (53x24)\n%s\n", port::font_name().c_str(), cols, rows,
                   port::console_info().c_str());
        return 0;
    }
    if (!port::set_font(argv[1])) { eprintf("setfont: %s: font not found (try 4x6, 4x8, 5x8 or 6x10)\n", argv[1]); return 1; }
    port::set_setting("font", argv[1]);
    return 0;
}

DCMD(logger, 6, "enter messages into the system log")
{
    std::string tag = users::uname(os::self()->euid), msg;
    bool to_err = false;
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if ((!strcmp(argv[i], "-t") || !strcmp(argv[i], "--tag")) && i + 1 < argc) tag = argv[++i];
        else if (!strcmp(argv[i], "-s")) to_err = true;
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) i++;
    }
    for (; i < argc; i++) msg += (msg.empty() ? "" : " ") + std::string(argv[i]);
    auto log1 = [&](const std::string &m) {
        users::syslog("/var/log/syslog", tag.c_str(), m);
        if (to_err) eprintf("<13>%s: %s\n", tag.c_str(), m.c_str());
    };
    if (msg.empty()) {
        os::Reader rd(0);
        std::string l;
        while (rd.getline(l)) log1(l);
    } else log1(msg);
    return 0;
}

// ---------------------------------------------------------------- accounts
static std::map<int, uint32_t> g_sudo_ts;   // uid -> millis of the last successful sudo
static std::mutex g_sudo_mx;

static bool sudo_auth(const std::string &user, int uid)
{
    {
        std::lock_guard<std::mutex> lk(g_sudo_mx);
        auto it = g_sudo_ts.find(uid);
        if (it != g_sudo_ts.end() && os::millis() - it->second < 15 * 60 * 1000) return true;
    }
    if (!users::has_password(user)) {
        users::Shadow s;
        if (users::get_shadow(user, &s) && s.hash.empty()) return true;
    }
    for (int k = 0; k < 3; k++) {
        std::string pw = init::read_secret(("[sudo] password for " + user + ": ").c_str());
        if (users::check_password(user, pw)) {
            std::lock_guard<std::mutex> lk(g_sudo_mx);
            g_sudo_ts[uid] = os::millis();
            return true;
        }
        os::sleep_ms(1500);
        if (k < 2) eprintf("Sorry, try again.\n");
    }
    eprintf("sudo: 3 incorrect password attempts\n");
    users::auth_log("sudo", "%s : 3 incorrect password attempts ; TTY=%s ; PWD=%s ; USER=root", user.c_str(), os::ctty()->name.c_str(), os::self()->cwd.c_str());
    return false;
}

DCMD(sudo, 20, "execute a command as another user")
{
    os::Proc *p = os::self();
    std::string me = users::uname(p->uid);
    std::string target = "root";
    bool login = false, shell = false, preserve = false, list = false, validate = false, kill_ts = false, noninteractive = false;
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        std::string a = argv[i];
        if (a == "--") { i++; break; }
        if ((a == "-u" || a == "--user") && i + 1 < argc) { target = argv[++i]; continue; }
        if (a == "-i" || a == "--login") { login = true; continue; }
        if (a == "-s" || a == "--shell") { shell = true; continue; }
        if (a == "-E" || a == "--preserve-env") { preserve = true; continue; }
        if (a == "-l" || a == "--list") { list = true; continue; }
        if (a == "-v" || a == "--validate") { validate = true; continue; }
        if (a == "-k" || a == "-K" || a == "--reset-timestamp") { kill_ts = true; continue; }
        if (a == "-n" || a == "--non-interactive") { noninteractive = true; continue; }
        if (a == "-h" || a == "--help") {
            os::printf("usage: sudo -h | -K | -k | -V\nusage: sudo -v [-u user]\nusage: sudo -l [-u user]\nusage: sudo [-EHins] [-u user] [command [arg ...]]\n");
            return 0;
        }
        if (a == "-V" || a == "--version") { os::printf("Sudo version 1.9.15p5 compatible (tandem)\n"); return 0; }
        if (a == "-H" || a == "-S" || a == "-b") continue;
        eprintf("sudo: invalid option -- '%s'\n", a.c_str() + 1);
        return 1;
    }
    if (kill_ts) {
        std::lock_guard<std::mutex> lk(g_sudo_mx);
        g_sudo_ts.erase(p->uid);
        if (i >= argc) return 0;
    }
    if (i >= argc && !login && !shell && !list && !validate) {
        eprintf("usage: sudo -h | -K | -k | -V\nusage: sudo -v [-u user]\nusage: sudo -l [-u user]\nusage: sudo [-EHins] [-u user] [command [arg ...]]\n");
        return 1;
    }
    users::User tu;
    if (!users::by_name(target, &tu)) { eprintf("sudo: unknown user %s\nsudo: error initializing audit plugin sudoers_audit\n", target.c_str()); return 1; }
    std::string cmdline;
    for (int k = i; k < argc; k++) cmdline += (k > i ? " " : "") + std::string(argv[k]);
    if (p->uid != 0) {
        if (!users::may_sudo(me)) {
            if (!noninteractive) sudo_auth(me, p->uid);
            eprintf("%s is not in the sudoers file.\n", me.c_str());
            users::auth_log("sudo", "%s : user NOT in sudoers ; TTY=%s ; PWD=%s ; USER=%s ; COMMAND=%s", me.c_str(), os::ctty()->name.c_str(), p->cwd.c_str(), target.c_str(), cmdline.c_str());
            return 1;
        }
        if (noninteractive) {
            std::lock_guard<std::mutex> lk(g_sudo_mx);
            auto it = g_sudo_ts.find(p->uid);
            if (it == g_sudo_ts.end() || os::millis() - it->second >= 15 * 60 * 1000) { eprintf("sudo: a password is required\n"); return 1; }
        } else if (!sudo_auth(me, p->uid)) return 1;
    }
    if (validate) return 0;
    if (list) {
        os::printf("Matching Defaults entries for %s on %s:\n    env_reset\n\nUser %s may run the following commands on %s:\n    (ALL : ALL) ALL\n", me.c_str(),
                   procfs::hostname().c_str(), me.c_str(), procfs::hostname().c_str());
        return 0;
    }
    std::vector<std::string> cmdv;
    if (login) {
        cmdv = {"-" + vfs::basename(tu.shell.empty() ? "/bin/bash" : tu.shell)};
        if (i < argc) { cmdv.push_back("-c"); cmdv.push_back(cmdline); }
    } else if (shell) {
        cmdv = {vfs::basename(tu.shell.empty() ? "/bin/bash" : tu.shell)};
        if (i < argc) { cmdv.push_back("-c"); cmdv.push_back(cmdline); }
    } else cmdv = operands(argc, argv, i);
    std::string resolved = cmdv[0];
    if (!login && !shell) {
        sh::Shell tmp;
        tmp.import_env(p->env);
        std::string where = tmp.find_in_path(cmdv[0]);
        if (where.empty() && cmdv[0].find('/') == std::string::npos) {
            eprintf("sudo: %s: command not found\n", cmdv[0].c_str());
            return 1;
        }
        if (!where.empty()) resolved = where;
    }
    users::auth_log("sudo", "%8s : TTY=%s ; PWD=%s ; USER=%s ; COMMAND=%s%s%s", me.c_str(), os::ctty()->name.c_str(), p->cwd.c_str(), target.c_str(), login || shell ? "/bin/bash" : resolved.c_str(),
                    login || shell ? "" : " ", login || shell ? "" : util::join(std::vector<std::string>(cmdv.begin() + 1, cmdv.end()), " ").c_str());
    // become the target user (sudo is setuid root, so it may)
    std::string orig_user = me;
    int orig_uid = p->uid, orig_gid = p->gid;
    std::vector<std::string> keep = p->env;
    users::become(p, tu, !preserve);
    if (preserve) p->env = keep, p->setenv("HOME", tu.home), p->setenv("USER", tu.name), p->setenv("LOGNAME", tu.name);
    p->setenv("SUDO_USER", orig_user);
    p->setenv("SUDO_UID", std::to_string(orig_uid));
    p->setenv("SUDO_GID", std::to_string(orig_gid));
    p->setenv("SUDO_COMMAND", login || shell ? "/bin/bash" : resolved + (cmdv.size() > 1 ? " " + util::join(std::vector<std::string>(cmdv.begin() + 1, cmdv.end()), " ") : ""));
    if (!preserve) {
        std::string term;
        for (auto &e : keep) if (!e.compare(0, 5, "TERM=")) term = e.substr(5);
        if (!term.empty()) p->setenv("TERM", term);
    }
    if (login) {
        int e = vfs::chdir(tu.home);
        if (e) vfs::chdir("/");
        std::vector<std::string> a = cmdv;
        std::vector<char *> av;
        for (auto &s : a) av.push_back(&s[0]);
        av.push_back(nullptr);
        return sh::shell_main((int)a.size(), av.data());
    }
    if (shell) {
        std::vector<std::string> a = cmdv;
        std::vector<char *> av;
        for (auto &s : a) av.push_back(&s[0]);
        av.push_back(nullptr);
        return sh::shell_main((int)a.size(), av.data());
    }
    return sh::run_program(cmdv, true);
}

DCMD(su, 20, "run a command with substitute user and group ID")
{
    os::Proc *p = os::self();
    bool login = false, preserve = false;
    std::string target = "root", cmd, shell;
    int i = 1;
    for (; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-" || a == "-l" || a == "--login") login = true;
        else if ((a == "-c" || a == "--command") && i + 1 < argc) cmd = argv[++i];
        else if ((a == "-s" || a == "--shell") && i + 1 < argc) shell = argv[++i];
        else if (a == "-m" || a == "-p" || a == "--preserve-environment") preserve = true;
        else if (a[0] == '-') { eprintf("su: invalid option -- '%s'\n", a.c_str() + 1); return 1; }
        else { target = a; i++; break; }
    }
    users::User tu;
    if (!users::by_name(target, &tu)) { eprintf("su: user %s does not exist or the user entry does not contain all the required fields\n", target.c_str()); return 1; }
    std::string me = users::uname(p->uid);
    if (p->uid != 0) {
        if (!users::has_password(target)) {
            users::Shadow s;
            bool empty = users::get_shadow(target, &s) && s.hash.empty();
            if (!empty) {
                init::read_secret("Password: ");
                os::sleep_ms(2000);
                eprintf("su: Authentication failure\n");
                users::auth_log("su", "pam_unix(su:auth): authentication failure; logname=%s uid=%d euid=0 tty=%s ruser=%s rhost=  user=%s", me.c_str(), p->uid, os::tty_name().c_str(), me.c_str(), target.c_str());
                return 1;
            }
        } else {
            std::string pw = init::read_secret("Password: ");
            if (!users::check_password(target, pw)) {
                os::sleep_ms(2000);
                eprintf("su: Authentication failure\n");
                users::auth_log("su", "pam_unix(su:auth): authentication failure; logname=%s uid=%d euid=0 tty=%s ruser=%s rhost=  user=%s", me.c_str(), p->uid, os::tty_name().c_str(), me.c_str(), target.c_str());
                return 1;
            }
        }
    }
    users::auth_log("su", "(to %s) %s on %s", target.c_str(), me.c_str(), os::ctty()->name.c_str());
    users::auth_log("su", "pam_unix(su:session): session opened for user %s(uid=%d) by %s(uid=%d)", target.c_str(), tu.uid, me.c_str(), p->uid);
    users::become(p, tu, login && !preserve);
    if (!login && !preserve && tu.uid != 0) {}
    if (login) {
        if (vfs::chdir(tu.home)) vfs::chdir("/");
    }
    std::string sh = shell.empty() ? (tu.shell.empty() ? "/bin/bash" : tu.shell) : shell;
    std::string base = vfs::basename(sh);
    if (base == "nologin" || base == "false") { os::printf("This account is currently not available.\n"); return 1; }
    std::vector<std::string> a = {(login ? "-" : "") + base};
    if (!cmd.empty()) { a.push_back("-c"); a.push_back(cmd); }
    for (; i < argc; i++) a.push_back(argv[i]);
    std::vector<char *> av;
    for (auto &s : a) av.push_back(&s[0]);
    av.push_back(nullptr);
    int r = sh::shell_main((int)a.size(), av.data());
    users::auth_log("su", "pam_unix(su:session): session closed for user %s", target.c_str());
    return r;
}

static bool weak(const std::string &pw, std::string *why)
{
    if (pw.size() < 6) { *why = "You must choose a longer password."; return true; }
    return false;
}

DCMD(passwd, 10, "change user password")
{
    os::Proc *p = os::self();
    bool lock = false, unlock = false, del = false, status = false, all = false;
    std::string target;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-l" || a == "--lock") lock = true;
        else if (a == "-u" || a == "--unlock") unlock = true;
        else if (a == "-d" || a == "--delete") del = true;
        else if (a == "-S" || a == "--status") status = true;
        else if (a == "-a" || a == "--all") all = true;
        else if (a[0] != '-') target = a;
        else { eprintf("passwd: unrecognized option '%s'\n", a.c_str()); return 1; }
    }
    std::string me = users::uname(p->uid);
    if (target.empty()) target = me;
    users::User tu;
    if (!users::by_name(target, &tu)) { eprintf("passwd: user '%s' does not exist\n", target.c_str()); return 1; }
    bool root = p->uid == 0;
    if (!root && target != me) { eprintf("passwd: You may not view or modify password information for %s.\n", target.c_str()); return 1; }
    users::AsRoot ar;
    if (status) {
        auto show = [&](const std::string &n) {
            users::Shadow s;
            if (!users::get_shadow(n, &s)) return;
            const char *st = s.hash.empty() ? "NP" : (s.hash[0] == '!' || s.hash[0] == '*') ? "L" : "P";
            time_t t = (time_t)s.lastchg * 86400;
            struct tm tm;
            gmtime_r(&t, &tm);
            char b[16];
            strftime(b, sizeof b, "%m/%d/%Y", &tm);
            os::printf("%s %s %s %ld %ld %ld -1\n", n.c_str(), st, s.lastchg ? b : "01/01/1970", s.min, s.max, s.warn);
        };
        if (all && root) for (auto &u : users::all_users()) show(u.name);
        else show(target);
        return 0;
    }
    if (lock || unlock || del) {
        if (!root) { eprintf("passwd: Permission denied.\n"); return 1; }
        if (del) {
            users::set_password(target, "x");
            // an empty field: no password at all
            std::string d;
            vfs::read_file("/etc/shadow", &d);
            std::string out2;
            for (auto &l : util::split(d, '\n')) {
                if (l.empty()) continue;
                auto f = util::split(l, ':');
                if (f[0] == target && f.size() > 1) f[1] = "";
                out2 += util::join(f, ":") + "\n";
            }
            vfs::write_file("/etc/shadow", out2, false, 0640);
        } else users::lock_password(target, lock);
        os::printf("passwd: password changed.\n");
        users::auth_log("passwd", "password for '%s' %s by '%s'", target.c_str(), lock ? "locked" : unlock ? "unlocked" : "deleted", me.c_str());
        return 0;
    }
    os::printf("Changing password for %s.\n", target.c_str());
    if (!root && users::has_password(target)) {
        std::string cur = init::read_secret("Current password: ");
        if (!users::check_password(target, cur)) {
            os::sleep_ms(2000);
            eprintf("passwd: Authentication token manipulation error\npasswd: password unchanged\n");
            users::auth_log("passwd", "pam_unix(passwd:chauthtok): authentication failure; logname=%s uid=%d euid=0 tty=%s ruser= rhost=  user=%s", me.c_str(), p->uid, vfs::basename(os::tty_name()).c_str(), target.c_str());
            return 10;
        }
    }
    for (int tries = 0; tries < 3; tries++) {
        std::string a = init::read_secret("New password: ");
        std::string why;
        if (weak(a, &why)) {
            if (!root) { os::printf("%s\n", why.c_str()); continue; }
            os::printf("BAD PASSWORD: %s\n", why.c_str());
        }
        std::string b = init::read_secret("Retype new password: ");
        if (a != b) { os::printf("Sorry, passwords do not match.\n"); continue; }
        if (users::set_password(target, a)) { eprintf("passwd: Authentication token manipulation error\npasswd: password unchanged\n"); return 10; }
        os::printf("passwd: password updated successfully\n");
        users::auth_log("passwd", "pam_unix(passwd:chauthtok): password changed for %s", target.c_str());
        return 0;
    }
    eprintf("passwd: Have exhausted maximum number of retries for service\npasswd: password unchanged\n");
    return 10;
}

DCMD(login, 20, "begin session on the system")
{
    if (os::self()->euid != 0) { eprintf("login: Cannot possibly work without effective root\n"); return 1; }
    return init::login_session(false);
}

DCMD(useradd, 10, "create a new user or update default new user information")
{
    if (need_root("useradd")) return 1;
    users::User u;
    bool home = false;
    std::vector<std::string> groups;
    os::Getopt g(argc, argv, "md:s:g:G:u:c:MrN", "create-home=m,home-dir:=d,shell:=s,gid:=g,groups:=G,uid:=u,comment:=c,no-create-home=M,system=r,no-user-group=N");
    int c;
    bool system = false;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'm': home = true; break;
            case 'M': home = false; break;
            case 'd': u.home = g.arg; break;
            case 's': u.shell = g.arg; break;
            case 'g': u.gid = users::parse_gid(g.arg); if (u.gid < 0) { eprintf("useradd: group '%s' does not exist\n", g.arg); return 6; } break;
            case 'G': groups = util::split(g.arg, ','); break;
            case 'u': u.uid = atoi(g.arg); break;
            case 'c': u.gecos = g.arg; break;
            case 'r': system = true; break;
            case 'N': u.gid = 100; break;
            default: return 2;
        }
    }
    if (g.ind >= argc) { eprintf("Usage: useradd [options] LOGIN\n"); return 2; }
    u.name = argv[g.ind];
    if (!sh::valid_name(u.name) && u.name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos) { eprintf("useradd: invalid user name '%s'\n", u.name.c_str()); return 3; }
    if (u.shell.empty()) u.shell = "/bin/sh";
    if (system && u.uid < 0) {
        int id = 100;
        users::User x;
        while (users::by_uid(id, &x)) id++;
        u.uid = id;
    }
    for (auto &gr : groups) { users::Group x; if (!users::group_by_name(gr, &x)) { eprintf("useradd: group '%s' does not exist\n", gr.c_str()); return 6; } }
    int e = users::add_user(u, home, groups);
    if (e == -EEXIST) { eprintf("useradd: user '%s' already exists\n", u.name.c_str()); return 9; }
    if (e) { eprintf("useradd: %s\n", os::errstr(e)); return 1; }
    users::auth_log("useradd", "new user: name=%s, UID=%d, GID=%d, home=%s, shell=%s, from=%s", u.name.c_str(), users::parse_uid(u.name), u.gid, u.home.empty() ? ("/home/" + u.name).c_str() : u.home.c_str(), u.shell.c_str(), os::tty_name().c_str());
    return 0;
}

DCMD(adduser, 14, "add a user to the system (interactive)")
{
    if (need_root("adduser")) return 1;
    std::vector<std::string> ops;
    for (int i = 1; i < argc; i++) if (argv[i][0] != '-') ops.push_back(argv[i]);
    if (ops.size() == 2) {
        // adduser USER GROUP
        int e = users::add_to_group(ops[0], ops[1]);
        if (e) { eprintf("adduser: The group `%s' does not exist.\n", ops[1].c_str()); return 1; }
        os::printf("Adding user `%s' to group `%s' ...\nDone.\n", ops[0].c_str(), ops[1].c_str());
        return 0;
    }
    if (ops.empty()) { eprintf("adduser: Only one or two names allowed.\n"); return 1; }
    users::User u;
    u.name = ops[0];
    u.shell = "/bin/bash";
    os::printf("info: Adding user `%s' ...\ninfo: Adding new group `%s' ...\ninfo: Creating home directory `/home/%s' ...\ninfo: Copying files from `/etc/skel' ...\n",
               u.name.c_str(), u.name.c_str(), u.name.c_str());
    int e = users::add_user(u, true, {"users"});
    if (e == -EEXIST) { eprintf("fatal: The user `%s' already exists.\n", u.name.c_str()); return 1; }
    if (e) { eprintf("adduser: %s\n", os::errstr(e)); return 1; }
    for (;;) {
        std::string a = init::read_secret("New password: ");
        std::string b = init::read_secret("Retype new password: ");
        if (a != b) { os::printf("Sorry, passwords do not match.\npasswd: Authentication token manipulation error\npasswd: password unchanged\nTry again? [y/N] "); os::flush(); char c = 0, x; os::tty()->read(&c, 1); while (c != '\n' && os::tty()->read(&x, 1) == 1 && x != '\n') {} if (c == 'y' || c == 'Y') continue; break; }
        users::set_password(u.name, a);
        os::printf("passwd: password updated successfully\n");
        break;
    }
    os::printf("Changing the user information for %s\nEnter the new value, or press ENTER for the default\n", u.name.c_str());
    os::Reader rd(0);
    std::string full, l;
    os::printf("\tFull Name []: ");
    os::flush();
    rd.getline(full);
    for (const char *q : {"\tRoom Number []: ", "\tWork Phone []: ", "\tHome Phone []: ", "\tOther []: "}) { os::printf("%s", q); os::flush(); rd.getline(l); }
    users::User ch;
    ch.gecos = full + ",,,";
    users::mod_user(u.name, ch);
    os::printf("Is the information correct? [Y/n] y\ninfo: Adding user `%s' to supplemental / extra groups `users' ...\n", u.name.c_str());
    users::auth_log("adduser", "new user: name=%s, UID=%d", u.name.c_str(), users::parse_uid(u.name));
    return 0;
}

DCMD(userdel, 10, "delete a user account and related files")
{
    if (need_root("userdel")) return 1;
    bool rm = false;
    std::string name;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-r") || !strcmp(argv[i], "--remove")) rm = true;
        else if (!strcmp(argv[i], "-f")) {}
        else name = argv[i];
    }
    if (name.empty()) { eprintf("Usage: userdel [options] LOGIN\n"); return 2; }
    if (name == "root") { eprintf("userdel: cannot remove the root account\n"); return 8; }
    int e = users::del_user(name, rm);
    if (e == -ENOENT) { eprintf("userdel: user '%s' does not exist\n", name.c_str()); return 6; }
    if (e) { eprintf("userdel: %s\n", os::errstr(e)); return 1; }
    users::auth_log("userdel", "delete user '%s'", name.c_str());
    return 0;
}
DCMD_ALIAS(deluser_, "deluser", cmd_userdel, 10, "remove a user from the system")

DCMD(usermod, 10, "modify a user account")
{
    if (need_root("usermod")) return 1;
    users::User ch;
    std::vector<std::string> groups;
    bool append = false, have_groups = false, lock = false, unlock = false;
    os::Getopt g(argc, argv, "aG:s:d:l:c:g:u:LUm", "append=a,groups:=G,shell:=s,home:=d,login:=l,comment:=c,gid:=g,uid:=u,lock=L,unlock=U,move-home=m");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'a': append = true; break;
            case 'G': groups = util::split(g.arg, ','); have_groups = true; break;
            case 's': ch.shell = g.arg; break;
            case 'd': ch.home = g.arg; break;
            case 'l': ch.name = g.arg; break;
            case 'c': ch.gecos = g.arg; break;
            case 'g': ch.gid = users::parse_gid(g.arg); if (ch.gid < 0) { eprintf("usermod: group '%s' does not exist\n", g.arg); return 6; } break;
            case 'u': ch.uid = atoi(g.arg); break;
            case 'L': lock = true; break;
            case 'U': unlock = true; break;
            case 'm': break;
            default: return 2;
        }
    }
    if (g.ind >= argc) { eprintf("Usage: usermod [options] LOGIN\n"); return 2; }
    std::string name = argv[g.ind];
    users::User u;
    if (!users::by_name(name, &u)) { eprintf("usermod: user '%s' does not exist\n", name.c_str()); return 6; }
    if (have_groups) {
        for (auto &gr : groups) { users::Group x; if (!users::group_by_name(gr, &x)) { eprintf("usermod: group '%s' does not exist\n", gr.c_str()); return 6; } }
        if (append) for (auto &gr : groups) users::add_to_group(name, gr);
        else users::set_groups(name, groups);
        users::auth_log("usermod", "add '%s' to group%s '%s'", name.c_str(), groups.size() > 1 ? "s" : "", util::join(groups, ",").c_str());
    }
    if (lock || unlock) users::lock_password(name, lock);
    if (!ch.name.empty() || !ch.shell.empty() || !ch.home.empty() || !ch.gecos.empty() || ch.gid >= 0 || ch.uid >= 0) users::mod_user(name, ch);
    return 0;
}

DCMD(groupadd, 8, "create a new group")
{
    if (need_root("groupadd")) return 1;
    int gid = -1;
    std::string name;
    for (int i = 1; i < argc; i++) {
        if ((!strcmp(argv[i], "-g") || !strcmp(argv[i], "--gid")) && i + 1 < argc) gid = atoi(argv[++i]);
        else if (argv[i][0] != '-') name = argv[i];
    }
    if (name.empty()) { eprintf("Usage: groupadd [options] GROUP\n"); return 2; }
    int e = users::add_group(name, gid);
    if (e == -EEXIST) { eprintf("groupadd: group '%s' already exists\n", name.c_str()); return 9; }
    if (e) { eprintf("groupadd: %s\n", os::errstr(e)); return 1; }
    users::auth_log("groupadd", "group added to /etc/group: name=%s, GID=%d", name.c_str(), users::parse_gid(name));
    return 0;
}

DCMD(groupdel, 8, "delete a group")
{
    if (need_root("groupdel")) return 1;
    if (argc < 2) { eprintf("Usage: groupdel [options] GROUP\n"); return 2; }
    int e = users::del_group(argv[argc - 1]);
    if (e) { eprintf("groupdel: group '%s' does not exist\n", argv[argc - 1]); return 6; }
    return 0;
}

DCMD(gpasswd, 8, "administer /etc/group")
{
    if (need_root("gpasswd")) return 1;
    if (argc == 4 && (!strcmp(argv[1], "-a") || !strcmp(argv[1], "--add"))) {
        if (users::add_to_group(argv[2], argv[3])) { eprintf("gpasswd: group '%s' does not exist in /etc/group\n", argv[3]); return 3; }
        os::printf("Adding user %s to group %s\n", argv[2], argv[3]);
        return 0;
    }
    if (argc == 4 && (!strcmp(argv[1], "-d") || !strcmp(argv[1], "--delete"))) {
        users::User u;
        if (!users::by_name(argv[2], &u)) { eprintf("gpasswd: user '%s' does not exist\n", argv[2]); return 3; }
        std::vector<std::string> keep;
        for (int g : users::groups_of(argv[2], -1)) { std::string n = users::gname(g); if (n != argv[3]) keep.push_back(n); }
        users::set_groups(argv[2], keep);
        os::printf("Removing user %s from group %s\n", argv[2], argv[3]);
        return 0;
    }
    eprintf("Usage: gpasswd [option] GROUP\n  -a, --add USER    add USER to GROUP\n  -d, --delete USER remove USER from GROUP\n");
    return 2;
}

DCMD(chpasswd, 10, "update passwords in batch mode")
{
    if (need_root("chpasswd")) return 1;
    os::Reader rd(0);
    std::string l;
    int r = 0;
    while (rd.getline(l)) {
        size_t c = l.find(':');
        if (c == std::string::npos) { eprintf("chpasswd: line '%s' is missing the password\n", l.c_str()); r = 1; continue; }
        if (users::set_password(l.substr(0, c), l.substr(c + 1))) { eprintf("chpasswd: user '%s' does not exist\n", l.substr(0, c).c_str()); r = 1; }
    }
    return r;
}

DCMD(chsh, 8, "change login shell")
{
    os::Proc *p = os::self();
    std::string shell, user = users::uname(p->uid);
    for (int i = 1; i < argc; i++) {
        if ((!strcmp(argv[i], "-s") || !strcmp(argv[i], "--shell")) && i + 1 < argc) shell = argv[++i];
        else if (argv[i][0] != '-') user = argv[i];
    }
    if (p->uid != 0 && user != users::uname(p->uid)) { eprintf("chsh: You may not change the shell for '%s'.\n", user.c_str()); return 1; }
    if (shell.empty()) {
        users::User u;
        users::by_name(user, &u);
        os::printf("Changing the login shell for %s\nEnter the new value, or press ENTER for the default\n\tLogin Shell [%s]: ", user.c_str(), u.shell.c_str());
        os::flush();
        os::Reader rd(0);
        rd.getline(shell);
        if (shell.empty()) return 0;
    }
    std::string shells;
    vfs::read_file("/etc/shells", &shells);
    if (shells.find(shell + "\n") == std::string::npos && p->uid != 0) { eprintf("chsh: %s is an invalid shell\n", shell.c_str()); return 1; }
    users::AsRoot ar;
    users::User ch;
    ch.shell = shell;
    users::mod_user(user, ch);
    return 0;
}

DCMD(lastb, 8, "show a listing of last bad login attempts")
{
    if (os::self()->euid != 0) { eprintf("lastb: cannot open /var/log/btmp: Permission denied\n"); return 1; }
    std::string d;
    vfs::read_file("/var/log/btmp", &d);
    auto ls = util::split(d, '\n');
    for (size_t i = ls.size(); i-- > 0;) {
        auto f = util::split(ls[i], ' ');
        if (f.size() < 4) continue;
        time_t t = (time_t)atoll(f[3].c_str());
        struct tm tm;
        localtime_r(&t, &tm);
        char b[32];
        strftime(b, sizeof b, "%a %b %e %H:%M", &tm);
        os::printf("%-8s %-12s %-16s %s - %s  (00:00)\n", f[0].c_str(), f[1].c_str(), "", b, b + 11);
    }
    os::printf("\nbtmp begins %s\n", "");
    return 0;
}
