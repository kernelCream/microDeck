// The instrument panel on the Cardputer: the classic six-pack (page 1), engine and controls
// (page 2), and a moving map (page 3). Tab changes page.
#include "panel.h"
#include "lcd.h"
#include "board.h"
#include "sim.h"
#include "input.h"
#include "imu.h"
#include "mission.h"
#include "flight.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <initializer_list>

namespace panel {
namespace {

Surface s_surf(LCD_W, LCD_H, 15);
int s_page = 0;
float s_map_scale = 25;   // metres per pixel

constexpr uint16_t FACE = 0x10A2, RIM = 0x4208, TICK = 0xDEFB, NEEDLE = 0xFFFF, ARC_W = 0xFFFF, ARC_G = 0x2E64, ARC_Y = 0xFEA0, ARC_R = 0xF800;
constexpr uint16_t SKY = 0x3C7F, EARTH = 0x9A86, ORANGE = 0xFC40, AMBER = 0xFD20;
constexpr float D2R = 3.14159265f / 180;

inline float sx(float a) { return sinf(a * D2R); }
inline float cy_(float a) { return -cosf(a * D2R); }

void line(Gfx &g, float x0, float y0, float x1, float y1, uint16_t c) { g.line((int)x0, (int)y0, (int)x1, (int)y1, c); }

void tick(Gfx &g, int cx, int cy, float r0, float r1, float a, uint16_t c)
{
    line(g, cx + sx(a) * r0, cy + cy_(a) * r0, cx + sx(a) * r1, cy + cy_(a) * r1, c);
}

void needle(Gfx &g, int cx, int cy, float len, float a, uint16_t c, float w = 2.2f)
{
    float x1 = cx + sx(a) * len, y1 = cy + cy_(a) * len;
    float px = sx(a + 90) * w, py = cy_(a + 90) * w;
    float bx = cx - sx(a) * 5, by = cy - cy_(a) * 5;
    g.tri((int)(bx + px), (int)(by + py), (int)(bx - px), (int)(by - py), (int)x1, (int)y1, c);
    g.circle(cx, cy, 3, 0x4A49);
}

void arc(Gfx &g, int cx, int cy, int r0, int r1, float a0, float a1, uint16_t c)
{
    if (!g.rows(cy - r1, 2 * r1 + 1)) return;
    g.s->fillArc(cx, cy - g.oy, r1, r0, a0 - 90, a1 - 90, c);
}

void bezel(Gfx &g, int cx, int cy, int r)
{
    g.circle(cx, cy, r + 2, RIM);
    g.circle(cx, cy, r, FACE);
}

void num(Gfx &g, int x, int y, const char *t, uint16_t c = TICK, const IFont *f = &F::Font0)
{
    g.text(x, y, t, f, c, lgfx::middle_center);
}

// ---------------------------------------------------------------- the six-pack
constexpr int R = 31;
const int GX[3] = {40, 120, 200}, GY[2] = {33, 101};

void asi(Gfx &g, int cx, int cy, float kt)
{
    bezel(g, cx, cy, R);
    auto ang = [](float v) { return -150 + (fmaxf(30, fminf(170, v)) - 30) / 140 * 300; };
    arc(g, cx, cy, 24, 26, ang(40), ang(85), ARC_W);
    arc(g, cx, cy, 27, 29, ang(48), ang(129), ARC_G);
    arc(g, cx, cy, 27, 29, ang(129), ang(163), ARC_Y);
    tick(g, cx, cy, 23, 30, ang(163), ARC_R);
    for (int v = 40; v <= 160; v += 10) tick(g, cx, cy, v % 20 ? 26 : 23, 30, ang(v), TICK);
    char b[8];
    for (int v = 40; v <= 160; v += 20) {
        snprintf(b, sizeof b, "%d", v);
        float a = ang(v);
        num(g, cx + sx(a) * 17, cy + cy_(a) * 17, b);
    }
    num(g, cx, cy + 12, "KNOTS", 0x8C71);
    needle(g, cx, cy, 27, ang(kt), NEEDLE);
}

void attitude(Gfx &g, int cx, int cy, float pitch, float roll)
{
    bezel(g, cx, cy, R);
    const int r = R - 3;
    if (g.rows(cy - r, 2 * r + 1)) {
        float sr = sinf(roll * D2R), cr = cosf(roll * D2R);
        float off = pitch * 1.3f;   // pixels per degree of pitch
        int y0 = cy - r > g.oy ? cy - r : g.oy, y1 = cy + r < g.oy + g.s->height() - 1 ? cy + r : g.oy + (int)g.s->height() - 1;
        for (int y = y0; y <= y1; y++) {
            int dy = y - cy;
            int span = (int)sqrtf((float)(r * r - dy * dy));
            for (int dx = -span; dx <= span; dx++) {
                float v = dx * sr + dy * cr - off;    // below the horizon when > 0
                float u = dx * cr - dy * sr;
                uint16_t c = v < 0 ? SKY : EARTH;
                if (fabsf(v) < 0.6f) c = 0xFFFF;
                for (int k = -20; k <= 20; k += 10) {   // the pitch ladder
                    if (!k) continue;
                    if (fabsf(v + k * 1.3f) < 0.5f && fabsf(u) < (k % 20 ? 5 : 9)) c = 0xFFFF;
                }
                g.s->drawPixel(cx + dx, y - g.oy, c);
            }
        }
    }
    // bank scale and pointer
    for (int a : {-60, -45, -30, -20, -10, 10, 20, 30, 45, 60}) tick(g, cx, cy, R - 4, R, (float)a, 0xFFFF);
    g.tri(cx, cy - R + 1, cx - 3, cy - R - 3, cx + 3, cy - R - 3, ORANGE);
    float pa = -roll;
    g.tri((int)(cx + sx(pa) * (R - 5)), (int)(cy + cy_(pa) * (R - 5)), (int)(cx + sx(pa - 6) * (R - 10)), (int)(cy + cy_(pa - 6) * (R - 10)),
          (int)(cx + sx(pa + 6) * (R - 10)), (int)(cy + cy_(pa + 6) * (R - 10)), 0xFFFF);
    // the little airplane
    g.fill(cx - 15, cy, 9, 2, ORANGE);
    g.fill(cx + 7, cy, 9, 2, ORANGE);
    g.circle(cx, cy, 2, ORANGE);
}

void altimeter(Gfx &g, int cx, int cy, float ft)
{
    bezel(g, cx, cy, R);
    char b[8];
    for (int i = 0; i < 50; i++) tick(g, cx, cy, i % 5 ? 27 : 24, 30, i * 7.2f, TICK);
    for (int i = 0; i < 10; i++) {
        snprintf(b, sizeof b, "%d", i);
        num(g, cx + sx(i * 36.0f) * 19, cy + cy_(i * 36.0f) * 19, b);
    }
    float a = ft < 0 ? 0 : ft;
    g.round(cx - 13, cy + 7, 26, 10, 2, 0x0000);
    snprintf(b, sizeof b, "%05d", (int)a);
    num(g, cx, cy + 12, b, AMBER);
    needle(g, cx, cy, 16, fmodf(a, 10000) / 10000 * 360, NEEDLE, 3.0f);
    needle(g, cx, cy, 27, fmodf(a, 1000) / 1000 * 360, NEEDLE);
}

void turn_coord(Gfx &g, int cx, int cy, float rate, float slip)
{
    bezel(g, cx, cy, R);
    tick(g, cx, cy, 20, 29, -90, TICK);
    tick(g, cx, cy, 20, 29, 90, TICK);
    tick(g, cx, cy, 20, 29, -90 + 15, TICK);   // standard rate: 3 degrees a second
    tick(g, cx, cy, 20, 29, 90 - 15, TICK);
    num(g, cx - 23, cy + 9, "L");
    num(g, cx + 23, cy + 9, "R");
    float a = fmaxf(-30, fminf(30, rate / 3.0f * 15));
    // the airplane, rolled by the turn rate
    float ca = cosf(a * D2R), sa = sinf(a * D2R);
    auto pt = [&](float x, float y, int &ox, int &oy) { ox = (int)(cx + x * ca - y * sa); oy = (int)(cy + x * sa + y * ca); };
    int ax0, ay0, ax1, ay1;
    pt(-20, 0, ax0, ay0);
    pt(20, 0, ax1, ay1);
    g.line(ax0, ay0, ax1, ay1, 0xFFFF);
    g.line(ax0, ay0 + 1, ax1, ay1 + 1, 0xFFFF);
    pt(0, -6, ax0, ay0);
    g.circle(cx, cy, 3, 0xFFFF);
    g.line(cx, cy, ax0, ay0, 0xFFFF);
    // the ball
    g.round(cx - 15, cy + 13, 30, 7, 3, 0x2945);
    float bx = fmaxf(-11, fminf(11, -slip * 90));
    g.circle(cx + (int)bx, cy + 16, 3, 0x0000);
    g.fill(cx - 4, cy + 13, 1, 7, 0x8C71);
    g.fill(cx + 4, cy + 13, 1, 7, 0x8C71);
    num(g, cx, cy - 15, "TURN", 0x8C71);
}

void heading(Gfx &g, int cx, int cy, float hdg)
{
    bezel(g, cx, cy, R);
    static const char *const L[12] = {"N", "3", "6", "E", "12", "15", "S", "21", "24", "W", "30", "33"};
    for (int b = 0; b < 360; b += 10) {
        float a = b - hdg;
        tick(g, cx, cy, b % 30 ? 26 : 23, 30, a, TICK);
        if (b % 30 == 0) num(g, cx + sx(a) * 18, cy + cy_(a) * 18, L[b / 30], b % 90 ? TICK : AMBER);
    }
    g.tri(cx, cy - R + 6, cx - 3, cy - R, cx + 3, cy - R, ORANGE);   // lubber line
    // the airplane
    g.fill(cx - 1, cy - 10, 2, 18, ORANGE);
    g.fill(cx - 8, cy - 3, 16, 2, ORANGE);
    g.fill(cx - 4, cy + 6, 8, 2, ORANGE);
}

void vsi(Gfx &g, int cx, int cy, float fpm)
{
    bezel(g, cx, cy, R);
    auto ang = [](float v) { return -90 + fmaxf(-2000, fminf(2000, v)) / 2000 * 170; };
    for (int v = -2000; v <= 2000; v += 250) tick(g, cx, cy, v % 500 ? 27 : 23, 30, ang((float)v), TICK);
    char b[6];
    for (int v = 0; v <= 20; v += 5) {
        snprintf(b, sizeof b, "%d", v);
        float a = ang(v * 100.0f), a2 = ang(-v * 100.0f);
        num(g, cx + sx(a) * 18, cy + cy_(a) * 18, b);
        if (v) num(g, cx + sx(a2) * 18, cy + cy_(a2) * 18, b);
    }
    num(g, cx + 8, cy - 9, "UP", 0x8C71);
    num(g, cx + 8, cy + 9, "DN", 0x8C71);
    needle(g, cx, cy, 27, ang(fpm), NEEDLE);
}

void draw_sixpack(Gfx &g)
{
    const Fdm &F = sim::F;
    asi(g, GX[0], GY[0], F.ias_kt);
    attitude(g, GX[1], GY[0], F.pitch, F.roll);
    altimeter(g, GX[2], GY[0], F.alt_ft);
    turn_coord(g, GX[0], GY[1], F.turn_rate, F.slip);
    heading(g, GX[1], GY[1], F.hdg);
    vsi(g, GX[2], GY[1], F.vs_fpm);
}

// ---------------------------------------------------------------- engine and controls
void draw_engine(Gfx &g)
{
    const Fdm &F = sim::F;
    const Controls &C = sim::C;
    // RPM
    int cx = 46, cy = 50, r = 40;
    bezel(g, cx, cy, r);
    auto ang = [](float v) { return -135 + fmaxf(0, fminf(3500, v)) / 3500 * 270; };
    arc(g, cx, cy, r - 7, r - 3, ang(2100), ang(2700), ARC_G);
    tick(g, cx, cy, r - 10, r - 2, ang(2700), ARC_R);
    char b[40];
    for (int v = 0; v <= 3500; v += 500) {
        tick(g, cx, cy, r - 8, r - 2, ang((float)v), TICK);
        snprintf(b, sizeof b, "%d", v / 100);
        num(g, cx + sx(ang((float)v)) * (r - 15), cy + cy_(ang((float)v)) * (r - 15), b);
    }
    num(g, cx, cy + 14, "RPM x100", 0x8C71);
    snprintf(b, sizeof b, "%4.0f", F.rpm);
    g.round(cx - 15, cy + 20, 30, 11, 2, 0x0000);
    num(g, cx, cy + 25, b, AMBER);
    needle(g, cx, cy, r - 6, ang(F.rpm), NEEDLE);
    // throttle lever
    int tx = 100, ty0 = 10, ty1 = 100;
    g.round(tx, ty0, 12, ty1 - ty0, 4, 0x2124);
    int ky = ty1 - 6 - (int)(C.throttle * (ty1 - ty0 - 12));
    g.round(tx - 5, ky, 22, 10, 3, 0x0000);
    g.round(tx - 4, ky + 1, 20, 8, 3, 0x31A6);
    snprintf(b, sizeof b, "THR %d%%", (int)(C.throttle * 100 + 0.5f));
    num(g, tx + 6, ty1 + 7, b);
    // flaps
    int fx = 136, fy0 = 14, fy1 = 92;
    num(g, fx + 12, 6, "FLAPS", 0x8C71);
    for (int k = 0; k <= 3; k++) {
        int y = fy0 + k * (fy1 - fy0) / 3;
        g.fill(fx, y, 8, 1, TICK);
        snprintf(b, sizeof b, "%d", k * 10);
        num(g, fx + 18, y, b, k == C.flaps ? AMBER : TICK);
    }
    int fyp = fy0 + (int)(F.flap_deg / 30 * (fy1 - fy0));
    g.tri(fx - 2, fyp, fx - 8, fyp - 4, fx - 8, fyp + 4, AMBER);
    // trim
    int rx = 180, ry0 = 14, ry1 = 92;
    num(g, rx + 4, 6, "TRIM", 0x8C71);
    g.round(rx, ry0, 8, ry1 - ry0, 3, 0x2124);
    num(g, rx + 15, ry0 + 3, "DN", 0x6B4D);
    num(g, rx + 15, ry1 - 3, "UP", 0x6B4D);
    int tyy = (ry0 + ry1) / 2 + (int)(C.trim * (ry1 - ry0) / 2);
    g.fill(rx - 3, tyy - 1, 14, 3, ORANGE);
    // lamps
    struct Lamp { const char *t; bool on; uint16_t c; };
    Lamp lamps[5] = {{"BRAKE", C.brake > 0.5f, ARC_R}, {"PARK", C.park, ARC_R}, {"A/RUD", (bool)sim::S.auto_rudder, ARC_G},
                     {"TILT", sim::S.tilt && imu::ok(), ARC_G}, {"STALL", F.stall_warn > 0.1f, ARC_R}};
    for (int i = 0; i < 5; i++) {
        int y = 8 + i * 18;
        g.round(204, y, 34, 13, 3, lamps[i].on ? lamps[i].c : 0x2124);
        num(g, 221, y + 7, lamps[i].t, lamps[i].on ? 0x0000 : 0x6B4D);
    }
    // the coach / mission line
    const char *m = mission::coach();
    g.fill(0, 112, LCD_W, 23, 0x18E3);
    if (m && *m) {
        char l1[48], l2[48];
        const char *nl = strchr(m, '\n');
        if (nl) { snprintf(l1, sizeof l1, "%.*s", (int)(nl - m), m); snprintf(l2, sizeof l2, "%s", nl + 1); }
        else { snprintf(l1, sizeof l1, "%s", m); l2[0] = 0; }
        g.text(4, 114, l1, &F::Font0, 0xFFE0);
        g.text(4, 124, l2, &F::Font0, 0xFFE0);
    } else {
        snprintf(b, sizeof b, "%.0f KIAS  %.0f ft  %+.0f fpm  HDG %03.0f", F.ias_kt, F.alt_ft, F.vs_fpm, F.hdg);
        g.text(4, 114, b, &F::Font0, TICK);
        if (sim::cyd_fps >= 0) { snprintf(b, sizeof b, "big screen: %d fps", sim::cyd_fps); g.text(4, 124, b, &F::Font0, 0x8C71); }
    }
}

// ---------------------------------------------------------------- moving map
void draw_map(Gfx &g)
{
    const Fdm &F = sim::F;
    g.fill(0, 0, LCD_W, LCD_H, 0x2A04);
    float ce = F.pe, cn = F.pn, k = 1.0f / s_map_scale;
    auto X = [&](float east) { return (int)(LCD_W / 2 + (east - ce) * k); };
    auto Y = [&](float north) { return (int)(LCD_H / 2 - (north - cn) * k); };
    // lake (three circles, like the renderer), town
    static const float L[3][3] = {{0, 0, 1.0f}, {700, 450, 0.62f}, {-650, -380, 0.55f}};
    for (auto &l : L) g.circle(X(FL_LAKE.x + l[0]), Y(FL_LAKE.z + l[1]), (int)(FL_LAKE.r * l[2] * k), 0x2B5A);
    g.circle(X(FL_TOWN.x), Y(FL_TOWN.z), (int)(FL_TOWN.r * k), 0x6B4D);
    // runways
    char b[32];
    for (int i = 0; i < FL_NRUNWAYS; i++) {
        const fl_runway_t &r = FL_RUNWAYS[i];
        float h = r.hdg * D2R, hl = r.len / 2;
        int x0 = X(r.x - sinf(h) * hl), y0 = Y(r.z - cosf(h) * hl), x1 = X(r.x + sinf(h) * hl), y1 = Y(r.z + cosf(h) * hl);
        for (int w = -1; w <= 1; w++) { g.line(x0 + w, y0, x1 + w, y1, 0xFFFF); g.line(x0, y0 + w, x1, y1 + w, 0xFFFF); }
        g.text(X(r.x) + 6, Y(r.z) + 6, r.ident, &F::Font0, 0x07FF);
    }
    // the airplane
    float a = F.hdg;
    int cx = LCD_W / 2, cy = LCD_H / 2;
    g.tri((int)(cx + sx(a) * 8), (int)(cy + cy_(a) * 8), (int)(cx + sx(a + 140) * 6), (int)(cy + cy_(a + 140) * 6),
          (int)(cx + sx(a - 140) * 6), (int)(cy + cy_(a - 140) * 6), 0xFFE0);
    // nearest airport
    int best = 0;
    float bd = 1e12f;
    for (int i = 0; i < FL_NRUNWAYS; i++) {
        float d = hypotf(FL_RUNWAYS[i].x - ce, FL_RUNWAYS[i].z - cn);
        if (d < bd) { bd = d; best = i; }
    }
    float brg = atan2f(FL_RUNWAYS[best].x - ce, FL_RUNWAYS[best].z - cn) / D2R;
    if (brg < 0) brg += 360;
    g.fill(0, 0, LCD_W, 12, 0x0000);
    snprintf(b, sizeof b, "%s %.1f nm  brg %03.0f   GS %.0f kt", FL_RUNWAYS[best].ident, bd / 1852, brg, F.tas * 1.944f);
    g.text(3, 2, b, &F::Font0, 0x07FF);
    snprintf(b, sizeof b, "%.1f nm", 50 * s_map_scale / 1852);
    g.fill(LCD_W - 56, LCD_H - 10, 50, 2, 0xFFFF);
    g.text(LCD_W - 56, LCD_H - 20, b, &F::Font0, 0xFFFF);
}

void draw(Gfx &g)
{
    switch (s_page) {
        case 1: draw_engine(g); break;
        case 2: draw_map(g); break;
        default: draw_sixpack(g); break;
    }
    const Fdm &F = sim::F;
    if (F.crashed || sim::paused) {   // a banner over every page
        g.round(10, 50, LCD_W - 20, 36, 8, F.crashed ? 0xA000 : 0x18E3);
        g.text(LCD_W / 2, 62, F.crashed ? "CRASH" : "PAUSED", &F::FreeSansBold9pt7b, 0xFFFF, lgfx::middle_center);
        g.text(LCD_W / 2, 78, F.crashed ? F.crash_reason : "G0 to fly on", &F::Font0, 0xFFFF, lgfx::middle_center);
    }
}

}  // namespace

void init() { s_surf.begin(&lcd::dev()); }
void next_page() { s_page = (s_page + 1) % 3; s_surf.invalidate(); }
int page() { return s_page; }
void map_zoom(int d) { s_map_scale *= d > 0 ? 0.7f : 1.43f; if (s_map_scale < 5) s_map_scale = 5; if (s_map_scale > 120) s_map_scale = 120; }
void render() { s_surf.render(draw, 0, LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); }); }
void invalidate() { s_surf.invalidate(); }

}  // namespace panel
