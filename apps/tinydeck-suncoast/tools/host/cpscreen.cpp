// The Cardputer's screen on the PC: runs the game with scripted keys and draws the map and the HUD.
#include "sim.h"
#include "hud.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
using namespace sim;
static void steps(float secs, Keys k) { int n = (int)(secs * 60); for (int i = 0; i < n; i++) { Keys x = k; if (i) x.action = x.cam = false; step(1 / 60.0f, x); } }
int main(int argc, char **argv)
{
    const char *scene = argc > 1 ? argv[1] : "start";
    init();
    hud::init();
    static uint16_t fb[hud::W * hud::H];
    Keys none = {};
    steps(1.0f, none);
    if (!strcmp(scene, "drive")) {
        for (int i = 0; i < 300 && !W.near_car; i++) {
            Traffic &c = W.cars[MAX_TRAFFIC];
            float want = atan2f(c.x - W.p.x, c.z - W.p.z), d = remainderf(want - W.p.yaw, 6.2831853f);
            Keys kk = {}; kk.left = d < -0.1f; kk.right = d > 0.1f; kk.fwd = fabsf(d) < 0.6f;
            step(1 / 60.0f, kk);
        }
        Keys f = {}; f.action = true; steps(0.1f, f);
        Keys go = {}; go.fwd = true; steps(3.0f, go);
    }
    for (int i = 0; i < 30; i++) hud::draw(fb, 27);
    char path[64]; snprintf(path, sizeof path, "out/cp_%s.ppm", scene);
    FILE *f = fopen(path, "wb"); fprintf(f, "P6\n%d %d\n255\n", hud::W, hud::H);
    for (int i = 0; i < hud::W * hud::H; i++) { uint16_t c = (uint16_t)(fb[i] << 8 | fb[i] >> 8); uint8_t p[3] = {(uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3)}; fwrite(p, 1, 3, f); }
    fclose(f);
    printf("%s\n", path);
}
