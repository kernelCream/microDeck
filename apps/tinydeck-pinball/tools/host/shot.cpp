// A host screenshot of both screens mid-game, with the firmware's own art and shading.
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "pinball.h"
#include "pbdraw.h"
#include "../../cyd/src/art_top.h"
#include "../../cardputer/main/art_bot.h"
static uint16_t top[240 * 320], bot[135 * 240];
static void put(uint16_t *img, int w, int h, int x, int y, uint16_t c) { if (x >= 0 && y >= 0 && x < w && y < h) img[y * w + x] = c; }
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
static void flipper(int i, float a)
{
    const float K = PB_BOT_PX;
    const pb_flipper_def_t &d = PB_FLIPPERS[i];
    float px = d.px * K, py = d.py * K, dx = cosf(a), dy = sinf(a), L = d.len * K, r0 = d.r0 * K, r1 = d.r1 * K;
    for (int pass = 0; pass < 2; pass++)
    for (int y = 0; y < 135; y++) for (int x = 0; x < 240; x++) {
        float ox = pass ? 0 : 2.5f, oy = pass ? 0 : 3.5f;
        float X = x + 0.5f - ox, Y = y + 0.5f - oy, rx = X - px, ry = Y - py, t = rx * dx + ry * dy;
        t = t < 0 ? 0 : t > L ? L : t;
        float qx = px + dx * t, qy = py + dy * t, rr = r0 + (r1 - r0) * t / L, ex = X - qx, ey = Y - qy;
        float d0 = sqrtf(ex * ex + ey * ey) - rr;
        uint16_t &o = bot[y * 240 + x];
        if (!pass) { if (d0 < 2) { float k = d0 < -1 ? 1 : (2 - d0) / 3; o = pb_scale(o, 32 - (int)(k * 13)); } continue; }
        float cov = 0.5f - d0; if (cov <= 0) continue; if (cov > 1) cov = 1;
        float s = (d0 + rr) / rr; if (s > 1) s = 1;
        float el = sqrtf(ex * ex + ey * ey) + 1e-4f, nx = ex / el * s, ny = ey / el * s, nz = sqrtf(fmaxf(0, 1 - s * s));
        float lit = 0.38f + 0.62f * fmaxf(0, -0.45f * nx - 0.6f * ny + 0.66f * nz);
        float sp = fmaxf(0, -0.3f * nx - 0.5f * ny + 0.81f * nz); sp = sp > 0.93f ? (sp - 0.93f) * 12 : 0;
        int r, g, b;
        if (s > 0.7f) { r = 220 * lit; g = 36 * lit; b = 58 * lit; } else if (s > 0.62f) { r = 90 * lit; g = 30 * lit; b = 40 * lit; } else { r = 238 * lit; g = 236 * lit; b = 244 * lit; }
        r += sp * 200; g += sp * 200; b += sp * 210;
        float pxx = X - px, pyy = Y - py, pd = sqrtf(pxx * pxx + pyy * pyy), br = r0 * 0.42f;
        if (pd < br) { float tt = pd / br; int c = 120 + 120 * (1 - tt) - 60 * (pxx + pyy) / br; r = g = c; b = c + 12; }
        o = pb_mix(o, pb_rgb(r, g, b), (int)(cov * 32));
    }
}
static void lit(uint16_t *img, const uint16_t *bg, const uint16_t *li, const uint8_t *mp, int n, const int *on)
{
    for (int i = 0; i < n; i++) { img[i] = bg[i]; if (mp[i] && on[mp[i]]) img[i] = li[i]; }
}
static void save(const char *fn, uint16_t *img, int w, int h)
{
    FILE *f = fopen(fn, "wb"); fprintf(f, "P6 %d %d 255\n", w, h);
    for (int i = 0; i < w * h; i++) { uint16_t v = img[i]; uint8_t p[3] = {(uint8_t)((v >> 11) << 3), (uint8_t)(((v >> 5) & 63) << 2), (uint8_t)((v & 31) << 3)}; fwrite(p, 1, 3, f); }
    fclose(f);
}
int main()
{
    int on[LAMP_COUNT] = {};
    on[LAMP_LANE1] = on[LAMP_BUMP2] = on[LAMP_DROP1] = on[LAMP_LOCK] = on[LAMP_X2] = on[LAMP_X3] = on[LAMP_HOLE] = on[LAMP_LORB] = on[LAMP_SLING0] = on[LAMP_B_AGAIN] = on[LAMP_B_INL] = 1;
    lit(top, TOP_BG, TOP_LIT, TOP_MAP, 320 * 240, on);
    lit(bot, BOT_BG, BOT_LIT, BOT_MAP, 240 * 135, on);
    ball(top, 320, 240, 200 * PB_TOP_PX, 300 * PB_TOP_PX, PB_BALL_R * PB_TOP_PX);
    flipper(0, PB_FLIPPERS[0].up * 0.0174533f);
    flipper(1, PB_FLIPPERS[1].rest * 0.0174533f);
    ball(bot, 240, 135, 150 * PB_BOT_PX, 70 * PB_BOT_PX, PB_BALL_R * PB_BOT_PX);
    save("shot_top.ppm", top, 320, 240);
    save("shot_bot.ppm", bot, 240, 135);
}
