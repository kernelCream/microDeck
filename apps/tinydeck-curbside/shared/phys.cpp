#include "phys.h"
#include <string.h>

namespace cb {

namespace {

constexpr float G = 9.81f, CG_H = 0.55f, MU = 0.95f;
constexpr float CUT = 0.3f;                       // the car's rounded corners
constexpr float TIRE_HL = 0.31f, TIRE_HW = 0.1f;
constexpr float CONE_R = 0.17f, CONE_M = 2.0f;

inline float inertia(const CarSpec &s) { return s.mass * (4 * s.hl * s.hl + 4 * s.hw * s.hw) / 12 * 0.95f; }

// ---- convex shapes as point lists
int box_pts(const Frame &f, float hx, float hy, float cut, V2 *o)
{
    if (cut < 0.001f) {
        o[0] = f.to_world(hx, hy); o[1] = f.to_world(-hx, hy); o[2] = f.to_world(-hx, -hy); o[3] = f.to_world(hx, -hy);
        return 4;
    }
    o[0] = f.to_world(hx, hy - cut); o[1] = f.to_world(hx - cut, hy);
    o[2] = f.to_world(-hx + cut, hy); o[3] = f.to_world(-hx, hy - cut);
    o[4] = f.to_world(-hx, -hy + cut); o[5] = f.to_world(-hx + cut, -hy);
    o[6] = f.to_world(hx - cut, -hy); o[7] = f.to_world(hx, -hy + cut);
    return 8;
}
inline int shape_pts(const Shape &s, V2 *o, float grow = 0) { return box_pts(s.f, s.hx + grow, s.hy + grow, s.r, o); }

struct Hit {
    V2 n;        // from the other thing towards the car (the way to push the car)
    float depth;
    V2 p;        // where
};

void project(const V2 *P, int n, V2 ax, float &mn, float &mx)
{
    mn = mx = dot(P[0], ax);
    for (int i = 1; i < n; i++) {
        float d = dot(P[i], ax);
        if (d < mn) mn = d;
        if (d > mx) mx = d;
    }
}
V2 centroid(const V2 *P, int n)
{
    V2 c;
    for (int i = 0; i < n; i++) c += P[i];
    return c * (1.0f / n);
}

// A (the car, or a tyre) against B: separating axes
bool sat(const V2 *A, int na, const V2 *B, int nb, Hit &h)
{
    float best = 1e9f;
    V2 bn;
    int owner = 0;
    for (int pass = 0; pass < 2; pass++) {
        const V2 *P = pass ? B : A;
        int np = pass ? nb : na;
        for (int i = 0; i < np; i++) {
            V2 e = P[(i + 1) % np] - P[i];
            float l = len(e);
            if (l < 1e-6f) continue;
            V2 ax(-e.y / l, e.x / l);
            float a0, a1, b0, b1;
            project(A, na, ax, a0, a1);
            project(B, nb, ax, b0, b1);
            float o = fmn(a1 - b0, b1 - a0);
            if (o <= 0) return false;
            if (o < best) best = o, bn = ax, owner = pass;
        }
    }
    if (dot(centroid(A, na) - centroid(B, nb), bn) < 0) bn = bn * -1.0f;
    V2 sum;
    int k = 0;
    if (owner == 1) {   // a face of B: the points of A deepest into it
        float mn = 1e9f;
        for (int i = 0; i < na; i++) mn = fmn(mn, dot(A[i], bn));
        for (int i = 0; i < na; i++) if (dot(A[i], bn) < mn + 0.02f) sum += A[i], k++;
    } else {            // a face of A: the points of B deepest into A
        float mx = -1e9f;
        for (int i = 0; i < nb; i++) mx = fmx(mx, dot(B[i], bn));
        for (int i = 0; i < nb; i++) if (dot(B[i], bn) > mx - 0.02f) sum += B[i], k++;
    }
    h.n = bn;
    h.depth = best;
    h.p = sum * (1.0f / (k ? k : 1));
    return true;
}

// a polygon A against a circle
bool poly_circle(const V2 *A, int na, V2 c, float r, Hit &h)
{
    float area = 0;
    for (int i = 0; i < na; i++) area += cross(A[i], A[(i + 1) % na]);
    bool inside = true;
    float best = 1e9f;
    V2 q;
    for (int i = 0; i < na; i++) {
        V2 a = A[i], b = A[(i + 1) % na], e = b - a;
        float side = cross(e, c - a);
        if (side * area < 0) inside = false;
        float l2 = dot(e, e);
        float t = l2 > 1e-9f ? clampf(dot(c - a, e) / l2, 0, 1) : 0;
        V2 p = a + e * t;
        float d = len(c - p);
        if (d < best) best = d, q = p;
    }
    if (!inside && best >= r) return false;
    V2 d = inside ? c - q : q - c;
    float l = len(d);
    h.n = l > 1e-6f ? d * (1 / l) : V2(1, 0);
    h.depth = inside ? r + best : r - best;
    h.p = q;
    return true;
}

// the car against something that doesn't move
void resolve_static(Car &c, const Hit &h, float e, float mu)
{
    const CarSpec &s = *c.spec;
    float m = s.mass, I = inertia(s);
    V2 r = h.p - V2(c.x, c.y);
    V2 vp(c.vx - c.w * r.y, c.vy + c.w * r.x);
    float vn = dot(vp, h.n);
    if (vn < 0) {
        float rn = cross(r, h.n);
        float j = -(1 + e) * vn / (1 / m + rn * rn / I);
        c.vx += h.n.x * j / m, c.vy += h.n.y * j / m, c.w += rn * j / I;
        vp = V2(c.vx - c.w * r.y, c.vy + c.w * r.x);
        V2 t = vp - h.n * dot(vp, h.n);
        float vt = len(t);
        if (vt > 1e-5f) {
            t = t * (1 / vt);
            float rt = cross(r, t);
            float jt = fmn(vt / (1 / m + rt * rt / I), mu * j);
            c.vx -= t.x * jt / m, c.vy -= t.y * jt / m, c.w -= rt * jt / I;
        }
    }
    float corr = fmx(h.depth - 0.002f, 0) * 0.8f;
    c.x += h.n.x * corr, c.y += h.n.y * corr;
}

void tire_pts(const Car &c, int i, V2 *o)
{
    V2 wp[4];
    wheel_pos(c, wp);
    box_pts(Frame(wp[i].x, wp[i].y, c.a + c.wa[i]), TIRE_HL, TIRE_HW, 0, o);
}

void collide(World &W)
{
    Car &c = W.car;
    const Level &L = *W.L;
    const CarSpec &s = *c.spec;
    float cbr = sqrtf(s.hl * s.hl + s.hw * s.hw);
    V2 body[8], P[8];
    car_outline(c, body);
    for (int k = 0; k < L.ns; k++) {
        const Shape &sh = L.s[k];
        float dx = sh.f.x - c.x, dy = sh.f.y - c.y, reach = sh.br + cbr + 0.3f;
        if (dx * dx + dy * dy > reach * reach) continue;
        Hit h;
        if (sh.what == W_CURB) {   // kerbs stop the tyres
            int n = shape_pts(sh, P);
            for (int i = 0; i < 4; i++) {
                V2 T[4];
                tire_pts(c, i, T);
                if (!sat(T, 4, P, n, h)) continue;
                V2 r = h.p - V2(c.x, c.y);
                float vn = dot(V2(c.vx - c.w * r.y, c.vy + c.w * r.x), h.n);
                c.curb = true;
                c.curb_v = fmx(c.curb_v, -vn);
                resolve_static(c, h, 0.05f, 0.4f);
                car_outline(c, body);
            }
            continue;
        }
        bool hit;
        if (sh.type == SH_CIRCLE) hit = poly_circle(body, 8, V2(sh.f.x, sh.f.y), sh.r, h);
        else hit = sat(body, 8, P, shape_pts(sh, P), h);
        if (!hit) continue;
        V2 r = h.p - V2(c.x, c.y);
        float vn = dot(V2(c.vx - c.w * r.y, c.vy + c.w * r.x), h.n);
        if (h.depth > 0.003f) c.solid = true;
        if (-vn > c.hit_v || c.hit_v == 0) {
            c.hit_v = fmx(c.hit_v, -vn);
            c.hit_what = sh.what;
            c.hit_x = h.p.x, c.hit_y = h.p.y;
        }
        resolve_static(c, h, sh.what == W_CAR ? 0.18f : sh.what == W_HEDGE ? 0.02f : 0.08f, 0.35f);
        car_outline(c, body);
    }
    // cones: light things the car shoves
    float m = s.mass, I = inertia(s);
    for (int k = 0; k < W.ncone; k++) {
        Cone &q = W.cone[k];
        float dx = q.x - c.x, dy = q.y - c.y;
        if (dx * dx + dy * dy > (cbr + 0.5f) * (cbr + 0.5f)) continue;
        Hit h;
        if (!poly_circle(body, 8, V2(q.x, q.y), CONE_R, h)) continue;
        V2 r = h.p - V2(c.x, c.y);
        V2 vp(c.vx - c.w * r.y, c.vy + c.w * r.x);
        float vn = dot(vp - V2(q.vx, q.vy), h.n);
        if (vn < 0) {
            float rn = cross(r, h.n);
            float j = -(1 + 0.3f) * vn / (1 / m + rn * rn / I + 1 / CONE_M);
            c.vx += h.n.x * j / m, c.vy += h.n.y * j / m, c.w += rn * j / I;
            q.vx -= h.n.x * j / CONE_M, q.vy -= h.n.y * j / CONE_M;
            float kick = j / CONE_M;
            q.w += cross(h.n, vp) * 2.0f;
            if (kick > 1.1f && !q.down) { q.down = true; q.a = atan2f(-h.n.y, -h.n.x); }
        }
        q.x -= h.n.x * h.depth, q.y -= h.n.y * h.depth;
        if (!q.touched) c.cone_hit = true;
        q.touched = true;
    }
}

void cones_step(World &W, float h)
{
    const Level &L = *W.L;
    V2 P[8];
    for (int k = 0; k < W.ncone; k++) {
        Cone &q = W.cone[k];
        float v = sqrtf(q.vx * q.vx + q.vy * q.vy);
        if (v > 1e-4f) {
            float dv = (q.down ? 0.55f : 0.4f) * G * h;
            float k2 = v > dv ? (v - dv) / v : 0;
            q.vx *= k2, q.vy *= k2;
        }
        q.w *= expf(-2.5f * h);
        q.x += q.vx * h, q.y += q.vy * h;
        q.a += q.w * h;
        for (int i = 0; i < L.ns; i++) {
            const Shape &sh = L.s[i];
            if (sh.what == W_CURB) continue;
            float dx = sh.f.x - q.x, dy = sh.f.y - q.y, reach = sh.br + 0.3f;
            if (dx * dx + dy * dy > reach * reach) continue;
            Hit hh;
            bool hit;
            if (sh.type == SH_CIRCLE) {
                float d = sqrtf(dx * dx + dy * dy);
                hit = d < sh.r + CONE_R;
                if (hit) { hh.n = d > 1e-6f ? V2(-dx / d, -dy / d) : V2(1, 0); hh.depth = sh.r + CONE_R - d; }
            } else {
                // the circle against the box: push the cone out (the box's view of it)
                hit = poly_circle(P, shape_pts(sh, P), V2(q.x, q.y), CONE_R, hh);
                if (hit) hh.n = hh.n * -1.0f;   // from the box to the cone
            }
            if (!hit) continue;
            q.x += hh.n.x * hh.depth, q.y += hh.n.y * hh.depth;
            float vn = q.vx * hh.n.x + q.vy * hh.n.y;
            if (vn < 0) q.vx -= hh.n.x * vn * 1.3f, q.vy -= hh.n.y * vn * 1.3f;
        }
    }
}

void substep(World &W, float h)
{
    Car &c = W.car;
    const CarSpec &s = *c.spec;
    const float m = s.mass, I = inertia(s);
    V2 fwd = dir(c.a), right = perp(fwd);
    c.u = c.vx * fwd.x + c.vy * fwd.y;
    // the front wheels, Ackermann: the inner one turns further
    float d = c.steer * s.lock;
    c.wa[0] = c.wa[1] = d;
    c.wa[2] = c.wa[3] = 0;
    if (fabsf(d) > 1e-4f) {
        float R = s.wb / tanf(fabsf(d));
        float din = atanf(s.wb / (R - s.track / 2)), dout = atanf(s.wb / (R + s.track / 2));
        if (d > 0) c.wa[0] = dout, c.wa[1] = din;
        else c.wa[0] = -din, c.wa[1] = -dout;
    }
    // the loads on the tyres
    float xf = s.ax + s.wb / 2, xr = s.ax - s.wb / 2;
    float ff = -xr / s.wb;
    float fz_f = m * G * ff - m * c.af * CG_H / s.wb;
    float fz_r = m * G - fz_f;
    float dl = m * c.ar * CG_H / s.track;
    float Fz[4] = {fz_f / 2 + dl * ff, fz_f / 2 - dl * ff, fz_r / 2 + dl * (1 - ff), fz_r / 2 - dl * (1 - ff)};
    for (float &z : Fz) z = fmx(z, 0.04f * m * G);
    // the engine through the gearbox
    c.torque += (c.thr - c.torque) * (1 - expf(-h / 0.12f));
    float drive = 0;
    const float creep = 0.07f * m * G;
    if (!c.hold && c.gear == G_D) {
        float cr = c.u < 0 ? 1 : clampf(1 - c.u / 1.3f, 0, 1);
        float eng = c.torque * fmn(s.fmax, s.power / fmx(c.u, 1.0f));
        drive = creep * cr * (1 - c.torque) + eng;
        if (c.u > 1.5f && c.torque < 0.05f) drive -= 0.012f * m * G;
    } else if (!c.hold && c.gear == G_R) {
        float u = -c.u;
        float cr = u < 0 ? 1 : clampf(1 - u / 1.1f, 0, 1);
        float eng = u > 5.0f ? 0 : c.torque * fmn(s.fmax * 0.8f, s.power * 0.4f / fmx(u, 1.0f));
        drive = -(creep * cr * (1 - c.torque) + eng);
    }
    float share[4];
    switch (s.drive) {
        case D_RWD: share[0] = share[1] = 0, share[2] = share[3] = 0.5f; break;
        case D_AWD: share[0] = share[1] = 0.2f, share[2] = share[3] = 0.3f; break;
        default: share[0] = share[1] = 0.5f, share[2] = share[3] = 0; break;
    }
    bool locked = c.hold || c.gear == G_P;
    V2 Ft;
    float T = 0;
    float skid_max = 0;
    for (int i = 0; i < 4; i++) {
        float px = i < 2 ? xf : xr, py = (i & 1) ? s.track / 2 : -s.track / 2;
        V2 r = fwd * px + right * py;
        V2 vp(c.vx - c.w * r.y, c.vy + c.w * r.x);
        V2 wd = dir(c.a + c.wa[i]), wn = perp(wd);
        float ul = dot(vp, wd), ut = dot(vp, wn);
        float mi = Fz[i] / G;
        float k = fmn(17 * Fz[i] / fmx(fabsf(ul), 0.5f), 0.5f * mi / h);
        float fy = -ut * k;
        float fd = drive * share[i];
        float cap = c.brk * Fz[i] * (i < 2 ? 1.15f : 0.85f) + 0.013f * Fz[i];
        if (locked) cap = fmx(cap, 1.2f * Fz[i]);
        float need = -ul * mi / h * 0.5f - fd;
        float fx = fd + clampf(need, -cap, cap);
        float fm = MU * Fz[i], f2 = fx * fx + fy * fy, sk = 0;
        if (f2 > fm * fm) {
            float k2 = fm / sqrtf(f2);
            fx *= k2, fy *= k2;
            sk = 1 - k2;
        }
        c.skid[i] += (clampf(sk * 3, 0, 1) - c.skid[i]) * 0.05f;
        skid_max = fmx(skid_max, sk);
        V2 F = wd * fx + wn * fy;
        Ft += F;
        T += cross(r, F);
    }
    float v = sqrtf(c.vx * c.vx + c.vy * c.vy);
    Ft -= V2(c.vx, c.vy) * (0.4f * v);
    c.vx += Ft.x / m * h, c.vy += Ft.y / m * h;
    c.w += T / I * h;
    // what the body feels: the weight shifting, the springs
    float k1 = 1 - expf(-h / 0.06f);
    c.af += (dot(Ft, fwd) / m - c.af) * k1;
    c.ar += (dot(Ft, right) / m - c.ar) * k1;
    const float ks = 75, cs = 6.0f;
    c.ofv += (-ks * c.of - cs * c.ofv - c.af * 1.3f) * h;
    c.orv += (-ks * c.or_ - cs * c.orv - c.ar * 1.1f) * h;
    c.of += c.ofv * h;
    c.or_ += c.orv * h;
    c.x += c.vx * h, c.y += c.vy * h;
    c.a = wrap(c.a + c.w * h);
    c.roll_ang += c.u / 0.31f * h;
    collide(W);
    cones_step(W, h);
}

// rays for the sensors
float ray_poly(V2 o, V2 d, const V2 *P, int n, float best)
{
    for (int i = 0; i < n; i++) {
        V2 a = P[i], e = P[(i + 1) % n] - a;
        float den = cross(d, e);
        if (fabsf(den) < 1e-9f) continue;
        V2 w = a - o;
        float t = cross(w, e) / den, s = cross(w, d) / den;
        if (t >= 0 && t < best && s >= 0 && s <= 1) best = t;
    }
    return best;
}
float ray_circle(V2 o, V2 d, V2 c, float r, float best)
{
    V2 w = c - o;
    float b = dot(w, d), q = dot(w, w) - r * r;
    if (q < 0) return 0;
    float disc = b * b - q;
    if (disc < 0) return best;
    float t = b - sqrtf(disc);
    return t >= 0 && t < best ? t : best;
}

}  // namespace

void car_outline(const Car &c, V2 out[8], float grow)
{
    box_pts(Frame(c.x, c.y, c.a), c.spec->hl + grow, c.spec->hw + grow, CUT, out);
}

void wheel_pos(const Car &c, V2 out[4])
{
    const CarSpec &s = *c.spec;
    Frame f(c.x, c.y, c.a);
    float xf = s.ax + s.wb / 2, xr = s.ax - s.wb / 2, t = s.track / 2;
    out[0] = f.to_world(xf, -t);
    out[1] = f.to_world(xf, t);
    out[2] = f.to_world(xr, -t);
    out[3] = f.to_world(xr, t);
}

void world_init(World &w, const Level &L, const CarSpec &spec)
{
    memset(&w, 0, sizeof w);
    w.L = &L;
    Car &c = w.car;
    c.spec = &spec;
    c.x = L.sx, c.y = L.sy, c.a = L.sa;
    c.gear = G_D;
    c.hold = true;
    c.rpm = 780;
    w.ncone = L.ncone;
    for (int i = 0; i < L.ncone; i++) {
        Cone &q = w.cone[i];
        q.x = q.x0 = L.cone[i].x;
        q.y = q.y0 = L.cone[i].y;
    }
}

bool shift(World &w, uint8_t gear)
{
    Car &c = w.car;
    if (c.gear == gear) return true;
    if (fabsf(c.u) > 0.35f && (gear == G_R || c.gear == G_R || gear == G_P)) return false;
    c.gear = gear;
    if (gear == G_D || gear == G_R) c.hold = c.hold || fabsf(c.u) < 0.05f;
    return true;
}

void step(World &W, const Pedals &p, float dt)
{
    Car &c = W.car;
    c.hit_v = 0;
    c.solid = c.curb = c.cone_hit = false;
    c.curb_v = 0;
    // the pedals: a key pressed is a foot going down, not a switch (a tap is a touch of throttle)
    c.thr = p.gas ? fmn(1, c.thr + dt * 1.3f) : fmx(0, c.thr - dt * 5);
    c.brk = p.brake ? fmn(1, c.brk + dt * 5) : fmx(0, c.brk - dt * 8);
    // the steering wheel: turned while held; it comes back by itself as the car rolls (more going forward)
    float rate = p.fine ? 0.8f : 1.8f;
    if (p.left != p.right) c.steer = clampf(c.steer + (p.right ? rate : -rate) * dt, -1, 1);
    else if (fabsf(c.u) > 0.05f) {
        float back = dt * (c.u > 0 ? 1.1f : 0.45f) * fmn(fabsf(c.u) / 2.5f, 1);
        c.steer = c.steer > 0 ? fmx(0, c.steer - back) : fmn(0, c.steer + back);
    }
    // Auto Hold: on when braked to a stop, off when the accelerator goes down
    float v = sqrtf(c.vx * c.vx + c.vy * c.vy);
    if (c.hold && c.thr > 0.02f && (c.gear == G_D || c.gear == G_R)) c.hold = false;
    if (!c.hold && c.brk > 0.3f && v < 0.05f && fabsf(c.w) < 0.05f) c.hold = true;
    int n = (int)(dt * 480 + 0.5f);
    if (n < 1) n = 1;
    if (n > 24) n = 24;
    float h = dt / n;
    for (int i = 0; i < n; i++) substep(W, h);
    // the engine's revs (for the sound and the dial)
    float wheel = fabsf(c.u) * 30.8f;
    float ratio = fabsf(c.u) < 5.5f ? 13.5f : fabsf(c.u) < 10 ? 8.2f : 5.6f;
    float target;
    if (c.gear == G_N || c.gear == G_P) target = 780 + c.thr * 4200;
    else target = fmx(780, wheel * ratio) + c.torque * 1700 * (1 - clampf(fabsf(c.u) / 6, 0, 1));
    c.rpm += (target - c.rpm) * (1 - expf(-dt / 0.15f));
}

void sensors(const World &w, float out[8], float range)
{
    const Car &c = w.car;
    const CarSpec &s = *c.spec;
    const Level &L = *w.L;
    Frame f(c.x, c.y, c.a);
    static const float SY[4] = {-0.8f, -0.3f, 0.3f, 0.8f}, SA[4] = {-0.75f, -0.18f, 0.18f, 0.75f};
    V2 P[8];
    for (int i = 0; i < 8; i++) {
        bool rear = i >= 4;
        int j = i & 3;
        float lx = rear ? -s.hl + 0.05f : s.hl - 0.05f, ly = SY[j] * s.hw;
        if (j == 0 || j == 3) lx += rear ? 0.25f : -0.25f;
        V2 o = f.to_world(lx, ly);
        float best = range;
        for (int k = -1; k <= 1; k++) {
            float la = SA[j] + k * 0.22f;
            V2 d = f.vec_world(rear ? -cosf(la) : cosf(la), sinf(la));
            for (int q = 0; q < L.ns; q++) {
                const Shape &sh = L.s[q];
                if (sh.what == W_CURB) continue;
                float dx = sh.f.x - o.x, dy = sh.f.y - o.y, reach = sh.br + range;
                if (dx * dx + dy * dy > reach * reach) continue;
                if (sh.type == SH_CIRCLE) best = ray_circle(o, d, V2(sh.f.x, sh.f.y), sh.r, best);
                else best = ray_poly(o, d, P, shape_pts(sh, P), best);
            }
            for (int q = 0; q < w.ncone; q++) best = ray_circle(o, d, V2(w.cone[q].x, w.cone[q].y), CONE_R, best);
        }
        out[i] = best;
    }
}

bool pose_hits(const Level &L, const CarSpec &spec, float x, float y, float a, float grow, bool kerbs, const uint16_t *only, int nonly)
{
    V2 body[8], P[8];
    box_pts(Frame(x, y, a), spec.hl + grow, spec.hw + grow, CUT, body);
    float cbr = sqrtf(spec.hl * spec.hl + spec.hw * spec.hw) + grow;
    Hit h;
    int n = only ? nonly : L.ns;
    for (int kk = 0; kk < n; kk++) {
        const Shape &sh = L.s[only ? only[kk] : kk];
        if (!kerbs && sh.what == W_CURB) continue;
        float dx = sh.f.x - x, dy = sh.f.y - y, reach = sh.br + cbr;
        if (dx * dx + dy * dy > reach * reach) continue;
        if (sh.type == SH_CIRCLE ? poly_circle(body, 8, V2(sh.f.x, sh.f.y), sh.r, h) : sat(body, 8, P, shape_pts(sh, P), h)) return true;
    }
    for (int k = 0; k < L.ncone; k++) {
        float dx = L.cone[k].x - x, dy = L.cone[k].y - y;
        if (dx * dx + dy * dy < (cbr + 0.3f) * (cbr + 0.3f) && poly_circle(body, 8, V2(L.cone[k].x, L.cone[k].y), CONE_R + 0.05f, h)) return true;
    }
    return false;
}

}  // namespace cb
