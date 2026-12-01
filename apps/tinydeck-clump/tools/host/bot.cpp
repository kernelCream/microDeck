// PC check: a bot rolls each level (toward the nearest thing it can pick up) and reports how it grows.
//   bot [level] [seconds]     env VERBOSE=1 for a line a second
#include "sim.h"
#include "botai.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
static World W;
static Sim S;
static int crashes, picks;
static void ev(const ClEvent &e, void *) { if (e.kind == EV_CRASH) crashes++; if (e.kind == EV_PICK) picks++; }
static uint32_t bseed;
static float wrap(float a) { while (a > 3.14159f) a -= 6.28318f; while (a < -3.14159f) a += 6.28318f; return a; }
int main(int argc, char **argv)
{
    int l0 = argc > 1 ? atoi(argv[1]) : 0, l1 = argc > 1 ? l0 : NLEVELS - 1;
    bool verbose = getenv("VERBOSE");
    bseed = getenv("SEED") ? atoi(getenv("SEED")) * 7919u : 0;
    for (int lv = l0; lv <= l1; lv++) {
        clock_t c0 = clock();
        W.build(lv);
        double tb = (double)(clock() - c0) / CLOCKS_PER_SEC;
        S.on_event = ev;
        S.load(&W, lv);
        crashes = picks = 0;
        int types_used[N_TYPES] = {0}, nt = 0;
        for (int i = 0; i < W.n; i++) if (!types_used[W.obj[i].type]++) nt++;
        printf("== %s: %d objects (%d kinds), %d walkers, %d decals, built in %.1f ms\n", W.L->name, W.n, nt, W.npath, W.ndec, tb * 1000);
        float T = argc > 2 ? atof(argv[2]) : W.L->time_s;
        static Bot bot;
        bot.reset(S, bseed);
        float goal_t = -1;
        c0 = clock();
        int steps = 0;
        for (float t = 0; t < T; t += 1 / 240.0f, steps++) {
            bot.drive(S, 1 / 240.0f);
            S.step(1 / 240.0f);
            if (goal_t < 0 && S.goal_hit) goal_t = t;
            if (verbose && steps % (240 * 10) == 0)
                printf("  t=%5.0f D=%.3f m  items %4d  att %3d gone %4d loose %2d spikes %2d  crashes %d  pos %.2f %.2f %.2f\n", t, S.D(), S.items, S.natt, S.ngone, S.nloose, S.nsp, crashes, S.p.x, S.p.y, S.p.z);
        }
        double ts = (double)(clock() - c0) / CLOCKS_PER_SEC;
        printf("   D %.3f -> %.3f m (goal %.2f, %s at %.0f s), %d items, %d crashes, stars %d;  %.1f us/step\n", W.L->start_d, S.D(), W.L->goal_d,
               S.goal_hit ? "reached" : "NOT reached", goal_t, S.items, crashes, S.stars(), ts * 1e6 / steps);
    }
}
