// X-Ray, Inside: the deck as a glass model. Its layers come apart, its parts shine as hard as they're working, and it turns as you tilt it.
#include "xray/xr.h"
#include "core1.h"
#include "net.h"
#include "os.h"
#include <algorithm>
#include <atomic>
#include <mutex>

using namespace xr;

namespace {
struct Part {
    const char *name, *wired, *text;     // text nullptr: just there, not chosen
    float x, y, z, w, h, d, away;        // mm: middle and size, y down as you look at the deck, z towards you; away: how far it goes when taken apart
    Color c;
    bool upper;                          // Core 2's half
};
enum { TOUCH, SCREEN2, BOARD2, CHIP2, PSRAM, FLASH, RADIO2, LINK, KEYS, SCREEN1, BOARD1, CHIP1, SOUND, CARD_, MOTION, POWER, NPART };
const Part P[NPART] = {
    {"Touch", "FT6336G, I2C at 0x38", "A grid of clear wires in the glass. A finger changes the charge between them, and the chip works out where, for two fingers at once.", 0, -31, 5, 69, 49, 1, 27, BLUE, true},
    {"Top screen", "ILI9341, 320 x 240, SPI at 80 MHz", "A picture is 150 KB and takes about 15 ms to send. It's sent just behind the row the panel is refreshing, so you never see half of one.", 0, -31, 3, 57.6f, 43.2f, 1.6f, 15, BLUE, true},
    {"", "", nullptr, 0, -31, 0, 84, 50, 1.4f, 0, hex(0x2F8F7A), true},
    {"Core 2", "ESP32-S3, two processors at 240 MHz", "The computer: every window, thread and network connection in Tandem runs here. The Threads page shows what it's busy with.", -16, -31, -3, 17, 17, 2.4f, -12, AMBER, true},
    {"Memory", "8 MB PSRAM, in the chip's package", "Room for windows, stacks and the program itself, which is copied here at the start. The chip's own 512 KB is quicker but small, so pictures are drawn there in strips.", -16, -31, -6, 8, 8, 1.4f, -19, VIOLET, true},
    {"Flash", "16 MB, quad SPI at 80 MHz", "What stays when the power is off: Tandem itself, and the root file system with your home folder.", 6, -40, -3, 8, 6, 1.6f, -12, GREEN, true},
    {"Wi-Fi", "2.4 GHz, in Core 2's chip", "Joins your network. The antenna is a zigzag of copper at the board's edge.", -34, -31, -3, 7, 17, 1, -12, PINK, true},
    {"The link", "UART, 5 megabits a second each way", "Three wires join the two halves. Keys and sensors come up, the lower screen and sound go down, files go both ways. See the Link page.", 12, -10, -3, 12, 5, 4, -8, BLUE, true},
    {"Keyboard", "TCA8418, I2C at 0x34", "56 keys in a grid of 4 by 14, and a chip that does nothing but watch it. Press some: they light up here.", 0, 42, 4, 78, 27, 1.6f, 18, TEXT, false},
    {"Lower screen", "ST7789, 240 x 135, SPI at 40 MHz", "Core 2 draws it and sends only the parts that changed. Core 1 puts them on the glass.", -6.5f, 15, 4, 26.4f, 14.9f, 1.6f, 18, BLUE, false},
    {"", "", nullptr, 0, 31, 0, 84, 52, 1.4f, 0, hex(0x2F8F7A), false},
    {"Core 1", "ESP32-S3, two processors at 240 MHz", "The same chip as Core 2's, with no extra memory. It looks after the keys, card, sound, motion, battery and a second radio.", 26, 15, 4, 17, 20, 2.4f, 12, AMBER, false},
    {"Speaker", "ES8311 codec on I2S", "Numbers go in, 32,000 a second or more, and the codec makes a voltage of each. The speaker is behind the keys.", -27, 44, -4, 18, 14, 4, -14, PINK, false},
    {"Card", "microSD, on an SPI bus of its own", "Maps, courses, music and your files. Core 1 reads it, and Core 2 sees it as /mnt/sd over the link.", 32, 48, -3, 15, 11, 1, -14, GREEN, false},
    {"Motion", "BMI270, I2C", "Tiny weights on springs, etched in silicon. Fifty times a second it says which way is down and how fast you're turning it. It's turning this picture now.", -34, 24, -2, 5, 5, 1.2f, -9, VIOLET, false},
    {"Battery", "Lithium, one cell", "It runs both halves: 5 volts go up the same cable as the link. The charge is worked out from its voltage.", 4, 34, -8, 36, 30, 5, -26, GREEN, false},
};
struct V { float x, y, z; };

struct Inside : Page {
    std::mutex mx;
    float ax = 0, ay = 0;                       // how it lies, from the sensor (its thread)
    bool tilted = false;
    int imu = 0;

    int sel = CHIP2;
    float apart = 0, want_apart = 1;            // 0: in one piece
    float yaw = -0.55f, pitch = 0.95f, dyaw = 0, dpitch = 0, base_x = 0, base_y = 0, lean_x = 0, lean_y = 0;
    float zoom = 1.75f, cx = 0, cy = 0, cz = 0;
    bool close_up = false, held = false, moved = false;
    int fx = 0, fy = 0, x0 = 0, y0 = 0;
    uint32_t last = 0, turned = 0, sampled = 0, t0 = os::millis();
    uint64_t down = 0;
    float glow[NPART] = {}, heat[NPART] = {};
    float key_glow[56] = {};
    V mid[NPART] = {};                          // where each was drawn: for the finger
    int frames = 0, fps = 0;
    uint32_t fps_at = 0;
    // measured
    float load[2] = {}, link_rate = 0, net_rate = 0;
    uint64_t was_idle[2] = {}, was_at = 0, was_link = 0, was_net = 0;
    port::MemInfo mem;
    port::ChipInfo chip;
    c1::Status st;
    net::WifiStatus wifi;
    uint64_t card_all = 0, card_free = 0;
    float temp = 0;
    size_t program = 0;

    explicit Inside(wm::App &a) : Page(a)
    {
        chip = port::chip(), program = port::image_size();
        imu = c1::imu_open([this](const c1::Imu &i) { std::lock_guard<std::mutex> lk(mx); ax += (i.a[0] - ax) * 0.15f, ay += (i.a[1] - ay) * 0.15f, tilted = true; });
        sample();
    }
    ~Inside() override { c1::imu_close(imu); }

    void sample()
    {
        uint64_t total;
        const uint64_t now = os::micros();
        const float dt = was_at ? (float)(now - was_at) : 0;
        for (auto &t : port::tasks(&total))
            for (int c = 0; c < 2; c++)
                if (t.name == (c ? "IDLE1" : "IDLE0")) {
                    if (dt > 0) load[c] = std::min(1.0f, std::max(0.0f, 1 - (float)(t.run_us - was_idle[c]) / dt));
                    was_idle[c] = t.run_us;
                }
        st = c1::status(), wifi = net::wifi_status(), mem = port::mem(), temp = port::temperature_c();
        if (st.card) c1::card_info(&card_all, &card_free);
        uint64_t n = 0;
        for (auto &i : net::ifaces()) if (!i.loopback) n += i.rx_bytes + i.tx_bytes;
        const uint64_t l = (uint64_t)st.rx + st.tx;
        if (dt > 0) link_rate = l >= was_link ? (float)(l - was_link) * 1e6f / dt : 0, net_rate = n >= was_net ? (float)(n - was_net) * 1e6f / dt : 0;
        was_link = l, was_net = n, was_at = now;
        // how hard each is at it, 0..1
        const float cpu = std::max(load[0], load[1]);
        const float h[NPART] = {0, 0.5f, 0, cpu, 0.3f + cpu * 0.4f, 0.1f, std::min(1.0f, net_rate / 50000 + (wifi.connected ? 0.25f : 0)), std::min(1.0f, link_rate / 200000), 0, 0.35f, 0,
                                (float)st.cpu / 100, 0, st.card ? 0.2f : 0, 0.35f, st.charging ? 0.8f : 0.2f};
        memcpy(heat, h, sizeof h);
    }
    void tick(uint32_t now) override
    {
        if (now - sampled > 700) sampled = now, sample(), app.lower_dirty();
        if (now - fps_at >= 1000) fps = (int)((uint32_t)frames * 1000 / (now - fps_at)), frames = 0, fps_at = now;
    }

    // ---- moving
    void step(uint32_t now)
    {
        const float dt = last ? std::min(0.1f, (float)(now - last) / 1000) : 0.016f;
        last = now;
        const float k = 1 - expf(-dt * 5);
        const float grown = std::min(1.0f, (float)(now - t0) / 900);   // it opens a moment after the page does
        apart += ((grown < 1 ? 0 : want_apart) - apart) * k;
        {
            std::lock_guard<std::mutex> lk(mx);
            if (tilted) {
                if (base_x == 0 && base_y == 0) base_x = ax, base_y = ay;
                base_x += (ax - base_x) * dt * 0.35f, base_y += (ay - base_y) * dt * 0.35f;   // however you hold it soon is the middle
                lean_x += ((ax - base_x) - lean_x) * k, lean_y += ((ay - base_y) - lean_y) * k;
            }
        }
        if (!held) {
            yaw += dyaw * dt, pitch += dpitch * dt;
            dyaw *= expf(-dt * 2.5f), dpitch *= expf(-dt * 4);
            if (now - turned > 2500) yaw += dt * 0.12f;                // left alone it turns slowly
        }
        pitch = std::min(1.5f, std::max(-1.5f, pitch));
        const Part &p = P[sel];
        const float fit = std::min(1.0f, (float)ui.w / 320), tz = (close_up ? 3.6f : 1.36f + 0.36f * (1 - apart)) * fit, tx = close_up ? p.x : 0, ty = close_up ? p.y : 0, tt = close_up ? p.z + p.away * apart : 0;
        zoom += (tz - zoom) * k, cx += (tx - cx) * k, cy += (ty - cy) * k, cz += (tt - cz) * k;
        for (int i = 0; i < NPART; i++) glow[i] += ((i == sel ? 1.0f : 0.0f) - glow[i]) * (1 - expf(-dt * 9));
        if (!wm::keys_held(os::self()->pid, &down)) down = 0;
        for (int i = 0; i < 56; i++) key_glow[i] = down >> i & 1 ? 1 : key_glow[i] * expf(-dt * 4);
    }
    struct Cam { float a, b, c, d, e, f, g, h, i, z, x0, y0, cx, cy, cz; };
    Cam cam(Rect r) const
    {
        const float y = yaw - lean_x * 1.1f, p = pitch + lean_y * 1.1f, cs = cosf(y), sn = sinf(y), cp = cosf(p), sp = sinf(p);
        // turned about its own upright axis first, then leant back
        return {cs, -sn, 0, sn * cp, cs * cp, -sp, sn * sp, cs * sp, cp, zoom, (float)r.cx(), (float)r.cy() + 9 * apart * (close_up ? 0 : 1), cx, cy, cz};
    }
    static V see(const Cam &c, float x, float y, float z)
    {
        x -= c.cx, y -= c.cy, z -= c.cz;
        const float X = c.a * x + c.b * y, Y = c.d * x + c.e * y + c.f * z, Z = c.g * x + c.h * y + c.i * z;
        const float s = c.z * 340 / (340 - Z);
        return {c.x0 + X * s, c.y0 + Y * s, Z};
    }
    static void quad(Gfx &g, const V *a, const V *b, const V *c, const V *d, Color col, int t)   // a flat piece of coloured glass
    {
        const V *v[4] = {a, b, c, d};
        float lo = 1e9f, hi = -1e9f;
        for (auto *p : v) lo = std::min(lo, p->y), hi = std::max(hi, p->y);
        const int y0 = std::max(g.clip.y, (int)ceilf(lo - 0.5f)), y1 = std::min(g.clip.b() - 1, (int)floorf(hi - 0.5f));
        for (int y = y0; y <= y1; y++) {
            const float fy = (float)y + 0.5f;
            float l = 1e9f, r = -1e9f;
            for (int i = 0; i < 4; i++) {
                const V &p = *v[i], &q = *v[(i + 1) & 3];
                if ((p.y <= fy) == (q.y <= fy)) continue;
                const float x = p.x + (q.x - p.x) * (fy - p.y) / (q.y - p.y);
                l = std::min(l, x), r = std::max(r, x);
            }
            if (r > l) { const int x0 = (int)(l + 0.5f); g.tint({x0, y, (int)(r + 0.5f) - x0, 1}, col, t); }
        }
    }
    struct Solid { V v[8]; float depth, lit; bool face[6]; int i; };
    void model(Gfx &g, const Solid *s, const Cam &c, float sweep)
    {
        static const uint8_t F[6][4] = {{0, 1, 2, 3}, {7, 6, 5, 4}, {4, 5, 1, 0}, {3, 2, 6, 7}, {1, 5, 6, 2}, {4, 0, 3, 7}};   // front, back, top, bottom, right, left
        static const uint8_t E[12][4] = {{0, 1, 0, 2}, {1, 2, 0, 4}, {2, 3, 0, 3}, {3, 0, 0, 5}, {4, 5, 1, 2}, {5, 6, 1, 4}, {6, 7, 1, 3}, {7, 4, 1, 5}, {0, 4, 2, 5}, {1, 5, 2, 4}, {2, 6, 3, 4}, {3, 7, 3, 5}};
        for (int k = 0; k < NPART; k++) {
            const Solid &o = s[k];
            const Part &p = P[o.i];
            float lo = 1e9f, hi = -1e9f;
            for (auto &v : o.v) lo = std::min(lo, v.y), hi = std::max(hi, v.y);
            if (hi < (float)g.clip.y - 3 || lo > (float)g.clip.b() + 3) continue;
            const bool board = !p.text;
            const float on = glow[o.i];
            const int fill = (int)((board ? 3 : 4) + 3 * o.lit + 9 * on);
            for (int f = 0; f < 6; f++) if (o.face[f]) quad(g, &o.v[F[f][0]], &o.v[F[f][1]], &o.v[F[f][2]], &o.v[F[f][3]], p.c, fill);
            if (o.i == KEYS) keys(g, c);
            const Color base = on > 0.02f ? mix(p.c, 0xFFFF, (int)(on * 16)) : p.c;
            const int bright = std::min(32, (int)((board ? 9 : 15) + 8 * o.lit + 16 * on));
            for (auto &e : E) {
                const bool near = o.face[e[2]] || o.face[e[3]];
                const V &a = o.v[e[0]], &b = o.v[e[1]];
                if (near && on > 0.3f) g.line(a.x, a.y, b.x, b.y, 3.6f, grey(p.c, (int)(on * 11)));
                if (near) g.line(a.x, a.y, b.x, b.y, 1.1f, grey(base, bright));
                else if (!board) g.line(a.x, a.y, b.x, b.y, 0.8f, grey(base, bright / 3));
            }
        }
    }
    void keys(Gfx &g, const Cam &c)
    {
        const Part &p = P[KEYS];
        const float z = p.z + p.away * apart + p.d;
        for (int i = 0; i < 56; i++) {
            const float x = p.x - p.w / 2 + 3 + (float)(i % 14) * 5.3f, y = p.y - p.h / 2 + 2 + (float)(i / 14) * 6.1f, up = z - key_glow[i] * 1.4f;
            const V a = see(c, x, y, up), b = see(c, x + 3.9f, y, up), d = see(c, x + 3.9f, y + 4.4f, up), e = see(c, x, y + 4.4f, up);
            const float l = key_glow[i];
            quad(g, &a, &b, &d, &e, l > 0.05f ? mix(TEXT, AMBER, (int)(l * 32)) : TEXT, 5 + (int)(l * 27));
        }
    }
    void wire(Gfx &g, const Cam &c, uint32_t now)   // the cable, and what's in it
    {
        const V q[5] = {{12, -7.5f, -3 - 8 * apart}, {12, -4, -3 - 8 * apart}, {8, -1, -6}, {4, 3, -2 - 2 * apart}, {4, 8, 0}};
        for (int w = 0; w < 3; w++) {
            V s[5];
            for (int i = 0; i < 5; i++) s[i] = see(c, q[i].x + (float)(w - 1) * 1.6f, q[i].y, q[i].z);
            for (int i = 0; i < 4; i++) g.line(s[i].x, s[i].y, s[i + 1].x, s[i + 1].y, 1.2f, grey(w == 1 ? FAINT : BLUE, 14));
            if (w == 1) continue;
            const int n = 1 + (int)std::min(5.0f, link_rate / 30000);
            for (int k = 0; k < n; k++) {
                float t = fmodf((float)(now % 60000) / 700 + (float)k / (float)n, 1);
                if (w) t = 1 - t;
                const float f = t * 4;
                const int i = std::min(3, (int)f);
                const float u = f - (float)i;
                g.circle(s[i].x + (s[i + 1].x - s[i].x) * u, s[i].y + (s[i + 1].y - s[i].y) * u, 1.8f, w ? AMBER : TEXT);
            }
        }
    }
    void draw(Rect r)
    {
        const uint32_t now = ui.now;
        step(now);
        frames++;
        const Rect a = r;
        const Cam c = cam({r.x, r.y, r.w, r.h - (r.h > 120 ? 30 : 0)});
        const float sweep = (float)(now % 7000) / 7000 * 190 - 95;      // a sheet of light goes down through it
        static const float C[8][3] = {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}, {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}};
        static const uint8_t F[6][3] = {{0, 1, 2}, {7, 6, 5}, {4, 5, 1}, {3, 2, 6}, {1, 5, 6}, {4, 0, 3}};
        Solid s[NPART];
        for (int i = 0; i < NPART; i++) {
            const Part &p = P[i];
            const float z = p.z + p.away * apart, d = (p.y - sweep) / 9;
            for (int k = 0; k < 8; k++) s[i].v[k] = see(c, p.x + C[k][0] * p.w / 2, p.y + C[k][1] * p.h / 2, z + C[k][2] * p.d / 2);
            mid[i] = see(c, p.x, p.y, z);
            s[i].i = i, s[i].depth = mid[i].z;
            s[i].lit = std::min(1.0f, heat[i] * (0.8f + 0.2f * sinf((float)now * 0.006f + (float)i)) + expf(-d * d));
            for (int f = 0; f < 6; f++) {
                const V &u = s[i].v[F[f][0]], &v = s[i].v[F[f][1]], &w = s[i].v[F[f][2]];
                s[i].face[f] = (v.x - u.x) * (w.y - v.y) - (v.y - u.y) * (w.x - v.x) > 0;
            }
        }
        // the layers lie on each other: the farthest first, by how the pile lies, then by depth
        const bool top = c.i >= 0;
        std::sort(s, s + NPART, [&](const Solid &a, const Solid &b) {
            const float za = P[a.i].z + P[a.i].away * apart, zb = P[b.i].z + P[b.i].away * apart;
            if (P[a.i].upper != P[b.i].upper) return P[a.i].upper == (c.h >= 0);
            return za != zb ? (za < zb) == top : a.depth < b.depth;
        });
        const std::string about = value(sel);
        paint(a, [&](Gfx &g) {
            g.fill(a, BG);
            model(g, s, c, sweep);
            wire(g, c, now);
            // what's chosen, by name
            const V &m = mid[sel];
            const int tw = text_w(P[sel].name, F16) + 4;
            const bool right = m.x < (float)a.cx();
            const int lx = right ? a.r() - 10 - tw : a.x + 10, ly = a.y + 8;
            const float ex = right ? (float)lx : (float)(lx + tw), my = (float)(ly + 21);
            g.line((float)lx, my, (float)(lx + tw), my, 1, P[sel].c);
            g.line(ex, my, m.x, m.y, 1, grey(P[sel].c, 20));
            g.circle(m.x, m.y, 2.4f, TEXT);
            g.text(lx + 2, ly, P[sel].name, F16, TEXT);
            if (a.h > 120) {
                g.text_in({a.x + 10, a.b() - 26, a.w - 60, 20}, about, F12B, TEXT);
                g.text_in({a.r() - 50, a.b() - 26, 42, 20}, std::to_string(fps) + " fps", F10, FAINT, RIGHT);
            }
        });
    }

    // ---- what each says of itself
    static std::string pct(float v) { return std::to_string((int)(v * 100 + 0.5f)) + "%"; }
    static std::string rate(float v) { return os::human((uint64_t)v) + "B/s"; }
    std::string value(int i) const
    {
        const bool on = st.online;
        switch (i) {
            case TOUCH: return "Two fingers, " + std::to_string((int)(wm::idle_ms() / 1000)) + " s since the last touch or key";
            case SCREEN2: return "This page: " + std::to_string(fps) + " pictures a second";
            case CHIP2: return "Processors " + pct(load[0]) + " and " + pct(load[1]) + (temp == temp ? os::format(", %.0f\xC2\xB0", temp) : "");
            case PSRAM: return os::human(mem.free) + " free of " + os::human(mem.total);
            case FLASH: return "Tandem takes " + os::human(program) + " of " + os::human(chip.flash);
            case RADIO2: return wifi.connected ? wifi.ssid + os::format(", %d dBm, ", wifi.rssi) + rate(net_rate) : wifi.enabled ? "Not on a network" : "Off";
            case LINK: return on ? rate(link_rate) + " just now" : "Core 1 isn't answering";
            default: break;
        }
        if (!on) return "Core 1 isn't answering";
        switch (i) {
            case KEYS: { int n = 0; for (int k = 0; k < 56; k++) n += (int)(down >> k & 1); return n ? std::to_string(n) + (n == 1 ? " key down" : " keys down") : "Press a key"; }
            case SCREEN1: return "Only what changed is sent";
            case CHIP1: return os::format("Busy %d%%, ", st.cpu) + os::human(st.free_ram) + " free";
            case SOUND: return "Volume " + std::to_string(cfg::num("sound.volume", 60)) + "%";
            case CARD_: return !st.card ? "No card" : card_all ? os::human(card_free) + " free of " + os::human(card_all) : "In";
            case MOTION: return os::format("Lying %.0f\xC2\xB0 sideways, %.0f\xC2\xB0 forwards", asinf(std::max(-1.0f, std::min(1.0f, ax))) * -57.3f, asinf(std::max(-1.0f, std::min(1.0f, ay))) * 57.3f);
            case POWER: return st.batt_pct < 0 ? "Not known yet" : os::format("%d%%, %.2f V", st.batt_pct, st.batt_mv / 1000.0f) + (st.charging ? ", charging" : "");
            default: return "";
        }
    }

    // ---- hands
    void choose(int d) { do sel = (sel + d + NPART) % NPART; while (!P[sel].text); app.lower_dirty(); }
    bool touch(const Event &e) override
    {
        const uint32_t now = os::millis();
        if (e.t == Event::DOWN) { held = true, moved = false, x0 = fx = e.x, y0 = fy = e.y, dyaw = dpitch = 0; turned = now; return true; }
        if (e.t == Event::MOVE) {
            if (!moved && abs(e.x - x0) + abs(e.y - y0) < 7) return true;
            moved = true;
            const float a = (float)(e.x - fx) * -0.011f, b = (float)(e.y - fy) * 0.011f;
            yaw += a, pitch += b, fx = e.x, fy = e.y;
            dyaw = dyaw * 0.5f + a * 25, dpitch = dpitch * 0.5f + b * 25;   // let go, it goes on for a bit
            turned = now;
            return true;
        }
        held = false, turned = now;
        if (moved) return true;
        int best = -1;
        float bd = 34 * 34;
        for (int i = 0; i < NPART; i++) {
            if (!P[i].text) continue;
            const float d = (mid[i].x - (float)e.x) * (mid[i].x - (float)e.x) + (mid[i].y - (float)e.y) * (mid[i].y - (float)e.y);
            if (d < bd) bd = d, best = i;
        }
        if (best < 0) close_up = false; else if (best == sel) close_up = !close_up; else sel = best;
        app.lower_dirty();
        return true;
    }
    void view(Rect r) override
    {
        if (ui.key(K_RIGHT)) choose(1);
        if (ui.key(K_LEFT)) choose(-1);
        if (ui.key(K_ENTER)) close_up = !close_up;
        if (ui.plain(' ')) want_apart = want_apart > 0.5f ? 0 : 1;
        if (close_up && ui.back()) close_up = false;
        if (ui.drawing) draw(r);
    }
    void lower(Gfx &g) override
    {
        const Part &p = P[sel];
        head(g, I_CHIP, p.name, p.upper ? "Core 2" : "Core 1", p.c);
        g.text(8, 23, value(sel), F12B, p.c, 224);
        g.text(8, 40, p.wired, F10, DIM, 224);
        g.wrap({8, 57, 226, 78}, p.text, F12, TEXT);
    }
    std::vector<wm::Hint> hints() override { return {{", /", "Another part"}, {"Enter", "Closer, and back"}, {"Space", "Apart, together"}}; }
};
}  // namespace
xr::Page *xr::make_inside(wm::App &a) { return new Inside(a); }
