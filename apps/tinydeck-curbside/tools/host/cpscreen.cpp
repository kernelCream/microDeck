// CURBSIDE, the Cardputer's screen on the PC.
//   cpscreen menu [sel] [car]                 the levels
//   cpscreen play <level> [car] [0..1]        driving, at a point along the solver's path (reversing shows guide lines)
//   cpscreen parked|crashed <level>           how it went
#include "dash.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
using namespace cb;

int main(int argc, char **argv)
{
    const char *what = argc > 1 ? argv[1] : "menu";
    dash::init();
    static Game g;
    static dash::Progress pr = {};
    for (int i = 0; i < 9; i++) pr.stars[i] = (uint8_t)(1 + (i * 7) % 3), pr.best_cs[i] = 1530 + i * 70;
    dash::View v = {};
    v.g = &g, v.pr = &pr, v.cyd_fps = 50, v.volume = 7, v.beeps = true;
    int lv = argc > 2 ? atoi(argv[2]) - 1 : 0;
    int car = argc > 3 ? atoi(argv[3]) : 0;
    if (!strcmp(what, "menu")) { v.mode = dash::MODE_MENU; v.sel = lv < 0 ? 0 : lv; v.car = car; }
    else {
        g.load(lv, car);
        v.mode = dash::MODE_PLAY;
        Car &c = g.w.car;
        if (!strcmp(what, "play")) {
            float along = argc > 4 ? (float)atof(argv[4]) : 0.6f;
            char path[64];
            snprintf(path, sizeof path, "out/path_%d_%d.txt", lv, car);
            std::vector<float> P;
            if (FILE *f = fopen(path, "r")) { float a, b, cc; int d; while (fscanf(f, "%f %f %f %d", &a, &b, &cc, &d) == 4) { P.push_back(a); P.push_back(b); P.push_back(cc); P.push_back((float)d); } fclose(f); }
            int n = (int)P.size() / 4;
            if (n > 1) {
                int k = (int)(along * (n - 1));
                c.x = P[k * 4], c.y = P[k * 4 + 1], c.a = P[k * 4 + 2];
                c.gear = P[k * 4 + 3] < 0 ? G_R : G_D;
                c.hold = false;
                c.steer = -0.7f;
                g.phase = PH_DRIVE;
                g.t = 11.4f;
                Keys kk = {};
                kk.left = true;
                g.step(1 / 60.0f, kk);
                c.vx = cosf(c.a) * (c.gear == G_R ? -0.8f : 0.8f), c.vy = sinf(c.a) * (c.gear == G_R ? -0.8f : 0.8f);
                c.u = c.gear == G_R ? -0.8f : 0.8f;
            }
        } else if (!strcmp(what, "parked")) {
            c.x = g.L.bay.x, c.y = g.L.bay.y, c.a = g.L.bay.a + (g.L.bay.need == NEED_REV ? PI : 0) + 0.03f;
            Keys k = {};
            k.brake = true;
            g.phase = PH_DRIVE;
            for (int i = 0; i < 150 && g.phase == PH_DRIVE; i++) g.step(1 / 60.0f, k);
            v.mode = dash::MODE_RESULT;
        } else {
            Keys k = {};
            k.gas = true;
            for (int i = 0; i < 600 && g.phase != PH_CRASHED; i++) g.step(1 / 60.0f, k);
            v.mode = dash::MODE_RESULT;
        }
    }
    static uint16_t fb[dash::W * dash::H];
    dash::draw(fb, v);
    char path[64];
    snprintf(path, sizeof path, "out/cp_%s_%d.ppm", what, lv + 1);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", dash::W, dash::H);
    for (int i = 0; i < dash::W * dash::H; i++) {
        uint16_t c = (uint16_t)(fb[i] << 8 | fb[i] >> 8);
        uint8_t p[3] = {(uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3)};
        fwrite(p, 1, 3, f);
    }
    fclose(f);
    printf("%s\n", path);
}
