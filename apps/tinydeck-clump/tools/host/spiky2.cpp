#include "sim.h"
#include <stdio.h>
#include <stdlib.h>
static World W;
static Sim S;
int main()
{
    int stuck = 0, runs = 40;
    float total = 0;
    for (int run = 0; run < runs; run++) {
        W.build(0);
        S.load(&W, 0);
        S.R = 0.025f;
        S.p = V3(1.8f, S.R, -0.6f);
        S.mass = 4.18879f * S.R * S.R * S.R;
        srand(run * 77 + 5);
        int want[] = {T_PENCIL, T_CRAYON, T_KNIFE, T_SPOON, T_BATTERY};
        int n = 1 + run % 3;
        for (int w = 0; w < n; w++)
            for (int i = 0; i < W.n; i++)
                if (W.obj[i].type == want[(w + run) % 5] && S.st[i] == S_HOME) {
                    float a = rand() / (float)RAND_MAX * 6.28f, e = (rand() / (float)RAND_MAX - 0.5f) * 2.5f;
                    V3 dir(cosf(e) * sinf(a), sinf(e), cosf(e) * cosf(a));
                    S.attach(i, S.p + dir * S.R);
                    break;
                }
        S.R = 0.025f;
        S.respikes_pub();
        S.p.y = S.R + 0.05f;
        for (int k = 0; k < 240; k++) { S.in = Input{}; S.step(1 / 240.0f); }   // let it settle on its spikes
        V3 p0 = S.p;
        for (float t = 0; t < 6; t += 1 / 240.0f) { S.in = Input{}; S.in.fwd = 1; S.step(1 / 240.0f); }
        float d = len(V3(S.p.x - p0.x, 0, S.p.z - p0.z));
        total += d;
        if (d < 0.1f) stuck++;
    }
    printf("stuck %d of %d, average %.2f m in 6 s\n", stuck, runs, total / runs);
}
