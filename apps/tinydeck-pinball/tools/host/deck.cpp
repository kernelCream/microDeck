// Host picture: both screens to scale where they sit on the deck (the fit in table_geo.h), with the firmware's
// art, and a ball dropped on the upper table drawn every 40 ms (a strobe) on whichever screen shows it: it
// should leave the upper screen through the gate and come out on the Cardputer screen right below.
//   g++ -O2 -std=c++17 -I../../shared -I../../cardputer/main deck.cpp ../../cardputer/main/phys.cpp -o deck && ./deck [x y vx vy]
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "phys.h"
#include "pbdraw.h"
#include "../../cyd/src/art_top.h"
#include "../../cardputer/main/art_bot.h"
static uint16_t top[240 * 320], bot[135 * 240];
static void ball(uint16_t *img, int w, int h, float cx, float cy, float r)
{
    for (int y = (int)(cy - r * 2); y < cy + r * 2; y++) for (int x = (int)(cx - r * 2); x < cx + r * 2; x++) {
        if (x < 0 || y < 0 || x >= w || y >= h) continue;
        int k = pb_shadow(x + 0.5f - cx - 0.25f * r, y + 0.5f - cy - 0.4f * r, r);
        if (k) img[y * w + x] = pb_scale(img[y * w + x], 32 - k);
    }
    for (int y = (int)(cy - r - 1); y < cy + r + 2; y++) for (int x = (int)(cx - r - 1); x < cx + r + 2; x++) {
        if (x < 0 || y < 0 || x >= w || y >= h) continue;
        uint16_t c; int k = pb_ball_pixel(x + 0.5f - cx, y + 0.5f - cy, r, &c);
        if (k) img[y * w + x] = pb_mix(img[y * w + x], c, k);
    }
}
int main(int argc, char **argv)
{
    for (int i = 0; i < 320 * 240; i++) top[i] = TOP_BG[i];
    for (int i = 0; i < 240 * 135; i++) bot[i] = BOT_BG[i];
    static phys::Table T;
    T.build(PB_DEF_GAP_MM, PB_DEF_OFF_MM);
    float x = argc > 4 ? atof(argv[1]) : 470, y = argc > 4 ? atof(argv[2]) : 250, vx = argc > 4 ? atof(argv[3]) : -150, vy = argc > 4 ? atof(argv[4]) : 0;
    int b = T.add_ball(x, y, vx, vy);
    for (int k = 0; k < 4000 && T.ball[b].mode == phys::BM_FREE; k++) {
        for (int s = 0; s < 80; s++) { T.step(0.0005f); phys::Event e; while (T.next_event(&e)) if (e.type == phys::EV_SAUCER) T.eject(e.b, -250, 420); }   // 40 ms
        const phys::Ball &q = T.ball[b];
        if (q.mode != phys::BM_FREE) break;
        ball(top, 320, 240, q.x * PB_TOP_PX, q.y * PB_TOP_PX, PB_BALL_R * PB_TOP_PX);
        ball(bot, 240, 135, (q.x - T.ox) * PB_BOT_PX, (q.y - T.oy) * PB_BOT_PX, PB_BALL_R * PB_BOT_PX);
        if (q.y > T.oy + 140) break;
    }
    // the deck, 8 px a mm
    const float S = 8, U = PB_UNITS_PER_MM;
    int W = (int)(57.6f * S) + 40, H = (int)((T.oy + PB_BOT_H) / U * S) + 40;
    static uint8_t img[2000 * 2000 * 3];
    for (int i = 0; i < W * H * 3; i++) img[i] = 24;
    auto blit = [&](const uint16_t *src, int sw, int sh, float x0mm, float y0mm, float wmm, float hmm) {
        for (int py = 0; py < (int)(hmm * S); py++) for (int px = 0; px < (int)(wmm * S); px++) {
            int sx = (int)(px / (wmm * S) * sw), sy = (int)(py / (hmm * S) * sh);
            uint16_t v = src[sy * sw + sx];
            int X = 20 + (int)(x0mm * S) + px, Y = 20 + (int)(y0mm * S) + py;
            if (X < 0 || Y < 0 || X >= W || Y >= H) continue;
            uint8_t *o = img + (Y * W + X) * 3;
            o[0] = (v >> 11) << 3, o[1] = ((v >> 5) & 63) << 2, o[2] = (v & 31) << 3;
        }
    };
    blit(top, 320, 240, 0, 0, 57.6f, 43.2f);
    blit(bot, 240, 135, T.ox / U, T.oy / U, PB_BOT_W / U, PB_BOT_H / U);
    FILE *f = fopen("deck.ppm", "wb");
    fprintf(f, "P6 %d %d 255\n", W, H);
    fwrite(img, 1, W * H * 3, f);
    fclose(f);
    printf("deck.ppm %dx%d\n", W, H);
}
