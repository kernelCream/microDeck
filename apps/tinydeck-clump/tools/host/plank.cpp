#include "sim.h"
#include <stdio.h>
#include <stdlib.h>
static World W;
static Sim S;
int main(int argc, char **argv)
{
    float x = atof(argv[1]), z0 = atof(argv[2]), top = atof(argv[3]), D = atof(argv[4]);
    W.build(0);
    S.load(&W, 0);
    S.R = D / 2;
    S.p = V3(x, S.R, z0 - 0.06f);
    S.yaw = 0;
    for (float t = 0; t < 120; t += 1 / 240.0f) {
        S.in = Input{};
        S.in.fwd = 1;
        S.step(1 / 240.0f);
        if (S.p.y - S.R > top - 0.01f && S.sup_obj >= 0 && S.p.y > top) { printf("D=%.3f: up at t=%.1f s (items %d)\n", D, t, S.items); return 0; }
    }
    printf("D=%.3f: stuck at y=%.3f z=%.3f\n", D, S.p.y, S.p.z);
}
