// PC check: a clump with long things stuck on, pushed straight ahead on the floor: does it get anywhere?
#include "sim.h"
#include <stdio.h>
static World W;
static Sim S;
int main()
{
    W.build(0);
    S.load(&W, 0);
    S.R = 0.03f;
    S.p = V3(1.8f, S.R, -0.6f);   // open floor east of the table
    S.mass = 4.18879f * S.R * S.R * S.R;
    int want[] = {T_PENCIL, T_CRAYON, T_CRAYON, T_BATTERY, T_KNIFE, T_SPOON};
    int got = 0;
    for (int w = 0; w < 6; w++)
        for (int i = 0; i < W.n; i++)
            if (W.obj[i].type == want[w] && S.st[i] == S_HOME) {
                V3 dir = norm(V3(sinf(w * 2.1f), 0.3f * cosf(w * 1.3f), cosf(w * 2.1f)));
                S.attach(i, S.p + dir * S.R);
                got++;
                break;
            }
    S.R = 0.03f;
    S.respikes_pub();
    printf("stuck on %d things, %d spikes, reach %.3f (R %.3f)\n", got, S.nsp, S.reach, S.R);
    V3 p0 = S.p;
    for (float t = 0; t < 10; t += 1 / 240.0f) {
        S.in = Input{};
        S.in.fwd = 1;
        S.step(1 / 240.0f);
        if (((int)(t * 240)) % 240 == 0) printf("  t=%2.0f moved %.2f m  (free roll would be %.2f m)\n", t, len(S.p - p0), (S.top_speed()) * t);
    }
}
