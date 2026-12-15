// TinyDeck Maps: a hike along a trail (portable: the PC tests it with made-up walks).
//
// Fed each GPS fix (about once a second). Where along the trail you are is the nearest point of its line,
// looked for first near where you were (so a loop's end, which is also its start, doesn't pull you back to
// the beginning), then anywhere (a shortcut, a wrong turn and back). From that: how far is left, a time
// for it from your own pace once there is enough of it (else the trail's own estimate), and when you're
// done. And the numbers people like: how far you've walked (fixes a few metres apart, so standing still
// adds nothing), moving time, speeds, the climb from the GPS's height (in 3 m steps, so its wander
// doesn't add up), calories (roughly: a 70 kg walker).
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "maptrails.h"
#include "maplink.h"

namespace hike {

// a trail or camp for its card on the CYD (ML_TRAIL; then the name, detail and description)
inline int trail_to_link(uint8_t *out, int cap, const mtrails::Info &in, float away_m, uint8_t show)
{
    MlTrail t = {};
    t.id = in.id, t.kind = in.e.kind, t.flags = in.e.flags, t.diff = in.e.diff, t.show = show;
    t.len_m = in.e.len_m, t.est_min = in.e.est_min, t.facil = in.facil, t.surface = in.surface, t.dog = in.dog;
    t.away_m = (uint16_t)(away_m < 0 || away_m > 65000 ? 0xFFFF : away_m);
    int k = 0;
    memcpy(out, &t, sizeof t);
    k += sizeof t;
    auto put = [&](const char *s, int lb, int most) {
        int n = (int)strlen(s);
        if (n > most) n = most;
        if (k + lb + n > cap) n = cap - k - lb > 0 ? cap - k - lb : 0;
        out[k++] = (uint8_t)n;
        if (lb == 2) out[k++] = (uint8_t)(n >> 8);
        memcpy(out + k, s, n);
        k += n;
    };
    put(in.name, 1, 63);
    put(in.detail, 1, 63);
    put(in.desc, 2, 600);
    return k;
}

enum : uint8_t { OFF, ON, DONE };   // no hike, under way, finished (the summary shows until it's put away)

struct Track {
    int n = 0;
    uint32_t pt[mtrails::MAX_PTS * 2];   // x, y
    float cum[mtrails::MAX_PTS];         // metres from the start
    float total = 0;
    double m = 1;                        // metres per world unit, here
    void measure()
    {
        m = mtrails::mpu(n ? pt[1] : 0);
        cum[0] = 0;
        for (int i = 1; i < n; i++) cum[i] = cum[i - 1] + (float)(hypot((double)pt[i * 2] - pt[i * 2 - 2], (double)pt[i * 2 + 1] - pt[i * 2 - 1]) * m);
        total = n ? cum[n - 1] : 0;
    }
};

struct Where { int seg; float t, along, off; };   // segment, how far along it (0..1), metres along the trail, metres off it

class Hike {
public:
    uint8_t state = OFF;
    uint32_t id = mtrails::NONE;
    bool automatic = false;       // started by itself, at the trailhead
    float default_kmh = 4;        // until your own pace is known
    // where
    int seg = 0;
    float frac = 0, along = 0, off = 0;
    bool off_trail = false;
    // the numbers
    float walked = 0;             // metres
    uint32_t elapsed_ms = 0, moving_ms = 0;
    float speed_kmh = 0, max_kmh = 0;
    float alt = 0, up = 0, down = 0;
    bool have_alt = false;

    void begin(uint32_t trail, const Track &t, float est_kmh, bool by_itself, uint32_t now)
    {
        *this = Hike();
        state = ON;
        id = trail;
        default_kmh = est_kmh > 0.5f ? est_kmh : 4;
        automatic = by_itself;
        tr = &t;
        last_ms = now;
    }
    void end() { if (state == ON) state = DONE; }
    void close() { state = OFF; id = mtrails::NONE; }
    void attach(const Track &t) { tr = &t; }   // after the track was loaded again (a restart)

    float total() const { return tr ? tr->total : 0; }
    float left() const { float l = total() - along; return l > 0 ? l : 0; }
    float pace_kmh() const   // your own once you've moved a while, else the trail's estimate
    {
        if (moving_ms > 120000 && walked > 150) return walked / 1000.0f / (moving_ms / 3600000.0f);
        return default_kmh;
    }
    uint32_t left_s() const { return (uint32_t)(left() / 1000.0f / pace_kmh() * 3600.0f); }
    float kcal() const { return walked / 1000.0f * 55 + up * 0.7f; }

    // time passing (the clock runs while the hike is on, fix or not)
    void tick(uint32_t now)
    {
        if (state != ON) { last_ms = now; return; }
        uint32_t dt = now - last_ms;
        last_ms = now;
        if (dt > 5000) dt = 5000;   // the app was away: don't count the gap
        elapsed_ms += dt;
        if (moving) moving_ms += dt;
    }

    // a fix: x, y world units; acc metres; speed km/h; alt metres (has_alt false: none)
    void fix(uint32_t now, uint32_t x, uint32_t y, float acc, float kmh, bool has_alt, float alt_m)
    {
        tick(now);
        if (state != ON || !tr || tr->n < 2) return;
        const Track &t = *tr;
        double m = t.m;
        // where you are, the GPS's wander smoothed out (a second or two behind while you walk)
        if (!have_last) have_last = true, mx = x, my = y, lx = x, ly = y, last_fix = now;
        else mx += ((double)x - mx) * 0.3, my += ((double)y - my) * 0.3;
        float gap = (now - last_fix) / 1000.0f;
        last_fix = now;
        // along the trail: near where you were (no further ahead than you could have walked since), else
        // somewhere else on it once three fixes running agree (a shortcut, a wrong turn and back)
        float reach = 45 + (acc < 30 ? acc : 30);   // how far off the line still counts as on it
        Where w = nearest(mx, my, along - 150, along + 40 + 3 * (gap < 600 ? gap : 600), true);
        if (w.off > reach) {
            // elsewhere on it: you're right on that stretch, five fixes running; back along it only when
            // you're well away from where you were (a detour passing another stretch isn't taking it)
            Where g = nearest(mx, my, -1, t.total + 1, false);
            if (g.off <= 20 + (acc < 20 ? acc : 20) * 0.5f && (g.along > along || w.off > 150)) {
                jump_n = fabsf(g.along - jump_along) < 60 ? jump_n + 1 : 1;
                jump_along = g.along;
                if (jump_n >= 5) w = g, jump_n = 0;
            } else jump_n = 0;
        } else jump_n = 0;
        off = w.off;
        off_trail = off > reach;
        if (!off_trail) seg = w.seg, frac = w.t, along = w.along;
        // walked: from the last point kept, once you're clearly somewhere else
        // (standing, the smoothed wander can still reach a few metres: it counts only when the GPS says
        // you're moving, or you've clearly gone somewhere)
        float step = (float)(hypot(mx - lx, my - ly) * m);
        float need = 6 + (acc < 20 ? acc : 20) * 0.2f;
        bool stepped = step >= need && (kmh > 1.0f || step >= 3 * need);
        if (stepped) {
            if (step < 30 + 3 * gap) walked += step;   // more: a jump (a fix after a long gap), not walked
            lx = mx, ly = my;
        }
        speed_kmh = kmh;
        moving = kmh > 1.2f || stepped;
        if (moving && kmh < 25 && kmh > max_kmh) max_kmh = kmh;
        if (has_alt) {
            if (!have_alt) have_alt = true, alt = alt_m, ref_alt = alt_m;
            alt += (alt_m - alt) * 0.3f;
            if (alt - ref_alt >= 3) up += alt - ref_alt, ref_alt = alt;
            else if (ref_alt - alt >= 3) down += ref_alt - alt, ref_alt = alt;
        }
        // there: the end's within reach, and you've come most of the way
        double ex = t.pt[(t.n - 1) * 2], ey = t.pt[(t.n - 1) * 2 + 1];
        if (along > t.total * 0.85f && along >= t.total - 60 && hypot(mx - ex, my - ey) * m < 40 + (acc < 20 ? acc : 20)) state = DONE;
    }

    // The nearest point of the line between lo and hi metres along it. Where the line passes the same
    // place twice (out and back on one path, a lollipop), ahead: the pass at or ahead of where you were
    // wins (going back along it costs half a metre a metre).
    Where nearest(double x, double y, float lo, float hi, bool ahead) const
    {
        const Track &t = *tr;
        Where best = {0, 0, 0, 1e9f};
        float score = 1e9f;
        double m = t.m;
        for (int i = 0; i + 1 < t.n; i++) {
            if (t.cum[i + 1] < lo || t.cum[i] > hi) continue;
            double ax = t.pt[i * 2], ay = t.pt[i * 2 + 1], bx = t.pt[i * 2 + 2], by = t.pt[i * 2 + 3];
            double dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
            double u = l2 > 0 ? ((x - ax) * dx + (y - ay) * dy) / l2 : 0;
            u = u < 0 ? 0 : u > 1 ? 1 : u;
            float d = (float)(hypot(ax + u * dx - x, ay + u * dy - y) * m);
            float a = t.cum[i] + (float)u * (t.cum[i + 1] - t.cum[i]);
            float s = d + (ahead && a < along ? (along - a) * 0.5f : 0);
            if (s < score) score = s, best = {i, (float)u, a, d};
        }
        return best;
    }

    // for the CYD (ML_HIKE). day_s: the local time of day in seconds (-1: no clock)
    void to_link(MlHike &m, const char *name, bool loop, int32_t day_s) const
    {
        memset(&m, 0, sizeof m);
        m.state = state == ON ? HK_ON : state == DONE ? HK_DONE : HK_OFF;
        m.flags = (off_trail ? HF_OFF_TRAIL : 0) | (automatic ? HF_AUTO : 0) | (loop ? HF_LOOP : 0) | (day_s >= 0 ? HF_CLOCK : 0);
        m.seg = (uint16_t)seg;
        m.frac = (uint8_t)(frac * 255);
        m.off_m = (uint16_t)(off > 65000 ? 65000 : off);
        m.id = id;
        m.total_m = (uint32_t)total(), m.along_m = (uint32_t)along, m.walked_m = (uint32_t)walked;
        m.elapsed_s = elapsed_ms / 1000, m.moving_s = moving_ms / 1000, m.left_s = left_s();
        m.speed_d10 = (uint16_t)(speed_kmh * 10), m.max_d10 = (uint16_t)(max_kmh * 10), m.pace_d10 = (uint16_t)(pace_kmh() * 10);
        m.alt_m = (int16_t)alt, m.up_m = (uint16_t)up, m.down_m = (uint16_t)down, m.kcal = (uint16_t)kcal();
        m.eta = day_s >= 0 ? (uint32_t)(day_s + left_s()) % 86400 : 0;
        snprintf(m.name, sizeof m.name, "%s", name);
    }

    // what's kept on the Cardputer between runs (a trip to Home and back): the numbers, not the line
    struct Saved { uint32_t magic, pack, id, elapsed_ms, moving_ms; float along, walked, max_kmh, up, down, alt, default_kmh; uint8_t automatic, has_alt, pad[2]; };
    void save(Saved &s, uint32_t pack) const
    {
        s = {0x48494B31, pack, id, elapsed_ms, moving_ms, along, walked, max_kmh, up, down, alt, default_kmh, automatic, have_alt, {0, 0}};
    }
    void restore(const Saved &s, const Track &t, uint32_t now)
    {
        begin(s.id, t, s.default_kmh, s.automatic, now);
        elapsed_ms = s.elapsed_ms, moving_ms = s.moving_ms, along = s.along, walked = s.walked, max_kmh = s.max_kmh;
        up = s.up, down = s.down, alt = s.alt, ref_alt = s.alt, have_alt = s.has_alt;
        for (seg = 0; seg + 2 < t.n && t.cum[seg + 1] < along; seg++) {}   // the segment where it was
        float l = t.n > 1 ? t.cum[seg + 1] - t.cum[seg] : 0;
        frac = l > 0 ? (along - t.cum[seg]) / l : 0;
    }

private:
    const Track *tr = nullptr;
    uint32_t last_ms = 0, last_fix = 0;
    bool moving = false, have_last = false;
    double mx = 0, my = 0, lx = 0, ly = 0;   // smoothed position; the last point counted
    float ref_alt = 0;
    int jump_n = 0;                          // fixes running that put you elsewhere on the trail
    float jump_along = 0;
};

}  // namespace hike
