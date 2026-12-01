// Host test: a bot plays balls on the real physics. Prints what happened; writes a trajectory to animate.
#include "phys.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
using namespace phys;
int main(int argc, char **argv)
{
    int nballs = argc > 1 ? atoi(argv[1]) : 20;
    FILE *tr = fopen("traj.csv", "w");
    static Table T;
    T.build(argc > 2 ? atof(argv[2]) : PB_DEF_GAP_MM, PB_DEF_OFF_MM);
    printf("prims %d, ox %.1f oy %.1f\n", T.nprims, T.ox, T.oy);
    int counts[16] = {}, sw[32] = {};
    double total_t = 0; int lost = 0, top_visits = 0;
    srand(5);
    for (int n = 0; n < nballs; n++) {
        T.add_ball_plunger();
        float t = 0; const float dt = 0.0005f;
        // settle, pull, release
        float pull = 0.35f + (rand() % 100) / 160.0f;
        int phase = 0; float hold[2] = {0, 0};
        bool in_top = false;
        while (t < 120) {
            if (phase == 0 && t > 0.3f) { T.pulling = true; phase = 1; }
            if (phase == 1 && T.pull >= pull) { T.release_plunger(); phase = 2; }
            // the bot: flip when a ball comes down onto a flipper
            for (int s = 0; s < 2; s++) {
                Flipper &f = T.fl[s];
                bool want = false;
                for (Ball &b : T.ball) {
                    if (b.mode != BM_FREE) continue;
                    float rx = b.x - f.px, ry = b.y - f.py;
                    float along = rx * cosf(f.rest) + ry * sinf(f.rest);
                    if (along > 15 && along < f.len + 8 && ry > -45 && ry < 45 && b.vy > -50 && (rand() % 1000) < 60) want = true;
                }
                if (want) hold[s] = 0.18f + (rand() % 100) / 1000.0f;
                hold[s] -= dt;
                T.flip(s, hold[s] > 0);
            }
            for (int k = 0; k < 2; k++) T.step(dt);   // (two half steps would be 0.25 ms: here 2 x 0.5 ms)
            t += 2 * dt;
            Event e;
            bool gone = false;
            while (T.next_event(&e)) {
                counts[e.type]++;
                if (e.type == EV_SWITCH) sw[e.a]++;
                if (e.type == EV_SAUCER) T.eject(e.b, -250, 420);
                if (e.type == EV_DRAIN) gone = true;
                if (e.type == EV_LOST) { gone = true; lost++; printf("LOST ball %d at t %.2f\n", n, t); }
            }
            for (Ball &b : T.ball) if (b.mode == BM_FREE) { if (b.y < PB_TOP_H && !in_top && b.x < 560) { in_top = true; top_visits++; } if (b.y > PB_TOP_H + 40) in_top = false; }
            if (n < 3 && ((int)(t / dt / 2)) % 8 == 0) {   // 4 ms frames
                Ball &b = T.ball[0];
                fprintf(tr, "%d,%.4f,%.2f,%.2f,%.4f,%.4f,%.1f\n", n, t, b.x, b.y, T.fl[0].a, T.fl[1].a, T.plunger_y);
            }
            if (gone && T.balls_in_play() == 0) break;
        }
        total_t += t;
        printf("ball %2d: %.1f s (plunge %.2f)\n", n, t, pull);
    }
    printf("average ball %.1f s, top visits %d, lost %d\n", total_t / nballs, top_visits, lost);
    const char *EN[] = {"hit", "switch", "bumper", "sling", "drop", "standup", "saucer", "drain", "fliphit", "launch", "flip", "lost"};
    for (int i = 0; i < 12; i++) printf("  %-8s %d\n", EN[i], counts[i]);
    const char *SN[] = {"LANE0", "LANE1", "LANE2", "LORB_TOP", "LORB_BOT", "RORB_TOP", "RORB_BOT", "SPINNER", "SHOOTER", "GATE", "INL", "INR"};
    for (int i = 0; i < 12; i++) printf("  sw %-9s %d\n", SN[i], sw[i]);
}
