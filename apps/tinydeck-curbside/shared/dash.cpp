#include "dash.h"
#include "carart.h"
#include "ui.h"
#include <string.h>

namespace dash {
using namespace cb;

namespace {

const uint32_t ACCENT = 0x30D158, AMBER = 0xFF9F0A, RED = 0xFF453A, GOLD = 0xFFD60A;
const uint32_t BG = 0x0B0C0E, PANEL = 0x16181B, DIM = 0x4A4D52, MID = 0x8A8E95, LIGHT = 0xC9CDD3;

Tex s_icon;
uint16_t s_ic[7400];
uint8_t s_ia[7400];
int s_icon_car = -1;

char *put_int(char *o, int v)
{
    char b[12];
    int n = 0;
    if (v < 0) *o++ = '-', v = -v;
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *o++ = b[--n];
    *o = 0;
    return o;
}
char *put_str(char *o, const char *s) { while (*s) *o++ = *s++; *o = 0; return o; }
char *put_dec(char *o, int tenths)   // 12.4
{
    o = put_int(o, tenths / 10);
    *o++ = '.';
    *o++ = (char)('0' + tenths % 10);
    *o = 0;
    return o;
}

// ---------------------------------------------------------------- shapes in screen space, clipped
struct Clip { int x0, y0, x1, y1; };

void poly(const Surf &s, const Clip &c, const V2 *p, int n, uint32_t rgb, int alpha)
{
    float bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f;
    V2 cen;
    for (int i = 0; i < n; i++) {
        bx0 = fmn(bx0, p[i].x), bx1 = fmx(bx1, p[i].x), by0 = fmn(by0, p[i].y), by1 = fmx(by1, p[i].y);
        cen += p[i];
    }
    cen = cen * (1.0f / n);
    int x0 = (int)floorf(bx0) - 1, x1 = (int)ceilf(bx1) + 1, y0 = (int)floorf(by0) - 1, y1 = (int)ceilf(by1) + 1;
    if (x0 < c.x0) x0 = c.x0;
    if (y0 < c.y0) y0 = c.y0;
    if (x1 > c.x1) x1 = c.x1;
    if (y1 > c.y1) y1 = c.y1;
    if (x0 >= x1 || y0 >= y1) return;
    V2 nrm[8];
    float off[8];
    for (int i = 0; i < n; i++) {
        V2 e = p[(i + 1) % n] - p[i];
        float l = len(e);
        V2 q = l > 1e-6f ? V2(e.y / l, -e.x / l) : V2(0, 0);
        if (dot(cen - p[i], q) > 0) q = q * -1.0f;
        nrm[i] = q;
        off[i] = dot(p[i], q);
    }
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            V2 q(x + 0.5f, y + 0.5f);
            float d = -1e9f;
            for (int i = 0; i < n; i++) d = fmx(d, dot(q, nrm[i]) - off[i]);
            float a = 0.5f - d;
            if (a <= 0) continue;
            ui::blend_px(s, x, y, rgb, a >= 1 ? alpha : (int)(a * alpha));
        }
}
void circle(const Surf &s, const Clip &c, V2 p, float r, uint32_t rgb, int alpha)
{
    int x0 = (int)(p.x - r - 1), x1 = (int)(p.x + r + 2), y0 = (int)(p.y - r - 1), y1 = (int)(p.y + r + 2);
    if (x0 < c.x0) x0 = c.x0;
    if (y0 < c.y0) y0 = c.y0;
    if (x1 > c.x1) x1 = c.x1;
    if (y1 > c.y1) y1 = c.y1;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - p.x, dy = y + 0.5f - p.y;
            float a = 0.5f - (sqrtf(dx * dx + dy * dy) - r);
            if (a > 0) ui::blend_px(s, x, y, rgb, a >= 1 ? alpha : (int)(a * alpha));
        }
}
void seg(const Surf &s, const Clip &c, V2 a, V2 b, float w, uint32_t rgb, int alpha)
{
    V2 d = b - a;
    float l = len(d);
    if (l < 1e-4f) return;
    V2 n = V2(-d.y / l, d.x / l) * (w / 2);
    V2 q[4] = {a + n, b + n, b - n, a - n};
    poly(s, c, q, 4, rgb, alpha);
}

// ---------------------------------------------------------------- the parking camera
struct Cam {
    Frame cf;
    float cx, cy, spx;
    V2 sc(float wx, float wy) const { V2 l = cf.to_local(wx, wy); return {cx + l.y * spx, cy - l.x * spx}; }
};

void box_pts(const Cam &cm, float x, float y, float a, float hx, float hy, V2 *o)
{
    Frame f(x, y, a);
    V2 w[4] = {f.to_world(hx, hy), f.to_world(-hx, hy), f.to_world(-hx, -hy), f.to_world(hx, -hy)};
    for (int i = 0; i < 4; i++) o[i] = cm.sc(w[i].x, w[i].y);
}

uint32_t mat_col(uint8_t m)
{
    switch (m) {
        case MAT_GRASS: return 0x2C4529;
        case MAT_PAVE: return 0x45433F;
        case MAT_CONCRETE: return 0x403F3B;
        case MAT_ROOF: return 0x141517;
        case MAT_DARK: return 0x2A2622;
        case MAT_GRAVEL: return 0x46423C;
        default: return 0x2E3034;
    }
}

void camera(const Surf &s, const View &v)
{
    const Game &g = *v.g;
    const Level &L = g.L;
    const Car &car = g.w.car;
    const CarSpec &cs = *car.spec;
    const Clip clip = {0, 0, 136, H};
    Cam cm;
    cm.cf = Frame(car.x, car.y, car.a);
    cm.spx = 12.5f;
    cm.cx = 68, cm.cy = 70;
    ui::fill(s, 0, 0, 136, H, L.theme == T_GARAGE ? 0x343537 : 0x2B2D31);
    const float reach = 8.5f;
    auto near = [&](float x, float y, float r) { float dx = x - car.x, dy = y - car.y; return dx * dx + dy * dy < (reach + r) * (reach + r); };
    V2 q[8];
    // the ground and its paint
    for (int i = 0; i < L.np; i++) {
        const Prim &p = L.p[i];
        if (p.kind == P_AREA && p.mat != MAT_LIGHT && p.mat != MAT_HATCH) {
            if (!near(p.x, p.y, sqrtf(p.hx * p.hx + p.hy * p.hy))) continue;
            box_pts(cm, p.x, p.y, p.a, p.hx, p.hy, q);
            poly(s, clip, q, 4, mat_col(p.mat), 256);
        } else if (p.kind == P_AREA && p.mat == MAT_HATCH) {
            if (!near(p.x, p.y, sqrtf(p.hx * p.hx + p.hy * p.hy))) continue;
            box_pts(cm, p.x, p.y, p.a, p.hx, p.hy, q);
            poly(s, clip, q, 4, p.rgb, 40);
        } else if (p.kind == P_LINE) {
            float dx = p.x2 - p.x, dy = p.y2 - p.y, l = sqrtf(dx * dx + dy * dy);
            if (!near((p.x + p.x2) / 2, (p.y + p.y2) / 2, l / 2)) continue;
            uint32_t col = p.rgb;
            if (p.hx <= 0) seg(s, clip, cm.sc(p.x, p.y), cm.sc(p.x2, p.y2), fmx(p.w * cm.spx, 1.2f), col, 190);
            else
                for (float t = 0; t < l; t += p.hx + p.hy) {
                    float t1 = fmn(t + p.hx, l);
                    seg(s, clip, cm.sc(p.x + dx * t / l, p.y + dy * t / l), cm.sc(p.x + dx * t1 / l, p.y + dy * t1 / l), fmx(p.w * cm.spx, 1.2f), col, 190);
                }
        }
    }
    // the bay
    {
        const Bay &b = L.bay;
        box_pts(cm, b.x, b.y, b.a, b.hl, b.hw, q);
        bool ok = g.in_bay && g.right_way;
        uint32_t col = g.in_bay && !g.right_way ? AMBER : ACCENT;
        poly(s, clip, q, 4, col, ok ? 70 : 38);
        for (int i = 0; i < 4; i++) seg(s, clip, q[i], q[(i + 1) % 4], 2.0f, col, 230);
    }
    // what stands on it
    for (int i = 0; i < L.np; i++) {
        const Prim &p = L.p[i];
        switch (p.kind) {
            case P_CURB:
                if (!near(p.x, p.y, fmx(p.hx, p.hy))) break;
                if (p.flags == 1) {
                    V2 c4[4];
                    box_pts(cm, p.x, p.y, p.a, p.hx - 0.1f, p.hy - 0.1f, c4);
                    for (int k = 0; k < 4; k++) seg(s, clip, c4[k], c4[(k + 1) % 4], 0.2f * cm.spx, 0x8C8982, 256);
                } else {
                    box_pts(cm, p.x, p.y, p.a, p.hx, p.hy, q);
                    poly(s, clip, q, 4, 0x8C8982, 256);
                }
                break;
            case P_WALL: case P_PILLAR: case P_HEDGE: case P_BIN:
                if (!near(p.x, p.y, sqrtf(p.hx * p.hx + p.hy * p.hy))) break;
                box_pts(cm, p.x, p.y, p.a, p.hx, p.hy, q);
                poly(s, clip, q, 4, p.kind == P_HEDGE ? 0x2F5530 : p.kind == P_PILLAR ? 0x9A978F : p.kind == P_BIN ? 0x3E5A46 : 0x5E5D5A, 256);
                if (p.kind == P_PILLAR) for (int k = 0; k < 4; k++) seg(s, clip, q[k], q[(k + 1) % 4], 1.5f, 0xE6B42C, 220);
                break;
            case P_POST:
                if (near(p.x, p.y, 1)) circle(s, clip, cm.sc(p.x, p.y), fmx(p.r * cm.spx, 1.5f), 0xD9A520, 256);
                break;
            case P_TREE:
                if (!near(p.x, p.y, p.hx)) break;
                circle(s, clip, cm.sc(p.x, p.y), p.hx * cm.spx, 0x3D6A36, 50);
                circle(s, clip, cm.sc(p.x, p.y), 0.25f * cm.spx, 0x5A4632, 256);
                break;
            case P_CAR: {
                if (!near(p.x, p.y, p.hx)) break;
                Frame f(p.x, p.y, p.a);
                const float cut = 0.3f;
                V2 w8[8] = {f.to_world(p.hx, p.hy - cut), f.to_world(p.hx - cut, p.hy), f.to_world(-p.hx + cut, p.hy), f.to_world(-p.hx, p.hy - cut),
                            f.to_world(-p.hx, -p.hy + cut), f.to_world(-p.hx + cut, -p.hy), f.to_world(p.hx - cut, -p.hy), f.to_world(p.hx, -p.hy + cut)};
                for (int k = 0; k < 8; k++) q[k] = cm.sc(w8[k].x, w8[k].y);
                uint32_t body = ui::mixrgb(p.rgb, 0x6A6E75, 0.55f);
                poly(s, clip, q, 8, body, 256);
                V2 g4[4] = {f.to_world(p.hx * 0.42f, p.hy * 0.8f), f.to_world(p.hx * 0.15f, p.hy * 0.7f), f.to_world(p.hx * 0.15f, -p.hy * 0.7f), f.to_world(p.hx * 0.42f, -p.hy * 0.8f)};
                for (int k = 0; k < 4; k++) q[k] = cm.sc(g4[k].x, g4[k].y);
                poly(s, clip, q, 4, 0x15181C, 200);
                break;
            }
            default: break;
        }
    }
    for (int i = 0; i < g.w.ncone; i++) {
        const Cone &c = g.w.cone[i];
        if (near(c.x, c.y, 1)) circle(s, clip, cm.sc(c.x, c.y), c.down ? 2.0f : 2.4f, 0xFF6A1A, 256);
    }
    // the guide lines: where the wheels will go over the next 3 m, the way the wheel is turned now
    bool rev = car.gear == G_R;
    bool live = g.phase == PH_DRIVE || g.phase == PH_READY;
    if (live && (rev || car.gear == G_D)) {
        float k = tanf(car.steer * cs.lock) / cs.wb;
        float xr = cs.ax - cs.wb / 2;
        float edge = cs.hw + 0.05f;
        for (int side = -1; side <= 1; side += 2) {
            // follow the rear axle along its arc; the line runs off the corner on this side
            V2 prev;
            float a = 0;
            V2 r(xr, 0);
            for (int i = 0; i <= 30; i++) {
                float s_ = i * 0.1f;
                float dir_ = rev ? -1.0f : 1.0f;
                V2 fwd(cosf(a), sinf(a));
                V2 rgt = perp(fwd);
                float lead = rev ? (-cs.hl - xr) : (cs.hl - xr);   // from the rear axle to the bumper
                V2 pt = r + fwd * lead + rgt * (edge * side);
                V2 scr(cm.cx + pt.y * cm.spx, cm.cy - pt.x * cm.spx);
                if (i) {
                    uint32_t col = !rev ? 0xFFFFFF : s_ < 1.0f ? RED : s_ < 2.0f ? AMBER : ACCENT;
                    seg(s, clip, prev, scr, rev ? 2.0f : 1.4f, col, rev ? 220 : 90);
                }
                prev = scr;
                // one step along the arc
                float ds = 0.1f * dir_;
                a += ds * k;
                r += V2(cosf(a), sinf(a)) * ds;
                (void)s_;
            }
        }
    }
    // the car itself, its front wheels showing how they're turned
    {
        float xf = cs.ax + cs.wb / 2, tr = cs.track / 2;
        for (int w = 0; w < 2; w++) {
            float wa = car.wa[w];
            V2 c(xf, w ? tr : -tr);
            V2 d(cosf(wa), sinf(wa)), n = perp(d);
            V2 pts[4];
            V2 l4[4] = {c + d * 0.33f + n * 0.12f, c - d * 0.33f + n * 0.12f, c - d * 0.33f - n * 0.12f, c + d * 0.33f - n * 0.12f};
            for (int i = 0; i < 4; i++) pts[i] = V2(cm.cx + l4[i].y * cm.spx, cm.cy - l4[i].x * cm.spx);
            poly(s, clip, pts, 4, 0x0E0E10, 256);
        }
        float r = cs.hl + 0.3f;
        int x0 = (int)(cm.cx - r * cm.spx), x1 = (int)(cm.cx + r * cm.spx) + 1, y0 = (int)(cm.cy - r * cm.spx), y1 = (int)(cm.cy + r * cm.spx) + 1;
        static const float OFF[4][2] = {{-0.25f, -0.125f}, {0.125f, -0.25f}, {0.25f, 0.125f}, {-0.125f, 0.25f}};
        for (int y = y0 < 0 ? 0 : y0; y < (y1 > H ? H : y1); y++)
            for (int x = x0 < 0 ? 0 : x0; x < (x1 > 136 ? 136 : x1); x++) {
                int rr = 0, gg = 0, bb = 0, aa = 0;
                for (auto &o : OFF) {
                    float lx = (cm.cy - (y + 0.5f + o[1])) / cm.spx, ly = (x + 0.5f + o[0] - cm.cx) / cm.spx;
                    uint16_t c;
                    int al;
                    if (s_icon.at(lx, ly, c, al)) rr += (c >> 11) * al, gg += ((c >> 5) & 63) * al, bb += (c & 31) * al, aa += al;
                }
                if (!aa) continue;
                uint32_t col = (uint32_t)(rr * 255 / (31 * aa)) << 16 | (uint32_t)(gg * 255 / (63 * aa)) << 8 | (uint32_t)(bb * 255 / (31 * aa));
                ui::blend_px(s, x, y, col, aa * 256 / (4 * 255));
            }
    }
    // the sensors: an arc where each one hears something, closer and redder as it gets nearer
    static const float SA[4] = {-0.62f, -0.2f, 0.2f, 0.62f};
    for (int i = 0; i < 8; i++) {
        float d = g.sens[i];
        if (d >= 1.6f) continue;
        bool rear = i >= 4;
        int j = i & 3;
        float pivot = rear ? -(cs.hl - 0.9f) : (cs.hl - 0.9f);
        float py = cm.cy - pivot * cm.spx;
        float r = (0.9f + 0.12f + d) * cm.spx;
        float mid = (rear ? PI / 2 : -PI / 2) + (rear ? -SA[j] : SA[j]) * 0.9f;
        uint32_t col = d < 0.45f ? RED : d < 0.9f ? AMBER : ACCENT;
        ui::arc(s, cm.cx, py, r, 3.2f, mid - 0.17f, mid + 0.17f, col, 240);
    }
    // the edge of the picture
    for (int y = 0; y < H; y++) ui::blend_px(s, 135, y, 0x000000, 200);
}

// ---------------------------------------------------------------- the panel beside it
void wheel_icon(const Surf &s, float cx, float cy, float r, float steer)
{
    float rot = steer * 7.85f;   // 1.25 turns each way from the middle to the lock
    ui::ring(s, cx, cy, r, 3.2f, 0xD5D8DD);
    for (int k = 0; k < 3; k++) {
        float a = rot + PI / 2 + k * (2 * PI / 3) + PI / 6 * 0;
        float aa = k == 0 ? rot + PI / 2 : k == 1 ? rot + PI * 1.0f : rot;
        (void)a;
        ui::line(s, cx, cy, cx + cosf(aa) * (r - 2), cy + sinf(aa) * (r - 2), 2.6f, 0xA9ADB3);
    }
    ui::disc(s, cx, cy, 4.5f, 0x2A2C30);
    ui::disc(s, cx, cy, 3.0f, 0xA9ADB3);
    // the mark at the top of the rim
    float ta = rot - PI / 2;
    ui::line(s, cx + cosf(ta) * (r - 3.5f), cy + sinf(ta) * (r - 3.5f), cx + cosf(ta) * (r + 0.5f), cy + sinf(ta) * (r + 0.5f), 2.8f, AMBER);
}

void play(const Surf &s, const View &v)
{
    const Game &g = *v.g;
    const Car &c = g.w.car;
    camera(s, v);
    const int x0 = 144;
    char b[40];
    // the level
    char *o = put_str(b, g.level + 1 < 10 ? "0" : "");
    put_int(o, g.level + 1);
    ui::text(s, x0, 14, b, MID, ui::F_SB);
    char name[24];
    strncpy(name, g.L.name, sizeof name - 1);
    name[sizeof name - 1] = 0;
    while (ui::text_w(name, ui::F_S) > 236 - (x0 + 20) && strlen(name) > 3) name[strlen(name) - 1] = 0;
    ui::text(s, x0 + 20, 14, name, LIGHT, ui::F_S);
    // the clock and the par
    int ds = (int)(g.t * 10);
    put_dec(b, ds);
    bool over = g.t > g.L.par;
    ui::text(s, x0, 44, b, over ? AMBER : 0xFFFFFF, ui::F_L);
    o = put_str(b, "par ");
    put_int(o, (int)g.L.par);
    ui::text_r(s, 234, 30, b, MID, ui::F_S);
    if (g.curbs || g.cones) {
        o = b;
        if (g.curbs) { o = put_int(o, g.curbs); o = put_str(o, " kerb "); }
        if (g.cones) { o = put_int(o, g.cones); o = put_str(o, " cone"); }
        ui::text_r(s, 234, 44, b, AMBER, ui::F_S);
    } else ui::text_r(s, 234, 44, "clean", DIM, ui::F_S);
    // the gear
    static const char *GN[4] = {"P", "R", "N", "D"};
    for (int i = 0; i < 4; i++) {
        bool on = c.gear == i;
        int gx = x0 + 2 + i * 15;
        uint32_t col = on ? (i == G_R ? AMBER : 0xFFFFFF) : DIM;
        ui::text(s, gx, 72, GN[i], col, on ? ui::F_M : ui::F_S);
    }
    if (c.hold && g.phase != PH_PARKED) ui::text_r(s, 234, 72, "HOLD", ACCENT, ui::F_SB);
    // the steering wheel, and how far it's turned
    wheel_icon(s, x0 + 18, 104, 15, c.steer);
    ui::fill(s, x0, 127, 36, 1, 0x34373C);
    ui::disc(s, x0 + 18 + c.steer * 17, 127.5f, 2.6f, fabsf(c.steer) > 0.98f ? AMBER : 0xFFFFFF);
    // the speed, and the nearest thing the sensors hear
    float mph = fabsf(c.u) * 2.237f;
    o = put_dec(b, (int)(mph * 10 + 0.5f));
    ui::text_r(s, 208, 104, b, 0xFFFFFF, ui::F_M);
    ui::text(s, 211, 104, "mph", MID, ui::F_S);
    float near = 9;
    int from = c.gear == G_R ? 4 : 0;
    for (int i = from; i < from + 4; i++) near = fmn(near, g.sens[i]);
    if (c.gear != G_R && c.gear != G_D) for (int i = 0; i < 8; i++) near = fmn(near, g.sens[i]);
    if (near < 1.6f) {
        float in = near * 39.37f;
        if (in < 40) { o = put_int(b, (int)in); put_str(o, " in"); }
        else { o = put_dec(b, (int)(in / 12 * 10)); put_str(o, " ft"); }
        ui::text_r(s, 234, 124, b, near < 0.45f ? RED : near < 0.9f ? AMBER : ACCENT, ui::F_SB);
    } else ui::text_r(s, 234, 124, c.gear == G_R ? "rear clear" : "clear", DIM, ui::F_S);
}

// ---------------------------------------------------------------- the menu
void menu(const Surf &s, const View &v)
{
    const Progress &pr = *v.pr;
    const CarSpec &cs = PLAYER[v.car];
    char b[48];
    ui::text(s, 6, 13, "CURBSIDE", 0xFFFFFF, ui::F_SB);
    char *o = put_int(b, pr.total());
    put_str(o, " / 60");
    int w = ui::text_w(b, ui::F_S);
    ui::text_r(s, 234, 13, b, LIGHT, ui::F_S);
    ui::star(s, 234 - w - 8, 8.5f, 4.6f, GOLD);
    const int tw = 44, th = 22, gap = 3, gx = 4, gy = 20;
    for (int i = 0; i < NLEVELS; i++) {
        int cx = gx + (i % 5) * (tw + gap), cy = gy + (i / 5) * (th + gap);
        bool sel = i == v.sel, open = pr.open(i);
        uint32_t fillc = sel ? (open ? cs.paint : 0x3A3D42) : open ? 0x1D1F23 : 0x131416;
        ui::rrect(s, cx, cy, tw, th, 6, fillc);
        o = put_int(b, i + 1);
        uint32_t tc = sel ? (open ? 0x111111 : MID) : open ? LIGHT : 0x3A3D42;
        ui::text(s, cx + 6, cy + 15, b, tc, ui::F_SB);
        if (open) {
            for (int k = 0; k < 3; k++) {
                bool on = k < pr.stars[i];
                uint32_t sc = sel ? (on ? 0x111111 : ui::mixrgb(cs.paint, 0x000000, 0.35f)) : (on ? GOLD : 0x34373C);
                ui::star(s, cx + 22 + k * 7.5f, cy + 11, 3.4f, sc);
            }
        } else {   // a small padlock
            ui::rrect(s, cx + 28, cy + 10, 8, 6, 1.5f, tc);
            ui::ring(s, cx + 32, cy + 9.5f, 2.6f, 1.2f, tc);
        }
    }
    // the car
    int y = 128;
    ui::disc(s, 11, y - 4, 4.5f, cs.paint);
    o = put_str(b, cs.name);
    o = put_str(o, "  ");
    put_str(o, cs.kind);
    int x = ui::text(s, 21, y, b, 0xFFFFFF, ui::F_S);
    if (pr.total() < cs.stars) {
        o = put_str(b, "  needs ");
        o = put_int(o, cs.stars);
        put_str(o, " stars");
        ui::text(s, x, y, b, AMBER, ui::F_S);
    }
    ui::text_r(s, 234, y, "Tab: car", DIM, ui::F_S);
}

// ---------------------------------------------------------------- after a go
void result(const Surf &s, const View &v)
{
    const Game &g = *v.g;
    const Result &r = g.res;
    char b[48];
    bool parked = g.phase == PH_PARKED;
    if (parked) {
        bool perfect = r.perfect;
        ui::text(s, 10, 30, perfect ? "Perfect" : "Parked", perfect ? ACCENT : 0xFFFFFF, ui::F_L);
        for (int k = 0; k < 3; k++) {
            bool on = k < r.stars;
            float t = v.t;
            (void)t;
            if (on) ui::star(s, 166 + k * 24, 22, 9, GOLD);
            else ui::star(s, 166 + k * 24, 22, 9, DIM, 256, true);
        }
        char *o = put_str(b, "Accuracy  ");
        o = put_int(o, (int)r.acc);
        put_str(o, "%");
        ui::text(s, 10, 54, b, LIGHT, ui::F_M);
        o = put_str(b, "Time  ");
        o = put_dec(o, (int)(r.time * 10));
        o = put_str(o, " s   par ");
        o = put_int(o, (int)g.L.par);
        put_str(o, " s");
        ui::text(s, 10, 74, b, r.time <= g.L.par ? LIGHT : AMBER, ui::F_M);
        if (r.curbs || r.cones) {
            o = b;
            if (r.curbs) { o = put_int(o, r.curbs); o = put_str(o, r.curbs == 1 ? " kerb touched  " : " kerbs touched  "); }
            if (r.cones) { o = put_int(o, r.cones); o = put_str(o, r.cones == 1 ? " cone hit" : " cones hit"); }
            ui::text(s, 10, 94, b, AMBER, ui::F_S);
        } else if (v.new_best) ui::text(s, 10, 94, "New best", ACCENT, ui::F_SB);
        else {
            const Progress &pr = *v.pr;
            o = put_str(b, "Best  ");
            o = put_int(o, pr.stars[g.level]);
            o = put_str(o, pr.stars[g.level] == 1 ? " star, " : " stars, ");
            put_dec(o, pr.best_cs[g.level] / 10);
            o = b + strlen(b);
            put_str(o, " s");
            ui::text(s, 10, 94, b, MID, ui::F_S);
        }
        ui::text(s, 10, 126, g.level + 1 < NLEVELS ? "Enter next    Del again    ` levels" : "Enter again    ` levels", MID, ui::F_S);
    } else {
        ui::text(s, 10, 30, "Crashed", RED, ui::F_L);
        static const char *WHY[] = {"", "You hit a car.", "You hit the wall.", "You hit a column.", "Into the hedge.", "You hit a tree.",
                                    "You hit a post.", "You hit a bin.", "You left the lot."};
        ui::text(s, 10, 56, r.why < 9 ? WHY[r.why] : "", 0xFFFFFF, ui::F_M);
        ui::text(s, 10, 78, "Slow down near things: the sensors", MID, ui::F_S);
        ui::text(s, 10, 92, "beep faster as you get closer.", MID, ui::F_S);
        ui::text(s, 10, 126, "Enter again    ` levels", MID, ui::F_S);
    }
}

}  // namespace

int Progress::total() const
{
    int n = 0;
    for (int i = 0; i < NLEVELS; i++) n += stars[i];
    return n;
}
bool Progress::open(int level) const { return level < 3 || stars[level - 1] > 0 || stars[level] > 0; }
int Progress::need(int level) const { return open(level) ? 0 : 1; }

void init() { s_icon.c = s_ic, s_icon.a = s_ia; }

void draw(uint16_t *fb, const View &v)
{
    Surf s{fb, W, 0, H};
    ui::fill(s, 0, 0, W, H, BG);
    if (v.mode == MODE_MENU) menu(s, v);
    else {
        if (s_icon_car != v.g->car) {
            s_icon_car = v.g->car;
            make_car(s_icon, PLAYER[v.g->car].model, PLAYER[v.g->car].paint, 24);
        }
        if (v.mode == MODE_PLAY) play(s, v);
        else result(s, v);
    }
    if (v.toast) {
        int w = ui::text_w(v.toast, ui::F_SB) + 20;
        ui::rrect(s, W / 2 - w / 2, H / 2 - 14, w, 26, 8, 0x000000, 220);
        ui::text_c(s, W / 2, H / 2 + 4, v.toast, 0xFFFFFF, ui::F_SB);
    }
    if (v.cyd_fps < 0 && v.mode == MODE_MENU) {
        // nothing on the CYD: say so quietly, top left of the grid
    }
}

}  // namespace dash
