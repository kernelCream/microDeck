// The screens on the PC: renders the Cardputer view and the CYD view of a page, side by side, to a PNG.
//   preview <page> [selection] -> out/<page>_<sel>.ppm
#include <LovyanGFX.hpp>
#include "gfx.h"
#include "view_home.h"
#include "preview_pages.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void save(const char *path, lgfx::LGFX_Sprite &a, lgfx::LGFX_Sprite &b)
{
    // the Cardputer at 2x on the left, the CYD at 1.5x on the right, on a dark desk
    const int W = 480 + 16 + 480, H = 360;
    static uint8_t img[W * H * 3];
    memset(img, 18, sizeof img);
    auto put = [&](lgfx::LGFX_Sprite &s, int ox, int oy, float sc) {
        int w = (int)(s.width() * sc), h = (int)(s.height() * sc);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                uint16_t c = (uint16_t)s.readPixel((int)(x / sc), (int)(y / sc));
                uint8_t *p = img + ((oy + y) * W + ox + x) * 3;
                p[0] = (uint8_t)((c >> 11) << 3), p[1] = (uint8_t)(((c >> 5) & 63) << 2), p[2] = (uint8_t)((c & 31) << 3);
            }
    };
    put(a, 0, (H - 270) / 2, 2.0f);
    put(b, 496, 0, 1.5f);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    fwrite(img, 1, sizeof img, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *page = argc > 1 ? argv[1] : "home";
    int sel = argc > 2 ? atoi(argv[2]) : 0;
    lgfx::LGFX_Sprite cp, cyd;
    cp.setColorDepth(16);
    cp.createSprite(240, 135);
    cyd.setColorDepth(16);
    cyd.createSprite(320, 240);
    Gfx gc{&cp, 0}, gy{&cyd, 0};
    Status st = demo_status();
    // twice, as frames on the chips: the second shows the steady state (exact icon masks, not stand-ins)
    if (!draw_pages(page, sel, gc, gy, st)) { fprintf(stderr, "unknown page %s\n", page); return 1; }
    gfx_frame()++;
    draw_pages(page, sel, gc, gy, st);
    char path[128];
    snprintf(path, sizeof path, "out/%s_%d.ppm", page, sel);
    save(path, cp, cyd);
    printf("%s\n", path);
}
