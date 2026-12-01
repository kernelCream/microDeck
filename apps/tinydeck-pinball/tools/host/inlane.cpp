#include "phys.h"
#include <stdio.h>
#include <math.h>
using namespace phys;
int main()
{
    static Table T;
    T.build(PB_DEF_GAP_MM, PB_DEF_OFF_MM);
    int stuck = 0, n = 0;
    for (int side = 0; side < 2; side++)
        for (float lx = 8; lx <= 30; lx += 2)
            for (float vx = -60; vx <= 60; vx += 30) {
                for (auto &b : T.ball) b.mode = BM_OFF;
                float x = side ? 275 - lx : lx;
                T.add_ball(T.ox + x, T.oy - 10, side ? -vx : vx, 80);
                float t = 0;
                Ball &b = T.ball[0];
                float minv = 1e9;
                while (t < 3 && b.mode == BM_FREE) { T.step(0.0005f); t += 0.0005f; Event e; while (T.next_event(&e)) {} }
                n++;
                if (b.mode == BM_FREE && b.y < T.oy + 100) { stuck++; if (stuck < 6) printf("stuck: side %d start %.0f -> at local (%.1f, %.1f) v (%.0f, %.0f)\n", side, lx, b.x - T.ox, b.y - T.oy, b.vx, b.vy); }
            }
    printf("%d of %d slow balls came to rest above a flipper\n", stuck, n);
}
