// Maps: following a hike. Fed a fix a second. You are at the nearest point of the trail, looked for first near where you
// were (so a loop's end, which is its start too, doesn't pull you back), and elsewhere on it only when five fixes running
// agree. The numbers were tuned on made-up and real walks in the older Maps app.
#pragma once
#include "find.h"

namespace maps {
struct Hike {
    enum S : uint8_t { OFF, ON, DONE } state = OFF;
    bool lost = false, reached = false;   // off the trail; been on it
    bool whole = false;              // walked to the end
    int seg = 0;
    float along = 0, off = 0, frac = 0;
    float walked = 0, speed = 0, fastest = 0, alt = 0, up = 0, down = 0;   // metres, km/h
    uint32_t ms = 0, moving_ms = 0;

    void begin(const Trail *trail, uint32_t now)
    {
        *this = Hike();
        t = trail, state = ON, last = now;
        const float h = (float)t->e.est_min / 60;
        guess = h > 0 ? (float)t->e.len_m / 1000 / h : 4;
        if (guess < 0.5f || guess > 12) guess = 4;
    }
    float left() const { return t ? std::max(0.0f, t->total() - along) : 0; }
    float pace() const { return moving_ms > 120000 && walked > 150 ? walked / 1000 / ((float)moving_ms / 3600000) : guess; }   // yours, once there is enough of it
    uint32_t left_s() const { return (uint32_t)(left() / 1000 / pace() * 3600); }
    void tick(uint32_t now)
    {
        const uint32_t dt = std::min<uint32_t>(now - last, 5000);
        last = now;
        if (state != ON) return;
        ms += dt;
        if (moving) moving_ms += dt;
    }
    void fix(uint32_t now, double x, double y, float acc, float kmh, bool has_alt, float a)
    {
        tick(now);
        if (state != ON || !t || t->cum.size() < 2) return;
        const double m = metres(y);
        if (!known) known = true, mx = lx = x, my = ly = y, last_fix = now;
        else mx += (x - mx) * 0.3, my += (y - my) * 0.3;   // the wander smoothed out
        const float gap = (float)(now - last_fix) / 1000, reach = 45 + std::min(acc, 30.0f);
        last_fix = now;
        At w = nearest(mx, my, m, along - 150, along + 40 + 3 * std::min(gap, 600.0f), true);
        if (w.off > reach) {
            const At g = nearest(mx, my, m, -1, t->total() + 1, false);
            if (g.off <= 20 + std::min(acc, 20.0f) / 2 && (g.along > along || w.off > 150)) {
                jumps = fabsf(g.along - jump) < 60 ? jumps + 1 : 1, jump = g.along;
                if (jumps >= 5) w = g, jumps = 0;
            } else jumps = 0;
        } else jumps = 0;
        off = w.off, lost = off > reach;
        if (!lost) reached = true, seg = w.seg, frac = w.t, along = w.along;
        const float step = (float)(hypot(mx - lx, my - ly) * m), need = 6 + std::min(acc, 20.0f) / 5;
        const bool stepped = step >= need && (kmh > 1 || step >= 3 * need);   // standing still adds nothing
        if (stepped) { if (step < 30 + 3 * gap) walked += step; lx = mx, ly = my; }
        speed = kmh, moving = kmh > 1.2f || stepped;
        if (moving && kmh < 25) fastest = std::max(fastest, kmh);
        if (has_alt) {
            if (!alt_known) alt_known = true, alt = ref = a;
            alt += (a - alt) * 0.3f;
            if (alt - ref >= 3) up += alt - ref, ref = alt; else if (ref - alt >= 3) down += ref - alt, ref = alt;
        }
        const size_t n = t->pt.size();
        if (along > t->total() * 0.85f && along >= t->total() - 60 && hypot(mx - t->pt[n - 2], my - t->pt[n - 1]) * m < 40 + std::min(acc, 20.0f)) state = DONE, whole = true;
    }

private:
    struct At { int seg; float t, along, off; };
    const Trail *t = nullptr;
    float guess = 4, ref = 0, jump = 0;
    int jumps = 0;
    bool moving = false, known = false, alt_known = false;
    uint32_t last = 0, last_fix = 0;
    double mx = 0, my = 0, lx = 0, ly = 0;
    // Where the line passes a place twice (out and back on one path), the pass ahead of where you were wins.
    At nearest(double x, double y, double m, float lo, float hi, bool ahead) const
    {
        At best = {0, 0, 0, 1e9f};
        float score = 1e9f;
        for (size_t i = 0; i + 1 < t->cum.size(); i++) {
            if (t->cum[i + 1] < lo || t->cum[i] > hi) continue;
            const double ax = t->pt[i * 2], ay = t->pt[i * 2 + 1], dx = t->pt[i * 2 + 2] - ax, dy = t->pt[i * 2 + 3] - ay, l2 = dx * dx + dy * dy;
            double u = l2 > 0 ? ((x - ax) * dx + (y - ay) * dy) / l2 : 0;
            u = u < 0 ? 0 : u > 1 ? 1 : u;
            const float d = (float)(hypot(ax + u * dx - x, ay + u * dy - y) * m), a = t->cum[i] + (float)u * (t->cum[i + 1] - t->cum[i]);
            const float s = d + (ahead && a < along ? (along - a) / 2 : 0);
            if (s < score) score = s, best = {(int)i, (float)u, a, d};
        }
        return best;
    }
};
}  // namespace maps
