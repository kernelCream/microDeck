// Drawing pieces both screens use: lamp blending, the chrome ball, its shadow. RGB565 (native order).
#pragma once
#include <stdint.h>
#include <math.h>

static inline uint16_t pb_mix(uint16_t a, uint16_t b, int k)   // k 0..32
{
    int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31;
    int br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)(((ar + (((br - ar) * k) >> 5)) << 11) | ((ag + (((bg - ag) * k) >> 5)) << 5) | (ab + (((bb - ab) * k) >> 5)));
}
static inline uint16_t pb_scale(uint16_t a, int k)   // k 0..32
{
    return (uint16_t)((((a >> 11) * k >> 5) << 11) | ((((a >> 5) & 63) * k >> 5) << 5) | ((a & 31) * k >> 5));
}
static inline uint16_t pb_rgb(int r, int g, int b)
{
    r = r < 0 ? 0 : r > 255 ? 255 : r;
    g = g < 0 ? 0 : g > 255 ? 255 : g;
    b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
}
static inline uint16_t pb_add(uint16_t a, int r, int g, int b)
{
    return pb_rgb(((a >> 11) << 3) + r, (((a >> 5) & 63) << 2) + g, ((a & 31) << 3) + b);
}

// The ball: polished steel reflecting a bright backbox above and the dark playfield below.
// dx, dy: the pixel's offset from the centre (pixels); r: radius (pixels). Returns coverage 0..32.
static inline int pb_ball_pixel(float dx, float dy, float r, uint16_t *out)
{
    float d2 = dx * dx + dy * dy;
    float d = sqrtf(d2);
    float cov = r - d + 0.5f;
    if (cov <= 0) return 0;
    if (cov > 1) cov = 1;
    float nx = dx / r, ny = dy / r, nn = nx * nx + ny * ny;
    float nz = nn < 1 ? sqrtf(1 - nn) : 0;
    // the view reflected: R = 2 n.z n - v
    float ry = 2 * nz * ny, rz = 2 * nz * nz - 1, rx = 2 * nz * nx;
    float cr, cg, cb;
    if (ry < -0.05f) {   // the lights above
        float t = -ry;
        cr = 150 + 105 * t; cg = 160 + 95 * t; cb = 200 + 55 * t;
    } else {             // the playfield below: deep violet, the horizon a sharp dark line
        float t = ry > 1 ? 1 : ry;
        cr = 125 - 55 * t; cg = 105 - 45 * t; cb = 170 - 60 * t;
        if (ry < 0.06f) { cr *= 0.55f; cg *= 0.55f; cb *= 0.6f; }
    }
    // a hot highlight up and left, a softer one opposite (a lamp)
    float s1 = -0.45f * rx - 0.62f * ry + 0.64f * rz;
    float s2 = 0.5f * rx + 0.3f * ry + 0.8f * rz;
    float h1 = s1 > 0.9f ? (s1 - 0.9f) * 10 : 0;
    float h2 = s2 > 0.96f ? (s2 - 0.96f) * 25 : 0;
    float rim = 1 - nz;
    cr = cr * (1 - rim * 0.45f) + h1 * 255 + h2 * 255 * 0.9f;
    cg = cg * (1 - rim * 0.45f) + h1 * 255 + h2 * 140;
    cb = cb * (1 - rim * 0.45f) + h1 * 255 + h2 * 230;
    *out = pb_rgb((int)cr, (int)cg, (int)cb);
    return (int)(cov * 32);
}

// the ball's soft shadow (cast down and to the right): darkening 0..32
static inline int pb_shadow(float dx, float dy, float r)
{
    float d = sqrtf(dx * dx + dy * dy) / (r * 1.1f);
    if (d >= 1) return 0;
    float k = 1 - d * d;
    return (int)(k * k * 15);
}
