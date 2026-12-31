// Rally's robot driver: along the road by pure pursuit, as fast as the corners, crests and slopes ahead allow. It drove
// the medal times, and it drives the tests and the pictures.
#pragma once
#include "rally/race.h"
#include <math.h>

namespace rally {

struct Bot {
    float grip_scale = 0.70f;   // how hard it dares to corner
    // steer toward a point ahead on the road; speed from the corners coming
    void drive(const Car &c, Input &in, float s_now, float dt)
    {
        const Stage &st = g_stage;
        float v = len(c.vel);
        float L = 7 + 0.55f * v;
        RoadPt tp = st.at(s_now + L);
        V3 rel = c.rot.to_body(V3(tp.x - c.pos.x, 0, tp.z - c.pos.z));
        float d2 = rel.x * rel.x + rel.z * rel.z;
        float curv = 2 * rel.x / fmaxf(d2, 1);
        float steer = atanf(curv * 2.5f) / 0.56f;
        steer = fmaxf(-1, fminf(1, steer));
        // counter-steer: steer toward where the car is going
        steer += c.drift_angle * 0.012f;
        // and back toward the middle of the road
        RoadHit rh;
        if (st.road(c.pos.x, c.pos.z, &rh)) steer -= rh.d * 0.012f;
        in.steer += (fmaxf(-1, fminf(1, steer)) - in.steer) * fminf(1, dt * 20);
        // the speed the road allows
        float mu = SURFS[st.theme == TH_TARMAC ? SF_TARMAC : st.theme == TH_SNOW ? SF_SNOW : SF_GRAVEL].mu;
        float alat = mu * 9.81f * grip_scale, abrk = mu * 9.81f * 0.85f;
        float vmax = 70;
        for (float a = 0; a < 160; a += 4) {
            RoadPt p0 = st.at(s_now + a - 4), p1 = st.at(s_now + a), p2 = st.at(s_now + a + 4);
            float h0 = atan2f(p1.x - p0.x, p1.z - p0.z), h1 = atan2f(p2.x - p1.x, p2.z - p1.z);
            float dh = h1 - h0;
            while (dh > 3.14159f) dh -= 6.28318f;
            while (dh < -3.14159f) dh += 6.28318f;
            float k = fabsf(dh) / 4 + 1e-4f;
            float vc = sqrtf(alat / k);
            // crests: the road falls away faster than gravity pulls the car down; in a corner, don't fly
            float hk = -(p2.h - 2 * p1.h + p0.h) / 16;   // + convex
            if (hk > 1e-4f) {
                float gl = k > 1.0f / 160 ? 0.55f : 1.1f;   // jumps are fine on a straight
                vc = fminf(vc, sqrtf(9.81f * gl / hk));
            }
            // downhill, gravity works against the brakes
            RoadPt q0 = st.at(s_now), q1 = st.at(s_now + a + 4);
            float down = fmaxf(0, (q0.h - q1.h) / (a + 4));
            float allowed = sqrtf(vc * vc + 2 * fmaxf(1.5f, abrk - 9.81f * down) * fmaxf(0, a - 3));
            vmax = fminf(vmax, allowed);
        }
        // throttle: full when well under the limit, feathered near it, more gently the harder it corners
        float lat = fabsf(c.angv.y) * v / (mu * 9.81f);
        in.throttle = fmaxf(0, fminf(1, (vmax - v) * 0.5f));
        if (lat > 0.5f) in.throttle *= fmaxf(0.3f, 1.6f - lat * 1.4f);
        // traction control: ease off when the driven wheels spin
        float slip = 0;
        for (int i = 0; i < 4; i++) slip = fmaxf(slip, c.w[i].slip_ratio);
        if (slip > 0.15f) in.throttle *= fmaxf(0.2f, 1 - (slip - 0.15f) * 4);
        in.brake = v > vmax + 1.5f ? fminf(1, (v - vmax) * 0.3f) : 0;
        in.handbrake = 0;
    }
};

// for rally::g_trial
inline void robot(const Car &c, Input &in, float along, float dt) { static Bot b; b.drive(c, in, along, dt); }

}  // namespace rally
