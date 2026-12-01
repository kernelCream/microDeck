// PC check: every level's two boards as the screens will show them -> levels.ppm
#include "render.h"
#include <stdio.h>
#include <string.h>
#include <vector>
int main(int argc, char **argv)
{
    static World w;
    static Scene sc;
    int n = NLEVELS;
    int cols = 4, cw = 320, ch = 240 + 8 + 135 + 12;
    std::vector<uint16_t> img(cols * cw * ((n + cols - 1) / cols) * ch, 0x2104);
    for (int li = 0; li < n; li++) {
        w.load(li);
        memset(&sc, 0, sizeof sc);
        sc.w = &w;
        sc.t = 1.3f + li;
        TlState &s = sc.s;
        s.mode = MODE_PLAY; s.level = li; s.flags = 4 | (li % 2 ? 1 : 0); s.tx = 60; s.ty = -40; s.t_ms = 23400 + li * 1000;
        int sx, sy;
        w.find(T_START, 0, &sx, &sy);
        s.screen = 0; s.x = (int16_t)((sx * 16 + 8 + 20) * 16); s.y = (int16_t)((sy * 16 + 8 + 6) * 16);
        s.q[0] = 3000; s.q[1] = 9000; s.q[2] = 2000; s.q[3] = 13000;
        s.gems = 0x5;
        static uint16_t top[320 * 240], bot[240 * 135];
        for (int y = 0; y < 240; y += 16) {
            if (y < TOP_Y0) render_bar(sc, top + y * 320, y, y + 16, false);
            else render_board(sc, 0, top + y * 320, 320, y, y + 16, TOP_Y0, false);
        }
        render_board(sc, 1, bot, 240, 0, 135, BOT_Y0, false);
        int ox = (li % cols) * cw, oy = (li / cols) * ch;
        int W = cols * cw;
        for (int y = 0; y < 240; y++) memcpy(&img[(oy + y) * W + ox], top + y * 320, 640);
        for (int y = 0; y < 135; y++) memcpy(&img[(oy + 248 + y) * W + ox + 40], bot + y * 240, 480);
    }
    int W = cols * cw, H = (int)img.size() / W;
    FILE *f = fopen(argc > 1 ? argv[1] : "levels.ppm", "wb");
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (uint16_t c : img) { uint8_t p[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)}; fwrite(p, 1, 3, f); }
    fclose(f);
}
