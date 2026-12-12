// The physics on a PC: a robot driver runs every stage; prints times, speeds, crashes.
//   cartest [stage] [-v]
#include "stage_impl.h"
#include "car.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"

int main(int argc, char **argv)
{
    stage_noise_init();
    int only = argc > 1 ? atoi(argv[1]) : -1;
    bool verbose = argc > 2 && !strcmp(argv[2], "-v");
    for (int si = 0; si < NSTAGES; si++) {
        if (only >= 0 && si != only) continue;
        g_stage.build(si);
        Stage &st = g_stage;
        Car car;
        RoadPt p = st.at(st.start_s - 6);
        car.place(p.x, p.z, st.heading_at(st.start_s - 6));
        Input in;
        Bot bot;
        float t = 0, dt = getenv("DT") ? atof(getenv("DT")) : 0.002f;
        float off = 0, maxv = 0, top_drift = 0, air = 0, sumv = 0;
        int resets = 0;
        float s = st.start_s - 6;
        bool done = false;
        while (t < 900) {
            RoadHit r;
            if (st.road(car.pos.x, car.pos.z, &r)) {
                if (fabsf(r.s - s) < 30) s = r.s;
                static bool was_off = false;
                bool isoff = fabsf(r.d) > st.half_w + 1;
                if (isoff) off += dt;
                if (isoff && !was_off && getenv("OFFS")) {
                    // the tightest radius in the 60 m before
                    float rmin = 1e9;
                    for (float a = -60; a < 0; a += 4) {
                        RoadPt p0 = st.at(s + a - 4), p1 = st.at(s + a), p2 = st.at(s + a + 4);
                        float h0 = atan2f(p1.x - p0.x, p1.z - p0.z), h1 = atan2f(p2.x - p1.x, p2.z - p1.z);
                        float dh = h1 - h0; while (dh > 3.14159f) dh -= 6.28318f; while (dh < -3.14159f) dh += 6.28318f;
                        rmin = fminf(rmin, 4 / (fabsf(dh) + 1e-5f));
                    }
                    printf("  off at s %5.0f  v %5.1f km/h  R %5.0f  d %5.1f  drift %6.1f  air %.2f  pitch %5.1f gear %d\n", s, len(car.vel) * 3.6f, rmin, r.d, car.drift_angle, car.airtime, car.pitch_deg(), car.gear);
                }
                was_off = isoff;
            }
            bot.drive(car, in, s, dt);
            car.step(dt, in);
            static float slow = 0;
            slow = len(car.vel) < 1 ? slow + dt : 0;
            if (car.stuck_time > 2.5f || !r.near || slow > 3) {
                slow = 0;
                RoadPt q = st.at(s);
                car.place(q.x, q.z, st.heading_at(s));
                resets++;
                t += 5;
            }
            t += dt;
            float v = len(car.vel);
            maxv = fmaxf(maxv, v);
            sumv += v * dt;
            top_drift = fmaxf(top_drift, fabsf(car.drift_angle) * (v > 10));
            if (car.airtime > 0.05f) air += dt;
            if (verbose && fmodf(t, 1) < dt)
                printf("  t %5.1f s %6.0f  v %5.1f km/h  gear %d rpm %4.0f  drift %5.1f  d %5.1f  surf %s dmg %.2f\n", t, s, v * 3.6f, car.gear, car.rpm, car.drift_angle, r.d,
                       surface_name(car.w[0].surf), car.damage);
            if (getenv("TRACE") && s > atof(getenv("TRACE")) && s < atof(getenv("TRACE")) + 50 && fmodf(t, 0.1f) < dt) {
                RoadPt a = st.at(s - 4), b = st.at(s), c2 = st.at(s + 4);
                float h0 = atan2f(b.x - a.x, b.z - a.z), h1 = atan2f(c2.x - b.x, c2.z - b.z);
                float dh = h1 - h0; while (dh > 3.14159f) dh -= 6.28318f; while (dh < -3.14159f) dh += 6.28318f;
                printf("  s %5.0f R %6.0f  v %5.1f vmax %5.1f  thr %.2f brk %.2f steer %5.2f  yaw %6.1f  drift %6.1f  d %5.1f  slip %5.2f %5.2f %5.2f %5.2f  sa %5.1f %5.1f %5.1f %5.1f g%d\n", s, 4 / (dh + 1e-5f), v * 3.6f, bot.dbg_vmax * 3.6f, in.throttle, in.brake, in.steer, car.angv.y * 57.3f, car.drift_angle, r.d,
                       car.w[0].slip_ratio, car.w[1].slip_ratio, car.w[2].slip_ratio, car.w[3].slip_ratio, car.w[0].slip_angle * 57.3f, car.w[1].slip_angle * 57.3f, car.w[2].slip_angle * 57.3f, car.w[3].slip_angle * 57.3f, car.gear);
            }
            if (getenv("LOADS") && s > atof(getenv("LOADS")) && s < atof(getenv("LOADS")) + 40 && fmodf(t, 0.05f) < dt) {
                printf("  s %5.1f v %5.1f yaw %6.1f roll %5.1f pitch %5.1f |", s, len(car.vel) * 3.6f, car.angv.y * 57.3f, car.roll_deg(), car.pitch_deg());
                for (int i = 0; i < 4; i++) {
                    V3 hp = car.pos + car.rot.to_world(car.w[i].hp);
                    printf(" %c%5.0fN c%4.2f g%6.2f", car.w[i].contact ? ' ' : '*', car.w[i].load, car.w[i].comp, st.ground(hp.x, hp.z) - st.ground(car.pos.x, car.pos.z));
                }
                printf("\n");
            }
            if (s >= st.finish_s) { done = true; break; }
        }
        float tt = t;
        printf("%-18s %s  %6.1f s  avg %5.1f km/h  top %5.1f km/h  off-road %4.1f s  air %4.1f s  max drift %4.1f deg  damage %.2f  resets %d\n", st.def->name,
               done ? "done" : "DNF ", tt, (st.finish_s - st.start_s) / tt * 3.6f, maxv * 3.6f, off, air, top_drift, car.damage, resets);
    }
}
