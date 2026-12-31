// The system monitor: what's running, the processors, memory, the network and the link between the cores.
#include "wm.h"
#include "core1.h"
#include "net.h"
#include "os.h"
#include "port.h"
#include "procfs.h"
#include "users.h"
#include <signal.h>
#include <string.h>
#include <algorithm>
#include <map>

using namespace wm;

namespace {
constexpr int N = 90;
struct Graph {
    float v[N] = {};
    int n = 0;
    void add(float x) { memmove(v, v + 1, sizeof v - sizeof *v); v[N - 1] = x; if (n < N) n++; }
    float now() const { return v[N - 1]; }
    float most() const { float m = 0; for (float x : v) m = std::max(m, x); return m; }
};
struct Row { int pid; std::string name, what, user; float cpu; size_t mem; char st; bool gui, own; };

struct Monitor : App {
    int tab = 0;
    Graph cpu[2], mem, down, up, link;
    std::vector<Row> rows;
    std::map<std::string, uint64_t> was;
    std::map<int, uint64_t> pwas;
    uint64_t at = 0, rx = 0, tx = 0, lb = 0;
    ListState st;
    int sort = 0, chosen = 0;

    void opened(const std::string &) override { ui.focus("procs"); sample(); }
    std::map<std::string, std::string> names;
    int period() override { return 1000; }
    bool tick() override { sample(); return true; }

    void sample()
    {
        uint64_t total;
        const auto ts = port::tasks(&total);
        const uint64_t now = os::micros();
        const double dt = at ? (double)(now - at) : 0;
        std::map<std::string, uint64_t> is;
        for (auto &t : ts) is[t.name] = t.run_us;
        if (dt > 0) {
            for (int c = 0; c < 2; c++) {
                const std::string id = "IDLE" + std::to_string(c);
                float busy = is.count(id) && was.count(id) ? 100 - (float)((double)(is[id] - was[id]) * 100 / dt) : 0;
                cpu[c].add(std::max(0.0f, std::min(100.0f, busy)));
            }
            uint64_t r = 0, t = 0;
            for (auto &i : net::ifaces()) if (!i.loopback) r += i.rx_bytes, t += i.tx_bytes;
            if (rx) down.add((float)((double)(r - rx) * 1e6 / dt)), up.add((float)((double)(t - tx) * 1e6 / dt));
            rx = r, tx = t;
            const auto c = c1::status();
            const uint64_t l = (uint64_t)c.rx + c.tx;
            if (lb && l >= lb) link.add((float)((double)(l - lb) * 1e6 / dt));
            lb = l;
        }
        const auto m = port::mem();
        mem.add(m.total ? 100.0f * (float)(m.total - m.free) / (float)m.total : 0);
        rows.clear();
        os::proc_lock();
        for (int p : os::pids()) {
            os::Proc *q = os::find(p);
            if (!q) continue;
            const uint64_t c = q->thread ? port::thread_cpu_us(q->thread) : 0;
            const float pct = dt > 0 && pwas.count(p) && c >= pwas[p] ? (float)((double)(c - pwas[p]) * 100 / dt) : 0;
            pwas[p] = c;
            rows.push_back({p, q->comm, q->cmdline, std::to_string(q->uid), pct, q->stack, q->state == os::St::STOP ? 'T' : q->state == os::St::RUN ? 'R' : 'S', q->gui, q->uid != 0});
        }
        os::proc_unlock();
        for (auto &r : rows) {
            std::string &n = names[r.user];   // looking one up reads /etc/passwd from flash
            if (n.empty()) n = users::uname(atoi(r.user.c_str()));
            r.user = n;
        }
        std::stable_sort(rows.begin(), rows.end(), [&](const Row &a, const Row &b) { return sort == 1 ? a.name < b.name : sort == 2 ? a.mem > b.mem : a.cpu != b.cpu ? a.cpu > b.cpu : a.pid > b.pid; });
        was = is, at = now;
    }

    void graph(Rect r, const Graph &a, const Graph *b, float top, Color ca, Color cb)
    {
        ui.g.round(r, RAD, th.panel);
        const Rect in = r.in(1, 4);
        if (top < 1) top = 1;
        auto y = [&](float v) { return (float)in.b() - v / top * (float)in.h; };
        for (int i = 1; i < N; i++) {
            const float x0 = (float)in.x + (float)(i - 1) * (float)in.w / (N - 1), x1 = (float)in.x + (float)i * (float)in.w / (N - 1);
            if (i >= N - a.n + 1) { for (int x = (int)x0; x < (int)x1; x++) { const float v = a.v[i - 1] + (a.v[i] - a.v[i - 1]) * ((float)x - x0) / (x1 - x0); const int yy = (int)y(v); ui.g.tint({x, yy, 1, in.b() - yy}, ca, 5); } ui.g.line(x0, y(a.v[i - 1]), x1, y(a.v[i]), 1.4f, ca); }
            if (b && i >= N - b->n + 1) ui.g.line(x0, y(b->v[i - 1]), x1, y(b->v[i]), 1.4f, cb);
        }
    }
    static std::string rate(float v) { return os::human((uint64_t)v) + "/s"; }
    static std::string pct(float v) { return std::to_string((int)(v + 0.5f)) + "%"; }

    void view() override
    {
        Rect r = ui.body();
        if (ui.tabs(r.top(30), {"Now", "Processes", "Network"}, &tab)) lower_dirty();
        ui.first("procs");
        const Color c2 = th.good;
        if (tab == 0) {
            if (!ui.drawing) return;
            const auto m = port::mem();
            Rect a = r.in(8, 4);
            auto head = [&](Rect q, const char *t, const std::string &v, Color c, const std::string &v2 = "") { const int w = ui.g.text(q.x, q.y, t, F12B, th.text); if (!v2.empty()) { const int k = text_w(v2, F10); ui.g.text(q.r() - k, q.y + 2, v2, F10, c2); q.w -= k + 10; } ui.g.text(q.r() - text_w(v, F10), q.y + 2, v, F10, c); (void)w; };
            head(a.top(17), "Processors", "Core 0  " + pct(cpu[0].now()), th.accent, "Core 1  " + pct(cpu[1].now()));
            graph(a.top(72), cpu[0], &cpu[1], 100, th.accent, c2);
            a.top(6);
            head(a.top(17), "Memory", os::human(m.total - m.free) + " of " + os::human(m.total) + " used", th.accent);
            graph(a.top(44), mem, nullptr, 100, th.accent, c2);
            a.top(4);
            ui.g.text(a.x, a.y, os::format("%zu processes, up %u:%02u", rows.size(), (unsigned)(os::millis() / 3600000), (unsigned)(os::millis() / 60000 % 60)), F10, th.dim);
        } else if (tab == 1) {
            int held = -1;
            Rect h = r.top(20);
            if (ui.drawing) { ui.g.text_in(h.in(12, 0), "Name", F10, sort == 1 ? th.accent : th.faint); ui.g.text_in({ui.w - 170, h.y, 50, h.h}, "User", F10, th.faint); ui.g.text_in({ui.w - 104, h.y, 42, h.h}, "CPU", F10, sort == 0 ? th.accent : th.faint, RIGHT); ui.g.text_in({ui.w - 58, h.y, 48, h.h}, "Stack", F10, sort == 2 ? th.accent : th.faint, RIGHT); }
            if (ui.hit(ui.id("sortn"), {0, h.y, ui.w - 170, h.h}, false).click) sort = 1, sample();
            if (ui.hit(ui.id("sortc"), {ui.w - 110, h.y, 50, h.h}, false).click) sort = 0, sample();
            if (ui.hit(ui.id("sortm"), {ui.w - 60, h.y, 60, h.h}, false).click) sort = 2, sample();
            const int hit = ui.list("procs", r, (int)rows.size(), 26, st, [&](int i, Rect q, bool sel) {
                const Row &p = rows[(size_t)i];
                if (!ui.drawing) return;
                if (sel) ui.g.round(q.in(4, 1), RAD, th.sel);
                const AppInfo *a = p.gui ? find_app(p.name) : nullptr;
                ui.g.icon(q.x + 12, q.y + 5, a ? a->icon : I_CHIP, sel ? th.accent : a ? th.dim : th.faint);
                ui.g.text_in({q.x + 34, q.y, ui.w - 210, q.h}, p.name, F12, p.st == 'T' ? th.faint : th.text);
                ui.g.text_in({ui.w - 170, q.y, 60, q.h}, p.user, F10, th.dim);
                ui.g.text_in({ui.w - 104, q.y, 42, q.h}, os::format("%.1f", p.cpu), F10, p.cpu > 50 ? th.warn : th.text, RIGHT);
                ui.g.text_in({ui.w - 58, q.y, 48, q.h}, os::human(p.mem), F10, th.dim, RIGHT);
            }, &held);
            const int k = hit >= 0 ? hit : held;
            if (k >= 0) { chosen = rows[(size_t)k].pid; ui.open_menu("proc", rows[(size_t)k].name + ", process " + std::to_string(chosen), {rows[(size_t)k].st == 'T' ? "Carry on" : "Pause", "Stop", "Force it to stop"}, {rows[(size_t)k].st == 'T' ? I_PLAY : I_PAUSE, I_STOP, I_CLOSE}); }
        } else {
            if (!ui.drawing) return;
            Rect a = r.in(8, 4);
            const float top = std::max(1024.0f, std::max(down.most(), up.most()));
            ui.g.text(a.x, a.y, "Wi-Fi", F12B, th.text);
            const std::string u = "Up " + rate(up.now()), d = "Down " + rate(down.now());
            ui.g.text(a.r() - text_w(u, F10), a.y + 2, u, F10, c2);
            ui.g.text(a.r() - text_w(u, F10) - 12 - text_w(d, F10), a.y + 2, d, F10, th.accent);
            a.top(17);
            graph(a.top(62), down, &up, top, th.accent, c2);
            a.top(6);
            const auto c = c1::status();
            ui.g.text(a.x, a.y, "Between the cores", F12B, th.text);
            const std::string l = rate(link.now());
            ui.g.text(a.r() - text_w(l, F10), a.y + 2, l, F10, th.accent);
            a.top(17);
            graph(a.top(40), link, nullptr, std::max(20000.0f, link.most()), th.accent, c2);
            a.top(4);
            ui.g.text(a.x, a.y, os::format("%u damaged, %u asked again, Core 1 up %u:%02u, %s free there", (unsigned)c.bad, (unsigned)c.resent, (unsigned)(c.up_s / 3600), (unsigned)(c.up_s / 60 % 60), os::human(c.free_ram).c_str()), F10, th.dim, a.w);
        }
        int i;
        if (ui.picked("proc", &i)) {
            const int e = os::kill(chosen, i == 0 ? (std::any_of(rows.begin(), rows.end(), [&](const Row &r) { return r.pid == chosen && r.st == 'T'; }) ? os::sig::CONT : os::sig::STOP) : i == 1 ? os::sig::TERM : os::sig::KILL);
            if (e) toast(os::errstr(e), I_WARNING);
            sample();
        }
    }
    std::vector<Hint> hints() override { return {{"Alt 1 2 3", "Pages"}, {"arrows", "Move"}, {"Enter", "Pause or stop"}}; }
};
}  // namespace
TANDEM_APP(monitor, "Monitor", I_MONITOR, 0xFF6B5E, Monitor, 12, 8, false, "Processes, processors, memory and the network")
