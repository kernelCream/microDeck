// The CYD's view on the PC: runs the game with scripted keys and renders frames to images.
//   shot <scene>   -> out/<scene>.ppm
#include "sim.h"
#include "render.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <chrono>
using namespace sim;

static void save(const char *path, const uint16_t *px, int W, int H)
{
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        uint16_t c = (uint16_t)(px[i] << 8 | px[i] >> 8);
        uint8_t p[3] = {(uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3)};
        fwrite(p, 1, 3, f);
    }
    fclose(f);
}
static double render_frame(uint16_t *fb)
{
    static uint8_t buf[1200];
    int n = pack(buf, sizeof buf);
    (void)n;
    const ScState &s = *(const ScState *)buf;
    const ScCar *cars = (const ScCar *)(buf + sizeof(ScState));
    const ScPed *peds = (const ScPed *)(buf + sizeof(ScState) + s.ncar * sizeof(ScCar));
    static uint32_t zb[SCR_W * 20];
    auto t0 = std::chrono::steady_clock::now();
    rnd::frame(s, cars, peds, W.t);
    for (int y = 0; y < SCR_H; y += 20) rnd::band(fb + y * SCR_W, zb, y, y + 20);
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
static void steps(float secs, Keys k) { int n = (int)(secs * 60); for (int i = 0; i < n; i++) { Keys x = k; if (i) x.action = x.cam = false; step(1 / 60.0f, x); } }

int main(int argc, char **argv)
{
    const char *scene = argc > 1 ? argv[1] : "start";
    init();
    rnd::init();
    static uint16_t fb[SCR_W * SCR_H];
    Keys none = {};
    steps(0.3f, none);
    if (!strcmp(scene, "start")) {}
    else if (!strcmp(scene, "turn")) { Keys k = {}; k.left = true; steps(0.9f, k); steps(0.6f, none); }
    else if (!strcmp(scene, "walk")) { Keys k = {}; k.right = true; steps(0.55f, k); Keys w = {}; w.fwd = true; steps(2.0f, w); }
    else if (!strcmp(scene, "drive") || !strcmp(scene, "downtown") || !strcmp(scene, "causeway")) {
        // to the car, in, and away
        for (int i = 0; i < 300 && !W.near_car; i++) {
            Traffic &c = W.cars[MAX_TRAFFIC];
            float want = atan2f(c.x - W.p.x, c.z - W.p.z), d = remainderf(want - W.p.yaw, 6.2831853f);
            Keys kk = {}; kk.left = d < -0.1f; kk.right = d > 0.1f; kk.fwd = fabsf(d) < 0.6f;
            step(1 / 60.0f, kk);
        }
        Keys f = {}; f.action = true; steps(0.1f, f);
        Keys go = {}; go.fwd = true; steps(3.5f, go);
        if (strcmp(scene, "drive")) {
            // brake, turn west at the next corner and head for the causeway (z = 1280)
            Keys br = {}; br.back = true;
            for (int i = 0; i < 600 && W.p.in_car && W.p.car.pos.z < 1262; i++) steps(0.05f, go);
            for (int i = 0; i < 200 && W.p.in_car && W.p.car.speed > 6; i++) steps(0.05f, br);
            Keys l = {}; l.left = true; l.fwd = true;
            for (int i = 0; i < 120 && fabsf(remainderf(player_heading() + 1.5708f, 6.2831853f)) > 0.12f; i++) steps(1 / 60.0f, l);
            float secs = !strcmp(scene, "causeway") ? 4.0f : 9.0f;
            // keep it on the road: steer to the lane z = 1281.75
            for (int i = 0; i < secs * 60; i++) {
                float err = W.p.car.pos.z - 1281.75f, hd = remainderf(player_heading() + 1.5708f, 6.2831853f);
                Keys k = {}; k.fwd = W.p.car.speed < 22; k.back = W.p.car.speed > 26;
                float s = err * 0.15f + hd * 2.5f;
                k.right = s < -0.15f; k.left = s > 0.15f;
                step(1 / 60.0f, k);
            }
        }
    } else if (!strcmp(scene, "high")) { Keys c = {}; c.cam = true; steps(0.1f, c); steps(0.1f, c); steps(1, none); }
    double ms = render_frame(fb);
    char path[64];
    snprintf(path, sizeof path, "out/%s.ppm", scene);
    save(path, fb, SCR_W, SCR_H);
    printf("%s: %d triangles (%d dropped), %.1f ms on the PC  [%s] at (%.0f, %.0f)\n", path, rnd::tris(), rnd::dropped(), ms, W.district, player_x(), player_z());
}
