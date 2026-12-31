// X-Ray, Fractal: one picture, drawn by as many as three processors on two chips. Every row lights up in the colour of who made it;
// Race draws it with one, two and three of them and shows the times.
#include "xray/xr.h"
#include "bus.h"
#include "core1.h"
#include "fractal.h"
#include "os.h"
#include <algorithm>
#include <atomic>
#include <errno.h>
#include <memory>
#include <mutex>

using namespace xr;

namespace {
constexpr int WHO = 3;
const Color HAND[WHO] = {BLUE, VIOLET, AMBER};
const char *const NAME[WHO] = {"Processor 0", "Processor 1", "Core 1"};

// The picture being made. The hands take the next row until there are none; a new picture has another number, and what comes in
// late for the old one is thrown away.
struct Job {
    std::mutex mx;
    int w = 0, h = 0, most = 200, hands = WHO, next = 0, left = 0;
    int32_t x0 = 0, y0 = 0, step = 0;
    uint32_t no = 0;
    std::vector<uint8_t> px, by;           // a byte a point; who made each row (0 nobody yet)
    std::vector<uint32_t> when;
    int made[WHO] = {};
    uint64_t t0 = 0, took = 0;
    std::atomic<bool> quit{false}, far_old{false};
    std::atomic<int> alive{0};
};
using JobP = std::shared_ptr<Job>;
struct Hand { JobP j; int who; };

void work(void *arg)
{
    std::unique_ptr<Hand> me((Hand *)arg);
    Job &j = *me->j;
    const int who = me->who;
    uint8_t *line = (uint8_t *)port::fast_alloc(400);
    std::string rep;
    while (line && !j.quit) {
        fractal::Piece p = {};
        int y = -1;
        uint32_t no = 0;
        {
            std::lock_guard<std::mutex> lk(j.mx);
            if (j.next < j.h && who < j.hands && j.w <= 400) y = j.next++, no = j.no, p = {j.x0, (int32_t)(j.y0 + (int64_t)j.step * y), j.step, (uint16_t)j.w, (uint16_t)j.most};
        }
        if (y < 0) { port::yield_ms(who == 2 ? 10 : 5); continue; }
        bool ok = true;
        if (who < 2) fractal::run(p, line);
        else for (int x = 0; ok && x < p.n;) {               // in pieces: Core 1 has keys and sound to see to between them
            fractal::Piece q = p;
            q.x = (int32_t)(p.x + (int64_t)p.step * x), q.n = (uint16_t)std::min<int>(p.n - x, std::max(16, 60000 / p.most));
            const int k = c1::rpc(bus::OP_FRACTAL, &q, sizeof q, &rep, 1500);
            if (k == -ENOSYS) j.far_old = true;
            ok = k == q.n && rep.size() >= q.n;
            if (ok) memcpy(line + x, rep.data(), q.n), x += q.n;
        }
        if (!ok) {                                            // it can't, or it's gone: the row is made here
            fractal::run(p, line);
            if (!j.far_old) port::yield_ms(200);
        }
        std::lock_guard<std::mutex> lk(j.mx);
        if (no != j.no) continue;
        memcpy(&j.px[(size_t)(y * j.w)], line, (size_t)j.w);
        j.by[(size_t)y] = (uint8_t)(ok || who < 2 ? who + 1 : 1), j.when[(size_t)y] = os::millis(), j.made[ok ? who : 0]++;
        if (--j.left == 0) j.took = os::micros() - j.t0;
        if (who == 2 && j.far_old) break;                     // Core 1's Tandem doesn't know how
    }
    port::big_free(line);
    j.alive--;
}

struct Fractal : Page {
    JobP j = std::make_shared<Job>();
    double cx = -0.6, cy = 0, span = 3.4;     // what's shown: the middle, and how wide
    Color pal[256];
    int race = -1;                            // how many hands are at it
    float times[WHO] = {};
    bool dive = false;
    uint32_t done_at = 0;
    Rnd rnd;
    int vw = 0, vh = 0, x0 = 0, y0 = 0;
    bool moved = false;
    static constexpr double HOME = 3.4, DEEP = 3.4e-6;

    explicit Fractal(wm::App &a) : Page(a)
    {
        rnd.s ^= os::millis();
        for (int i = 0; i < 256; i++) {       // round and round without a seam: night, sea, ice, sand, ember
            static const uint32_t K[] = {0x050B2A, 0x0B4C9C, 0x3FC3F0, 0xF4FBFF, 0xFFC44D, 0xE0452F, 0x4A0E4E};
            const float t = (float)i / 255 * 7;
            const int k = (int)t % 7;
            const float u = t - floorf(t);
            auto m = [&](int sh) { return (int)((float)(K[k] >> sh & 255) * (1 - u) + (float)(K[(k + 1) % 7] >> sh & 255) * u); };
            pal[i] = rgb(m(16), m(8), m(0));
        }
        static const char *const N[] = {"xray-cpu0", "xray-cpu1", "xray-core1"};
        for (int i = 0; i < WHO; i++) {
            j->alive++;
            auto *h = new Hand{j, i};
            if (!port::thread_start(work, h, 5 * 1024, N[i])) delete h, j->alive--;
        }
    }
    ~Fractal() override { j->quit = true; }

    void begin(bool keep)   // the picture for what's shown now; keep: the old one, stretched, until the rows come
    {
        if (keep) for (float &t : times) t = 0;      // those were for another picture
        std::lock_guard<std::mutex> lk(j->mx);
        const size_t n = (size_t)(vw * vh);
        const double st = span / vw, nx = cx - span / 2, ny = cy - st * vh / 2;
        if (keep && j->w == vw && j->h == vh && j->step) {
            std::vector<uint8_t> o(n);
            const double s0 = (double)j->step / fractal::ONE, ox = (double)j->x0 / fractal::ONE, oy = (double)j->y0 / fractal::ONE;
            const int32_t sx = (int32_t)(st / s0 * 65536), fx = (int32_t)((nx - ox) / s0 * 65536);
            for (int y = 0; y < vh; y++) {
                const int yy = (int)((ny + st * y - oy) / s0);
                if (yy < 0 || yy >= vh) continue;
                int32_t x = fx;
                for (int i = 0; i < vw; i++, x += sx) if (x >= 0 && x >> 16 < vw) o[(size_t)(y * vw + i)] = j->px[(size_t)(yy * vw + (x >> 16))];
            }
            j->px.swap(o);
        } else j->px.assign(n, 0);
        j->w = vw, j->h = vh, j->step = std::max<int32_t>(1, (int32_t)(st * fractal::ONE + 0.5));
        j->x0 = (int32_t)(nx * fractal::ONE), j->y0 = (int32_t)(ny * fractal::ONE);
        j->most = std::min(900, 140 + (int)(45 * log2(HOME / span)));
        j->by.assign((size_t)vh, 0), j->when.assign((size_t)vh, 0);
        for (int &m : j->made) m = 0;
        j->hands = race > 0 ? race : WHO;
        j->no++, j->next = 0, j->left = vh, j->took = 0, j->t0 = os::micros();
        done_at = 0;
    }
    void zoom(double by, double atx, double aty)   // about a place on the picture, from its middle, in widths of it
    {
        const double was = span;
        span = std::min(HOME, std::max(DEEP, span * by));
        cx += atx * (was - span), cy += aty * (was - span);
        clamp(), begin(true);
    }
    void clamp() { cx = std::min(1.2, std::max(-2.4, cx)), cy = std::min(1.5, std::max(-1.5, cy)); if (span >= HOME) cx = -0.6, cy = 0; }
    void stop() { race = -1, dive = false; }
    void start_race() { stop(); race = 1; for (float &t : times) t = 0; begin(false); app.lower_dirty(); }

    void tick(uint32_t now) override
    {
        uint64_t took;
        { std::lock_guard<std::mutex> lk(j->mx); took = j->left == 0 && j->h ? j->took : 0; }
        app.lower_dirty();
        if (!took) return;
        if (!done_at) {
            done_at = now;
            if (race > 0) times[race - 1] = (float)took / 1e6f;
        }
        if (race > 0 && now - done_at > 350) {
            if (race < WHO && !(race == 2 && (j->far_old || !c1::status().online))) race++, begin(false); else race = -1;
        } else if (dive && now - done_at > 500) deeper();
    }
    void deeper()   // towards where the most is going on, not far from the middle
    {
        if (span <= DEEP * 2) { cx = -0.6, cy = 0, span = HOME; begin(false); return; }
        int bx = vw / 2, by = vh / 2;
        long most = -1;
        {
            std::lock_guard<std::mutex> lk(j->mx);
            for (int k = 0; k < 60; k++) {
                const int x = vw / 5 + (int)(rnd() % (uint32_t)(vw * 3 / 5)), y = vh / 5 + (int)(rnd() % (uint32_t)(vh * 3 / 5));
                long s = 0;
                int in = 0;
                for (int d = -6; d <= 6; d += 2) for (int e = -6; e <= 6; e += 2) { const uint8_t *q = &j->px[(size_t)((y + d) * vw + x + e)]; s += abs(q[0] - q[1]) > 3; in += !q[0]; }
                if (in > 24) continue;
                s += in ? 14 : 0;           // the shore of the black sea is where it goes on for ever
                if (s > most) most = s, bx = x, by = y;
            }
        }
        cx += ((double)bx / vw - 0.5) * span * 0.8, cy += ((double)by - vh / 2.0) / vw * span * 0.8;
        span *= 0.55;
        begin(true);
    }

    void view(Rect r) override
    {
        const bool big = r.h > 120;
        Rect b = r.bottom(big ? 40 : 0);
        if (r.w != vw || r.h != vh) { vw = std::min(r.w, 400), vh = r.h; begin(false); }
        const double go = span * 0.18;
        if (ui.key(K_LEFT)) stop(), cx -= go, clamp(), begin(true);
        if (ui.key(K_RIGHT)) stop(), cx += go, clamp(), begin(true);
        if (ui.key(K_UP)) stop(), cy -= go, clamp(), begin(true);
        if (ui.key(K_DOWN)) stop(), cy += go, clamp(), begin(true);
        bool in = ui.plain('='), out = ui.plain('-'), ra = ui.key(K_ENTER), di = ui.plain(' ');
        if (big) {
            if (ui.drawing) ui.g.fill(b, BG);
            b = b.in(6, 3);
            const int w = (b.w - 88 - 12) / 2;
            out |= press(b.left(41), "out", "", I_MINUS), b.left(6);
            in |= press(b.left(41), "in", "", I_PLUS), b.left(6);
            di |= press(b.left(w), "dive", w < 50 ? "" : dive ? "Stop" : "Dive", dive ? I_STOP : I_PLAY, dive), b.left(6);
            ra |= press(b, "race", w < 50 ? "" : race > 0 ? "Racing" : "Race", I_FLAG, race > 0);
        }
        if (in) stop(), zoom(0.5, 0, 0);
        if (out) stop(), zoom(2, 0, 0);
        if (di) { const bool d = !dive; stop(); dive = d; }
        if (ra) start_race();
        if (ui.drawing) draw(r);
    }
    void draw(Rect r)
    {
        const uint32_t now = ui.now;
        Color p[256];                          // the colours wander through it
        const int turn = (int)(now / 45 % 255);
        for (int i = 1; i < 256; i++) p[i] = pal[(i - 1 + turn) % 255];
        p[0] = BG;
        std::lock_guard<std::mutex> lk(j->mx);
        if (j->w != r.w || j->h != r.h) return;
        for (int y = 0; y < r.h; y++) {
            Color line[400];
            const uint8_t *s = &j->px[(size_t)(y * j->w)];
            for (int x = 0; x < r.w; x++) line[x] = p[s[x]];
            const int who = j->by[(size_t)y];
            const uint32_t age = now - j->when[(size_t)y];
            if (!who) for (int x = 0; x < r.w; x++) line[x] = mix(line[x], BG, 14);
            else if (age < 450) { const int t = 22 - (int)(age * 22 / 450); for (int x = 0; x < r.w; x++) line[x] = mix(line[x], HAND[who - 1], t); }
            memcpy(ui.g.px + (r.y + y) * ui.g.stride + r.x, line, (size_t)r.w * 2);
            if (who) ui.g.fill({r.r() - 4, r.y + y, 4, 1}, HAND[who - 1]);
        }
    }
    bool touch(const Event &e) override
    {
        if (e.t == Event::DOWN) { if (e.y >= 28 + vh) return false; x0 = e.x, y0 = e.y, moved = false; return true; }
        const int dx = e.x - x0, dy = e.y - y0;
        if (e.t == Event::MOVE) { moved |= abs(dx) + abs(dy) > 10; return true; }
        stop();
        if (moved) cx -= (double)dx / vw * span, cy -= (double)dy / vw * span, clamp(), begin(true);
        else zoom(0.4, (double)e.x / vw - 0.5, ((double)(e.y - 28) - vh / 2.0) / vw);
        return true;
    }
    static std::string secs(float s) { return s < 1 ? os::format("%.0f ms", s * 1000) : os::format("%.2f s", s); }
    void lower(Gfx &g) override
    {
        int made[WHO], h;
        uint64_t took;
        { std::lock_guard<std::mutex> lk(j->mx); memcpy(made, j->made, sizeof made), h = std::max(1, j->h), took = j->left ? os::micros() - j->t0 : j->took; }
        const bool raced = times[0] > 0;
        const double z = HOME / span;
        head(g, I_FLAG, raced ? "The race" : "Who draws it", z < 1.5 ? std::string("All of it") : z < 1000 ? os::format("%.0f times closer", z) : os::format("%.0f thousand times", z / 1000), BLUE);
        const bool far = c1::status().online && !j->far_old;
        for (int i = 0; i < WHO; i++) {
            const int y = 27 + i * 26;
            if (raced) {
                static const char *const W[] = {"One processor", "Two", "Two, and Core 1"};
                g.text(8, y, W[i], F12, TEXT);
                g.text_in({150, y, 84, 16}, times[i] > 0 ? secs(times[i]) : race == i + 1 ? "\xE2\x80\xA6" : i == 2 && !far ? "not this time" : "", F12B, HAND[i], RIGHT);
                bar(g, {8, y + 17, 224, 5}, times[i] > 0 ? times[i] / times[0] : 0, HAND[i]);
            } else {
                g.text(8, y, NAME[i], F12, TEXT);
                g.text_in({110, y, 124, 16}, i == 2 && !far ? (j->far_old ? "update it first" : "not there") : std::to_string(made[i] * 100 / h) + "%", F12B, HAND[i], RIGHT);
                bar(g, {8, y + 17, 224, 5}, (float)made[i] / (float)h, HAND[i]);
            }
        }
        std::string s = secs((float)took / 1e6f) + " for this picture";
        const float last = times[2] > 0 ? times[2] : race < 0 ? times[1] : 0;
        if (raced) s = last > 0 ? os::format("%.1f times as fast together", times[0] / last) : "Each draws the same picture";
        g.text(8, 111, s, F12B, raced && last > 0 ? GREEN : DIM, 226);
    }
    std::vector<wm::Hint> hints() override { return {{"arrows", "Move"}, {"= -", "Closer, away"}, {"Space", "Dive, by itself"}, {"Enter", "Race"}}; }
};
}  // namespace
xr::Page *xr::make_fractal(wm::App &a) { return new Fractal(a); }
