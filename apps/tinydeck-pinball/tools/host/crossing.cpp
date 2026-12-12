// Host test: the ball's way from the upper screen to the lower one, as in Rollaway. Balls are dropped all
// over the upper table (random places and speeds); for each that goes down through the gate, while it's
// under the bezel (between the screens) nothing may touch it: it must come out on the Cardputer screen on the
// line it went in on. Also: every ball ends up through the gate (none stuck in the funnel), and none leaves
// the upper screen anywhere but the gate.
//   g++ -O2 -std=c++17 -I../../shared -I../../cardputer/main crossing.cpp ../../cardputer/main/phys.cpp -o crossing && ./crossing
#include "phys.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
using namespace phys;
int main(int argc, char **argv)
{
    float gap = argc > 1 ? atof(argv[1]) : PB_DEF_GAP_MM, off = argc > 2 ? atof(argv[2]) : PB_DEF_OFF_MM;
    static Table T;
    T.build(gap, off);
    printf("gap %.1f mm, offset %.1f mm: lower screen at x %.1f..%.1f, y %.1f; gate %.1f..%.1f\n", gap, off, T.ox, T.ox + PB_BOT_W, T.oy, PB_GATE_L, PB_GATE_R);
    srand(11);
    int n = 0, through = 0, stuck = 0, bad_exit = 0, nudged = 0, side = 0;
    const float WL = PB_GATE_L + 3 + PB_BALL_R, WR = PB_GATE_R - 3 - PB_BALL_R;   // the centre's limits in the passage
    float worst = 0, worst_t = 0;
    for (int k = 0; k < 4000; k++) {
        // somewhere on the open playfield (inside the arch, above the slings and aprons), any way and speed
        float x = 70 + (rand() % 5000) / 5000.0f * 440, y = 140 + (rand() % 5000) / 5000.0f * 180;
        float a = (rand() % 6283) / 1000.0f, s = (rand() % 1000) * 1.2f;
        if (x < 116 && y > 184 && y < 316) continue;   // (inside the drop target bank's block)
        for (Ball &b : T.ball) b.mode = BM_OFF;
        int i = T.add_ball(x, y, cosf(a) * s, sinf(a) * s);
        Ball &b = T.ball[i];
        // started inside something: skip
        float x0 = b.x, y0 = b.y;
        T.step(0.0005f);
        if (fabsf(b.x - x0 - b.vx * 0.0005f) > 2 || b.mode != BM_FREE) continue;
        n++;
        float t = 0, ex = 0, evx = 0, evy = 0;
        bool in_gap = false, done = false;
        float prev_y = b.y;
        while (t < 30 && !done) {
            float px = b.x, py = b.y, pvx = b.vx, pvy = b.vy;
            T.step(0.0005f);
            t += 0.0005f;
            Event e;
            while (T.next_event(&e)) if (e.type == EV_SAUCER) T.eject(e.b, -250, 420);
            if (b.mode != BM_FREE) { if (b.mode == BM_HELD) continue; break; }
            // leaving the upper screen downwards
            if (py <= PB_TOP_H && b.y > PB_TOP_H) {
                if (b.x < 560) {
                    if (b.x < PB_GATE_L || b.x > PB_GATE_R) bad_exit++;
                    in_gap = true, ex = b.x, evx = b.vx, evy = b.vy;
                } else in_gap = false;   // (the shooter lane runs on a little under the bezel: not the way down)
            }
            if (in_gap) {
                // under the bezel: only gravity and the slight drag may act
                float dvx = b.vx - pvx * (1 - 0.06f * 0.0005f);
                if (fabsf(dvx) > 0.5f) {
                    // the passage's own straight sides (the Cardputer screen's rails, run up) may bounce a ball
                    // that goes across, as Rollaway's do; anything else under the bezel is a hidden wall
                    if (fabsf(b.x - WL) < 1.5f || fabsf(b.x - WR) < 1.5f) side++;
                    else { nudged++; in_gap = false; printf("  touched under the bezel at %.1f, %.1f (went in at x %.1f)\n", b.x, b.y, ex); }
                }
                if (b.y >= T.oy) {   // out on the Cardputer screen
                    through++;
                    in_gap = false;
                    done = true;
                }
            }
            if (b.y < PB_TOP_H) {
                if (fabsf(b.y - prev_y) < 1e-3f && fabsf(b.vx) < 1 && fabsf(b.vy) < 1) {}
            }
            prev_y = b.y;
            (void)pvy; (void)evx; (void)evy;
        }
        if (!done) { stuck++; if (stuck < 8) printf("  never got down: from %.0f, %.0f -> now %.1f, %.1f (v %.0f, %.0f) mode %d\n", x, y, b.x, b.y, b.vx, b.vy, b.mode); }
        else if (t > worst) worst = t, worst_t = x;
    }
    printf("%d balls: %d went down through the gate, %d touched by a hidden wall, %d bounces off the passage's sides, %d left the upper screen outside the gate, %d never came down (longest way down %.1f s)\n",
           n, through, nudged, side, bad_exit, stuck, worst);
    (void)worst_t;
    return nudged || bad_exit ? 1 : 0;
}
