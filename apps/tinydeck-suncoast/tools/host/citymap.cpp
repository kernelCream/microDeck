// The whole city from above, 1 px = 2 m: ground materials, then the buildings and props on top.
#include "city.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
using namespace city;
int main()
{
    init();
    const int N = 1024; const float S = 2;
    static uint8_t img[N * N * 3];
    const uint32_t MC[] = {0x2A78A8, 0x3A3C42, 0x9A9A9A, 0xC8C2B4, 0x5E9A48, 0xE8D6A6, 0xB8B2A6, 0x5A5A5E, 0x4A4C52};
    auto put = [&](int x, int y, uint32_t c) { if (x < 0 || y < 0 || x >= N || y >= N) return; uint8_t *p = img + ((N - 1 - y) * N + x) * 3; p[0] = c >> 16; p[1] = c >> 8; p[2] = c; };
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) put(x, y, MC[mat_at((x + 0.5f) * S, (y + 0.5f) * S)]);
    Bld b[MAX_BLD]; PropI pr[MAX_PROP];
    for (int bz = 0; bz < NB; bz++) for (int bx = 0; bx < NB; bx++) {
        int n = buildings(bx, bz, b);
        for (int k = 0; k < n; k++)
            for (int y = (int)(b[k].z0 / S); y < (int)(b[k].z1 / S); y++)
                for (int x = (int)(b[k].x0 / S); x < (int)(b[k].x1 / S); x++) put(x, y, WALL_COL[b[k].col]);
        int m = props(bx, bz, pr);
        for (int k = 0; k < m; k++) put((int)(pr[k].x / S), (int)(pr[k].z / S), pr[k].kind == PR_LAMP ? 0xFFFF80 : 0x1E6E2A);
    }
    FILE *f = fopen("out/citymap.ppm", "wb"); fprintf(f, "P6\n%d %d\n255\n", N, N); fwrite(img, 1, sizeof img, f); fclose(f);
}
