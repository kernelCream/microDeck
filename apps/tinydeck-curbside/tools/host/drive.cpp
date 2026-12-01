// CURBSIDE: an autopilot that drives the real physics along the solver's path with nothing but the keys
// a player has (accelerator, brake, steer left/right, Drive/Reverse), to show that every level can be
// parked in the game itself, not just in the solver's simplified model, and that the par is fair.
//   drive [level 1..20] [car]     (no level: all of them, car 0)
#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <vector>
using namespace cb;

struct P { float x, y, a; int d; };

static std::vector<P> load_path(int lv, int car)
{
    std::vector<P> v;
    char path[64];
    snprintf(path, sizeof path, "out/path_%d_%d.txt", lv, car);
    FILE *f = fopen(path, "r");
    if (!f) return v;
    P p;
    while (fscanf(f, "%f %f %f %d", &p.x, &p.y, &p.a, &p.d) == 4) v.push_back(p);
    fclose(f);
    return v;
}

static bool run(int lv, int car, bool verbose)
{
    static Game g;
    g.load(lv, car);
    auto path = load_path(lv, car);
    if (path.size() < 2) { printf("%2d: no path\n", lv + 1); return false; }
    // the path's stretches, one per direction
    std::vector<std::vector<P>> segs;
    for (size_t i = 1; i < path.size(); i++) {
        if (segs.empty() || path[i].d != segs.back().back().d) {
            segs.push_back({});
            if (i > 1) segs.back().push_back(path[i - 1]);
        }
        segs.back().push_back(path[i]);
    }
    const CarSpec &cs = PLAYER[car];
    float xr = cs.ax - cs.wb / 2;
    size_t si = 0, near_i = 0;
    float t = 0;
    int stopped_for = 0;
    while (t < 120 && g.phase != PH_PARKED && g.phase != PH_CRASHED) {
        Keys k = {};
        Car &c = g.w.car;
        const auto &sg = segs[si];
        int d = sg.back().d;
        // the gear
        if ((d < 0) != (c.gear == G_R)) {
            k.brake = true;
            if (fabsf(c.u) < 0.05f) k.gear = true;
        } else {
            // where the rear axle is, and the point on the path a little ahead of it
            V2 ra = V2(c.x, c.y) + dir(c.a) * xr;
            float best = 1e9f;
            for (size_t i = near_i; i < sg.size() && i < near_i + 12; i++) {
                V2 q = V2(sg[i].x, sg[i].y) + dir(sg[i].a) * xr;
                float dd = len(q - ra);
                if (dd < best) best = dd, near_i = i;
            }
            float look = 1.3f;
            size_t li = near_i;
            while (li + 1 < sg.size() && len(V2(sg[li].x, sg[li].y) + dir(sg[li].a) * xr - ra) < look) li++;
            V2 tgt = V2(sg[li].x, sg[li].y) + dir(sg[li].a) * xr;
            V2 rel = tgt - ra;
            Frame f(0, 0, c.a);
            V2 l = f.to_local(rel.x, rel.y);
            if (d < 0) l.x = -l.x;   // going backwards: pursue behind
            float ld = fmx(len(l), 0.3f);
            float delta = atan2f(2 * cs.wb * l.y / (ld * ld), 1.0f);

            float want = clampf(delta / cs.lock, -1, 1);
            if (c.steer < want - 0.04f) k.right = true;
            if (c.steer > want + 0.04f) k.left = true;
            // the speed: brisk, slowing for the end of the stretch
            V2 end = V2(sg.back().x, sg.back().y);
            float left_m = len(end - V2(c.x, c.y)) + (float)(sg.size() - 1 - near_i) * 0.0f;
            bool last = si + 1 == segs.size();
            float vmax = d > 0 ? 2.2f : 1.4f;
            float target = fmn(vmax, 0.25f + left_m * 0.9f);
            if (!last && near_i + 1 >= sg.size() && left_m < 0.2f) target = 0;
            if (last) {   // the last stretch: on until the game says it's in
                target = fmx(target, 0.35f);
                if (g.in_bay && g.right_way) target = 0;
            }
            float sp = fabsf(c.u);
            if (target == 0) k.brake = true;
            else if (sp < target - 0.1f) k.gas = sp < target * 0.7f || c.thr < 0.25f;
            else if (sp > target + 0.25f) k.brake = true;
            if (target == 0 && sp < 0.03f && !last) {
                if (++stopped_for > 5) { si++; near_i = 0; stopped_for = 0; }
            }
        }
        g.step(1 / 60.0f, k);
        t += 1 / 60.0f;
        if (verbose && ((int)(t * 60) % 30 == 0)) printf("  t %5.1f seg %zu/%zu i %zu/%zu  pos %.2f %.2f a %.2f  u %.2f gear %d hold %d steer %.2f inbay %d way %d hold %.2f\n", t, si, segs.size(), near_i, segs[si].size(),
            g.w.car.x, g.w.car.y, g.w.car.a, g.w.car.u, g.w.car.gear, g.w.car.hold, g.w.car.steer, g.in_bay, g.right_way, g.hold);
    }
    bool ok = g.phase == PH_PARKED;
    static const char *WHY[] = {"", "car", "wall", "pillar", "hedge", "tree", "post", "bin", "out"};
    printf("%2d %-13s %-8s %s  %5.1f s (par %3.0f)  %d stars  acc %3.0f%%  kerbs %d cones %d %s\n", lv + 1, g.L.name, cs.name,
           ok ? "parked " : g.phase == PH_CRASHED ? "CRASHED" : "STUCK  ", g.res.time > 0 ? g.res.time : t, g.L.par, g.res.stars, g.res.acc,
           g.curbs, g.cones, g.phase == PH_CRASHED ? WHY[g.res.why] : "");
    return ok;
}

int main(int argc, char **argv)
{
    int car = argc > 2 ? atoi(argv[2]) : 0;
    if (argc > 1 && atoi(argv[1]) > 0) return run(atoi(argv[1]) - 1, car, true) ? 0 : 1;
    int ok = 0;
    for (int lv = 0; lv < NLEVELS; lv++) ok += run(lv, car, false);
    printf("%d of %d parked\n", ok, NLEVELS);
}
