// CURBSIDE: proves every level can be parked by every car, and sets the par times.
// A hybrid A* search over the car's own geometry (the kinematic model the physics follows at parking
// speeds: the rear axle rolls along the car, the front wheels steer up to their lock), with kerbs and
// cones counted as walls and a few centimetres to spare. The par is the time the path found would take
// driven briskly but carefully, with time for every change between Drive and Reverse, and some slack.
//   solve            all levels and cars: writes ../../shared/pars.h and out/path_<level>_<car>.txt
//   solve <level>    one level, every car, verbose
#include "level.h"
#include "phys.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <queue>
#include <chrono>
using namespace cb;

static const float CELL = 0.12f;
static const int NA = 72;
struct Node { float x, y, a, g; int parent; int8_t d; float steer; };

struct Out { bool ok; float len, est; int changes, expanded; std::vector<Node> path; };

static bool goal(const Level &L, const CarSpec &s, float x, float y, float a)
{
    const Bay &b = L.bay;
    Frame bf(b.x, b.y, b.a), cf(x, y, a);
    float cx[4] = {s.hl, s.hl, -s.hl, -s.hl}, cy[4] = {s.hw, -s.hw, s.hw, -s.hw};
    for (int i = 0; i < 4; i++) {
        V2 q = cf.to_world(cx[i], cy[i]);
        V2 l = bf.to_local(q.x, q.y);
        if (fabsf(l.x) > b.hl - 0.02f || fabsf(l.y) > b.hw - 0.03f) return false;
    }
    // well inside, not just inside: near the middle (as a good driver would leave it)
    V2 c = bf.to_local(x, y);
    float slat = fmx(b.hw - s.hw, 0.08f), slon = fmx(b.hl - s.hl, 0.15f);
    if (fabsf(c.y) > fmx(slat * 0.55f, 0.06f) || fabsf(c.x) > fmx(slon * 0.6f, 0.1f)) return false;
    float d = wrap(a - b.a), tol = 5 * PI / 180;
    switch (b.need) {
        case NEED_FWD: return fabsf(d) < tol;
        case NEED_REV: return fabsf(wrap(d - PI)) < tol;
        case NEED_ALONG: return fabsf(d) < tol || fabsf(wrap(d - PI)) < tol;
        default: return true;
    }
}

// the shapes near each 1 m square (within the car's reach), so a pose checks a handful, not all of them
struct Near { std::vector<uint16_t> idx[28][21]; };
static void make_near(const Level &L, const CarSpec &s, Near &nr)
{
    float cbr = sqrtf(s.hl * s.hl + s.hw * s.hw) + 0.1f;
    for (int gy = 0; gy < 21; gy++)
        for (int gx = 0; gx < 28; gx++) {
            nr.idx[gx][gy].clear();
            float cx = gx + 0.5f, cy = gy + 0.5f;
            for (int k = 0; k < L.ns; k++) {
                float dx = L.s[k].f.x - cx, dy = L.s[k].f.y - cy, r = L.s[k].br + cbr + 0.75f;
                if (dx * dx + dy * dy < r * r) nr.idx[gx][gy].push_back((uint16_t)k);
            }
        }
}
static Near s_near;
static bool hits(const Level &L, const CarSpec &s, float x, float y, float a)
{
    int gx = (int)x, gy = (int)y;
    if (gx < 0 || gy < 0 || gx > 27 || gy > 20) return true;
    auto &v = s_near.idx[gx][gy];
    static const uint16_t none = 0;
    return pose_hits(L, s, x, y, a, 0.05f, true, v.empty() ? &none : v.data(), (int)v.size());
}

static Out search(const Level &L, const CarSpec &s, int max_nodes = 6000000)
{
    Out o = {};
    make_near(L, s, s_near);
    int NX = (int)(WORLD_W / CELL) + 1, NY = (int)(WORLD_H / CELL) + 1;
    std::vector<float> best((size_t)NX * NY * NA * 2, 1e30f);
    std::vector<Node> nodes;
    nodes.reserve(1 << 20);
    typedef std::pair<float, int> QE;
    std::priority_queue<QE, std::vector<QE>, std::greater<QE>> q;
    auto key = [&](float x, float y, float a, int d) -> long {
        int ix = (int)(x / CELL), iy = (int)(y / CELL);
        int ia = (int)floorf(wrap(a) / (2 * PI) * NA + NA + 0.5f) % NA;
        if (ix < 0 || iy < 0 || ix >= NX || iy >= NY) return -1;
        return (((long)iy * NX + ix) * NA + ia) * 2 + (d > 0);
    };
    auto h = [&](float x, float y) { float dx = x - L.bay.x, dy = y - L.bay.y; return sqrtf(dx * dx + dy * dy); };
    nodes.push_back({L.sx, L.sy, L.sa, 0, -1, 0, 0});
    q.push({h(L.sx, L.sy), 0});
    const float STEP = 0.45f;
    const float xr = s.ax - s.wb / 2;
    const float steers[7] = {-1, -0.66f, -0.33f, 0, 0.33f, 0.66f, 1};
    int found = -1, expanded = 0;
    while (!q.empty() && (int)nodes.size() < max_nodes) {
        QE e = q.top();
        q.pop();
        Node n = nodes[e.second];
        long kk = key(n.x, n.y, n.a, n.d ? n.d : 1);
        if (n.parent >= 0 && kk >= 0 && best[kk] < n.g - 1e-4f) continue;
        expanded++;
        if (goal(L, s, n.x, n.y, n.a)) { found = e.second; break; }
        for (int d = -1; d <= 1; d += 2)
            for (float st : steers) {
                float x = n.x, y = n.y, a = n.a;
                float k = tanf(st * s.lock) / s.wb;
                bool bad = false;
                for (int i = 0; i < 5 && !bad; i++) {
                    float ds = d * STEP / 5;
                    V2 r = V2(x, y) + dir(a) * xr;   // the rear axle
                    float a2 = a + ds * k;
                    r += dir((a + a2) / 2) * ds;
                    a = a2;
                    x = r.x - cosf(a) * xr, y = r.y - sinf(a) * xr;
                    if (x < 0.2f || y < 0.2f || x > WORLD_W - 0.2f || y > WORLD_H - 0.2f) bad = true;
                    else if (hits(L, s, x, y, a)) bad = true;
                }
                if (bad) continue;
                float g = n.g + STEP * (d < 0 ? 1.25f : 1.0f) + (n.d && n.d != d ? 2.5f : 0) + fabsf(st - n.steer) * 0.15f;
                long k2 = key(x, y, a, d);
                if (k2 < 0 || best[k2] <= g) continue;
                best[k2] = g;
                nodes.push_back({x, y, wrap(a), g, e.second, (int8_t)d, st});
                q.push({g + h(x, y), (int)nodes.size() - 1});
            }
    }
    o.expanded = expanded;
    if (found < 0) return o;
    o.ok = true;
    for (int i = found; i >= 0; i = nodes[i].parent) o.path.insert(o.path.begin(), nodes[i]);
    int prev = 0;
    float est = 2.0f;
    for (size_t i = 1; i < o.path.size(); i++) {
        int d = o.path[i].d;
        o.len += STEP;
        est += STEP / (d > 0 ? 2.2f : 1.5f);
        if (prev && d != prev) o.changes++, est += 2.5f;
        prev = d;
    }
    o.est = est + 1.5f;
    return o;
}

int main(int argc, char **argv)
{
    int only = argc > 1 ? atoi(argv[1]) : -1;
    static Level L;
    float pars[NLEVELS][NPLAYER];
    bool all = true;
    for (int lv = 0; lv < NLEVELS; lv++) {
        if (only >= 0 && lv != only) continue;
        for (int c = 0; c < NPLAYER; c++) {
            build_level(lv, c, L);
            auto t0 = std::chrono::steady_clock::now();
            bool start_bad = pose_hits(L, PLAYER[c], L.sx, L.sy, L.sa, 0.0f, true);
            Out o = search(L, PLAYER[c]);
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            float par = o.ok ? ceilf(o.est * 1.35f + 3) : 60;
            pars[lv][c] = par;
            printf("%2d %-13s %-8s %s  len %5.1f m  changes %d  est %5.1f s  par %3.0f s  (%d expanded, %.0f ms)%s\n", lv + 1, L.name,
                   PLAYER[c].name, o.ok ? "ok    " : "NO WAY", o.len, o.changes, o.est, par, o.expanded, ms, start_bad ? "  START HITS" : "");
            if (!o.ok || start_bad) all = false;
            char path[64];
            snprintf(path, sizeof path, "out/path_%d_%d.txt", lv, c);
            if (FILE *f = fopen(path, "w")) {
                for (auto &n : o.path) fprintf(f, "%.3f %.3f %.4f %d\n", n.x, n.y, n.a, n.d);
                fclose(f);
            }
        }
    }
    if (only < 0) {
        FILE *f = fopen("../../shared/pars.h", "w");
        fprintf(f, "// Made by tools/host/solve: the seconds a good park takes, level by level and car by car (the third star).\n");
        fprintf(f, "#pragma once\nstatic const float PARS[20][4] = {\n");
        for (int lv = 0; lv < NLEVELS; lv++) fprintf(f, "    {%g, %g, %g, %g},\n", pars[lv][0], pars[lv][1], pars[lv][2], pars[lv][3]);
        fprintf(f, "};\n");
        fclose(f);
    }
    printf(all ? "every level can be parked\n" : "SOME LEVELS CAN'T BE PARKED\n");
    return all ? 0 : 1;
}
