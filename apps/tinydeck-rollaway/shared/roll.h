// Rollaway: a ball that rolls around the TinyDeck and from one screen onto the other.
//
// The two screens are one table, measured in millimetres as they really are: the top screen (CYD-S3,
// 2.8" ILI9341: 320 x 240 px, 57.6 x 43.2 mm, 0.18 mm a pixel) and, below it and a little to the left, the
// Cardputer's (1.14" ST7789: 240 x 135 px, 26.4 x 14.85 mm, 0.11 mm a pixel). The ball is the same size
// on both (so it's drawn larger, in pixels, on the Cardputer's denser screen). Between the screens it rolls
// on under the bezels, where they overlap side to side; everywhere else their edges are walls.
//
// The Cardputer moves the ball (its accelerometer tilts the table; keys and the CYD's touch push it) and
// draws its screen; the CYD draws its own from where the ball is (told 100 times a second, moved on
// between). Both draw with this file, so the table looks the same on each.
//
// Frame: A5 52 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload), 2 Mbaud.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

// ---------------------------------------------------------------- the screens (mm: x right, y down)
#define RW_TOP_WMM 57.6f
#define RW_TOP_HMM 43.2f
#define RW_TOP_W 320
#define RW_TOP_H 240
#define RW_BOT_WMM 26.4f
#define RW_BOT_HMM 14.85f
#define RW_BOT_W 240
#define RW_BOT_H 135
#define RW_DEF_GAP 20.0f   // the top screen's lower edge to the Cardputer screen's upper edge
#define RW_DEF_OFF 8.0f    // the Cardputer screen's centre this far left of the top screen's centre
#define RW_R 3.4f          // the ball's radius (a 6.8 mm marble)
#define RW_GRID 3.0f       // the table's dots, this far apart on both screens

// where the screens are, and the passage between them (where they overlap side to side)
struct RwGeo {
    float gap, off;
    float bx0, by0, bx1, by1;   // the Cardputer screen
    float cx0, cx1;             // the passage
};
static inline RwGeo rw_geo(float gap, float off)
{
    RwGeo g;
    g.gap = gap, g.off = off;
    g.bx0 = RW_TOP_WMM / 2 - off - RW_BOT_WMM / 2;
    g.bx1 = g.bx0 + RW_BOT_WMM;
    g.by0 = RW_TOP_HMM + gap;
    g.by1 = g.by0 + RW_BOT_HMM;
    g.cx0 = g.bx0 > 0 ? g.bx0 : 0;
    g.cx1 = g.bx1 < RW_TOP_WMM ? g.bx1 : RW_TOP_WMM;
    return g;
}
// a screen (0 top, 1 the Cardputer's): pixels a millimetre, and its top-left in mm
static inline float rw_ppm(int s) { return s ? RW_BOT_W / RW_BOT_WMM : RW_TOP_W / RW_TOP_WMM; }
static inline void rw_origin(int s, const RwGeo &g, float *ox, float *oy)
{
    *ox = s ? g.bx0 : 0;
    *oy = s ? g.by0 : 0;
}

// The table's outline, a polygon (clockwise, mm): the top screen, the passage, the Cardputer screen.
// The ball's centre stays RW_R inside it (Cardputer's physics).
static inline int rw_outline(const RwGeo &g, float *xy)
{
    const float W = RW_TOP_WMM, H = RW_TOP_HMM;
    float p[] = {0, 0, W, 0, W, H, g.cx1, H, g.cx1, g.by0, g.bx1, g.by0, g.bx1, g.by1, g.bx0, g.by1, g.bx0, g.by0, g.cx0, g.by0, g.cx0, H, 0, H};
    int n = 0;
    for (int i = 0; i < 12; i++) {   // (points that coincide are left out)
        float x = p[2 * i], y = p[2 * i + 1];
        if (n && fabsf(xy[2 * n - 2] - x) < 1e-4f && fabsf(xy[2 * n - 1] - y) < 1e-4f) continue;
        xy[2 * n] = x, xy[2 * n + 1] = y, n++;
    }
    if (n > 1 && fabsf(xy[0] - xy[2 * n - 2]) < 1e-4f && fabsf(xy[1] - xy[2 * n - 1]) < 1e-4f) n--;
    return n;
}

// ---------------------------------------------------------------- the link
#define RW_BAUD 2000000
enum {
    RW_BALL = 0x01,    // RwBallMsg
    RW_TABLE = 0x02,   // RwTableMsg
    RW_REQ = 0x40,     // CYD -> Cardputer: I'm here, send everything
    RW_TOUCH = 0x41,   // CYD -> Cardputer: u8 state (1 down, 2 move, 0 up), s16 x, s16 y (top screen pixels)
    RW_FPS = 0x42,     // CYD -> Cardputer: u8 frames a second
};
struct __attribute__((packed)) RwBallMsg {
    float x, y, vx, vy;    // mm, mm/s
    float q[4];            // its turn (w, x, y, z): body to table
    uint8_t look;          // RwLook
    uint8_t flags;         // RWB_*
    uint16_t pad;
};
enum { RWB_HELD = 1 };     // a finger holds it
struct __attribute__((packed)) RwTableMsg {
    float gap, off;
    uint8_t calib;         // 1: the fitting pattern (adjusting the gap and offset)
    uint8_t pad[3];
};
enum RwLook { LOOK_CANDY, LOOK_OCEAN, LOOK_CHROME, LOOK_STAR, LOOK_COUNT };
static const char *const RW_LOOK_NAMES[LOOK_COUNT] = {"Candy", "Ocean", "Chrome", "Star"};

static inline uint16_t rw_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}
struct rw_parser_t { uint8_t buf[3 + 64 + 2]; int state, pos, need; };
static inline int rw_feed(rw_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x52 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= 64 ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != rw_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0], *payload = p->buf + 3, *len = p->need;
            return 1;
    }
}
static inline int rw_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5, out[1] = 0x52, out[2] = type, out[3] = (uint8_t)n, out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = rw_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c, out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}

// ---------------------------------------------------------------- turning (quaternions)
static inline void rw_qnorm(float *q)
{
    float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (n < 1e-6f) { q[0] = 1, q[1] = q[2] = q[3] = 0; return; }
    for (int i = 0; i < 4; i++) q[i] /= n;
}
// turned on by the angular velocity w (rad/s, table axes) for dt
static inline void rw_qturn(float *q, float wx, float wy, float wz, float dt)
{
    float h = 0.5f * dt;
    float a = -wx * q[1] - wy * q[2] - wz * q[3], b = wx * q[0] + wy * q[3] - wz * q[2];
    float c = -wx * q[3] + wy * q[0] + wz * q[1], d = wx * q[2] - wy * q[1] + wz * q[0];
    q[0] += h * a, q[1] += h * b, q[2] += h * c, q[3] += h * d;
    rw_qnorm(q);
}
// rolling without slipping on the table (z into the screen, the table below the ball): w = (vy, -vx, 0) / R
static inline void rw_roll(float *q, float vx, float vy, float dt) { rw_qturn(q, vy / RW_R, -vx / RW_R, 0, dt); }
// the matrix taking table directions into the ball's own (the inverse turn), rows
static inline void rw_qmat_inv(const float *q, float *m)
{
    float w = q[0], x = q[1], y = q[2], z = q[3];
    // R (body -> table), then transposed
    float r00 = 1 - 2 * (y * y + z * z), r01 = 2 * (x * y - w * z), r02 = 2 * (x * z + w * y);
    float r10 = 2 * (x * y + w * z), r11 = 1 - 2 * (x * x + z * z), r12 = 2 * (y * z - w * x);
    float r20 = 2 * (x * z - w * y), r21 = 2 * (y * z + w * x), r22 = 1 - 2 * (x * x + y * y);
    m[0] = r00, m[1] = r10, m[2] = r20, m[3] = r01, m[4] = r11, m[5] = r21, m[6] = r02, m[7] = r12, m[8] = r22;
}

// ---------------------------------------------------------------- drawing
static inline uint16_t rw_565(float r, float g, float b)
{
    int R = (int)(r * 31.0f + 0.5f), G = (int)(g * 63.0f + 0.5f), B = (int)(b * 31.0f + 0.5f);
    R = R < 0 ? 0 : R > 31 ? 31 : R, G = G < 0 ? 0 : G > 63 ? 63 : G, B = B < 0 ? 0 : B > 31 ? 31 : B;
    return (uint16_t)(R << 11 | G << 5 | B);
}
// with a 4x4 ordered dither: 16-bit colour shows the table's slow shading as rings without it
static inline uint16_t rw_565d(float r, float g, float b, int x, int y)
{
    static const uint8_t B[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    float d = (B[(y & 3) * 4 + (x & 3)] + 0.5f) / 16.0f - 0.5f;
    int R = (int)floorf(r * 31.0f + 0.5f + d), G = (int)floorf(g * 63.0f + 0.5f + d), Bl = (int)floorf(b * 31.0f + 0.5f + d);
    R = R < 0 ? 0 : R > 31 ? 31 : R, G = G < 0 ? 0 : G > 63 ? 63 : G, Bl = Bl < 0 ? 0 : Bl > 31 ? 31 : Bl;
    return (uint16_t)(R << 11 | G << 5 | Bl);
}
static inline void rw_unpack(uint16_t c, float *r, float *g, float *b) { *r = (c >> 11) / 31.0f, *g = ((c >> 5) & 63) / 63.0f, *b = (c & 31) / 31.0f; }
static inline float rw_clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static inline float rw_mix(float a, float b, float t) { return a + (b - a) * t; }

// The table under the ball at (mm): a deep slate lit from up and to the left, a fine grid of dots the same
// on both screens (so they read as one table), a soft light where the ball can pass between the screens,
// and when fitting the screens, lines that run straight through both only once the gap and offset are right.
struct RwPix { float r, g, b; };
static inline RwPix rw_table(float x, float y, float ppm, const RwGeo &g, bool calib)
{
    // the light: a broad pool, the same place for both screens
    float dx = x - 18, dy = y - 8;
    float l = 1.0f - rw_clamp01(sqrtf(dx * dx + dy * dy) / 90.0f);
    l = l * l;
    RwPix p = {0.035f + 0.055f * l, 0.043f + 0.067f * l, 0.060f + 0.092f * l};
    // dots: a soft disc every RW_GRID mm
    float gx = x - RW_GRID * floorf(x / RW_GRID + 0.5f), gy = y - RW_GRID * floorf(y / RW_GRID + 0.5f);
    float dd = sqrtf(gx * gx + gy * gy) * ppm;   // in pixels, for a sharp edge on both screens
    float rad = 0.20f * ppm;
    float a = rw_clamp01(rad + 0.6f - dd) * 0.55f;
    p.r += a * 0.10f, p.g += a * 0.12f, p.b += a * 0.15f;
    // the passage: a soft glow at the edges where the ball goes across
    if (x > g.cx0 && x < g.cx1) {
        float e = -1;
        if (y < RW_TOP_HMM && y > RW_TOP_HMM - 2.2f) e = (y - (RW_TOP_HMM - 2.2f)) / 2.2f;
        else if (y > g.by0 && y < g.by0 + 2.2f) e = 1 - (y - g.by0) / 2.2f;
        if (e > 0) {
            float side = rw_clamp01((x - g.cx0) / 2.5f) * rw_clamp01((g.cx1 - x) / 2.5f);
            float k = e * e * side * 0.22f;
            p.r += k * 0.35f, p.g += k * 0.75f, p.b += k * 1.0f;
        }
    }
    if (calib) {   // the fitting pattern: verticals every 5 mm and 45 degree diagonals
        float w = 0.55f / ppm + 0.12f;
        float v = fabsf(x - 5 * floorf(x / 5 + 0.5f));
        float d1 = (x + y) / 1.41421f, d2 = (x - y) / 1.41421f;
        float a1 = fabsf(d1 - 7.0711f * floorf(d1 / 7.0711f + 0.5f)), a2 = fabsf(d2 - 7.0711f * floorf(d2 / 7.0711f + 0.5f));
        float m = fminf(v, fminf(a1, a2));
        float k = rw_clamp01((w - m) * ppm) * 0.7f;
        p.r = rw_mix(p.r, 0.25f, k), p.g = rw_mix(p.g, 0.85f, k), p.b = rw_mix(p.b, 1.0f, k);
        // the passage's middle, in amber and a little bolder: it runs straight down both screens when fitted
        float cm = fabsf(x - (g.cx0 + g.cx1) / 2);
        float kc = rw_clamp01((w * 1.6f - cm) * ppm);
        p.r = rw_mix(p.r, 1.0f, kc), p.g = rw_mix(p.g, 0.72f, kc), p.b = rw_mix(p.b, 0.22f, kc);
    }
    return p;
}

// the ball's own colour at a point of it (n: the surface direction in the ball's own axes)
static inline void rw_albedo(int look, float bx, float by, float bz, float *r, float *g, float *b)
{
    switch (look) {
        case LOOK_OCEAN: {   // a glass marble: a deep blue with a turquoise ribbon wound through it
            float s = sinf(3.0f * atan2f(by, bx) + 4.5f * bz);
            float t = rw_clamp01(s * 1.6f - 0.2f);
            *r = rw_mix(0.02f, 0.10f, t), *g = rw_mix(0.16f, 0.80f, t), *b = rw_mix(0.52f, 0.76f, t);
            break;
        }
        case LOOK_STAR: {   // white with twelve soft violet spots (an icosahedron's corners)
            static const float V[12][3] = {{0, .5257f, .8507f}, {0, -.5257f, .8507f}, {0, .5257f, -.8507f}, {0, -.5257f, -.8507f},
                                           {.5257f, .8507f, 0}, {-.5257f, .8507f, 0}, {.5257f, -.8507f, 0}, {-.5257f, -.8507f, 0},
                                           {.8507f, 0, .5257f}, {-.8507f, 0, .5257f}, {.8507f, 0, -.5257f}, {-.8507f, 0, -.5257f}};
            float best = -1;
            for (auto &v : V) { float d = v[0] * bx + v[1] * by + v[2] * bz; if (d > best) best = d; }
            float t = rw_clamp01((best - 0.90f) * 40.0f);
            *r = rw_mix(0.94f, 0.42f, t), *g = rw_mix(0.94f, 0.26f, t), *b = rw_mix(0.96f, 0.95f, t);
            break;
        }
        case LOOK_CHROME: *r = *g = *b = 0; break;   // (it only reflects)
        default: {   // candy: coral, with a cream band round its middle and a cream spot at each pole
            float a = fabsf(bz);
            float band = rw_clamp01((0.30f - a) * 30.0f), pole = rw_clamp01((a - 0.90f) * 40.0f);
            float t = band > pole ? band : pole;
            *r = rw_mix(1.00f, 0.98f, t), *g = rw_mix(0.33f, 0.94f, t), *b = rw_mix(0.20f, 0.86f, t);
            break;
        }
    }
}

// What a screen shows of the ball: where (this screen's pixels), how big, its turn
struct RwView {
    bool show;
    float x, y, r;     // pixels
    float m[9];        // table -> ball (rw_qmat_inv)
    int look;
};
// the pixels the ball and its shadow can touch (x0, y0, x1, y1), on a screen of w x h
static inline void rw_bounds(const RwView &v, int w, int h, int *x0, int *y0, int *x1, int *y1)
{
    // the shadow reaches furthest: sqrt(3) radii from its centre, which is 0.3 / 0.4 radii down and right
    int a = (int)floorf(v.x - v.r * 1.45f - 2), b = (int)floorf(v.y - v.r * 1.35f - 2), c = (int)ceilf(v.x + v.r * 2.05f + 2), d = (int)ceilf(v.y + v.r * 2.15f + 2);
    *x0 = a < 0 ? 0 : a, *y0 = b < 0 ? 0 : b, *x1 = c > w ? w : c, *y1 = d > h ? h : d;
}

// Rows [y0, y1) x [x0, x1) of screen s into out (stride: the row length), RGB565 (byte-swapped for the
// panel when swap). bg: the screen's background already drawn (panel order, the same as out when swap),
// or null to work it out here. Fast where it can be: pixels the ball's shadow doesn't reach are the
// background as it is; in the shadow they're darkened in whole numbers; only the ball itself is lit.
static inline void rw_bg_pixel(int s, const RwGeo &g, bool calib, float ox, float oy, float ppm, const uint16_t *bg, int bgw, int x, int y, RwPix *p)
{
    if (bg) {
        uint16_t c = bg[y * bgw + x];
        c = (uint16_t)(c << 8 | c >> 8);
        rw_unpack(c, &p->r, &p->g, &p->b);
    } else *p = rw_table(ox + (x + 0.5f) / ppm, oy + (y + 0.5f) / ppm, ppm, g, calib);
    (void)s;
}
static inline void rw_draw(uint16_t *out, int stride, int x0, int y0, int x1, int y1, int s, const RwGeo &g, bool calib,
                           const RwView &v, const uint16_t *bg, int bgw, bool swap)
{
    float ppm = rw_ppm(s), ox, oy;
    rw_origin(s, g, &ox, &oy);
    // the light: up and to the left, a little toward us
    const float LX = -0.42f, LY = -0.56f, LZ = -0.71f;
    float hx = LX, hy = LY, hz = LZ - 1;   // halfway between the light and us (0, 0, -1)
    float hn = sqrtf(hx * hx + hy * hy + hz * hz);
    hx /= hn, hy /= hn, hz /= hn;
    const float R = v.r > 0.5f ? v.r : 0.5f, iR = 1 / R, sx = v.x + R * 0.30f, sy = v.y + R * 0.40f;   // the shadow falls down and to the right
    const float SR = R * 1.7321f;   // the shadow's reach (sqrt 3 radii)
    const bool direct = bg && swap;   // the background can go straight across
    for (int y = y0; y < y1; y++) {
        uint16_t *o = out + (y - y0) * stride;
        float py = y + 0.5f;
        // where the shadow and the ball cross this row: everything else is just the background
        int a = x1, b = x0;
        if (v.show) {
            float ry = py - sy;
            if (fabsf(ry) < SR) { float hw = sqrtf(SR * SR - ry * ry); a = (int)floorf(sx - hw), b = (int)ceilf(sx + hw); }
            float by = py - v.y;
            if (fabsf(by) < R + 1.5f) {
                float hw = sqrtf((R + 1.5f) * (R + 1.5f) - by * by);
                int c = (int)floorf(v.x - hw), d = (int)ceilf(v.x + hw);
                a = c < a ? c : a, b = d > b ? d : b;
            }
            a = a < x0 ? x0 : a, b = b > x1 ? x1 : b;
        }
        for (int x = x0; x < x1; x++) {
            if (x == a && a < b) {   // ---- the shadow and the ball
                for (; x < b; x++) {
                    float px = x + 0.5f;
                    float dx = (px - v.x) * iR, dy = (py - v.y) * iR, d2 = dx * dx + dy * dy;
                    float edge = (1.0f - sqrtf(d2)) * R;   // pixels inside the rim
                    // the shadow: soft, and darker right under the ball
                    float qx = (px - sx) * iR, qy = (py - sy) * iR, q2 = qx * qx + qy * qy, sh = 0;
                    if (q2 < 3.0f && edge < 1.0f) {
                        float t = 1 - q2 * (1 / 3.0f);
                        sh = t * t * 0.62f;
                        float cx = dx - 0.10f, cy = dy - 0.12f, c2 = cx * cx + cy * cy;
                        if (c2 < 1.2f) { float u = 1 - c2 * (1 / 1.2f); sh += u * u * u * 0.30f; }
                        sh = sh > 0.85f ? 0.85f : sh;
                    }
                    if (edge <= -1.0f) {   // the shadow only: darkened in whole numbers
                        uint16_t c;
                        if (direct) c = bg[y * bgw + x], c = (uint16_t)(c << 8 | c >> 8);
                        else { RwPix p; rw_bg_pixel(s, g, calib, ox, oy, ppm, bg, bgw, x, y, &p); c = rw_565d(p.r, p.g, p.b, x, y); }
                        if (sh > 0.004f) {
                            int k = (int)((1 - sh) * 256);
                            int r5 = ((c >> 11) * k + 128) >> 8, g6 = (((c >> 5) & 63) * k + 128) >> 8, b5 = ((c & 31) * k + 128) >> 8;
                            c = (uint16_t)(r5 << 11 | g6 << 5 | b5);
                        }
                        o[x - x0] = swap ? (uint16_t)(c << 8 | c >> 8) : c;
                        continue;
                    }
                    float cov = rw_clamp01(edge + 0.5f);
                    RwPix p = {0, 0, 0};
                    if (cov < 1) {   // the rim: the table shows through a little
                        rw_bg_pixel(s, g, calib, ox, oy, ppm, bg, bgw, x, y, &p);
                        p.r *= 1 - sh, p.g *= 1 - sh, p.b *= 1 - sh;
                    }
                    float dc = d2 < 1 ? d2 : 0.9999f;
                    float nx = dx, ny = dy, nz = -sqrtf(1 - dc);   // the surface, facing us
                    if (d2 >= 1) { float k = 1 / sqrtf(d2); nx *= k, ny *= k, nz = 0; }
                    const float *m = v.m;
                    float bx = m[0] * nx + m[1] * ny + m[2] * nz, by2 = m[3] * nx + m[4] * ny + m[5] * nz, bz = m[6] * nx + m[7] * ny + m[8] * nz;
                    float ar, ag, ab;
                    rw_albedo(v.look, bx, by2, bz, &ar, &ag, &ab);
                    float diff = nx * LX + ny * LY + nz * LZ;
                    diff = diff < 0 ? 0 : diff;
                    float nh = nx * hx + ny * hy + nz * hz;
                    nh = nh < 0 ? 0 : nh;
                    float rim = 1 + nz;   // 0 facing us, 1 at the edge
                    rim = rim * rim * rim;
                    float cr, cg, cb;
                    if (v.look == LOOK_CHROME) {
                        // a mirror: the room above (bright, cool), the table below it (dark)
                        float ry = -2 * nz * ny;   // the view (0, 0, 1) reflected: its up/down part (y down)
                        float up = rw_clamp01(-ry * 0.55f + 0.45f);
                        up = up * up * (3 - 2 * up);
                        cr = rw_mix(0.14f, 0.88f, up), cg = rw_mix(0.17f, 0.91f, up), cb = rw_mix(0.23f, 0.97f, up);
                        float band = rw_clamp01(1 - fabsf(ry + 0.15f) * 6);   // the horizon's bright line
                        cr += band * 0.25f, cg += band * 0.25f, cb += band * 0.28f;
                        float s2 = nh * nh, s4 = s2 * s2, s8 = s4 * s4, s16 = s8 * s8;
                        cr += s16 * 1.2f, cg += s16 * 1.2f, cb += s16 * 1.2f;
                    } else {
                        float lit = 0.26f + 0.80f * diff;
                        cr = ar * lit, cg = ag * lit, cb = ab * lit;
                        // a clear-coat: a sharp highlight and a sky glint along the rim
                        float s2 = nh * nh, s4 = s2 * s2, s8 = s4 * s4, s16 = s8 * s8, s32 = s16 * s16, s64 = s32 * s32;
                        float spec = s64 * 1.1f + s8 * 0.10f;
                        cr += spec + rim * 0.154f, cg += spec + rim * 0.176f, cb += spec + rim * 0.22f;
                    }
                    p.r = rw_mix(p.r, cr, cov), p.g = rw_mix(p.g, cg, cov), p.b = rw_mix(p.b, cb, cov);
                    uint16_t c = rw_565d(p.r, p.g, p.b, x, y);
                    o[x - x0] = swap ? (uint16_t)(c << 8 | c >> 8) : c;
                }
                x--;
                continue;
            }
            // ---- the background, as it is
            if (direct) o[x - x0] = bg[y * bgw + x];
            else {
                RwPix p;
                rw_bg_pixel(s, g, calib, ox, oy, ppm, bg, bgw, x, y, &p);
                uint16_t c = rw_565d(p.r, p.g, p.b, x, y);
                o[x - x0] = swap ? (uint16_t)(c << 8 | c >> 8) : c;
            }
        }
    }
}
// what a screen sees of a ball at (mm) with turn q
static inline RwView rw_view(int s, const RwGeo &g, float xmm, float ymm, const float *q, int look)
{
    RwView v;
    float ppm = rw_ppm(s), ox, oy;
    rw_origin(s, g, &ox, &oy);
    float w = s ? RW_BOT_WMM : RW_TOP_WMM, h = s ? RW_BOT_HMM : RW_TOP_HMM;
    v.x = (xmm - ox) * ppm, v.y = (ymm - oy) * ppm, v.r = RW_R * ppm, v.look = look;
    float lx = xmm - ox, ly = ymm - oy, e = RW_R * 1.8f;
    v.show = lx > -e && lx < w + e && ly > -e && ly < h + e;
    rw_qmat_inv(q, v.m);
    return v;
}
