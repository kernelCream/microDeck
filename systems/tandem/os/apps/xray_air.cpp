// X-Ray, Air: the Wi-Fi frames flying about the room, as Core 1's radio hears them: hills over the channels, going away from you as
// time passes, and a click for each frame, like a Geiger counter's. It only listens.
#include "xray/xr.h"
#include "core1.h"
#include "dissect.h"
#include "os.h"
#include <algorithm>
#include <errno.h>
#include <mutex>

using namespace xr;

namespace {
constexpr int ROWS = 30, WID = 80, CH = 13;
constexpr uint32_t EVERY = 150;            // ms between two rows
struct Heard { uint32_t us; int8_t rssi; uint8_t ch, n; uint16_t len; uint8_t b[108]; };
struct Net { std::string name; int rssi, ch; uint32_t at, n; };
struct Spark { float ch, life, hi; Color c; };

struct Air : Page {
    std::mutex mx;                         // the link's thread adds, the window takes
    std::vector<Heard> in;
    uint32_t dropped = 0;
    int err = 0;
    bool on = false;

    uint8_t rows[ROWS][WID] = {};
    int first = 0;                         // the newest
    float power[CH + 1] = {};
    uint32_t row_at = 0, sec_at = 0, tried = 0, clicked = 0;
    int count = 0, per_s = 0, kinds[3] = {}, kind_s[3] = {};      // about networks, data, the rest
    int channel = 0;                       // 0: all of them in turn
    bool clicks = cfg::num("xray.clicks", 1);
    std::vector<Net> nets;
    std::vector<Spark> sparks;
    std::string said[4];
    Color said_c[4] = {DIM, DIM, DIM, DIM};
    Rnd rnd;
    int axis_y = 200;
    uint32_t last = 0;

    explicit Air(wm::App &a) : Page(a) { in.reserve(64); listen(); }
    ~Air() override { if (on) c1::mon_close(); }
    void listen()
    {
        tried = os::millis();
        err = c1::mon_open([this](const c1::Air &a) {
            std::lock_guard<std::mutex> lk(mx);
            if (in.size() >= 64) { dropped++; return; }
            Heard h = {a.us, a.rssi, a.channel, (uint8_t)std::min<int>(a.cap, sizeof h.b), a.len, {}};
            memcpy(h.b, a.data, h.n);
            in.push_back(h);
        }, channel, 108);
        on = !err;
    }
    static float strong(int rssi) { return std::min(1.0f, std::max(0.05f, (float)(rssi + 95) / 60)); }
    void tick(uint32_t now) override
    {
        if (on && !c1::status().online) c1::mon_close(), on = false, err = -ENODEV;
        if (!on) { if (now - tried > 1500) listen(); app.lower_dirty(); if (!on) return; }
        std::vector<Heard> v;
        { std::lock_guard<std::mutex> lk(mx); v.swap(in); in.reserve(64); }
        float loud = 0;
        for (auto &h : v) {
            const float s = strong(h.rssi);
            const int ch = std::min(CH, std::max(1, (int)h.ch));
            power[ch] = std::max(power[ch], s * 0.75f) + 0.05f;
            loud = std::max(loud, s), count++;
            pkt::Info k;
            pkt::dissect(pkt::WIFI, h.b, h.n, h.len, &k);
            const int kind = k.kind == pkt::K_WIFI_MGMT ? 0 : k.kind == pkt::K_WIFI_DATA || k.encrypted ? 1 : 2;
            kinds[kind]++;
            if (sparks.size() < 40) sparks.push_back({(float)ch + (rnd.f() - 0.5f) * 0.7f, 1, s, kind == 0 ? BLUE : kind == 1 ? AMBER : PINK});
            if (k.beacon) {
                const std::string name = k.ssid.empty() ? "(no name)" : k.ssid;
                auto n = std::find_if(nets.begin(), nets.end(), [&](const Net &x) { return x.name == name; });
                if (n == nets.end()) { if (nets.size() < 60) nets.push_back({name, h.rssi, k.wifi_ch ? k.wifi_ch : ch, now, 1}); }
                else n->rssi = (n->rssi * 3 + h.rssi) / 4, n->at = now, n->n++;
                if (n != nets.end()) continue;           // it says that ten times a second
                tell("New: " + name, GREEN);
            } else if (kind == 1) tell(who(h.b + 10) + os::format(" sends %d bytes", h.len), AMBER);
            else if (h.b[0] == 0x40) tell(who(h.b + 10) + (k.ssid.empty() ? " looks for any network" : " looks for " + k.ssid), PINK);
        }
        // a click, higher for a nearer one; not more than the ear can tell apart
        if (clicks && !v.empty() && now - clicked >= 45 && app.focused()) clicked = now, c1::tone(700 + (int)(loud * 2300), 4);
        if (now - row_at >= EVERY) {
            row_at = now, first = (first + ROWS - 1) % ROWS;
            for (int i = 0; i < WID; i++) {
                const float c = 0.4f + (float)i * (CH + 0.2f) / (WID - 1);
                float h = 0;
                for (int k = 1; k <= CH; k++) if (power[k] > 0.01f) { const float d = (c - (float)k) / 0.95f; if (d * d < 9) h += power[k] * expf(-d * d); }
                rows[first][i] = (uint8_t)std::min(255.0f, h * 175 + rnd.f() * 5);
            }
            for (float &p : power) p *= channel ? 0.80f : 0.93f;
        }
        if (now - sec_at >= 1000) {
            per_s = count * 1000 / (int)(now - sec_at), count = 0, sec_at = now;
            for (int i = 0; i < 3; i++) kind_s[i] = kinds[i], kinds[i] = 0;
            nets.erase(std::remove_if(nets.begin(), nets.end(), [&](const Net &n) { return now - n.at > 30000; }), nets.end());
            std::sort(nets.begin(), nets.end(), [](const Net &a, const Net &b) { return a.rssi > b.rssi; });
        }
        app.lower_dirty();
    }
    static std::string who(const uint8_t *mac)
    {
        if (pkt::made_up_mac(mac)) return "A phone or so";
        const std::string v = pkt::vendor(mac);
        return v.empty() ? "Something" : v;
    }
    void tell(const std::string &s, Color c)
    {
        if (said[0] == s) return;
        for (int i = 3; i > 0; i--) said[i] = said[i - 1], said_c[i] = said_c[i - 1];
        said[0] = s, said_c[0] = c;
    }
    void tune(int ch)
    {
        channel = (ch + CH + 1) % (CH + 1);
        if (on) c1::mon_channel(channel);
        app.lower_dirty();
    }
    static Color height(int v)   // the sea, the shore, the peaks
    {
        v = std::min(255, v);
        return v < 40 ? mix(hex(0x0F3A52), BLUE, v * 32 / 40) : v < 120 ? mix(BLUE, VIOLET, (v - 40) * 32 / 80) : v < 200 ? mix(VIOLET, PINK, (v - 120) * 32 / 80) : mix(PINK, hex(0xFFF0C8), (v - 200) * 32 / 55);
    }

    void view(Rect r) override
    {
        if (ui.key(K_RIGHT)) tune(channel + 1);
        if (ui.key(K_LEFT)) tune(channel - 1);
        bool c = ui.plain(' ');
        const bool big = r.h > 130;
        const Rect b = {r.r() - 84, r.y + 6, 78, 34};
        if (!ui.drawing && big) c |= press(b, "clicks", "");
        if (c) clicks = !clicks, cfg::set("xray.clicks", clicks);
        if (!ui.drawing) return;
        if (!on) {
            ui.g.fill(r, BG);
            ui.g.icon_in({r.x, r.cy() - 40, r.w, 32}, I_WIFI_OFF, FAINT, 32);
            ui.g.text_in({r.x, r.cy(), r.w, 20}, err == -EBUSY ? "Packets is listening already" : "Core 1 isn't answering", F12B, TEXT, CENTER);
            ui.g.text_in({r.x, r.cy() + 20, r.w, 18}, err == -EBUSY ? "There's one radio: stop it there first" : "The radio for this is in Core 1", F12, DIM, CENTER);
            return;
        }
        draw(r);
        if (big) press(b, "clicks", "Clicks", clicks ? I_VOLUME : I_MUTE, clicks);
    }
    void draw(Rect r)
    {
        const uint32_t now = ui.now;
        const float dt = last ? std::min(0.1f, (float)(now - last) / 1000) : 0;
        last = now;
        for (auto &s : sparks) s.life -= dt * 1.4f;
        sparks.erase(std::remove_if(sparks.begin(), sparks.end(), [](const Spark &s) { return s.life <= 0; }), sparks.end());
        // For every column, the pieces of each row's hill that no nearer one hides, from near to far
        const int W = std::min(320, r.w);
        struct Slice { int16_t top, edge, end; Color line, body; };
        static constexpr int MOST = ROWS;
        std::vector<Slice> sl((size_t)W * MOST);
        std::vector<uint8_t> num((size_t)W);
        const float ahead = std::min(1.0f, (float)(now - row_at) / EVERY), near = (float)(r.b() - 26), far = (float)r.y + (float)r.h * 0.46f, tall = (float)r.h * 0.40f;
        axis_y = (int)near;
        std::vector<int16_t> low((size_t)W, (int16_t)near);
        for (int k = 0; k < ROWS; k++) {
            const float d = ((float)k + ahead) / ROWS, s = 1 / (1 + 1.5f * d), base = far + (near - far) * (s - 0.4f) / 0.6f;
            const uint8_t *row = rows[(first + k) % ROWS];
            const int fade = 32 - (int)(d * 25);
            const float over = (float)(WID - 1) / ((float)W * (0.62f + 0.38f * s) * 0.985f), from = (float)(WID - 1) / 2 - (float)W / 2 * over;
            int before = 0;
            for (int x = 0; x < W; x++) {
                const float u = from + (float)x * over;
                if (u < 0 || u >= WID - 1) { before = 0; continue; }
                const int i = (int)u;
                const float v = (float)row[i] + (float)(row[i + 1] - row[i]) * (u - (float)i);
                const int y = (int)(base - v / 255 * tall * s), y0 = low[(size_t)x];
                const int edge = std::max(y + 1, before ? std::min(before, y + 14) : y + 1);      // steep ones stay joined up
                before = y;
                if (y >= y0) continue;
                const Color c = height((int)v);
                Slice &q = sl[(size_t)(x * MOST + num[(size_t)x]++)];
                q = {(int16_t)y, (int16_t)std::min(edge, y0), (int16_t)y0, grey(c, fade), grey(c, 1 + (int)(v / 255 * 9))};
                low[(size_t)x] = (int16_t)y;
                q.line = k == 0 ? mix(q.line, 0xFFFF, 8) : q.line;
            }
        }
        const int cur = c1::mon_stat().channel;
        paint(r, [&](Gfx &g) {
            g.fill(r, BG);
            const int y0 = g.clip.y, y1 = g.clip.b();
            for (int x = 0; x < W; x++) {
                const Slice *q = &sl[(size_t)x * MOST];
                for (int i = 0; i < num[(size_t)x]; i++, q++) {
                    if (q->end <= y0) break;
                    if (q->top >= y1) continue;
                    Color *p = g.px + r.x + x;
                    for (int y = std::max<int>(q->top, y0), e = std::min<int>(q->end, y1); y < e; y++) p[y * g.stride] = y <= q->edge ? q->line : q->body;
                }
            }
            for (auto &s : sparks) {
                const float x = chx(r, s.ch), y = near - (1 - s.life) * (30 + 90 * s.hi);
                g.circle(x, y, 1 + 1.6f * s.life, grey(s.c, (int)(s.life * 32)));
            }
            for (int c = 1; c <= CH; c++) {
                const int x = (int)chx(r, (float)c);
                const bool here = c == cur, held = c == channel;
                if (r.w < 250 && !here && !held && c % 3 != 1) continue;
                if (held) g.round({x - 11, (int)near + 5, 22, 17}, 5, mix(CARD, BLUE, 9));
                g.text_in({x - 12, (int)near + 5, 24, 17}, std::to_string(c), here ? F12B : F10, here ? TEXT : FAINT, CENTER);
                if (here) g.fill({x - 7, (int)near + 1, 14, 2}, BLUE);
            }
            const int w = g.text(r.x + 10, r.y + 3, std::to_string(per_s), F34, TEXT);
            if (r.w > 250) g.text(r.x + 14 + w, r.y + 10, "frames", F10, DIM), g.text(r.x + 14 + w, r.y + 22, "a second", F10, DIM);
        });
    }
    static float chx(Rect r, float c) { return (float)r.x + (float)r.w * (0.5f + ((c - 0.4f) / (CH + 0.2f) - 0.5f) / 0.985f * 1.0f); }
    bool touch(const Event &e) override
    {
        if (e.t == Event::DOWN && e.x > ui.w - 90 && e.y < 74) return false;
        if (e.t != Event::UP || !on) return true;
        int best = 1;
        for (int c = 2; c <= CH; c++) if (fabsf(chx(ui.body(), (float)c) - (float)e.x) < fabsf(chx(ui.body(), (float)best) - (float)e.x)) best = c;
        tune(best == channel ? 0 : best);
        return true;
    }
    void lower(Gfx &g) override
    {
        head(g, I_WIFI3, channel ? "Channel " + std::to_string(channel) : "All 13 channels", nets.empty() ? "" : std::to_string(nets.size()) + (nets.size() == 1 ? " network" : " networks"), BLUE);
        if (!on) return;
        int y = 24;
        for (size_t i = 0; i < nets.size() && i < 4; i++, y += 15) {
            const Net &n = nets[i];
            g.text(8, y, n.name, F12, TEXT, 118);
            bar(g, {132, y + 5, 66, 6}, strong(n.rssi), BLUE);
            g.text_in({200, y, 34, 15}, std::to_string(n.rssi), F10, DIM, RIGHT);
        }
        if (nets.empty()) g.text(8, 24, "Listening\xE2\x80\xA6", F12, DIM);
        g.hline(8, 86, 224, LINE);
        for (int i = 0; i < 3; i++) if (!said[i].empty()) g.text(8, 89 + i * 15, said[i], F10, i ? mix(said_c[i], BG, 8 + i * 5) : said_c[i], 226);
    }
    std::vector<wm::Hint> hints() override { return {{", /", "Stay on a channel"}, {"Space", "Clicks on, off"}}; }
};
}  // namespace
xr::Page *xr::make_air(wm::App &a) { return new Air(a); }
