// X-Ray, Threads: Core 2's two processors as suns, and every thread in orbit round the one it runs on. The busier, the nearer,
// the bigger and the faster; one that may run on either flies round both.
#include "xray/xr.h"
#include "core1.h"
#include "os.h"
#include <algorithm>

using namespace xr;

namespace {
struct Known { const char *name, *what; Color c; };
const Known KNOWN[] = {
    {"core1-link", "Reads every byte that comes up the cable from Core 1", BLUE}, {"core1", "Greets Core 1 twice a second, and tells it the time", BLUE}, {"desktop", "Puts the windows on both screens, and moves the focus", GREEN},
    {"xray", "This app: it draws what you're looking at", TEXT}, {"xray-wire", "This app's Link page, asking questions", TEXT}, {"wifi", "The radio's driver", PINK}, {"tiT", "The network: TCP, UDP and IP (lwIP)", PINK},
    {"sys_evt", "Passes news round, such as an address on Wi-Fi", PINK}, {"NetworkManager", "Joins the networks you know", PINK}, {"esp_timer", "Whatever has to happen at a certain moment", VIOLET}, {"Tmr Svc", "The small kernel's own timers", VIOLET},
    {"ipc0", "Lets processor 1 ask something of processor 0", VIOLET}, {"ipc1", "Lets processor 0 ask something of processor 1", VIOLET}, {"reaper", "Tidies up after threads that have ended", VIOLET}, {"main", "The start: it brought all this up", VIOLET},
    {"touch", "Asks the glass where your finger is", GREEN}, {"rally-car", "Rally's physics, 500 steps a second", RED}, {"rally-draw", "Half of each picture in Rally", RED}, {"rally-sound", "Rally's engine note", RED},
};
struct Orbit {
    std::string name;
    float cpu = 0, r = 60, phase = 0, x = 0, y = 0, size = 2;
    uint64_t run = 0;
    int core = -1, prio = 0;
    uint32_t stack = 0;
    char state = 'S';
    Color c = DIM;
    const char *what = nullptr;
    bool seen = false;
};

struct Threads : Page {
    std::vector<Orbit> v;                 // the busiest first
    float load[2] = {}, shown[2] = {};
    uint64_t idle[2] = {}, at = 0;
    uint32_t sampled = 0, last = 0;
    std::string sel;
    bool chosen = false;
    explicit Threads(wm::App &a) : Page(a) { sample(); }

    void sample()
    {
        uint64_t total;
        const uint64_t now = os::micros();
        const float dt = at ? (float)(now - at) : 0;
        at = now;
        for (auto &o : v) o.seen = false;
        for (auto &t : port::tasks(&total)) {
            if (t.name == "IDLE0" || t.name == "IDLE1") {
                const int c = t.name[4] - '0';
                if (dt > 0) load[c] = std::min(1.0f, std::max(0.0f, 1 - (float)(t.run_us - idle[c]) / dt));
                idle[c] = t.run_us;
                continue;
            }
            Orbit *o = nullptr;
            for (auto &q : v) if (!q.seen && q.name == t.name) { o = &q; break; }
            if (!o) {
                v.push_back({});
                o = &v.back();
                o->name = t.name, o->run = t.run_us;
                uint32_t h = 2166136261u;
                for (char c : t.name) h = (h ^ (uint8_t)c) * 16777619u;
                o->phase = (float)(h % 6283) / 1000;
                for (auto &k : KNOWN) if (t.name == k.name) o->what = k.what, o->c = k.c;
                if (!o->what) if (auto *a = wm::find_app(t.name)) o->what = a->about, o->c = hex(a->color);
            }
            const float c = dt > 0 && t.run_us >= o->run ? (float)(t.run_us - o->run) / dt : 0;
            o->cpu += (c - o->cpu) * (dt > 0 ? 0.6f : 1), o->run = t.run_us, o->core = t.core, o->prio = t.prio, o->stack = t.stack_free, o->state = t.state, o->seen = true;
        }
        v.erase(std::remove_if(v.begin(), v.end(), [](const Orbit &o) { return !o.seen; }), v.end());
        std::stable_sort(v.begin(), v.end(), [](const Orbit &a, const Orbit &b) { return a.cpu > b.cpu; });
        if ((!find(sel) || !chosen) && !v.empty()) sel = v[0].name, chosen = dt > 0;   // the busiest, to begin with
    }
    Orbit *find(const std::string &n) { for (auto &o : v) if (o.name == n) return &o; return nullptr; }
    void tick(uint32_t now) override { if (now - sampled > 600) sampled = now, sample(), app.lower_dirty(); }
    int lower_every() override { return 250; }

    void place(const Orbit &o, float ph, float cx, float cy, float dx, float ry, float *x, float *y) const
    {
        const float s = sinf(ph), c = cosf(ph);
        if (o.core >= 0) { *x = cx + (o.core ? dx : -dx) + c * o.r * dx * 0.92f, *y = cy + s * o.r * ry; return; }
        // round both: an eight lying on its side
        *x = cx + c * dx * (1.25f + 0.62f * o.r), *y = cy + s * c * ry * (0.75f + 0.9f * o.r);
    }
    static Rect label(const Orbit &o, Rect r, bool big)
    {
        const int w = text_w(o.name, big ? F12B : F10);
        return {std::min(r.r() - w - 4, std::max(r.x + 4, (int)(o.x + o.size + 4))), (int)o.y - 7, w, 14};
    }
    void view(Rect r) override
    {
        if (!v.empty()) {
            int i = 0;
            while (i < (int)v.size() && v[(size_t)i].name != sel) i++;
            const int was = i;
            if (ui.key(K_RIGHT) || ui.key(K_DOWN)) i++;
            if (ui.key(K_LEFT) || ui.key(K_UP)) i--;
            if (i != was) chosen = true, sel = v[(size_t)((i + (int)v.size()) % (int)v.size())].name, app.lower_dirty();
        }
        if (!ui.drawing) return;
        const uint32_t now = ui.now;
        const float dt = last ? std::min(0.1f, (float)(now - last) / 1000) : 0.016f, k = 1 - expf(-dt * 3);
        last = now;
        const float cx = (float)r.cx(), cy = (float)r.cy() + 2, dx = (float)r.w * 0.245f, ry = (float)r.h / 2 - 14;
        for (size_t i = 0; i < v.size(); i++) {
            Orbit &o = v[i];
            const float f = (float)i / (float)std::max<size_t>(8, v.size());
            o.r += ((0.5f + 0.5f * f) - o.r) * k;
            o.size += ((1.7f + 7.5f * sqrtf(std::min(1.0f, o.cpu))) - o.size) * k;
            o.phase += dt * (0.12f + 3.2f * sqrtf(std::min(1.0f, o.cpu)));
            if (o.phase > 6.2832f) o.phase -= 6.2832f;
            place(o, o.phase, cx, cy, dx, ry, &o.x, &o.y);
        }
        for (int c = 0; c < 2; c++) shown[c] += (load[c] - shown[c]) * k;
        struct Dot { float x, y; };
        static constexpr int TAIL = 7;
        std::vector<Dot> tail(v.size() * TAIL);
        for (size_t i = 0; i < v.size(); i++) for (int t = 0; t < TAIL; t++) { Dot &d = tail[i * TAIL + (size_t)t]; place(v[i], v[i].phase - (float)(t + 1) * (0.05f + 0.1f * std::min(1.0f, sqrtf(v[i].cpu))), cx, cy, dx, ry, &d.x, &d.y); }
        const Orbit *so = find(sel);
        Dot path[49];
        if (so) for (int i = 0; i < 49; i++) place(*so, (float)i * 6.2832f / 48, cx, cy, dx, ry, &path[i].x, &path[i].y);
        paint(r, [&](Gfx &g) {
            g.fill(r, BG);
            if (so) for (int i = 0; i < 48; i++) g.line(path[i].x, path[i].y, path[i + 1].x, path[i + 1].y, 1, grey(so->c, 9));
            for (int c = 0; c < 2; c++) {
                const float x = cx + (c ? dx : -dx), R = 15 + 6 * shown[c];
                const Color hot = mix(hex(0xE0701C), hex(0xFFE48C), (int)(shown[c] * 32));
                for (int k = 4; k > 0; k--) g.circle(x, cy, R + (float)k * (2.5f + 3 * shown[c]), grey(hot, 7 - k));
                g.circle(x, cy, R, hot);
                g.text_in({(int)x - 20, (int)cy - 14, 40, 16}, std::to_string((int)(shown[c] * 100 + 0.5f)), F16, BG, CENTER);
                g.text_in({(int)x - 20, (int)cy + 1, 40, 12}, "%", F10, BG, CENTER);
            }
            for (size_t i = v.size(); i-- > 0;) {
                const Orbit &o = v[i];
                for (int t = TAIL; t-- > 0;) { const Dot &d = tail[i * TAIL + (size_t)t]; g.circle(d.x, d.y, o.size * (0.85f - 0.09f * (float)t), grey(o.c, 11 - t)); }
                g.circle(o.x, o.y, o.size, o.c);
                if (o.name == sel) g.circle(o.x, o.y, o.size * 0.5f, mix(o.c, 0xFFFF, 26));
            }
            int named = 0;
            Rect taken[4];
            if (so) taken[0] = label(*so, r, true);
            for (auto &o : v) {
                const bool s = o.name == sel;
                if (!s && named >= 3) continue;
                if (!s) named++;
                const Rect q = label(o, r, s);
                bool free = true;
                for (int c = 0; c < 2 && !s; c++) free &= q.meet({(int)(cx + (c ? dx : -dx)) - 22, (int)cy - 22, 44, 44}).empty();
                if (!s) { for (auto &t : taken) free &= t.meet(q).empty(); taken[named] = free ? q : Rect(); }
                if (free) g.text(q.x, q.y, o.name, s ? F12B : F10, s ? TEXT : DIM);
            }
            g.text(r.x + 8, r.y + 5, "Processor 0", F10, FAINT);
            g.text_in({r.r() - 108, r.y + 5, 100, 13}, "Processor 1", F10, FAINT, RIGHT);
            g.text_in({r.x + 8, r.b() - 18, r.w - 16, 13}, std::to_string(v.size()) + " threads", F10, FAINT, CENTER);
        });
    }
    bool touch(const Event &e) override
    {
        if (e.t != Event::DOWN) return true;
        chosen = true;
        float best = 40 * 40;
        for (auto &o : v) { const float d = (o.x - (float)e.x) * (o.x - (float)e.x) + (o.y - (float)e.y) * (o.y - (float)e.y); if (d < best) best = d, sel = o.name; }
        app.lower_dirty();
        return true;
    }
    void lower(Gfx &g) override
    {
        const Orbit *o = find(sel);
        if (!o) return;
        head(g, I_CHIP, o->name, o->core < 0 ? "on either" : o->core ? "on processor 1" : "on processor 0", o->c);
        g.wrap({8, 23, 226, 30}, o->what ? o->what : "A thread some program started", F12, TEXT);
        g.text(8, 55, os::format("%.1f%%", o->cpu * 100), F16, o->c);
        g.text_in({70, 56, 164, 16}, os::format("rank %d, ", o->prio) + os::human(o->stack) + " of stack untouched", F10, DIM, RIGHT);
        int y = 77;
        for (size_t i = 0; i < v.size() && i < 4; i++, y += 14) {
            const Orbit &q = v[i];
            g.text(8, y, q.name, F10, q.name == sel ? TEXT : DIM, 92);
            bar(g, {104, y + 4, 92, 6}, q.cpu, q.c);
            g.text_in({196, y, 38, 13}, os::format("%.1f", q.cpu * 100), F10, DIM, RIGHT);
        }
    }
    std::vector<wm::Hint> hints() override { return {{", /", "Another thread"}}; }
};
}  // namespace
xr::Page *xr::make_threads(wm::App &a) { return new Threads(a); }
