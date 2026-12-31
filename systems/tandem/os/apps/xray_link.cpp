// X-Ray, Link: the frames that pass between the cores, as they pass, over both screens and the gap between them. The wire can be
// filled to see what it carries, and a frame spoilt to see it mended.
#include "xray/xr.h"
#include "bus.h"
#include "core1.h"
#include "os.h"
#include <algorithm>
#include <atomic>
#include <memory>

using namespace xr;

namespace {
enum Sort { S_SCREEN, S_SOUND, S_FILES, S_KEYS, S_SENSE, S_AIR, S_STATE, NSORT };
const char *const SORT[NSORT] = {"Lower screen", "Sound", "Requests", "Keys", "Motion, GPS", "Radio", "Upkeep"};
const Color HUE[NSORT] = {BLUE, PINK, GREEN, TEXT, VIOLET, AMBER, FAINT};
Sort sort_of(uint8_t t)
{
    using namespace bus;
    switch (t) {
        case T_BLIT: case T_BLIT_OK: case T_REDRAW: return S_SCREEN;
        case T_PCM: case T_PCM_AT: case T_TONE: case T_VOLUME: case T_GROOVE: return S_SOUND;
        case T_REQ: case T_REP: return S_FILES;
        case T_KEYS: return S_KEYS;
        case T_IMU: case T_GPS: case T_SENSE: return S_SENSE;
        case T_AIR: case T_MON: return S_AIR;
        default: return S_STATE;
    }
}
const char *name_of(uint8_t t)
{
    using namespace bus;
    switch (t) {
        case T_REQ: return "Request"; case T_BLIT: return "Piece of this screen"; case T_LIGHT: return "Light"; case T_VOLUME: return "Volume"; case T_TONE: return "Tone";
        case T_PCM: return "Sound"; case T_SENSE: return "Sensors on or off"; case T_MON: return "Radio on or off"; case T_PING: return "I'm here"; case T_REP: return "Answer";
        case T_KEYS: return "Keys"; case T_STATUS: return "Core 1's state"; case T_BLIT_OK: return "Piece arrived"; case T_PCM_AT: return "Sound played"; case T_GPS: return "GPS";
        case T_IMU: return "Motion"; case T_AIR: return "Wi-Fi frame heard"; case T_LOG: return "Message"; case T_REDRAW: return "Draw it again"; case T_GROOVE: return "Groove"; default: return "?";
    }
}

// What asks and measures: a thread of its own, since each question waits for its answer
struct Asker {
    std::atomic<bool> quit{false}, over{false}, fill{false}, spoil{false}, old{false};
    std::atomic<int> way{0};                  // 0 down, 1 up, 2 there and back
    std::atomic<uint32_t> trip{0}, moved{0};  // us there and back; bytes a test has moved
    std::atomic<uint32_t> mended{0}, mends{0};   // ms until the spoilt one was through; how many so far
    static void run(void *arg)
    {
        std::unique_ptr<std::shared_ptr<Asker>> own((std::shared_ptr<Asker> *)arg);
        Asker &a = **own;
        uint8_t *b = (uint8_t *)port::big_alloc(bus::CHUNK);
        if (b) port::random_bytes(b, bus::CHUNK);
        uint32_t at = 0;
        std::string rep;
        while (b && !a.quit) {
            if (a.spoil.exchange(false)) {
                const uint8_t q[64] = {8};
                const uint64_t t = os::micros();
                c1::spoil_next();
                if (c1::rpc(bus::OP_TEST, q, sizeof q, &rep) != -ETIMEDOUT) a.mended = (uint32_t)((os::micros() - t) / 1000), a.mends++;
                continue;
            }
            if (a.fill) {
                const int w = a.way;
                const size_t up = w ? bus::CHUNK : 0, down = w == 1 ? 2 : bus::CHUNK;
                b[0] = (uint8_t)up, b[1] = (uint8_t)(up >> 8);
                const int k = c1::rpc(bus::OP_TEST, b, down, &rep);
                if (k == -ENOSYS) { a.old = true, a.fill = false; continue; }
                if (k < 0) { port::yield_ms(100); continue; }
                a.moved += (uint32_t)(down + rep.size());
                continue;
            }
            if (os::millis() - at > 400) {
                at = os::millis();
                const uint8_t q[2] = {};
                const uint64_t t = os::micros();
                const int k = c1::rpc(bus::OP_TEST, q, 2, &rep);
                if (k == -ENOSYS) a.old = true;
                if (k >= 0 || k == -ENOSYS) { const uint32_t us = (uint32_t)(os::micros() - t); if (us < 60000) a.trip = a.trip ? (a.trip * 3 + us) / 4 : us; }
            }
            port::yield_ms(15);
        }
        port::big_free(b);
        a.over = true;
    }
};

struct Link : Page {
    static constexpr int SPAN = 100;          // the chart: 10 s
    struct Bit { float s, v; uint8_t kind, len; bool up, bad; };       // mm along the lane; len in half mm
    struct Shard { float x, y, vx, vy, life; };
    std::shared_ptr<Asker> ask = std::make_shared<Asker>();
    std::vector<Bit> bits;
    std::vector<Shard> shards;
    Rnd rnd;
    uint32_t bytes[NSORT] = {}, rate[NSORT] = {}, count = 0, per_s = 0, sum_at = 0, last = 0, chart_at = 0;
    uint32_t win[2] = {}, now_rate[2] = {};   // down, up: bytes a second over the last 100 ms, smoothed
    float chart[2][SPAN] = {};
    c1::Passed lastone = {}, pick = {};
    uint32_t pick_at = 0, said_at = 0, mends = 0, flash = 0;
    std::string said;
    bool there = false;

    explicit Link(wm::App &a) : Page(a)
    {
        c1::watch(true);
        bits.reserve(96), shards.reserve(48);
        auto *own = new std::shared_ptr<Asker>(ask);
        if (!port::thread_start(Asker::run, own, 5 * 1024, "xray-wire")) delete own, ask->over = true;
    }
    ~Link() override { ask->quit = true; c1::watch(false); }
    int lower_every() override { return 45; }

    // the lane, in mm from where Core 2's end of it begins on the top screen to Core 1's box below
    int top_y0 = 60, off_y = 24;
    float start() const { return (float)(top_y0 + off_y) / TOP_PX; }
    float length() const { return TOP_H + GAP + 5.4f - start(); }

    void tick(uint32_t now) override
    {
        there = c1::status().online;
        c1::Passed p[64];
        for (int n; (n = c1::passed(p, 64)) > 0;)
            for (int i = 0; i < n; i++) {
                const Sort k = sort_of(p[i].type);
                bytes[k] += p[i].len, win[p[i].up] += p[i].len, count++;
                lastone = p[i];
                if (p[i].type != bus::T_BLIT && p[i].type != bus::T_BLIT_OK) pick = p[i], pick_at = now;   // this page's own aren't news
                launch(p[i], k);
            }
        if (now - pick_at > 1200) pick = lastone;
        if (now - chart_at >= 100) {
            const float dt = (float)(now - chart_at) / 1000;
            for (int d = 0; d < 2; d++) {
                memmove(chart[d], chart[d] + 1, sizeof chart[d] - sizeof(float));
                const float v = chart_at ? (float)win[d] / dt : 0;
                chart[d][SPAN - 1] = v, now_rate[d] = (uint32_t)((float)now_rate[d] * 0.75f + v * 0.25f), win[d] = 0;
            }
            chart_at = now;
        }
        if (now - sum_at >= 1000) { for (int i = 0; i < NSORT; i++) rate[i] = bytes[i] * 1000 / (now - sum_at), bytes[i] = 0; per_s = count * 1000 / (now - sum_at), count = 0, sum_at = now; }
        if (ask->mends != mends) mends = ask->mends, say(os::format("Sent again after %u ms: it's there", (unsigned)ask->mended.load()));
        if (ask->old && ask->way) ask->way = 0;
    }
    void say(const std::string &s) { said = s, said_at = os::millis(); }
    void launch(const c1::Passed &p, Sort k)
    {
        // not every one, or there'd be no telling them apart: they keep their distance
        const float len = std::min(9.0f, 0.8f + (float)p.len / 450);
        if (!p.spoilt) for (auto &b : bits) if (b.up == p.up && b.s < (float)b.len / 2 + 1.2f) { if (len * 2 > b.len && b.s < 1) b.len = (uint8_t)(len * 2), b.kind = (uint8_t)k; return; }
        if (bits.size() < 90) bits.push_back({p.spoilt ? -len : 0, p.spoilt ? 46.0f : 78.0f, (uint8_t)k, (uint8_t)(len * 2), p.up, p.spoilt});
    }
    void step(uint32_t now)
    {
        const float dt = last ? std::min(0.1f, (float)(now - last) / 1000) : 0.016f, end = length();
        last = now;
        for (auto &b : bits) b.s += b.v * dt;
        for (auto &b : bits) if (b.bad && b.s >= end) {   // Core 1 adds it up, and it's wrong
            flash = now;
            for (int i = 0; i < 26; i++) { const float a = rnd.f() * 6.283f, v = 20 + rnd.f() * 90; shards.push_back({low_x(-8.4f), 46, cosf(a) * v, sinf(a) * v - 25, 0.5f + rnd.f() * 0.5f}); }
            say("The check fails: thrown away");
        }
        bits.erase(std::remove_if(bits.begin(), bits.end(), [&](const Bit &b) { return b.s - (float)b.len / 2 > end || (b.bad && b.s >= end); }), bits.end());
        for (auto &s : shards) s.x += s.vx * dt, s.y += s.vy * dt, s.vy += 160 * dt, s.life -= dt;
        shards.erase(std::remove_if(shards.begin(), shards.end(), [](const Shard &s) { return s.life <= 0; }), shards.end());
    }
    static void beam(Gfx &g, float x, float y0, float y1, float w, Color c)   // a frame: a lit rod
    {
        if (y1 < y0) std::swap(y0, y1);
        if (y1 < (float)g.clip.y - 6 || y0 > (float)g.clip.b() + 6) return;
        const float m = std::max(0.0f, (y1 - y0) / 2 - w / 2), y = (y0 + y1) / 2;
        g.line(x, y - m, x, y + m, w * 2.3f, grey(c, 9));
        g.line(x, y - m, x, y + m, w, c);
        g.line(x, y - m, x, y + m, w * 0.35f, mix(c, 0xFFFF, 24));
    }
    void frames_on(Gfx &g, bool low, float dx)
    {
        const float px = low ? LOW_PX : TOP_PX, from = low ? TOP_H + GAP : 0, a = start(), len = length();
        auto Y = [&](float mm) { return (mm - from) * px - (low ? 0 : (float)off_y); };
        for (auto &b : bits) {
            const float s0 = std::max(0.0f, b.s - (float)b.len / 2), s1 = std::min(len, b.s);
            if (s1 <= s0) continue;
            const float p0 = b.up ? a + len - s0 : a + s0, p1 = b.up ? a + len - s1 : a + s1, mm = b.up ? LOW_X + 1.9f : LOW_X - 1.9f;
            beam(g, (low ? low_x(mm) : top_x(mm) + dx), Y(p0), Y(p1), low ? 7 : 4.4f, b.bad ? RED : HUE[b.kind]);
        }
    }

    void view(Rect r) override
    {
        const bool big = r.w > 250 && r.h > 150;
        static const char *const WAY[] = {"Down", "Up", "Both"};
        bool fill = ui.plain(' '), brk = ui.key(K_ENTER);
        int way = ask->way;
        if (ui.key(K_RIGHT)) way++;
        if (ui.key(K_LEFT)) way += 2;
        const int x = big ? 168 : r.x + 8, w = r.r() - x - 8;
        const Rect b1 = {x, r.b() - 78, (w - 6) * 3 / 5, 34}, b2 = {b1.r() + 6, b1.y, w - 6 - b1.w, 34}, b3 = {x, r.b() - 40, w, 34};
        if (r.h > 110) {
            const Rect q = {r.x, r.b() - 84, r.w, 84};
            if (ui.drawing && !big) ui.g.fill(q, BG);
        }
        if (ui.drawing) draw(big || r.h <= 110 ? r : Rect{r.x, r.y, r.w, r.h - 84}, big, x, w);
        if (r.h > 110) {
            fill |= press(b1, "fill", ask->fill ? "Stop" : "Fill the wire", ask->fill ? I_STOP : I_BOLT, ask->fill, there);
            if (press(b2, "way", WAY[way % 3], I_NONE, false, there)) way++;
            brk |= press(b3, "break", "Spoil a frame", I_CLOSE, false, there);
        }
        way %= 3;
        if (way != ask->way) { if (ask->old && way) say("Update Core 1 first"); else ask->way = way; }
        if (fill && there) { if (ask->old && !ask->fill) say("Update Core 1 first"); else ask->fill = !ask->fill, ask->moved = 0; }
        if (brk && there) ask->spoil = true, say("One bit is turned over");
    }
    void draw(Rect r, bool big, int x, int w)
    {
        off_y = wm::SH - ui.h, top_y0 = r.y + 40;
        step(ui.now);
        const float dx = big ? 0 : (float)ui.w / 2 - top_x(LOW_X);
        const int down = (int)(top_x(LOW_X - 1.9f) + dx), up = (int)(top_x(LOW_X + 1.9f) + dx);
        const uint32_t all = now_rate[0] + now_rate[1];
        paint(r, [&](Gfx &g) {
            g.fill(r, BG);
            // the lanes, and Core 2 where they begin
            g.fill({down - 4, top_y0, 9, r.b() - top_y0}, PANEL), g.fill({up - 4, top_y0, 9, r.b() - top_y0}, PANEL);
            frames_on(g, false, dx);
            const Rect c = {down - 22, r.y + 10, up - down + 45, 31};
            for (int i = 0; i < 6; i++) g.fill({c.x - 4, c.y + 4 + i * 4, c.w + 8, 2}, LINE);
            g.round(c, 5, mix(CARD, BLUE, std::min(12, (int)(all / 30000))));
            g.text_in(c, "Core 2", F12B, TEXT, CENTER);
            if (!big) return;
            // who's on it
            uint32_t most = 1;
            for (uint32_t v : rate) most = std::max(most, v);
            for (int i = 0; i < NSORT; i++) {
                const int y = r.y + 10 + i * 25;
                const bool on = rate[i] > 0;
                g.round({r.x + 8, y + 3, 5, 9}, 2, on ? HUE[i] : LINE);
                g.text(r.x + 18, y, SORT[i], F10, on ? TEXT : FAINT, 74);
                g.text(r.x + 18, y + 11, on ? os::human(rate[i]) + "B/s" : "-", F10, on ? HUE[i] : FAINT, 74);
            }
            // how much, all in all
            const std::string n = std::to_string((all + 512) / 1024);
            const int tw = g.text(x, r.y + 2, n, F34, there ? TEXT : FAINT);
            g.text(x + tw + 5, r.y + 9, "KB/s", F12B, DIM);
            const uint32_t t = ask->trip;
            if (!there) g.text_in({x, r.y + 25, w, 14}, "no answer", F10, RED, RIGHT);
            else if (t) g.text_in({x, r.y + 9, w, 16}, os::format("%.1f ms", (float)t / 1000), F12B, GREEN, RIGHT), g.text_in({x, r.y + 25, w, 14}, "round trip", F10, DIM, RIGHT);
            const Rect q = {x, r.y + 48, w, r.b() - 84 - 20 - r.y - 48};
            graph(g, q);
            const bool fresh = !said.empty() && ui.now - said_at < 4500;
            g.text_in({x, q.b() + 2, w, 16}, fresh ? said : ask->fill ? os::format("%d%% of the wire", (int)((float)all / 5000)) : os::format("%u frames a second", (unsigned)per_s), F10, fresh ? AMBER : DIM);
        });
    }
    void graph(Gfx &g, Rect q)
    {
        g.round(q, 5, PANEL);
        float top = 60000;
        for (auto &c : chart) for (float v : c) top = std::max(top, v * 1.1f);
        for (int k = 1; k < 4; k++) g.hline(q.x + 4, q.y + q.h * k / 4, q.w - 8, LINE);
        for (int d = 0; d < 2; d++) {
            const Color c = d ? AMBER : BLUE;
            auto Y = [&](int i) { return (float)q.b() - 3 - chart[d][i] / top * (float)(q.h - 8); };
            for (int px = 0; px < q.w - 6; px++) {
                const float f = (float)px * (SPAN - 1) / (float)(q.w - 6);
                const int i = (int)f;
                const float y = Y(i) + (Y(std::min(SPAN - 1, i + 1)) - Y(i)) * (f - (float)i);
                g.tint({q.x + 3 + px, (int)y, 1, q.b() - 3 - (int)y}, c, 5);
            }
            for (int i = 1; i < SPAN; i++) if (chart[d][i] > 0 || chart[d][i - 1] > 0) { const float sx = (float)(q.w - 6) / (SPAN - 1); g.line((float)q.x + 3 + (float)(i - 1) * sx, Y(i - 1), (float)q.x + 3 + (float)i * sx, Y(i), 1.3f, c); }
        }
        g.text(q.x + 6, q.y + 3, "down", F10, BLUE), g.text(q.x + 36, q.y + 3, "up", F10, AMBER);
    }
    void lower(Gfx &g) override
    {
        const int down = (int)low_x(LOW_X - 1.9f), up = (int)low_x(LOW_X + 1.9f), box = 49;
        g.fill({down - 7, 0, 15, box}, PANEL), g.fill({up - 7, 0, 15, box}, PANEL);
        frames_on(g, true, 0);
        const bool hurt = flash && os::millis() - flash < 350;
        const Rect c = {down - 26, box, up - down + 52, 26};
        for (int i = 0; i < 4; i++) g.fill({c.x - 5, c.y + 5 + i * 5, c.w + 10, 2}, LINE);
        g.round(c, 6, hurt ? mix(CARD, RED, 20) : CARD);
        g.text_in(c, "Core 1", F12B, TEXT, CENTER);
        for (auto &s : shards) g.circle(s.x, s.y, 1 + s.life * 2, mix(BG, s.life > 0.6f ? hex(0xFFD0C0) : RED, std::min(32, (int)(s.life * 60))));
        g.text(6, 4, "down", F10, BLUE), g.text(6, 16, os::human(now_rate[0]) + "B/s", F12B, TEXT);
        g.text_in({140, 3, 94, 14}, "up", F10, AMBER, RIGHT), g.text_in({140, 15, 94, 16}, os::human(now_rate[1]) + "B/s", F12B, TEXT, RIGHT);
        const auto st = c1::status();
        g.text_in({158, 40, 76, 14}, os::format("%u spoilt", (unsigned)(st.bad + mends)), F10, DIM, RIGHT);
        g.text_in({158, 52, 76, 14}, os::format("%u again", (unsigned)st.resent), F10, DIM, RIGHT);
        // one of them, taken apart
        const c1::Passed &p = pick;
        if (!p.len) return;
        const Sort k = sort_of(p.type);
        g.text(6, 80, name_of(p.type), F12B, HUE[k] == FAINT ? DIM : HUE[k], 170);
        g.text_in({140, 80, 94, 15}, p.up ? "from Core 1" : "to Core 1", F10, DIM, RIGHT);
        const int body = p.len - 8;
        struct { const char *what; std::string v; int w; Color c; } F[] = {
            {"start", os::format("%02X %02X", p.head[0], p.head[1]), 36, FAINT}, {"what", os::format("%02X", p.head[2]), 25, HUE[k]}, {"no.", os::format("%02X", p.head[3]), 22, DIM},
            {"length", std::to_string(body), 34, GREEN}, {"what it says", body > 3 ? os::format("%02X %02X %02X %02X", p.head[6], p.head[7], p.head[8], p.head[9]) + (body > 4 ? "\xE2\x80\xA6" : "") : os::format("%d bytes", body), 72, TEXT},
            {"check", os::format("%02X %02X", p.crc[0], p.crc[1]), 36, p.spoilt ? RED : VIOLET}};
        int x = 4;
        for (auto &f : F) {
            g.round({x, 97, f.w, 19}, 4, mix(PANEL, f.c, 6));
            g.text_in({x, 97, f.w, 19}, f.v, F10, f.c == FAINT ? DIM : f.c, CENTER);
            g.text_in({x, 118, f.w, 13}, f.what, F10, FAINT, CENTER);
            x += f.w + 1;
        }
    }
    std::vector<wm::Hint> hints() override { return {{"Space", "Fill the wire"}, {", /", "Which way"}, {"Enter", "Spoil a frame"}}; }
};
}  // namespace
xr::Page *xr::make_link(wm::App &a) { return new Link(a); }
