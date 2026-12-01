// The game without screens: walk to the car, get in, drive up Ocean Drive, turn, get out. Prints what happens.
#include "sim.h"
#include <stdio.h>
#include <math.h>
using namespace sim;
int main()
{
    init();
    Keys k = {};
    auto run = [&](float secs, Keys kk, const char *what) {
        int n = (int)(secs * 60);
        for (int i = 0; i < n; i++) { Keys x = kk; if (i) x.action = x.cam = false; step(1 / 60.0f, x); }
        int tl = 0, st = 0, pd = 0;
        for (int i = 0; i < MAX_TRAFFIC; i++) tl += W.cars[i].live && W.cars[i].state == T_DRIVE;
        for (auto &c : W.cars) st += c.live && c.state == T_STALLED;
        for (auto &p : W.peds) pd += p.live;
        printf("%-22s t=%5.1f  %s  at (%7.1f, %7.1f) hdg %4.0f  v %5.1f m/s  traffic %d stalled %d people %d  [%s] %s\n", what, W.t,
               W.p.in_car ? "CAR " : "FOOT", player_x(), player_z(), player_heading() * 57.3f, player_speed(), tl, st, pd, W.district, W.hint);
    };
    run(0.5f, k, "start");
    // walk toward the car: turn to face it, walk
    for (int i = 0; i < 200; i++) {
        Traffic &c = W.cars[MAX_TRAFFIC];
        float want = atan2f(c.x - W.p.x, c.z - W.p.z), d = remainderf(want - W.p.yaw, 6.2831853f);
        Keys kk = {}; kk.left = d < -0.1f; kk.right = d > 0.1f; kk.fwd = fabsf(d) < 0.6f;
        step(1 / 60.0f, kk);
        if (W.near_car) break;
    }
    run(0.1f, k, "near the car");
    Keys f = {}; f.action = true; run(0.1f, f, "F");
    Keys go = {}; go.fwd = true; run(6, go, "drive north 6 s");
    run(4, go, "drive 4 s more");
    Keys br = {}; br.back = true; run(3, br, "brake");
    Keys tr = {}; tr.fwd = true; tr.right = true; run(1.5f, tr, "turn right");
    run(3, go, "drive");
    run(3, br, "stop");
    run(0.1f, f, "F (get out)");
    run(5, k, "stand");
    int peds_walking = 0; for (auto &p : W.peds) peds_walking += p.live && p.state == PS_WALK;
    printf("walking people: %d\n", peds_walking);
    uint8_t buf[1200]; int n = pack(buf, sizeof buf);
    printf("state packet: %d bytes (%d cars, %d people)\n", n, ((ScState *)buf)->ncar, ((ScState *)buf)->nped);
    // a long drive round the city: does anything blow up?
    run(0.1f, f, "F (back in)");
    for (int i = 0; i < 60; i++) { Keys r = {}; r.fwd = true; r.left = (i % 7) < 2; r.right = (i % 11) < 2; r.sprint = i % 13 == 0; run(1, r, i % 10 ? "" : "roaming"); }
}
