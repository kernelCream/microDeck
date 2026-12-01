// Builds every stage and draws it from above (stage_N.ppm): height shading, road, objects.
#include "stage_impl.h"
#include <stdio.h>
#include <vector>
int main()
{
    stage_noise_init();
    for (int si = 0; si < NSTAGES; si++) {
        Stage &st = g_stage;
        if (!st.build(si)) { printf("stage %d: build failed\n", si); continue; }
        int hp = 0, crest = 0, jump = 0, grades[8] = {0};
        for (int i = 0; i < st.nnotes; i++) {
            if (st.notes[i].flags & NF_JUMP) jump++;
            else if (st.notes[i].flags & NF_CREST) crest++;
            else if (st.notes[i].grade < 7) grades[st.notes[i].grade]++;
        }
        float hmin = 1e9, hmax = -1e9;
        for (int i = 0; i < st.n; i++) { hmin = fminf(hmin, st.pt[i].h); hmax = fmaxf(hmax, st.pt[i].h); }
        printf("%-18s %-7s %5.0f m  pts %4d  notes %3d  hairpins %d  1:%d 2:%d 3:%d 4:%d 5:%d 6:%d  crests %d jumps %d  climb %.0f m  grid %dx%d\n",
               st.def->name, theme_name(st.theme), st.length, st.n, st.nnotes, grades[0], grades[1], grades[2], grades[3], grades[4], grades[5], grades[6], crest, jump, hmax - hmin, st.gw, st.gh);
        // the map: 1 px = 4 m
        float x0 = st.minx - 60, z0 = st.minz - 60;
        int W = (int)((st.maxx - st.minx + 120) / 4), H = (int)((st.maxz - st.minz + 120) / 4);
        std::vector<unsigned char> img(W * H * 3);
        for (int py = 0; py < H; py++)
            for (int px = 0; px < W; px++) {
                float x = x0 + px * 4, z = z0 + (H - 1 - py) * 4;
                GroundSample g;
                st.sample(x, z, &g);
                int r, gg, b;
                switch (g.surf) {
                    case SF_GRAVEL: r = 160, gg = 135, b = 100; break;
                    case SF_TARMAC: r = 70, gg = 70, b = 75; break;
                    case SF_SNOW: r = 235, gg = 240, b = 250; break;
                    case SF_DIRT: r = 120, gg = 95, b = 70; break;
                    case SF_SAND: r = 215, gg = 170, b = 110; break;
                    case SF_ROCK: r = 130, gg = 115, b = 105; break;
                    default: r = 70, gg = 130, b = 60;
                }
                float k = g.shade;
                unsigned char *o = &img[(py * W + px) * 3];
                o[0] = (unsigned char)fminf(255, r * k), o[1] = (unsigned char)fminf(255, gg * k), o[2] = (unsigned char)fminf(255, b * k);
            }
        // objects
        for (int cz = (int)(z0 / OBJ_CELL); cz < (int)((z0 + H * 4) / OBJ_CELL); cz++)
            for (int cx = (int)(x0 / OBJ_CELL); cx < (int)((x0 + W * 4) / OBJ_CELL); cx++) {
                Obj ob[2];
                int k = st.objects(cx, cz, ob);
                for (int q = 0; q < k; q++) {
                    int px = (int)((ob[q].x - x0) / 4), py = H - 1 - (int)((ob[q].z - z0) / 4);
                    if (px < 0 || py < 0 || px >= W || py >= H) continue;
                    unsigned char *o = &img[(py * W + px) * 3];
                    if (ob[q].kind == OB_POLE) o[0] = 255, o[1] = 40, o[2] = 40;
                    else o[0] /= 2, o[1] = (unsigned char)(o[1] * 0.6f), o[2] /= 2;
                }
            }
        char fn[64];
        snprintf(fn, sizeof fn, "stage_%d.ppm", si);
        FILE *f = fopen(fn, "wb");
        fprintf(f, "P6 %d %d 255\n", W, H);
        fwrite(img.data(), 1, img.size(), f);
        fclose(f);
    }
}
