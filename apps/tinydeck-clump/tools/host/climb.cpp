// PC check: can a tiny clump get up the book stairs, the track to the kid's chair and onto the table?
#include "sim.h"
#include <stdio.h>
static World W;
static Sim S;
static float steer(float want) { float d = want - S.yaw; while (d > 3.14159f) d -= 6.28318f; while (d < -3.14159f) d += 6.28318f; S.in.turn = clampf(d * 4, -1, 1); return d; }
int main()
{
    W.build(0);
    S.load(&W, 0);
    S.p = V3(-0.25f, S.R, -1.565f);   // at the foot of the first ruler, facing west up the stairs
    S.yaw = -1.5708f;
    int phase = 0;
    for (float t = 0; t < 90; t += 1 / 240.0f) {
        S.in = Input{};
        S.in.fwd = 1;
        if (phase == 0 && S.p.x < -1.645f && S.p.y > 0.1f) phase = 1;
        if (phase == 1 && S.p.y > 0.45f && S.p.z > -0.16f) phase = 2;
        float d = steer(phase == 0 ? -1.5708f : phase == 1 ? 0 : 1.5708f);
        if (fabsf(d) > 0.3f) S.in.fwd = 0.15f;
        S.step(1 / 240.0f);
        if (((int)(t * 240)) % 960 == 0) printf("t=%5.1f phase %d p=(%6.3f %6.3f %6.3f) support %d\n", t, phase, S.p.x, S.p.y, S.p.z, S.sup_obj);
        if (S.p.y > 0.74f && S.p.x > -0.24f) { printf("on the table at t=%.1f s\n", t); return 0; }
    }
    printf("did not make it: p=(%.3f %.3f %.3f)\n", S.p.x, S.p.y, S.p.z);
    return 1;
}
