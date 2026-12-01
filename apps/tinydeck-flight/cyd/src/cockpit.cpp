// The Cessna 172 cockpit seen from the left seat. A static mask (4 bits a pixel, built once at
// start-up: glareshield, panel, door posts, side windows with the wing strut and the underside of
// the wing, headliner, compass housing), then the live parts drawn over it every frame: the six
// instruments, the radios, engine gauges, the yoke (turns and moves with your inputs), throttle,
// flap lever and the wet compass. Looking sideways shows the door window instead.
#include "cockpit.h"
#include "render.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

inline uint16_t pack(int r, int g, int b) { return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)); }

uint8_t *s_mask;   // RW x RH, two pixels a byte (only while building)
struct Run { uint16_t x0, x1; uint16_t c; };
Run *s_runs;
uint8_t s_hide[(RW / 4) * (RH / 4) / 8];   // a bit per 4x4 block the cockpit covers
uint16_t s_row0[RH + 1];
uint8_t s_ceil[RW], s_floor[RW];   // per column: covered above s_ceil and from s_floor down   // the runs of row y are s_runs[s_row0[y] .. s_row0[y+1])
const uint16_t PAL[16] = {
    0, pack(62, 64, 68), pack(50, 52, 56), pack(28, 29, 32), pack(84, 86, 90), pack(112, 106, 98), pack(72, 68, 62),
    pack(184, 176, 160), pack(152, 144, 130), pack(94, 90, 82), pack(210, 212, 216), pack(196, 198, 202), pack(14, 14, 16),
    pack(22, 24, 26), pack(18, 18, 20), pack(124, 118, 108),
};

inline void mset(int x, int y, int v)
{
    if (x < 0 || x >= RW || y < 0 || y >= RH) return;
    uint8_t &b = s_mask[(y * RW + x) >> 1];
    if (x & 1) b = (uint8_t)((b & 0x0F) | (v << 4));
    else b = (uint8_t)((b & 0xF0) | v);
}
inline int mget(int x, int y)
{
    uint8_t b = s_mask[(y * RW + x) >> 1];
    return (x & 1) ? b >> 4 : b & 15;
}

void mpoly(const float *xs, const float *ys, int n, int v)
{
    for (int y = 0; y < RH; y++) {
        float yc = y + 0.5f, xl = 1e9f, xr = -1e9f;
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            float a = ys[i], b = ys[j];
            if ((yc < a && yc < b) || (yc >= a && yc >= b)) continue;
            float xx = xs[i] + (yc - a) * (xs[j] - xs[i]) / (b - a);
            if (xx < xl) xl = xx;
            if (xx > xr) xr = xx;
        }
        for (int x = (int)ceilf(xl - 0.5f); x <= (int)floorf(xr - 0.5f); x++) mset(x, y, v);
    }
}
void mcircle(float cx, float cy, float r, int v)
{
    for (int y = (int)(cy - r); y <= (int)(cy + r) + 1; y++)
        for (int x = (int)(cx - r); x <= (int)(cx + r) + 1; x++)
            if ((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy) <= r * r) mset(x, y, v);
}
void mline(float x0, float y0, float x1, float y1, float w, int v)
{
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    float nx = -dy / l * w / 2, ny = dx / l * w / 2;
    float xs[4] = {x0 + nx, x1 + nx, x1 - nx, x0 - nx}, ys[4] = {y0 + ny, y1 + ny, y1 - ny, y0 - ny};
    mpoly(xs, ys, 4, v);
}

inline float glare_y(int x) { float t = (x - 160) / 160.0f; return 156 + 5 * t * t; }
inline float head_y(int x) { float t = (x - 160) / 160.0f; return 14 + 13 * t * t; }

void static_parts(const Band &b);   // gauge faces, ticks, labels: baked into the runs

// the six instruments and other panel positions
const float GX[3] = {58, 96, 134}, GY[2] = {185, 219}, GR = 15.5f;

}  // namespace

void cockpit_init()
{
    if (s_runs) return;
    s_mask = (uint8_t *)calloc(RW * RH / 2, 1);
    if (!s_mask) return;
    for (int side = 0; side < 2; side++) {   // side windows: the wing's underside, the strut, the door frame
        auto X = [side](float x) { return side ? RW - 1 - x : x; };
        for (int y = 0; y < 160; y++)
            for (int xx = 0; xx < 40; xx++) {
                int x = (int)X((float)xx);
                if (y < 34 + xx * 0.45f) mset(x, y, 10);
            }
        { float xs[4] = {X(0), X(40), X(40), X(0)}, ys[4] = {34, 52, 54, 36}; mpoly(xs, ys, 4, 6); }   // the wing's trailing edge
        mline(X(-2), 140, X(24), 42, 5, 11);   // the strut
        mline(X(-2), 140, X(24), 42, 1.2f, 8);
        { float xs[4] = {X(0), X(4), X(4), X(0)}, ys[4] = {30, 30, 160, 160}; mpoly(xs, ys, 4, 6); }   // window frame
        // the door below the window
        for (int y = 158; y < RH; y++)
            for (int xx = 0; xx < 22; xx++) mset((int)X((float)xx), y, 9);
        { float xs[4] = {X(2), X(20), X(20), X(2)}, ys[4] = {188, 188, 196, 196}; mpoly(xs, ys, 4, 6); }   // armrest
        // door post (A-pillar) and its dark edge
        { float xs[4] = {X(20), X(36), X(64), X(50)}, ys[4] = {160, 160, 18, 14}; mpoly(xs, ys, 4, 5); }
        mline(X(36), 160, X(64), 18, 1.5f, 6);
    }
    for (int x = 0; x < RW; x++) {   // headliner
        int hy = (int)head_y(x);
        for (int y = 0; y < hy; y++) mset(x, y, y > hy - 3 ? 8 : 7);
    }
    { float xs[4] = {138, 182, 178, 142}, ys[4] = {0, 0, 16, 16}; mpoly(xs, ys, 4, 15); }   // overhead console
    { float xs[4] = {134, 186, 186, 134}, ys[4] = {12, 12, 33, 33}; mpoly(xs, ys, 4, 14); }   // compass housing
    for (int x = 18; x < RW - 18; x++) {   // glareshield and panel
        int gy = (int)glare_y(x);
        for (int y = gy; y < RH; y++) {
            int v = y < gy + 1 ? 4 : y < gy + 9 ? 3 : y > 233 ? 2 : 1;
            mset(x, y, v);
        }
    }
    for (int r = 0; r < 2; r++)
        for (int c = 0; c < 3; c++) mcircle(GX[c], GY[r], GR + 1.5f, 12);
    { float xs[4] = {172, 236, 236, 172}, ys[4] = {168, 168, 236, 236}; mpoly(xs, ys, 4, 13); }   // radio stack
    mcircle(264, 184, 13, 12);
    mcircle(291, 184, 11, 12);
    { float xs[4] = {250, 304, 304, 250}, ys[4] = {204, 204, 230, 230}; mpoly(xs, ys, 4, 13); }   // engine strip
    // turn the mask into runs of one colour: drawing is then a few fills a row
    // (the instruments' faces, scales and labels never move, so they are baked in too)
    const uint16_t NONE = 0x0001;   // transparent: a colour nothing uses
    uint16_t *rowbuf = (uint16_t *)malloc(RW * 2);
    if (!rowbuf) return;
    int n = 0;
    for (int pass = 0; pass < 2; pass++) {
        n = 0;
        for (int y = 0; y < RH; y++) {
            if (pass) s_row0[y] = (uint16_t)n;
            for (int x = 0; x < RW; x++) { int v = mget(x, y); rowbuf[x] = v ? PAL[v] : NONE; }
            Band rb = {rowbuf, y, 1, 0, RW, RW};
            static_parts(rb);
            int x = 0;
            while (x < RW) {
                uint16_t c = rowbuf[x];
                int e = x + 1;
                while (e < RW && rowbuf[e] == c) e++;
                if (c != NONE) { if (pass) s_runs[n] = {(uint16_t)x, (uint16_t)e, c}; n++; }
                x = e;
            }
        }
        if (!pass) { s_runs = (Run *)malloc(sizeof(Run) * (n + 1)); if (!s_runs) { free(rowbuf); return; } }
    }
    free(rowbuf);
    s_row0[RH] = (uint16_t)n;
    for (int x = 0; x < RW; x++) {
        int y = 0;
        while (y < RH && mget(x, y)) y++;
        s_ceil[x] = (uint8_t)(y > 239 ? 239 : y);
        y = RH;
        while (y > 0 && mget(x, y - 1)) y--;
        s_floor[x] = (uint8_t)(y > 239 ? 239 : y);
    }
    for (int by = 0; by < RH / 4; by++)
        for (int bx = 0; bx < RW / 4; bx++) {
            bool all = true;
            for (int y = by * 4; y < by * 4 + 4 && all; y++)
                for (int x = bx * 4; x < bx * 4 + 4; x++)
                    if (!mget(x, y)) { all = false; break; }
            int k = by * (RW / 4) + bx;
            if (all) s_hide[k >> 3] |= (uint8_t)(1 << (k & 7));
        }
    free(s_mask);
    s_mask = nullptr;
}

namespace {

inline float sxa(float a) { return sinf(a * 0.0174533f); }
inline float cya(float a) { return -cosf(a * 0.0174533f); }

void needle(const Band &b, float cx, float cy, float len, float a, uint16_t c)
{
    d2_line(b, cx - sxa(a) * 3, cy - cya(a) * 3, cx + sxa(a) * len, cy + cya(a) * len, 1.6f, c);
}

void dial_ticks(const Band &b, float cx, float cy, float r, int n, float a0, float a1, uint16_t c)
{
    for (int i = 0; i <= n; i++) {
        float a = a0 + (a1 - a0) * i / n;
        d2_line(b, cx + sxa(a) * (r - 3), cy + cya(a) * (r - 3), cx + sxa(a) * r, cy + cya(a) * r, 1, c);
    }
}

const uint16_t FACE = pack(20, 20, 22), TICKC = pack(220, 220, 220), NEEDLEC = pack(250, 250, 250), GREEN = pack(40, 190, 70),
               AMBERC = pack(255, 170, 40), SKYC = pack(60, 140, 230), EARTHC = pack(150, 96, 50), ORANGEC = pack(255, 130, 20);

void gauges(const Band &b, const fl_state_t &s)
{
    if (b.y0 > 236 || b.y0 + b.h < 168) return;
    // airspeed
    float cx = GX[0], cy = GY[0];
    auto asa = [](float v) { return -150 + (fmaxf(30, fminf(170, v)) - 30) / 140 * 300; };
    needle(b, cx, cy, GR - 3, asa(s.ias_kt), NEEDLEC);
    // attitude
    cx = GX[1];
    {
        float sr = sinf(s.roll_deg * 0.0174533f), cr = cosf(s.roll_deg * 0.0174533f), off = s.pitch_deg * 0.7f;
        int ya = (int)(cy - GR) < b.y0 ? b.y0 : (int)(cy - GR), yb = (int)(cy + GR) > b.y0 + b.h - 1 ? b.y0 + b.h - 1 : (int)(cy + GR);
        for (int y = ya; y <= yb; y++) {
            float dy = y + 0.5f - cy;
            float span = GR * GR - dy * dy;
            if (span <= 0) continue;
            int sp = (int)sqrtf(span);
            uint16_t *row = b.buf + (y - b.y0) * b.stride;
            for (int x = (int)cx - sp; x <= (int)cx + sp; x++) {
                if (x < b.x0 || x >= b.x1) continue;
                float dx = x + 0.5f - cx, v = dx * sr + dy * cr - off;
                row[x] = fabsf(v) < 0.6f ? 0xFFFF : v < 0 ? SKYC : EARTHC;
            }
        }
        d2_line(b, cx - 9, cy, cx - 3, cy, 1.5f, ORANGEC);
        d2_line(b, cx + 3, cy, cx + 9, cy, 1.5f, ORANGEC);
        d2_circle(b, cx, cy, 1.2f, ORANGEC);
    }
    // altimeter
    cx = GX[2];
    float alt = s.alt_ft < 0 ? 0 : s.alt_ft;
    needle(b, cx, cy, GR - 7, fmodf(alt, 10000) / 10000 * 360, NEEDLEC);
    needle(b, cx, cy, GR - 3, fmodf(alt, 1000) / 1000 * 360, NEEDLEC);
    // turn coordinator (rate from the bank, as the needle would read in a coordinated turn)
    cx = GX[0]; cy = GY[1];
    float tr = fmaxf(-30, fminf(30, s.roll_deg * 0.55f));
    d2_line(b, cx - cosf(tr * 0.0174533f) * 11, cy - sinf(tr * 0.0174533f) * 11, cx + cosf(tr * 0.0174533f) * 11, cy + sinf(tr * 0.0174533f) * 11, 1.8f, NEEDLEC);
    d2_circle(b, cx, cy, 2, NEEDLEC);
    // heading
    cx = GX[1];
    for (int h = 0; h < 360; h += 30) {
        float a = h - s.hdg_deg;
        d2_line(b, cx + sxa(a) * (GR - 4), cy + cya(a) * (GR - 4), cx + sxa(a) * GR, cy + cya(a) * GR, h % 90 ? 1 : 1.8f, h ? TICKC : AMBERC);
    }
    {
        static const char *const L[4] = {"N", "E", "S", "W"};
        for (int k = 0; k < 4; k++) {
            float a = k * 90 - s.hdg_deg;
            d2_text(b, (int)(cx + sxa(a) * 9) - 2, (int)(cy + cya(a) * 9) - 3, L[k], k ? TICKC : AMBERC);
        }
    }
    // vertical speed
    cx = GX[2];
    needle(b, cx, cy, GR - 3, -90 + fmaxf(-2000, fminf(2000, s.vs_fpm)) / 2000 * 170, NEEDLEC);
}

void radios(const Band &b, const fl_state_t &s)
{
    if (b.y0 > 236 || b.y0 + b.h < 168) return;
    char t[16];
    snprintf(t, sizeof t, "%4.0f", s.rpm);
    d2_text(b, 202, 224, t, pack(120, 200, 255));
    needle(b, 264, 184, 9, -135 + fmaxf(0, fminf(3500, s.rpm)) / 3500 * 270, NEEDLEC);
    needle(b, 291, 184, 7, s.rpm > 300 ? 20 : -120, NEEDLEC);
}

// everything on the panel that never moves; drawn once, into the runs
void static_parts(const Band &b)
{
    if (b.y0 > 236 || b.y0 + b.h < 166) return;
    float cx = GX[0], cy = GY[0];
    d2_circle(b, cx, cy, GR, FACE);   // airspeed
    d2_ring(b, cx, cy, GR - 4, GR - 2, GREEN);
    dial_ticks(b, cx, cy, GR, 12, -150, 150, TICKC);
    cx = GX[2];                       // altimeter
    d2_circle(b, cx, cy, GR, FACE);
    dial_ticks(b, cx, cy, GR, 10, 0, 360, TICKC);
    cx = GX[0]; cy = GY[1];           // turn coordinator
    d2_circle(b, cx, cy, GR, FACE);
    d2_rect(b, (int)cx - 8, (int)cy + 8, 16, 4, pack(60, 60, 64));
    d2_circle(b, cx, cy + 10, 1.8f, pack(0, 0, 0));
    cx = GX[1];                       // heading
    d2_circle(b, cx, cy, GR, FACE);
    d2_tri(b, cx, cy - GR + 2, cx - 2, cy - GR - 1, cx + 2, cy - GR - 1, ORANGEC);
    cx = GX[2];                       // vertical speed
    d2_circle(b, cx, cy, GR, FACE);
    dial_ticks(b, cx, cy, GR, 8, -90 - 170, -90 + 170, TICKC);
    const uint16_t G = pack(80, 255, 120), A = pack(255, 176, 60);   // radios
    d2_rect(b, 174, 184, 60, 1, pack(60, 60, 64));
    d2_rect(b, 174, 201, 60, 1, pack(60, 60, 64));
    d2_rect(b, 174, 218, 60, 1, pack(60, 60, 64));
    d2_text(b, 178, 173, "122.80", G);
    d2_text(b, 178, 190, "110.30", G);
    d2_text(b, 178, 207, "XP 1200", A);
    d2_text(b, 178, 224, "RPM", pack(120, 200, 255));
    d2_circle(b, 264, 184, 11.5f, FACE);   // tachometer, oil, fuel
    dial_ticks(b, 264, 184, 11.5f, 7, -135, 135, TICKC);
    d2_circle(b, 291, 184, 9.5f, FACE);
    d2_rect(b, 254, 208, 46, 7, pack(40, 40, 44));
    d2_rect(b, 254, 219, 46, 7, pack(40, 40, 44));
    d2_rect(b, 254, 208, 36, 7, GREEN);
    d2_rect(b, 254, 219, 36, 7, GREEN);
}

void yoke(const Band &b, float cx, float cy, float scale, float ail, float elev)
{
    float a = ail * 32 * 0.0174533f;
    float ca = cosf(a), sa = sinf(a);
    cy += elev * 9;   // pulled back: toward you
    scale *= 1 + elev * 0.06f;
    if (b.y0 + b.h < cy - 30 * scale) return;
    auto P = [&](float x, float y, float &ox, float &oy) { x *= scale; y *= scale; ox = cx + x * ca - y * sa; oy = cy + x * sa + y * ca; };
    const uint16_t Y = pack(26, 26, 28), HL = pack(70, 70, 74);
    d2_rect(b, (int)(cx - 5 * scale), (int)cy, (int)(10 * scale), RH, pack(40, 40, 42));   // the shaft
    float x0, y0, x1, y1, x2, y2;
    for (int side = -1; side <= 1; side += 2) {
        P(side * 12.0f, 0, x0, y0);
        P(side * 36.0f, -3, x1, y1);
        P(side * 42.0f, -20, x2, y2);
        d2_line(b, x0, y0, x1, y1, 8 * scale, Y);
        d2_line(b, x1, y1, x2, y2, 8 * scale, Y);
        d2_line(b, x1, y1 - 2 * scale, x2 - side * 2 * scale, y2, 1.5f * scale, HL);
    }
    float hx[4], hy[4];
    P(-14, -6, hx[0], hy[0]); P(14, -6, hx[1], hy[1]); P(14, 6, hx[2], hy[2]); P(-14, 6, hx[3], hy[3]);
    d2_poly(b, hx, hy, 4, Y);
    P(-4, -3, hx[0], hy[0]); P(4, -3, hx[1], hy[1]); P(4, 3, hx[2], hy[2]); P(-4, 3, hx[3], hy[3]);
    d2_poly(b, hx, hy, 4, pack(150, 120, 40));   // the emblem
}

void controls(const Band &b, const fl_state_t &s)
{
    if (b.y0 + b.h < 200) return;
    // throttle (black) and mixture (red) knobs; full throttle is pushed in
    float ty = 232 + (100 - s.throttle) * 0.07f;
    d2_rect(b, 158, 230, 4, (int)(ty - 230), pack(160, 160, 164));
    d2_circle(b, 160, ty, 6, pack(16, 16, 18));
    d2_circle(b, 158, ty - 2, 1.5f, pack(90, 90, 96));
    d2_rect(b, 176, 233, 3, 3, pack(160, 160, 164));
    d2_circle(b, 177.5f, 237, 5, pack(190, 30, 30));
    // flap lever and its slot
    d2_rect(b, 241, 204 + 6, 4, 22, pack(10, 10, 12));
    float fy = 211 + s.flaps * 6.0f;
    d2_rect(b, 236, (int)fy, 14, 4, pack(230, 230, 230));
}

void compass(const Band &b, const fl_state_t &s)
{
    if (b.y0 > 34 || b.y0 + b.h < 12) return;
    Band c = b;
    c.x0 = b.x0 > 137 ? b.x0 : 137;
    c.x1 = b.x1 < 183 ? b.x1 : 183;
    if (c.x0 >= c.x1) return;
    d2_rect(c, 137, 15, 46, 15, pack(236, 230, 210));   // the card
    for (int k = -4; k <= 4; k++) {
        int h10 = ((int)(s.hdg_deg / 10) + k + 36) % 36;
        float off = h10 * 10 - s.hdg_deg;
        while (off > 180) off -= 360;
        while (off < -180) off += 360;
        int x = 160 + (int)(off * 1.5f);
        d2_rect(c, x, 26, 1, 3, pack(30, 30, 30));
        if (h10 % 3) continue;
        static const char *const L[4] = {"N", "E", "S", "W"};
        char t[4];
        if (h10 % 9 == 0) snprintf(t, sizeof t, "%s", L[h10 / 9]);
        else snprintf(t, sizeof t, "%d", h10);
        d2_text(c, x - d2_text_w(t) / 2, 17, t, h10 % 9 == 0 ? pack(200, 30, 20) : pack(20, 20, 20));
    }
    d2_rect(c, 160, 14, 1, 16, pack(230, 40, 30));
}

void side_view(const Band &b, bool left)
{
    auto X = [left](float x) { return left ? x : RW - 1 - x; };
    const uint16_t FR = pack(112, 106, 98), FRD = pack(72, 68, 62), WING = pack(210, 212, 216), DOOR = pack(94, 90, 82), STRUT = pack(196, 198, 202);
    // the wing above, the door below, posts at either side
    { float xs[4] = {0, (float)RW, (float)RW, 0}, ys[4] = {0, 0, 52, 40}; if (!left) { ys[2] = 40; ys[3] = 52; } d2_poly(b, xs, ys, 4, WING); }
    { float xs[4] = {0, (float)RW, (float)RW, 0}, ys[4] = {40, 52, 56, 44}; if (!left) { ys[0] = 52; ys[1] = 40; ys[2] = 44; ys[3] = 56; } d2_poly(b, xs, ys, 4, FRD); }
    d2_rect(b, 0, 190, RW, RH - 190, DOOR);
    d2_rect(b, 0, 186, RW, 4, FRD);
    { float xs[4] = {X(0), X(16), X(16), X(0)}, ys[4] = {0, 0, (float)RH, (float)RH}; d2_poly(b, xs, ys, 4, FR); }
    { float xs[4] = {X(296), X(320), X(320), X(306)}, ys[4] = {0, 0, (float)RH, (float)RH}; d2_poly(b, xs, ys, 4, FR); }
    // the strut, from below the window up to the wing
    d2_line(b, X(236), 196, X(70), 48, 9, STRUT);
    d2_line(b, X(236), 196, X(70), 48, 2, pack(150, 150, 154));
}

}  // namespace

int cockpit_ceil(int x) { return s_runs ? s_ceil[x] : 0; }
int cockpit_floor(int x) { return s_runs ? (s_floor[x] < s_ceil[x] ? s_ceil[x] : s_floor[x]) : RH; }

bool cockpit_hides(int bx, int by)
{
    if (bx < 0 || by < 0 || bx >= RW / 4 || by >= RH / 4 || !s_runs) return false;
    int k = by * (RW / 4) + bx;
    return (s_hide[k >> 3] >> (k & 7)) & 1;
}

void cockpit_draw(const Band &b, const fl_state_t &s, float look_yaw)
{
    if (fabsf(look_yaw) >= 25) {
        if (fabsf(look_yaw) > 50) side_view(b, look_yaw < 0);
        return;
    }
    if (!s_runs) return;
    for (int yy = 0; yy < b.h; yy++) {
        int y = b.y0 + yy;
        uint16_t *row = b.buf + yy * b.stride;
        // a row's runs are in order: find the first that reaches our columns, stop past them
        int lo = s_row0[y], hi = s_row0[y + 1];
        while (lo < hi) { int mid = (lo + hi) >> 1; if (s_runs[mid].x1 <= b.x0) lo = mid + 1; else hi = mid; }
        for (int k = lo, end = s_row0[y + 1]; k < end && s_runs[k].x0 < b.x1; k++) {
            const Run &r = s_runs[k];
            int a = r.x0 < b.x0 ? b.x0 : r.x0, e = r.x1 > b.x1 ? b.x1 : r.x1;
            for (int x = a; x < e; x++) row[x] = r.c;
        }
    }
    // each part only where it is (the screen goes out in narrow bands of columns)
    auto in = [&](int a, int c) { return b.x1 > a && b.x0 < c; };
    if (in(38, 154)) gauges(b, s);
    if (in(170, 308)) radios(b, s);
    if (in(148, 254)) controls(b, s);
    if (in(20, 172)) yoke(b, 96, 238, 1.25f, s.aileron, s.elevator);
    if (in(210, 320)) yoke(b, 272, 244, 1.0f, s.aileron, s.elevator);
    if (in(136, 184)) compass(b, s);
}

#ifdef BENCH
#include "esp_timer.h"
// where the cockpit's time goes: each part drawn over the whole screen, band by band, on one core
void cockpit_profile(const fl_state_t &s)
{
    uint16_t *buf = (uint16_t *)malloc(RW * 24 * 2);
    if (!buf) return;
    struct P { const char *name; int id; } parts[] = {{"runs", 0}, {"gauges", 1}, {"radios", 2}, {"controls", 3}, {"yokes", 4}, {"compass", 5}};
    for (auto &p : parts) {
        int64_t t0 = esp_timer_get_time();
        for (int rep = 0; rep < 5; rep++)
            for (int y = 0; y < RH; y += 24) {
                Band b = {buf, y, 24, 0, RW, RW};
                switch (p.id) {
                    case 0:
                        for (int yy = 0; yy < 24; yy++) {
                            uint16_t *row = buf + yy * RW;
                            for (int k = s_row0[y + yy]; k < s_row0[y + yy + 1]; k++) for (int x = s_runs[k].x0; x < s_runs[k].x1; x++) row[x] = s_runs[k].c;
                        }
                        break;
                    case 1: gauges(b, s); break;
                    case 2: radios(b, s); break;
                    case 3: controls(b, s); break;
                    case 4: yoke(b, 96, 238, 1.25f, s.aileron, s.elevator); yoke(b, 272, 244, 1.0f, s.aileron, s.elevator); break;
                    case 5: compass(b, s); break;
                }
            }
        printf("  cockpit %-10s %6.2f ms per frame\n", p.name, (esp_timer_get_time() - t0) / 5000.0f);
    }
    printf("  cockpit runs: %d\n", (int)s_row0[RH]);
    free(buf);
}
#endif
