// Where a frame's time goes: building it (frame) and drawing its bands (ground+sky, triangles).
#include "sim.h"
#include "render.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <chrono>
using namespace sim;
namespace rnd { extern double g_prof[4]; }
static double now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static void steps(float secs, Keys k) { int n = (int)(secs * 60); for (int i = 0; i < n; i++) { Keys x = k; if (i) x.action = x.cam = false; step(1 / 60.0f, x); } }
int main()
{
    init(); rnd::init();
    static uint16_t fb[SCR_W * SCR_H]; static uint32_t zb[SCR_W * 20]; static uint8_t buf[1200];
    struct { const char *name; float x, z, yaw; } spots[] = {{"ocean drive", 1541, 770, -1.3f}, {"downtown", 1000, 860, 0.8f}, {"midtown", 620, 1100, 1.6f}, {"port", 1000, 250, 0.4f}, {"houses", 250, 700, 2.0f}};
    for (auto &sp : spots) {
        W.p.x = sp.x; W.p.z = sp.z; W.p.yaw = sp.yaw; W.cam_yaw = sp.yaw;
        steps(2, Keys{});
        pack(buf, sizeof buf);
        const ScState &s = *(const ScState *)buf;
        const ScCar *cars = (const ScCar *)(buf + sizeof(ScState));
        const ScPed *peds = (const ScPed *)(buf + sizeof(ScState) + s.ncar * sizeof(ScCar));
        double tf = 0, tb = 0; int N = 60;
        for (int i = 0; i < N; i++) {
            double a = now(); rnd::frame(s, cars, peds, i * 0.016f); double b = now();
            for (int y = 0; y < SCR_H; y += 20) rnd::band(fb + y * SCR_W, zb, y, y + 20);
            double c = now(); tf += b - a; tb += c - b;
        }
        // the bands without triangles: just ground and sky
        rnd::frame(s, cars, peds, 0);
        double g0 = now();
        // a frame with nothing in it: render with no cars/peds and zero detail can't remove buildings, so time the ground alone via band on an empty frame
        printf("  ground+sky %.2f  tris %.2f per frame\n", rnd::g_prof[0] / N, rnd::g_prof[1] / N); rnd::g_prof[0] = rnd::g_prof[1] = 0;
        printf("%-12s frame %.2f ms  bands %.2f ms  tris %d\n", sp.name, tf / N, tb / N, rnd::tris());
        (void)g0;
    }
}
