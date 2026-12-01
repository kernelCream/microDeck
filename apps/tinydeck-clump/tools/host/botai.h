// The PC bot: rolls toward the nearest thing it can pick up (bigger things count as nearer),
// gives up on a target after a few seconds, backs off when stuck.
#pragma once
#include "sim.h"
#include <string.h>
struct Bot {
    int target = -1;
    float retarget = 0, chase = 0, stuck = 0, tick = 0;
    V3 lastp;
    uint32_t seed = 0;
    uint8_t black[MAXOBJ];
    void reset(const Sim &S, uint32_t s) { target = -1; retarget = chase = stuck = tick = 0; lastp = S.p; seed = s; memset(black, 0, sizeof black); }
    static float wrap(float a) { while (a > 3.14159f) a -= 6.28318f; while (a < -3.14159f) a += 6.28318f; return a; }
    void drive(Sim &S, float dt)
    {
        const World &W = *S.W;
        retarget -= dt; chase += dt; tick += dt;
        if (target >= 0 && chase > 5) { black[target] = 1; target = -1; }
        if (retarget <= 0 || target < 0 || S.st[target] == S_ATT || S.st[target] == S_GONE) {
            float best = 1e30f;
            int old = target;
            target = -1;
            for (int i = 0; i < W.n; i++) {
                if (black[i] || S.st[i] == S_ATT || S.st[i] == S_GONE || !S.pickable(W.obj[i].type)) continue;
                V3 pos;
                if (!S.where(i, pos)) continue;
                if (pos.y - TYPES[W.obj[i].type].dy * 0.0005f > S.p.y + S.R) continue;   // up on a table: out of reach
                V3 d = pos - S.p;
                float dist = sqrtf(d.x * d.x + d.z * d.z);
                float ang = fabsf(wrap(atan2f(d.x, d.z) - S.yaw));
                float score = dist * (1 + ang * 0.6f) / (0.3f + type_size(W.obj[i].type) / S.D()) * (1 + 0.5f * (float)(((i * 2654435761u) ^ seed) % 1000) / 1000);
                if (score < best) { best = score; target = i; }
            }
            if (target != old) chase = 0;
            retarget = 0.5f;
        }
        S.in = Input{};
        if (target >= 0) {
            V3 pos;
            S.where(target, pos);
            V3 d = pos - S.p;
            float ang = wrap(atan2f(d.x, d.z) - S.yaw);
            S.in.turn = clampf(ang * 2.5f, -1, 1);
            S.in.fwd = fabsf(ang) < 0.9f ? 1 : 0.2f;
        }
        if (tick >= 1) {
            tick = 0;
            if (len(S.p - lastp) < S.D() * 0.3f) stuck += 1; else stuck = 0;
            lastp = S.p;
            if (stuck > 2) { if (target >= 0) black[target] = 1; target = -1; retarget = 1; stuck = 0; S.yaw += 1.5f; }
        }
    }
};
