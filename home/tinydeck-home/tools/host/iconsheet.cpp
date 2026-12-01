// Every icon on one sheet: rows = big tile (92), Cardputer tile (56), dock selected (22), dock resting (18), bare glyph (48)
//   iconsheet -> out/icons.ppm
#include <LovyanGFX.hpp>
#include "gfx.h"
#include "icons.h"
#include <stdio.h>
int main()
{
    const int N = 15, CW = 104, W = N * CW, H = 104 + 70 + 34 + 30 + 60;
    lgfx::LGFX_Sprite sp;
    sp.setColorDepth(16);
    sp.createSprite(W, H);
    sp.fillScreen(0);
    Gfx g{&sp, 0};
    for (int id = 0; id < N; id++) {
        int cx = id * CW + CW / 2;
        uint16_t acc = 0x7BEF;
        for (int a = 0; a < A_COUNT; a++) if (APPS[a].icon == id) acc = APPS[a].accent;
        auto tile = [&](int cy, int size, float bright, float sat) { draw_tile_icon(g, id, cx, cy, size, acc, bright, sat); };
        tile(52, 92, 1, 1);
        tile(104 + 35, 56, 1, 1);
        tile(104 + 70 + 17, 22, 1, 1);
        tile(104 + 70 + 34 + 15, 18, 0.7f, 0.06f);
        draw_icon(g, id, cx, 104 + 70 + 34 + 30 + 30, 48, 0xFFFF, 0);
    }
    FILE *f = fopen("out/icons.ppm", "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        uint16_t c = (uint16_t)sp.readPixel(x, y);
        uint8_t p[3] = {(uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3)};
        fwrite(p, 1, 3, f);
    }
    fclose(f);
}
