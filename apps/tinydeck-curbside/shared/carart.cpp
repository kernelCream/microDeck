#include "carart.h"
#include <string.h>

namespace cb {

namespace {

// where things are along the car, as fractions of its length from the nose
struct Look {
    float ws0, ws1;      // the windscreen
    float rf1;           // the roof's end
    float rw1;           // the rear glass's end
    float roofw;         // the roof's half width, of the body's
    float rfront, rrear; // the corners' rounding (m)
    uint8_t bed, rails, ribs;
};
const Look LOOKS[M_COUNT] = {
    {0.27f, 0.42f, 0.84f, 0.95f, 0.74f, 0.40f, 0.30f, 0, 0, 0},   // hatch
    {0.29f, 0.44f, 0.70f, 0.81f, 0.76f, 0.38f, 0.30f, 0, 0, 0},   // saloon
    {0.23f, 0.35f, 0.88f, 0.96f, 0.80f, 0.34f, 0.26f, 0, 1, 0},   // SUV
    {0.35f, 0.52f, 0.70f, 0.84f, 0.72f, 0.42f, 0.32f, 0, 0, 0},   // coupe
    {0.08f, 0.19f, 0.985f, 0.99f, 0.86f, 0.30f, 0.22f, 0, 0, 1},  // van
    {0.21f, 0.31f, 0.52f, 0.55f, 0.80f, 0.32f, 0.20f, 1, 0, 0},   // pickup
};

struct C3 { float r, g, b; };
inline C3 rgb(uint32_t c) { return {((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f}; }
inline C3 mul(C3 c, float k) { return {c.r * k, c.g * k, c.b * k}; }
inline C3 lerp(C3 a, C3 b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
inline C3 lift(C3 c, float w) { return {c.r + (1 - c.r) * w, c.g + (1 - c.g) * w, c.b + (1 - c.b) * w}; }
inline uint16_t pack(C3 c)
{
    int r = (int)(clampf(c.r, 0, 1) * 31 + 0.5f), g = (int)(clampf(c.g, 0, 1) * 63 + 0.5f), b = (int)(clampf(c.b, 0, 1) * 31 + 0.5f);
    return (uint16_t)(r << 11 | g << 5 | b);
}

float body_sd(const Look &k, float hl, float hw, float x, float y)
{
    float r = x > 0 ? k.rfront : k.rrear;
    float taper = 1 - 0.05f * smooth(0.55f, 1.0f, x / hl) - 0.03f * smooth(0.6f, 1.0f, -x / hl);
    return sd_box(x, y / taper, hl, hw, r);
}

}  // namespace

void car_tex_size(uint8_t model, float tpm, int &w, int &h)
{
    w = (int)ceilf(2 * (MODEL_HL[model] + 0.04f) * tpm);
    h = (int)ceilf(2 * (MODEL_HW[model] + 0.17f) * tpm);
}

void make_car(Tex &t, uint8_t model, uint32_t paint, float tpm)
{
    const Look &k = LOOKS[model];
    const float hl = MODEL_HL[model], hw = MODEL_HW[model];
    car_tex_size(model, tpm, t.w, t.h);
    t.tpm = tpm;
    t.ox = t.w / 2.0f, t.oy = t.h / 2.0f;
    const C3 P = rgb(paint);
    const C3 GLASS = {0.085f, 0.11f, 0.145f}, TRIM = {0.05f, 0.05f, 0.06f};
    const float xm = hl - (k.ws0 + 0.02f) * 2 * hl;   // the mirrors, at the windscreen's foot
    for (int j = 0; j < t.h; j++)
        for (int i = 0; i < t.w; i++) {
            float x = (i + 0.5f - t.ox) / tpm, y = (j + 0.5f - t.oy) / tpm;
            float ay = fabsf(y);
            float d = body_sd(k, hl, hw, x, y);
            // the mirrors stand out of the body's side
            float mdx = (x - xm) / 0.10f, mdy = (ay - (hw + 0.05f)) / 0.075f;
            float md = (sqrtf(mdx * mdx + mdy * mdy) - 1) * 0.075f;
            float cover_b = clampf(0.5f - d * tpm, 0, 1), cover_m = clampf(0.5f - md * tpm, 0, 1);
            float cover = fmx(cover_b, cover_m);
            int idx = j * t.w + i;
            if (cover <= 0) { t.a[idx] = 0; t.c[idx] = 0; continue; }
            C3 c;
            if (cover_m > cover_b) {   // a mirror
                c = mul(P, 0.8f - 0.25f * smooth(-0.4f, 0.4f, mdy));
                if (md > -0.015f) c = mul(c, 0.5f);
            } else {
                float tt = (hl - x) / (2 * hl);       // 0 at the nose, 1 at the tail
                float e = clampf(-d / 0.26f, 0, 1);   // 0 at the edge, 1 well inside
                float edge = 0.5f + 0.5f * smooth(0, 1, e);
                float roof_hw = k.roofw * hw;
                float s = 0.78f;
                float hi = 0;
                bool glass = false;
                float gdist = 1;   // how far inside the glass (m), for its trim
                if (tt < k.ws0) {                                       // the bonnet
                    s = 0.84f + 0.10f * expf(-(y * y) / (0.09f * hw * hw)) * (1 - tt / k.ws0 * 0.4f);
                    if (fabsf(ay - 0.46f * hw) < 0.012f) s *= 0.93f;
                    if (fabsf(tt - (k.ws0 - 0.012f)) < 0.006f && ay < 0.9f * hw) s *= 0.6f;
                } else if (tt < k.ws1) {                                // the windscreen
                    float f = (tt - k.ws0) / (k.ws1 - k.ws0);
                    float gw = (0.88f + (k.roofw - 0.88f) * f) * hw;
                    if (ay < gw) {
                        glass = true;
                        gdist = fmn(gw - ay, fmn(tt - k.ws0, k.ws1 - tt) * 2 * hl);
                        hi = 0.04f + 0.10f * smooth(-1, 1, -y / hw) + 0.16f * expf(-powf((x - (hl - (k.ws0 + 0.05f) * 2 * hl) + y * 0.5f) / 0.09f, 2));
                    } else s = 0.7f;
                } else if (tt < k.rf1) {                                // the roof, the side glass
                    if (ay < roof_hw) {
                        s = 0.95f - 0.14f * (ay / roof_hw) * (ay / roof_hw);
                        float hx = x - (hl - (k.ws1 + 0.07f) * 2 * hl), hy = y + 0.3f * hw;
                        hi = 0.16f * expf(-(hx * hx + hy * hy) / 0.12f);
                        if (k.rails && fabsf(ay - (roof_hw - 0.07f)) < 0.025f) { s = 0.25f; hi = 0.05f; }
                        if (k.ribs && fmodf(tt * 2 * hl, 0.45f) < 0.03f) s *= 0.9f;
                        if (ay > roof_hw - 0.02f) s *= 0.75f;
                    } else if (ay < roof_hw + 0.12f && !k.ribs) {
                        glass = true;
                        gdist = fmn(fmn(ay - roof_hw, roof_hw + 0.12f - ay), fmn(tt - k.ws1, k.rf1 - tt) * 2 * hl);
                        float pillar = fabsf(tt - (k.ws1 + k.rf1) / 2) * 2 * hl;
                        if (pillar < 0.04f) glass = false, s = 0.3f;
                        hi = 0.03f + 0.07f * smooth(-1, 1, -y / hw);
                    } else {
                        s = 0.70f;
                        if (fabsf(tt - (k.ws1 + k.rf1) / 2) * 2 * hl < 0.008f) s *= 0.6f;   // the door seam
                    }
                } else if (tt < k.rw1) {                                // the rear glass
                    float f = (tt - k.rf1) / fmx(k.rw1 - k.rf1, 0.01f);
                    float gw = (k.roofw + (0.80f - k.roofw) * f) * hw;
                    if (ay < gw) {
                        glass = true;
                        gdist = fmn(gw - ay, fmn(tt - k.rf1, k.rw1 - tt) * 2 * hl);
                        hi = 0.03f + 0.08f * smooth(-1, 1, -y / hw);
                    } else s = 0.7f;
                } else {                                                // the boot, or a pickup's bed
                    s = 0.82f + 0.06f * expf(-(y * y) / (0.09f * hw * hw));
                    if (k.bed && tt > 0.575f && tt < 0.972f && ay < hw - 0.11f) {
                        s = -1;
                        float rib = fmodf(ay, 0.17f);
                        c = rib < 0.03f ? C3{0.24f, 0.24f, 0.25f} : C3{0.16f, 0.16f, 0.17f};
                    }
                }
                if (s >= 0) {
                    if (glass) {
                        c = lift(GLASS, hi);
                        if (gdist < 0.035f) c = TRIM;
                    } else {
                        c = lift(mul(P, s * edge), hi * edge);
                    }
                }
                // the lights
                float fy0 = 0.42f * hw, fy1 = 0.92f * hw;
                if (x > hl - 0.15f && ay > fy0 && ay < fy1 && d < -0.025f) {
                    c = (x > hl - 0.13f && ay > fy0 + 0.02f && ay < fy1 - 0.02f && d < -0.04f) ? C3{0.93f, 0.95f, 0.97f} : C3{0.25f, 0.27f, 0.3f};
                }
                if (x < -hl + 0.11f && ay > 0.48f * hw && ay < 0.94f * hw && d < -0.02f) {
                    c = (x < -hl + 0.09f && d < -0.035f) ? C3{0.62f, 0.07f, 0.1f} : C3{0.3f, 0.03f, 0.05f};
                }
                if (model == M_COUPE && x < -hl + 0.06f && d < -0.02f) c = C3{0.55f, 0.05f, 0.08f};
                // a dark rim all round: where the body turns under
                if (d > -0.03f) c = mul(c, 0.55f);
            }
            t.c[idx] = pack(c);
            t.a[idx] = (uint8_t)(cover * 255 + 0.5f);
        }
}

}  // namespace cb
