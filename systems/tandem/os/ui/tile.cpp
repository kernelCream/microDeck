// Coloured tiles: an app's own picture (art.cpp), or a sign in white on a colour.
#include "gfx.h"
#include "art.h"
#include <math.h>

void Gfx::tile(Rect r, Icon i, uint32_t rgb, bool dim)
{
    for (int k = 0; k < ART_N; k++)
        if (ART[k].icon == i && r.w >= 18) {
            static const int S[] = {40, 32, 24, 18};
            int z = 0;
            while (S[z] > r.w) z++;
            const int n = S[z], x0 = r.x + (r.w - n) / 2, y0 = r.y + (r.h - n) / 2;
            const Rect q = Rect{x0, y0, n, n}.meet(clip);
            for (int y = q.y; y < q.b(); y++) {
                Color *p = px + y * stride;
                int o = (y - y0) * n + q.x - x0;
                for (int x = q.x; x < q.r(); x++, o++) {
                    const int c = ART[k].alpha[z][o >> 1] >> (o & 1 ? 0 : 4) & 15;
                    if (!c) continue;
                    const Color v = dim ? mix(ART[k].px[z][o], 0, 9) : (Color)ART[k].px[z][o];
                    p[x] = c == 15 ? v : mix(p[x], v, c * 2 + 1);
                }
            }
            return;
        }
    // Lighter at the top, and deeper towards a neighbouring colour at the bottom: amber to orange, blue to indigo.
    const float R = (float)(rgb >> 16 & 255) / 255, G = (float)(rgb >> 8 & 255) / 255, B = (float)(rgb & 255) / 255;
    const float hi = R > G ? (R > B ? R : B) : (G > B ? G : B), lo = R < G ? (R < B ? R : B) : (G < B ? G : B), d = hi - lo;
    float h = d <= 0 ? 0 : hi == R ? 60 * (G - B) / d : hi == G ? 120 + 60 * (B - R) / d : 240 + 60 * (R - G) / d;
    if (h < 0) h += 360;
    const float sat = hi > 0 ? d / hi : 0, turn = h < 75 || h >= 330 ? -13.0f : h < 260 ? 13.0f : -14.0f;
    const auto make = [&](float hh, float ss, float v) {
        if (hh < 0) hh += 360;
        if (hh >= 360) hh -= 360;
        ss = ss > 1 ? 1 : ss, v = v > 1 ? 1 : v;
        if (dim) v *= 0.55f, ss *= 0.7f;
        const auto f = [&](float n) { float k = fmodf(n + hh / 60, 6); k = k < 4 - k ? k : 4 - k; k = k < 0 ? 0 : k > 1 ? 1 : k; return (uint32_t)((v - v * ss * k) * 255 + 0.5f); };
        return f(5) << 16 | f(3) << 8 | f(1);
    };
    const int rad = r.w * 9 / 32;
    const uint32_t top = make(h - turn * 0.4f, sat * 0.82f, hi * 1.0f + 0.10f), low = make(h + turn, sat * 1.12f, hi * 0.80f);
    round_grad(r, rad, top, low);
    tint({r.x + rad, r.y, r.w - 2 * rad, 1}, 0xFFFF, 9);   // light along its top edge
    if (r.w < 17) return;   // too small for a sign
    const int size = r.w >= 34 ? 24 : 16;
    icon(r.x + (r.w - size) / 2, r.y + (r.h - size) / 2, i, dim ? mix(0xFFFF, 0, 10) : (Color)0xFFFF, size);
}
