// Level: a spirit level. Flat on something it's a bubble, stood on an edge it's a horizon and one angle (level/level.h).
// Core 1 has the motion sensor, and shows the same as two vials.
#include "wm.h"
#include "core1.h"
#include "os.h"
#include "level/level.h"
#include <math.h>
#include <mutex>

using namespace wm;

namespace {
struct LevelApp : App {
    std::mutex mx;                      // the link's thread fills these
    Level in;
    uint32_t in_at = 0;
    int hi = 0;

    Level L;                            // what's shown
    Shown sx, sy, se, st;
    float X = 0, Y = 0, E = 0, T = 0;   // from the zero that's set; T: flat, the steepest way
    float zx = 0, zy = 0, ze = 0;       // your zero, flat and on edge
    float drawn[3] = {}, stirred[3] = {};
    bool hold = false, there = false, level = false, online = false;
    uint32_t opened_at = 0, awake_at = 0;

    void opened(const std::string &) override
    {
        covers = true, lower_every = 60, opened_at = os::millis();
        zx = (float)cfg::num("level.x", 0) / 100, zy = (float)cfg::num("level.y", 0) / 100, ze = (float)cfg::num("level.edge", 0) / 100;
        hi = c1::imu_open([this](const c1::Imu &i) { std::lock_guard<std::mutex> lk(mx); in.feed(i.a, i.at), in_at = os::millis(); });
    }
    ~LevelApp() override { if (hi) c1::imu_close(hi); }

    int period() override { return 20; }   // the sensor's 50 a second
    bool tick() override
    {
        const uint32_t now = os::millis();
        Level l;
        bool ok;
        { std::lock_guard<std::mutex> lk(mx); l = in, ok = in.have && now - in_at < 1500; }
        const bool turned = ok != there || (ok && !hold && (l.edge != L.edge || l.quarter != L.quarter));
        there = ok;
        if (ok && !hold) L = l, look();
        const float v[3] = {X, Y, E};
        auto moved = [&](const float *was, float by) { return fabsf(v[0] - was[0]) > by || fabsf(v[1] - was[1]) > by || fabsf(v[2] - was[2]) > by; };
        if (moved(stirred, 0.2f)) {        // somebody is levelling something: the screens stay on
            for (int i = 0; i < 3; i++) stirred[i] = v[i];
            if (focused() && now - awake_at > 1000) awake_at = now, stay_awake();
        }
        const bool was = online;
        online = c1::status().online;
        if (!turned && !moved(drawn, 0.02f)) return !there && (online != was || now - opened_at < 2500);
        for (int i = 0; i < 3; i++) drawn[i] = v[i];
        return true;
    }
    void look()
    {
        X = L.edge ? 0 : L.x - zx, Y = L.edge ? 0 : L.y - zy, E = L.edge ? L.e - ze : 0;
        T = sqrtf(X * X + Y * Y);
        level = (L.edge ? fabsf(E) : T) < (level ? 0.45f : 0.3f);
        sx(X), sy(Y), se(E), st(T);
    }
    bool zeroed() const { return L.edge ? ze != 0 : zx != 0 || zy != 0; }
    void zero()   // this is level; again: back to what the sensor says
    {
        if (!there) return;
        const bool clear = zeroed();
        if (L.edge) ze = clear ? 0 : L.e, cfg::set("level.edge", (int)lroundf(ze * 100));
        else zx = clear ? 0 : L.x, zy = clear ? 0 : L.y, cfg::set("level.x", (int)lroundf(zx * 100)), cfg::set("level.y", (int)lroundf(zy * 100));
        look();
        ui.dirty = true;
    }

    // ---- drawing
    Color ink() const { return level ? th.good : th.accent; }
    static std::string deg(float v) { return os::format("%.1f\xC2\xB0", fabsf(v)); }
    static const char *side(float v, const char *more, const char *less, const char *none) { return v > 0.04f ? more : v < -0.04f ? less : none; }
    const char *say_x() const { return side(sx.v, "Right is higher", "Left is higher", "Left and right"); }
    const char *say_y() const { return side(sy.v, "Far is higher", "Near is higher", "Near and far"); }
    const char *say_e() const { return side(se.v, "Right is higher", "Left is higher", "Level"); }
    static float go(float deg, float room) { const float r = room * (1 - expf(-fabsf(deg) / 7)); return deg < 0 ? -r : r; }   // fine near the middle, never off the end

    void bubble(float cx, float cy, float R)
    {
        Gfx &g = ui.g;
        const float b = fmaxf(8, R * 0.18f), room = R - b - 3, t = go(T, room);
        const float bx = T > 0 ? t * X / T : 0, by = T > 0 ? -t * Y / T : 0;
        g.circle(cx, cy, R, level ? mix(th.panel, th.good, 5) : th.panel);
        g.circle(cx, cy, R * 0.6f, level ? mix(th.card, th.good, 6) : th.card);
        const Color line = level ? mix(th.line, th.good, 10) : th.line;
        g.line(cx - R + 1, cy, cx + R - 1, cy, 1, line), g.line(cx, cy - R + 1, cx, cy + R - 1, 1, line);
        g.circle(cx, cy, b + 4, level ? mix(th.card, th.good, 12) : th.press);
        g.circle(cx + bx, cy + by, b, ink());
        g.circle(cx + bx - b * 0.32f, cy + by - b * 0.36f, b * 0.24f, mix(ink(), 0xFFFF, 18));
    }
    void flat(Rect a)
    {
        Gfx &g = ui.g;
        g.fill(a, th.bg);
        const Color big = level ? th.good : th.text;
        if (a.w < 250) {                                   // half a screen: the number under it
            const int R = std::min(a.w, a.h - 46) / 2 - 6;
            if (R > 20) bubble((float)a.cx(), (float)(a.y + R + 6), (float)R);
            g.text_in({a.x, a.b() - 44, a.w, 40}, deg(st.v), F34, big, CENTER);
            return;
        }
        const int R = a.h / 2 - 7, x = a.x + 2 * R + 34, w = a.r() - x - 12;
        bubble((float)(a.x + R + 14), (float)a.cy(), (float)R);
        const bool tall = a.h > 140;
        int y = a.cy() - (tall ? 68 : 32);
        g.text(x - 2, y, deg(st.v), tall ? F48 : F34, big, w + 4);
        y += tall ? 70 : 44;
        auto row = [&](const char *what, float v) { g.text(x, y, what, F12, th.dim, w - 36); g.text_in({x, y - 1, w, 18}, deg(v), F12B, th.text, RIGHT); y += 21; };
        row(say_x(), sx.v);
        if (tall) row(say_y(), sy.v), state(x, y + 4);
    }
    void state(int x, int y)
    {
        if (hold) ui.g.icon(x, y, I_PAUSE, th.warn, 16), ui.g.text(x + 20, y + 1, "Held", F12, th.warn);
        else if (zeroed()) ui.g.text(x, y + 1, "From your zero", F12, th.faint);
    }
    void horizon(Rect a)   // the land stays level, however the deck leans
    {
        Gfx &g = ui.g;
        const float t = ((float)L.quarter * 90 + E) * 0.0174533f;
        const float ux = sinf(t), uy = -cosf(t);           // up
        const Color land = mix(th.bg, ink(), level ? 13 : 10);
        const int32_t dx = (int32_t)(-ux * 2097152);       // how deep a pixel is, 32 a pixel, in 16.16
        for (int y = a.y; y < a.b(); y++) {
            Color *p = g.px + y * g.stride + a.x;
            const float d = -((float)a.x + 0.5f - (float)a.cx()) * ux - ((float)y + 0.5f - (float)a.cy()) * uy;
            int32_t v = (int32_t)((d + 0.5f) * 2097152);
            for (int x = 0; x < a.w; x++, v += dx) p[x] = v <= 0 ? th.bg : v >= 32 << 16 ? land : mix(th.bg, land, v >> 16);
        }
        const bool large = a.w >= 200 && a.h >= 110;
        // where it would be, level
        const Color mark = level ? th.good : th.dim;
        if (L.quarter & 1) g.fill({a.cx() - 1, a.y + 4, 2, 16}, mark), g.fill({a.cx() - 1, a.b() - 20, 2, 16}, mark);
        else g.fill({a.x + 6, a.cy() - 1, 22, 2}, mark), g.fill({a.r() - 28, a.cy() - 1, 22, 2}, mark);
        g.text_in({a.x, a.cy() - (large ? 42 : 24), a.w, large ? 68 : 44}, deg(se.v), large ? F48 : F34, level ? th.good : th.text, CENTER);
        g.text_in({a.x, a.cy() + (large ? 30 : 18), a.w, 18}, say_e(), F12, th.text, CENTER);
        if (large) state(a.x + 12, a.b() - 24);
    }
    bool press(Rect r, const char *id, const char *label, Icon ic, bool on)   // for fingers: Enter and Space do the same
    {
        const auto h = ui.hit(ui.id(id), r, false);
        if (ui.drawing) {
            const Color c = on ? th.accent : th.text;
            const int tw = text_w(label, F12B), iw = r.w > tw + 34 ? 22 : 0, x = r.x + (r.w - tw - iw) / 2;
            ui.g.round(r, RAD, h.down ? th.press : on ? th.sel : th.card);
            if (iw) ui.g.icon(x, r.cy() - 8, ic, c);
            ui.g.text(x + iw, r.y + (r.h - F12B.h) / 2, label, F12B, c);
        }
        return h.click;
    }
    void view() override
    {
        Rect r = ui.body();
        if (!there) {
            if (!ui.drawing) return;
            ui.g.fill(th.bg);
            const bool on = c1::status().online, soon = on && os::millis() - opened_at < 2000;
            ui.g.icon_in({r.x, r.cy() - 44, r.w, 32}, I_LEVEL, th.faint, 32);
            ui.g.text_in({r.x, r.cy() - 4, r.w, 22}, !on ? "Core 1 isn't answering" : soon ? "One moment" : "No motion sensor", F16, th.text, CENTER);
            if (!soon) ui.g.text_in({r.x, r.cy() + 20, r.w, 18}, on ? "Core 1 has none, or it didn't start" : "The sensor is in Core 1", F12, th.dim, CENTER);
            return;
        }
        bool z = ui.key(K_ENTER), h = ui.plain(' ');
        if (r.h >= 130) {
            Rect b = r.bottom(46);
            if (ui.drawing) ui.g.fill(b, th.bg);
            b = b.in(8, 4);
            const int w = (b.w - 8) / 2;
            z |= press({b.x, b.y, w, b.h}, "zero", zeroed() ? "Clear zero" : "Set zero", I_LOCATE, zeroed());
            h |= press({b.x + w + 8, b.y, w, b.h}, "hold", hold ? "Let go" : "Hold", hold ? I_PLAY : I_PAUSE, hold);
        }
        if (z) zero();
        if (h) hold = !hold, ui.dirty = true;
        if (!ui.drawing) return;
        ui.g.clip = r;
        if (L.edge) horizon(r); else flat(r);
        ui.g.clip = ui.body();
    }

    // below: the same as vials
    void vial(Gfx &g, Rect r, float v)
    {
        const int b = r.h - 6, bw = b * 2;
        g.round(r, 5, level ? mix(th.card, th.good, 6) : th.card);
        for (int s = -1; s <= 1; s += 2) g.fill({r.cx() + s * (bw / 2 + 3) - (s < 0), r.y, 1, r.h}, level ? th.good : th.faint);
        const int x = r.cx() + (int)lroundf(go(v, (float)(r.w - bw) / 2 - 4));
        g.round({x - bw / 2, r.y + 3, bw, b}, 4, ink());
    }
    bool lower(Gfx &g) override
    {
        if (!there) return false;
        g.fill(th.bg);
        g.fill({0, 0, LW, 20}, th.panel);
        g.icon(6, 2, I_LEVEL, ink());
        g.text_in({26, 0, 110, 20}, level ? "Level" : L.edge ? "On its edge" : "Lying flat", F12B, th.text);
        g.text_in({LW - 104, 0, 98, 20}, hold ? "Held" : zeroed() ? "From your zero" : "", F10, hold ? th.warn : th.dim, RIGHT);
        if (L.edge) {
            g.text_in({0, 22, LW, 52}, deg(se.v), F34, level ? th.good : th.text, CENTER);
            vial(g, {12, 78, LW - 24, 24}, E);
        } else for (int k = 0; k < 2; k++) {
            const int y = 25 + k * 42;
            g.text(8, y, k ? say_y() : say_x(), F12, th.dim);
            g.text_in({LW - 78, y - 2, 70, 20}, deg(k ? sy.v : sx.v), F16, level ? th.good : th.text, RIGHT);
            vial(g, {8, y + 19, LW - 16, 16}, k ? Y : X);
        }
        g.text(8, 118, std::string("Enter: ") + (zeroed() ? "clear zero" : "set zero") + "    Space: " + (hold ? "let go" : "hold") + "    Esc: home", F10, th.faint);
        return true;
    }
    std::vector<Hint> hints() override { return {{"Enter", "Set zero, clear it"}, {"Space", "Hold the reading"}}; }
};
}  // namespace
TANDEM_APP(level, "Level", I_LEVEL, 0xA4C639, LevelApp, 12, 6, false, "A spirit level: flat, or stood on an edge")
