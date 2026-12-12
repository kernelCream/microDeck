// PC preview: both screens drawn as the devices draw them, placed at their real size and place (8 px a mm),
// with the ball in a few places (crossing between the screens too).   ./preview out.ppm [look] [calib]
#include "roll.h"
#include <stdio.h>
#include <stdlib.h>
#include <vector>

int main(int argc, char **argv)
{
    int look = argc > 2 ? atoi(argv[2]) : 0;
    bool calib = argc > 3 && atoi(argv[3]);
    RwGeo g = rw_geo(RW_DEF_GAP, RW_DEF_OFF);
    const float S = 8;   // composite pixels a mm
    int W = (int)(66 * S), H = (int)((g.by1 + 6) * S);
    std::vector<uint8_t> img(W * H * 3, 0);
    for (int i = 0; i < W * H; i++) img[i * 3] = 38, img[i * 3 + 1] = 40, img[i * 3 + 2] = 44;   // the deck
    // three balls (the preview draws them one at a time: the devices only ever have one)
    struct B { float x, y; float q[4]; } balls[3] = {{14, 12, {1, 0, 0, 0}}, {g.cx0 + 9, RW_TOP_HMM - 1.0f, {0.92f, 0.3f, 0.2f, 0.1f}}, {g.bx0 + 17, g.by0 + 9, {0.7f, -0.2f, 0.6f, 0.3f}}};
    for (int s = 0; s < 2; s++) {
        int w = s ? RW_BOT_W : RW_TOP_W, h = s ? RW_BOT_H : RW_TOP_H;
        std::vector<uint16_t> scr(w * h);
        rw_draw(scr.data(), w, 0, 0, w, h, s, g, calib, RwView{false}, nullptr, 0, false);
        for (auto &b : balls) {
            RwView v = rw_view(s, g, b.x, b.y, b.q, look);
            if (!v.show) continue;
            int x0, y0, x1, y1;
            rw_bounds(v, w, h, &x0, &y0, &x1, &y1);
            std::vector<uint16_t> bg(scr);
            rw_draw(scr.data() + y0 * w + x0, w, x0, y0, x1, y1, s, g, calib, v, nullptr, 0, false);
            (void)bg;
        }
        float ox, oy, ppm = rw_ppm(s);
        rw_origin(s, g, &ox, &oy);
        int X0 = (int)((ox + 4) * S), Y0 = (int)((oy + 3) * S);
        int CW = (int)(w / ppm * S), CH = (int)(h / ppm * S);
        for (int y = 0; y < CH; y++)
            for (int x = 0; x < CW; x++) {
                int sx = (int)(x * w / (float)CW), sy = (int)(y * h / (float)CH);
                uint16_t c = scr[sy * w + sx];
                int o = ((Y0 + y) * W + X0 + x) * 3;
                if (o < 0 || o >= (int)img.size()) continue;
                img[o] = (uint8_t)((c >> 11) * 255 / 31), img[o + 1] = (uint8_t)(((c >> 5) & 63) * 255 / 63), img[o + 2] = (uint8_t)((c & 31) * 255 / 31);
            }
        // and the screen at its own pixels, beside (top right corner of the image), for detail
        if (s == 1) {
            FILE *f = fopen("bottom_native.ppm", "wb");
            fprintf(f, "P6 %d %d 255\n", w, h);
            for (uint16_t c : scr) { uint8_t p[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)}; fwrite(p, 1, 3, f); }
            fclose(f);
        } else {
            FILE *f = fopen("top_native.ppm", "wb");
            fprintf(f, "P6 %d %d 255\n", w, h);
            for (uint16_t c : scr) { uint8_t p[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)}; fwrite(p, 1, 3, f); }
            fclose(f);
        }
    }
    FILE *f = fopen(argc > 1 ? argv[1] : "deck.ppm", "wb");
    fprintf(f, "P6 %d %d 255\n", W, H);
    fwrite(img.data(), 1, img.size(), f);
    fclose(f);
    return 0;
}
