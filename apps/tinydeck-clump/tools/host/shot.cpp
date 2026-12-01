// PC check of the CYD's picture: a bot plays a level for a while, the Cardputer's frames go through the
// scene exactly as over the wire, and the CYD's bands are drawn into an image.
//   shot LEVEL SECONDS out.ppm [MODE]
#include "sim.h"
#include "scene.h"
#include "gfx.h"
#include "botai.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static World W;
static Sim S;
static Scene SC;
static Scene *g_sc;
static void ev(const ClEvent &, void *) {}
int main(int argc, char **argv)
{
    int lv = argc > 1 ? atoi(argv[1]) : 0;
    float T = argc > 2 ? atof(argv[2]) : 20;
    const char *out = argc > 3 ? argv[3] : "shot.ppm";
    int mode = argc > 4 ? atoi(argv[4]) : M_PLAY;
    gfx::init();
    SC.init();
    g_sc = &SC;
    W.build(lv);
    S.on_event = ev;
    S.load(&W, lv);
    static Bot bot;
    bot.reset(S, 1);
    bool climb = getenv("CLIMB") != nullptr;
    if (climb) { S.p = V3(-1.300f, S.R, -2.062f - 0.413f - 0.05f); S.yaw = 0; }
    static uint8_t buf[CL_MAXPAY];
    for (float t = 0; t < T; t += 1 / 240.0f) {
        if (climb) {
            S.in = Input{};
            S.in.fwd = 1;
            if (S.p.y > 0.45f && S.p.z > 0.295f) { float d = 1.5708f - S.yaw; S.in.turn = clampf(d * 4, -1, 1); if (fabsf(d) > 0.3f) S.in.fwd = 0.2f; }
        } else bot.drive(S, 1 / 240.0f);
        S.step(1 / 240.0f);
        static int k;
        if (++k % 4 == 0) { int n = S.pack(buf, CL_MAXPAY, (uint8_t)mode, (uint8_t)lv, 1); SC.apply(buf, n); SC.step(1 / 60.0f); }
    }
    // a few more frames so every record has arrived
    for (int k = 0; k < 400; k++) { int n = S.pack(buf, CL_MAXPAY, (uint8_t)mode, (uint8_t)lv, 1); SC.apply(buf, n); }
    if (getenv("CAM")) {
        // a fixed camera for looking at the level: CAM="ex ey ez tx ty tz" (metres)
        float e[6];
        sscanf(getenv("CAM"), "%f %f %f %f %f %f", &e[0], &e[1], &e[2], &e[3], &e[4], &e[5]);
        SC.s.eye[0] = e[0]; SC.s.eye[1] = e[1]; SC.s.eye[2] = e[2];
        SC.s.at[0] = e[3]; SC.s.at[1] = e[4]; SC.s.at[2] = e[5];
        SC.s.view = getenv("VIEW") ? atof(getenv("VIEW")) : 0.5f;
    }
    if (getenv("NOTEX")) gfx::textures(false);
    SC.pop_t = 1.0f; snprintf(SC.pop, sizeof SC.pop, "Rubber Duck"); SC.pop_new = true;
    static uint16_t img[SCR_W * SCR_H];
    static uint32_t zb[SCR_W * 20];
    clock_t c0 = clock();
    int reps = 20;
    double tb = 0, tr = 0, to = 0;
    for (int r = 0; r < reps; r++) {
        clock_t a = clock();
        SC.build();
        clock_t b = clock();
        for (int y = 0; y < SCR_H; y += 20) gfx::band(img + y * SCR_W, zb, y, y + 20);
        clock_t c = clock();
        for (int y = 0; y < SCR_H; y += 20) SC.overlay(img + y * SCR_W, y, y + 20);
        tb += b - a; tr += c - b; to += clock() - c;
    }
    double ms = (double)(clock() - c0) / CLOCKS_PER_SEC * 1000 / reps;
    printf("  build %.3f ms, bands %.3f ms, words %.3f ms\n", tb / CLOCKS_PER_SEC * 1000 / reps, tr / CLOCKS_PER_SEC * 1000 / reps, to / CLOCKS_PER_SEC * 1000 / reps);
    printf("%s t=%.0fs D=%.3f items %d att %d: %d tris (%d dropped), %.2f ms/frame on the PC\n", W.L->name, T, S.D(), S.items, S.natt,
           gfx::tris(), gfx::dropped(), ms);
    FILE *f = fopen(out, "wb");
    fprintf(f, "P6 %d %d 255\n", SCR_W, SCR_H);
    for (int i = 0; i < SCR_W * SCR_H; i++) { uint16_t c = (uint16_t)(img[i] << 8 | img[i] >> 8); uint8_t p[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)}; fwrite(p, 1, 3, f); }
    fclose(f);
}
