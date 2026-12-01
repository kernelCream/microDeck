#include "gfx.h"
#include "material.h"
#include <string.h>
#include <stdlib.h>


// ================================================================ colours
uint16_t gfx::rgb565(uint32_t c) { return (uint16_t)(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)); }
static inline uint16_t swap16(uint16_t c) { return (uint16_t)(c << 8 | c >> 8); }
static inline uint32_t mix_rgb(uint32_t a, uint32_t b, int k)   // k 0..256 toward b
{
    int r = ((a >> 16) & 255) + ((((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * k) >> 8);
    int g = ((a >> 8) & 255) + ((((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * k) >> 8);
    int bl = (a & 255) + ((((int)(b & 255) - (int)(a & 255)) * k) >> 8);
    return (uint32_t)(r << 16 | g << 8 | bl);
}
// richer colours: push each away from its grey by k/256
static inline uint32_t sat_rgb(uint32_t a, int k)
{
    int r = (a >> 16) & 255, gg = (a >> 8) & 255, b = a & 255;
    int y = (r * 77 + gg * 150 + b * 29) >> 8;
    r = y + (((r - y) * k) >> 8); gg = y + (((gg - y) * k) >> 8); b = y + (((b - y) * k) >> 8);
    r = r < 0 ? 0 : r > 255 ? 255 : r; gg = gg < 0 ? 0 : gg > 255 ? 255 : gg; b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (uint32_t)(r << 16 | gg << 8 | b);
}
static const int SAT = 330;   // how much richer than the catalogue's colours
static inline uint32_t scale_rgb(uint32_t a, int k)   // k 0..256 (to 384: brighter)
{
    int r = (((a >> 16) & 255) * k) >> 8, g = (((a >> 8) & 255) * k) >> 8, b = ((a & 255) * k) >> 8;
    r = r > 255 ? 255 : r; g = g > 255 ? 255 : g; b = b > 255 ? 255 : b;
    return (uint32_t)(r << 16 | g << 8 | b);
}

// ================================================================ the clump's core (in RAM: it gets painted)
CoreMesh CORE;
void CoreMesh::build(uint32_t ca, uint32_t cb)
{
    const int SL = 12, ST = 7;
    const float PI = 3.14159265f;
    int nvv = 0, ntt = 0;
    V3 fv[96];
    fv[nvv++] = V3(0, -1, 0);
    for (int j = 1; j < ST; j++) {
        float lat = -PI / 2 + PI * j / ST;
        for (int k = 0; k < SL; k++) {
            float a = 2 * PI * (k + (j & 1) * 0.5f) / SL;
            fv[nvv++] = V3(cosf(lat) * cosf(a), sinf(lat), cosf(lat) * sinf(a));
        }
    }
    int top = nvv;
    fv[nvv++] = V3(0, 1, 0);
    for (int i = 0; i < nvv; i++) v[i] = MV{(int16_t)lrintf(fv[i].x * 32000), (int16_t)lrintf(fv[i].y * 32000), (int16_t)lrintf(fv[i].z * 32000)};
    auto add = [&](int a, int b, int c, uint32_t col) {
        V3 n = norm(cross(fv[b] - fv[a], fv[c] - fv[a]));
        if (dot(n, fv[a] + fv[b] + fv[c]) < 0) { int k = b; b = c; c = k; n = -n; }
        MT &t = this->t[ntt++];
        t.a = (uint8_t)a; t.b = (uint8_t)b; t.c = (uint8_t)c;
        t.n[0] = (int8_t)lrintf(n.x * 127); t.n[1] = (int8_t)lrintf(n.y * 127); t.n[2] = (int8_t)lrintf(n.z * 127);
        t.col = gfx::rgb565(col);
    };
    auto colour = [&](int j, int k) { return ((j + (k / 2)) & 1) ? ca : cb; };
    for (int k = 0; k < SL; k++) add(0, 1 + k, 1 + (k + 1) % SL, colour(0, k));
    for (int j = 0; j + 1 < ST - 1; j++)
        for (int k = 0; k < SL; k++) {
            int a = 1 + j * SL + k, a1 = 1 + j * SL + (k + 1) % SL, b = a + SL, b1 = a1 + SL;
            uint32_t c = colour(j + 1, k);
            if (j & 1) { add(a, b1, b, c); add(a, a1, b1, c); }
            else { add(a, a1, b, c); add(a1, b1, b, c); }
        }
    int lr = 1 + (ST - 2) * SL;
    for (int k = 0; k < SL; k++) add(lr + k, lr + (k + 1) % SL, top, colour(ST, k));
    m.v = v; m.t = t; m.nv = (uint16_t)nvv; m.nt = (uint16_t)ntt; m.k = 1 / 32000.0f; m.mr = nullptr; m.nmr = 0;
    for (int i = 0; i < ntt; i++) orig[i] = t[i].col;
}
void CoreMesh::reset() { for (int i = 0; i < m.nt; i++) t[i].col = orig[i]; }

// ================================================================ the camera
void Camera::look(const V3 &e, const V3 &at)
{
    eye = e;
    f = norm(at - e);
    r = cross(f, V3(0, 1, 0));
    if (len2(r) < 1e-8f) r = V3(1, 0, 0);
    r = norm(r);
    u = cross(r, f);
}
bool Camera::project(const V3 &p, float &sx, float &sy, float &z) const
{
    V3 v = to_view(p);
    z = v.z;
    if (z < nearz) return false;
    float k = F / z;
    sx = SCR_W * 0.5f + v.x * k;
    sy = SCR_H * 0.5f - v.y * k;
    return true;
}

// ================================================================ a frame
namespace {
struct STri { int16_t x[3], y[3]; uint32_t z[3]; uint16_t col, tex; };   // x,y 12.4 fixed; col big-endian; tex: TexTri or 0xFFFF (28 bytes)
// a patterned triangle: the pattern's coordinates at its corners (in pattern cells), its four colours
struct TexTri { float s[3], t[3]; uint16_t c[4]; uint8_t kind; };
struct VV { V3 v; float s, t; };   // a view-space corner and where it is in the pattern
struct Row {
    float ux, uz, dux, duz;    // the ground under each pixel of the row (metres)
    float dist;                // how far that ground is
    uint16_t sky;              // big-endian, for rows that see no ground
    uint8_t ground, fogk;      // fogk 0..255
};
struct Shadow { float x, z, r; uint8_t k; };

STri *s_tri;
int s_nt, s_drop, s_maxtri;
TexTri *s_tex;
int s_ntex, s_maxtex;
bool s_textures = true;
Spark *s_spark;
int s_nspark, s_maxspark;
Shadow s_shadow[MAXSHADOW];
int s_nshadow;
Row s_row[SCR_H];
Camera s_cam;
const LevelDef *s_L;
float s_t;
uint32_t s_fog;
V3 s_light, s_fill;
const World *s_W;
int s_ndec;

const float GUARD = 1800;   // pixels from the centre that 12.4 fixed can still hold

// depth: 1/z, scaled so the near plane is 2^30 (32 bits: the whole room stays in order from a few mm away)
inline uint32_t zq(float z) { float k = s_cam.nearz * 1073741824.0f / z; return (uint32_t)(k > 1073741824.0f ? 1073741824.0f : k < 2 ? 2 : k); }

void emit(const VV *pv, int n, uint16_t col, const TexTri *tt)
{
    // pv: view-space polygon (already clipped): a fan
    float sx[8], sy[8];
    uint32_t sz[8];
    for (int i = 0; i < n; i++) {
        float k = s_cam.F / pv[i].v.z;
        sx[i] = SCR_W * 0.5f + pv[i].v.x * k;
        sy[i] = SCR_H * 0.5f - pv[i].v.y * k;
        sz[i] = zq(pv[i].v.z);
    }
    for (int i = 1; i + 1 < n; i++) {
        int a = 0, b = i, c = i + 1;
        float ymin = fminf(sy[a], fminf(sy[b], sy[c])), ymax = fmaxf(sy[a], fmaxf(sy[b], sy[c]));
        float xmin = fminf(sx[a], fminf(sx[b], sx[c])), xmax = fmaxf(sx[a], fmaxf(sx[b], sx[c]));
        if (xmax < 0 || xmin > SCR_W || ymax < 0 || ymin > SCR_H) continue;
        int r0 = (int)ceilf(ymin - 0.5f), r1 = (int)ceilf(ymax - 0.5f) - 1;
        if (r0 < 0) r0 = 0;
        if (r1 > SCR_H - 1) r1 = SCR_H - 1;
        if (r1 < r0) continue;
        if (xmax - xmin < 0.5f && r1 == r0 && (int)ceilf(xmin - 0.5f) == (int)ceilf(xmax - 0.5f)) continue;   // covers no pixel centre
        if (s_nt >= s_maxtri) { s_drop++; continue; }
        STri &t = s_tri[s_nt++];
        int idx[3] = {a, b, c};
        for (int k = 0; k < 3; k++) { t.x[k] = (int16_t)lrintf(sx[idx[k]] * 16); t.y[k] = (int16_t)lrintf(sy[idx[k]] * 16); t.z[k] = sz[idx[k]]; }
        t.col = col;
        t.tex = 0xFFFF;
        if (tt && s_ntex < s_maxtex) {
            TexTri &x = s_tex[s_ntex];
            x = *tt;
            for (int k = 0; k < 3; k++) { x.s[k] = pv[idx[k]].s; x.t[k] = pv[idx[k]].t; }
            t.tex = (uint16_t)s_ntex++;
        }
    }
}

// clip a view-space polygon against the near plane and the guard band (the pattern comes along)
int clip_plane(const VV *in, int n, VV *out, int plane)
{
    float g = GUARD / s_cam.F;
    int m = 0;
    for (int i = 0; i < n; i++) {
        const VV &a = in[i], &b = in[(i + 1) % n];
        float da, db;
        switch (plane) {
            case 0: da = a.v.z - s_cam.nearz; db = b.v.z - s_cam.nearz; break;
            case 1: da = a.v.x + g * a.v.z; db = b.v.x + g * b.v.z; break;
            case 2: da = g * a.v.z - a.v.x; db = g * b.v.z - b.v.x; break;
            case 3: da = a.v.y + g * a.v.z; db = b.v.y + g * b.v.z; break;
            default: da = g * a.v.z - a.v.y; db = g * b.v.z - b.v.y; break;
        }
        if (da >= 0) out[m++] = a;
        if ((da >= 0) != (db >= 0)) {
            float t = da / (da - db);
            VV &o = out[m++];
            o.v = a.v + (b.v - a.v) * t; o.s = a.s + (b.s - a.s) * t; o.t = a.t + (b.t - a.t) * t;
        }
        if (m >= 7) break;
    }
    return m;
}
void tri_vv(const VV &a, const VV &b, const VV &c, uint16_t col, const TexTri *tt)
{
    float g = GUARD / s_cam.F;
    bool need = false;
    const VV *p[3] = {&a, &b, &c};
    for (int i = 0; i < 3; i++) {
        const V3 &v = p[i]->v;
        if (v.z < s_cam.nearz || fabsf(v.x) > g * v.z || fabsf(v.y) > g * v.z) need = true;
    }
    if (!need) { VV pv[3] = {a, b, c}; emit(pv, 3, col, tt); return; }
    if (a.v.z < s_cam.nearz && b.v.z < s_cam.nearz && c.v.z < s_cam.nearz) return;
    VV A[8] = {a, b, c}, Bf[8];
    int n = 3;
    for (int pl = 0; pl < 5 && n >= 3; pl++) {
        n = clip_plane(A, n, Bf, pl);
        memcpy(A, Bf, sizeof(VV) * n);
    }
    if (n >= 3) emit(A, n, col, tt);
}
void tri_view(const V3 &a, const V3 &b, const V3 &c, uint16_t col)
{
    VV A{a, 0, 0}, B{b, 0, 0}, Cc{c, 0, 0};
    tri_vv(A, B, Cc, col, nullptr);
}
// the four colours of a patterned triangle: the base (already lit and fogged), two shades, an accent
// q 0..1: how much of the pattern's contrast to show (small on screen: less, so it doesn't shimmer)
void tex_colours(TexTri &tt, const MatDef &md, uint32_t base_lit, int fog, uint32_t fogc, int ki, float q = 1)
{
    auto fin = [&](uint32_t c) { return swap16(gfx::rgb565(mix_rgb(c, fogc, fog))); };
    int qk = (int)(q * 256);
    tt.c[0] = fin(base_lit);
    tt.c[1] = fin(mix_rgb(base_lit, scale_rgb(base_lit, md.k1 * 2), qk));
    tt.c[2] = fin(mix_rgb(base_lit, scale_rgb(base_lit, md.k2 * 2), qk));
    uint32_t acc = md.accent ? scale_rgb(sat_rgb(md.accent, 300), ki * 8) : scale_rgb(base_lit, 300);
    tt.c[3] = fin(mix_rgb(base_lit, acc, qk));
    tt.kind = md.kind;
}
}  // namespace

bool gfx::init()
{
    // as many triangles as the heap allows, up to MAXTRI
    // as many as the heap allows (each tries smaller until it fits)
    for (s_maxtri = MAXTRI; s_maxtri >= 600; s_maxtri -= 200) if ((s_tri = (STri *)malloc(sizeof(STri) * s_maxtri))) break;
    for (s_maxspark = MAXSPARK + 300; s_maxspark >= 64; s_maxspark -= 64) if ((s_spark = (Spark *)malloc(sizeof(Spark) * s_maxspark))) break;
    for (s_maxtex = 256; s_maxtex >= 64; s_maxtex -= 64) if ((s_tex = (TexTri *)malloc(sizeof(TexTri) * s_maxtex))) break;
    if (!s_tri) s_maxtri = 0;
    if (!s_spark) s_maxspark = 0;
    if (!s_tex) s_maxtex = 0;
    return s_tri && s_spark;
}
int gfx::tris() { return s_nt; }
void *gfx::scratch(size_t *n) { *n = sizeof(STri) * s_maxtri; return s_tri; }
void gfx::abandon() { s_nt = s_ntex = s_nspark = 0; }
int gfx::capacity(int what) { return what == 0 ? s_maxtri : what == 1 ? s_maxtex : s_maxspark; }
int gfx::dropped() { return s_drop; }

uint16_t gfx::fogged(uint32_t rgb, float dist)
{
    float k = clampf((dist - s_cam.fog0) / (s_cam.fog1 - s_cam.fog0), 0, 1);
    return rgb565(mix_rgb(rgb, s_fog, (int)(k * k * 256)));
}

void gfx::begin(const Camera &cam, const LevelDef &L, float t)
{
    s_cam = cam;
    s_L = &L;
    s_t = t;
    s_fog = L.fog;
    s_nt = s_drop = s_nspark = s_nshadow = s_ntex = 0;
    s_light = norm(V3(-0.5f, 0.78f, -0.42f));
    s_fill = norm(V3(0.65f, 0.25f, 0.55f));
    // the rows: where each one meets the ground, and the sky above
    for (int y = 0; y < SCR_H; y++) {
        Row &r = s_row[y];
        V3 d0 = cam.f + cam.u * ((SCR_H * 0.5f - (y + 0.5f)) / cam.F);
        float el = d0.y / len(d0);
        uint32_t sky = mix_rgb(L.sky_low, L.sky_top, (int)(clampf(el * 2.2f, 0, 1) * 256));
        if (el < 0.02f) sky = mix_rgb(L.fog, L.sky_low, (int)(clampf(el / 0.02f, 0, 1) * 256));
        r.sky = swap16(rgb565(sky));
        r.ground = 0;
        if (d0.y < -1e-5f && cam.eye.y > 0) {
            float tt = -cam.eye.y / d0.y;
            float dist = tt * len(d0);
            if (dist < cam.farz) {
                V3 c = cam.eye + d0 * tt;
                float k = tt / cam.F;
                r.dux = cam.r.x * k; r.duz = cam.r.z * k;
                r.ux = c.x - r.dux * (SCR_W * 0.5f - 0.5f);
                r.uz = c.z - r.duz * (SCR_W * 0.5f - 0.5f);
                r.dist = dist;
                float fk = clampf((dist - cam.fog0) / (cam.fog1 - cam.fog0), 0, 1);
                r.fogk = (uint8_t)(fk * fk * 255);
                r.ground = 1;
            }
        }
    }
}
void gfx::mesh(const Mesh &m, const M3 &rot, const V3 &pos, float scale, int fog_override, uint16_t tint)
{
    if (!m.nt) return;
    // object -> view in one matrix
    const Camera &c = s_cam;
    M3 V;
    V.m[0] = c.r.x; V.m[1] = c.r.y; V.m[2] = c.r.z;
    V.m[3] = c.u.x; V.m[4] = c.u.y; V.m[5] = c.u.z;
    V.m[6] = c.f.x; V.m[7] = c.f.y; V.m[8] = c.f.z;
    M3 M = mmul3(V, rot);
    V3 tv = mmul(V, pos - c.eye);
    static V3 vv[256], lp[256];
    int nv = m.nv > 256 ? 256 : m.nv;
    float ks = m.k * scale;
    for (int i = 0; i < nv; i++) {
        V3 p(m.v[i].x * ks, m.v[i].y * ks, m.v[i].z * ks);
        lp[i] = p;
        vv[i] = V3(M.m[0] * p.x + M.m[1] * p.y + M.m[2] * p.z + tv.x, M.m[3] * p.x + M.m[4] * p.y + M.m[5] * p.z + tv.y,
                   M.m[6] * p.x + M.m[7] * p.y + M.m[8] * p.z + tv.z);
    }
    // the light, turned into the object's own frame
    V3 lo = mtmul(rot, s_light), lf = mtmul(rot, s_fill);
    float dist = len(pos - c.eye);
    float fk = clampf((dist - c.fog0) / (c.fog1 - c.fog0), 0, 1);
    int fog = fog_override >= 0 ? fog_override : (int)(fk * fk * 256);
    uint32_t fogc = s_fog;
    uint16_t last_in = 0xFFFF, last_out = 0;
    int last_k = -1;
    // patterns: only where a step of the pattern is at least most of a pixel (else it would just shimmer)
    int run = 0;
    bool any_tex = s_textures && m.nmr && s_ntex < s_maxtex;
    float px_per_m = c.F / fmaxf(dot(pos - c.eye, c.f), c.nearz) * scale;
    for (int i = 0; i < m.nt; i++) {
        const MT &t = m.t[i];
        if (t.a >= nv || t.b >= nv || t.c >= nv) continue;
        const V3 &a = vv[t.a], &b = vv[t.b], &cc = vv[t.c];
        // facing away? (the normal in view space against the direction to the camera)
        float nx = t.n[0], ny = t.n[1], nz = t.n[2];
        float vx = M.m[0] * nx + M.m[1] * ny + M.m[2] * nz, vy = M.m[3] * nx + M.m[4] * ny + M.m[5] * nz, vz = M.m[6] * nx + M.m[7] * ny + M.m[8] * nz;
        if (vx * a.x + vy * a.y + vz * a.z >= 0) continue;
        // shade: sun + sky, a little light from below
        // a warm sun, a cool fill from the other side, the sky above, dark below: shapes read as solid
        float ld = (nx * lo.x + ny * lo.y + nz * lo.z) * (1 / 127.0f);
        float lfd = (nx * lf.x + ny * lf.y + nz * lf.z) * (1 / 127.0f);
        float up = ny * (1 / 127.0f);
        float k = 0.36f + 0.70f * (ld > 0 ? ld : 0) + 0.22f * (lfd > 0 ? lfd : 0) + 0.12f * up;
        k = k < 0.22f ? 0.22f : k > 1.3f ? 1.3f : k;
        int ki = (int)(k * 32);
        uint16_t col;
        if (t.col == last_in && ki == last_k) col = last_out;
        else {
            uint32_t base = sat_rgb((uint32_t)((t.col >> 11) << 19 | ((t.col >> 5) & 63) << 10 | (t.col & 31) << 3), SAT);
            uint32_t s = scale_rgb(base, ki * 8);
            if (tint) s = mix_rgb(s, 0xFFFFFF, tint);
            col = swap16(rgb565(mix_rgb(s, fogc, fog)));
            last_in = t.col; last_k = ki; last_out = col;
        }
        if (any_tex) {
            while (run < m.nmr && i >= m.mr[run].t0 + m.mr[run].n) run++;
            if (run < m.nmr && i >= m.mr[run].t0) {
                const MatDef &md = MATS[m.mr[run].mat];
                float cpx = md.cell * px_per_m, mn = PK_MINPX[md.kind];
                if (cpx >= mn * 0.5f) {
                    // the pattern lies on the face: its two coordinates are the object's own, across the face
                    float ax = fabsf(nx), ay = fabsf(ny), az = fabsf(nz);
                    int sa, ta;
                    if (ax >= ay && ax >= az) { sa = 2; ta = 1; }
                    else if (ay >= az) { sa = 0; ta = 2; }
                    else { sa = 0; ta = 1; }
                    float ic = 1 / md.cell;
                    const V3 *P[3] = {&lp[t.a], &lp[t.b], &lp[t.c]};
                    VV q[3];
                    const V3 *Q[3] = {&a, &b, &cc};
                    for (int k2 = 0; k2 < 3; k2++) {
                        const float *pp = &P[k2]->x;
                        q[k2].v = *Q[k2]; q[k2].s = pp[sa] * ic; q[k2].t = pp[ta] * ic;
                    }
                    uint32_t base = sat_rgb((uint32_t)((t.col >> 11) << 19 | ((t.col >> 5) & 63) << 10 | (t.col & 31) << 3), SAT);
                    uint32_t lit = scale_rgb(base, ki * 8);
                    if (tint) lit = mix_rgb(lit, 0xFFFFFF, tint);
                    TexTri tt;
                    tex_colours(tt, md, lit, fog, fogc, ki, clampf((cpx - mn * 0.5f) / (mn * 0.5f), 0, 1));
                    tri_vv(q[0], q[1], q[2], col, &tt);
                    continue;
                }
            }
        }
        tri_view(a, b, cc, col);
    }
}
void gfx::quad(const V3 &a, const V3 &b, const V3 &c, const V3 &d, uint32_t rgb, bool two_sided, int mat)
{
    V3 va = s_cam.to_view(a), vb = s_cam.to_view(b), vc = s_cam.to_view(c), vd = s_cam.to_view(d);
    V3 n = cross(b - a, c - a);
    V3 mid = (a + c) * 0.5f;
    bool front = dot(n, mid - s_cam.eye) < 0;
    if (!front && !two_sided) return;
    V3 nn = norm(front ? n : -n);
    float ld = dot(nn, s_light), lfd = dot(nn, s_fill);
    uint32_t s = scale_rgb(sat_rgb(rgb, 300), (int)((0.5f + 0.42f * (ld > 0 ? ld : 0) + 0.15f * (lfd > 0 ? lfd : 0)) * 256));
    float dist = len(mid - s_cam.eye);
    uint16_t col = swap16(fogged(s, dist));
    if (mat && s_textures && s_ntex + 2 <= s_maxtex) {
        // a wall: the pattern runs along it (s) and up it (t), in its own world coordinates
        const MatDef &md = MATS[mat];
        float ic = 1 / md.cell;
        bool along_x = fabsf(nn.z) > fabsf(nn.x);
        auto st = [&](const V3 &w, const V3 &v) { VV o; o.v = v; o.s = (along_x ? w.x : w.z) * ic; o.t = w.y * ic; return o; };
        TexTri tt;
        float fk = clampf((dist - s_cam.fog0) / (s_cam.fog1 - s_cam.fog0), 0, 1);
        float cpx = md.cell * s_cam.F / fmaxf(dist, s_cam.nearz), mn = PK_MINPX[md.kind];
        if (cpx < mn * 0.5f) { tri_view(va, vb, vc, col); tri_view(va, vc, vd, col); return; }
        tex_colours(tt, md, s, (int)(fk * fk * 256), s_fog, 32, clampf((cpx - mn * 0.5f) / (mn * 0.5f), 0, 1));
        VV A = st(a, va), B = st(b, vb), Cc = st(c, vc), Dd = st(d, vd);
        tri_vv(A, B, Cc, col, &tt);
        tri_vv(A, Cc, Dd, col, &tt);
        return;
    }
    tri_view(va, vb, vc, col);
    tri_view(va, vc, vd, col);
}
void gfx::textures(bool on) { s_textures = on; }
void gfx::disc(const V3 &c, const V3 &n, float r, uint32_t rgb)
{
    V3 a = norm(cross(n, fabsf(n.y) < 0.9f ? V3(0, 1, 0) : V3(1, 0, 0))), b = cross(n, a);
    uint16_t col = swap16(fogged(rgb, len(c - s_cam.eye)));
    V3 vc = s_cam.to_view(c), prev;
    const int N = 12;
    for (int k = 0; k <= N; k++) {
        float an = k * 6.2831853f / N;
        V3 v = s_cam.to_view(c + a * (cosf(an) * r) + b * (sinf(an) * r));
        if (k) tri_view(vc, prev, v, col);
        prev = v;
    }
}
void gfx::shadow(float x, float z, float r, int dark)
{
    if (s_nshadow < MAXSHADOW) s_shadow[s_nshadow++] = {x, z, r, (uint8_t)dark};
}
void gfx::spark(const V3 &p, uint32_t rgb, int size)
{
    if (s_nspark >= s_maxspark) return;
    float sx, sy, z;
    if (!s_cam.project(p, sx, sy, z)) return;
    if (sx < -8 || sx > SCR_W + 8 || sy < -8 || sy > SCR_H + 8) return;
    Spark &s = s_spark[s_nspark++];
    s.x = sx; s.y = sy; s.z = zq(z); s.col = swap16(rgb565(rgb)); s.size = (uint8_t)size;
}
void gfx::dot(const V3 &p, uint32_t rgb, float world_r)
{
    if (s_nspark >= s_maxspark) return;
    float sx, sy, z;
    if (!s_cam.project(p, sx, sy, z)) return;
    if (sx < -2 || sx > SCR_W + 2 || sy < -2 || sy > SCR_H + 2) return;
    Spark &s = s_spark[s_nspark++];
    s.x = sx; s.y = sy; s.z = zq(z);
    float lit = 0.85f;
    s.col = swap16(fogged(scale_rgb(rgb, (int)(lit * 256)), z));
    float pr = world_r * s_cam.F / z;
    s.size = (uint8_t)(pr < 0.9f ? 1 : pr < 1.8f ? 2 : 3);
}
void gfx::end()
{
    // which decals could be seen at all this frame
    s_ndec = 0;
    (void)s_W;
}

// ================================================================ the ground
namespace {
inline uint32_t hash2(int32_t x, int32_t z) { uint32_t h = (uint32_t)x * 73856093u ^ (uint32_t)z * 19349663u; h ^= h >> 13; h *= 0x5bd1e995u; return h ^ (h >> 15); }

// the decals: the stretch [a, b) of a row (pixels) they cover, by kind
struct Span { int a, b; };
int row_spans(const Row &r, const Decal &d, Span *out, float scale)
{
    float x0 = d.x0 * scale, z0 = d.z0 * scale, x1 = d.x1 * scale, z1 = d.z1 * scale;
    int n = 0;
    if (d.kind == D_RECT) {
        float lo = 0, hi = SCR_W;
        // x(t) = ux + dux * t within [x0, x1]
        if (fabsf(r.dux) < 1e-9f) { if (r.ux < x0 || r.ux > x1) return 0; }
        else { float ta = (x0 - r.ux) / r.dux, tb = (x1 - r.ux) / r.dux; if (ta > tb) { float k = ta; ta = tb; tb = k; } lo = fmaxf(lo, ta); hi = fminf(hi, tb); }
        if (fabsf(r.duz) < 1e-9f) { if (r.uz < z0 || r.uz > z1) return 0; }
        else { float ta = (z0 - r.uz) / r.duz, tb = (z1 - r.uz) / r.duz; if (ta > tb) { float k = ta; ta = tb; tb = k; } lo = fmaxf(lo, ta); hi = fminf(hi, tb); }
        if (hi <= lo) return 0;
        out[0] = {(int)ceilf(lo - 0.5f), (int)ceilf(hi - 0.5f)};
        return 1;
    }
    // a disc (and a ring's hole): |u + du t - c|^2 <= rad^2
    auto disc = [&](float rad, float &ta, float &tb) {
        float px = r.ux - x0, pz = r.uz - z0;
        float A = r.dux * r.dux + r.duz * r.duz, B = 2 * (px * r.dux + pz * r.duz), C = px * px + pz * pz - rad * rad;
        float disc_ = B * B - 4 * A * C;
        if (disc_ <= 0 || A < 1e-18f) return false;
        float s = sqrtf(disc_);
        ta = (-B - s) / (2 * A); tb = (-B + s) / (2 * A);
        return true;
    };
    float ta, tb;
    if (!disc(x1, ta, tb)) return 0;
    if (d.kind == D_DISC) { out[0] = {(int)ceilf(ta - 0.5f), (int)ceilf(tb - 0.5f)}; return 1; }
    float ia, ib;
    if (!disc(z1, ia, ib)) { out[0] = {(int)ceilf(ta - 0.5f), (int)ceilf(tb - 0.5f)}; return 1; }
    out[n++] = {(int)ceilf(ta - 0.5f), (int)ceilf(ia - 0.5f)};
    out[n++] = {(int)ceilf(ib - 0.5f), (int)ceilf(tb - 0.5f)};
    return n;
}
inline void fill_span(uint16_t *row, Span s, uint16_t c)
{
    int a = s.a < 0 ? 0 : s.a, b = s.b > SCR_W ? SCR_W : s.b;
    for (int x = a; x < b; x++) row[x] = c;
}
inline uint16_t dark565(uint16_t be, int k)   // be in, be out; k 0..256 kept
{
    uint16_t c = swap16(be);
    int r = ((c >> 11) * k) >> 8, g = (((c >> 5) & 63) * k) >> 8, b = ((c & 31) * k) >> 8;
    return swap16((uint16_t)(r << 11 | g << 5 | b));
}

void ground_row(uint16_t *out, const Row &r, const LevelDef &L)
{
    // the colours this row needs, already in the fog
    int fk = r.fogk;
    uint32_t fog = L.fog;
    float ppx = sqrtf(r.dux * r.dux + r.duz * r.duz);   // metres a pixel covers
    switch (L.floor) {
        case FL_TILES: {
            const float T = 0.3f;
            uint16_t ca = swap16(gfx::rgb565(mix_rgb(L.floor_a, fog, fk))), cb = swap16(gfx::rgb565(mix_rgb(L.floor_b, fog, fk)));
            uint16_t cg = swap16(gfx::rgb565(mix_rgb(mix_rgb(L.floor_a, 0xFFFFFF, 90), fog, fk)));
            uint16_t cm = swap16(gfx::rgb565(mix_rgb(mix_rgb(L.floor_a, L.floor_b, 128), fog, fk)));
            if (ppx > T * 0.6f) { for (int x = 0; x < SCR_W; x++) out[x] = cm; break; }
            int32_t u = (int32_t)(r.ux / T * 65536) + (1 << 28), v = (int32_t)(r.uz / T * 65536) + (1 << 28);
            int32_t du = (int32_t)(r.dux / T * 65536), dv = (int32_t)(r.duz / T * 65536);
            int g = ppx < T * 0.04f ? 9 : ppx < T * 0.1f ? 14 : 0;
            for (int x = 0; x < SCR_W; x++, u += du, v += dv) {
                int fu = (u >> 8) & 255, fv = (v >> 8) & 255;
                uint16_t c = (((u >> 16) ^ (v >> 16)) & 1) ? ca : cb;
                if (fu < g || fv < g) c = cg;
                out[x] = c;
            }
            break;
        }
        case FL_LAWN: case FL_ISLAND: {
            bool isl = L.floor == FL_ISLAND;
            const float CELL = isl ? 3.0f : 0.06f, STRIPE = isl ? 40.0f : 1.6f;
            uint16_t sh[2][4];
            for (int s = 0; s < 2; s++)
                for (int k = 0; k < 4; k++) {
                    uint32_t c = s ? L.floor_a : L.floor_b;
                    c = scale_rgb(c, isl ? 246 + k * 5 : 240 + k * 8);
                    sh[s][k] = swap16(gfx::rgb565(mix_rgb(c, fog, fk)));
                }
            uint16_t avg[2] = {swap16(gfx::rgb565(mix_rgb(scale_rgb(L.floor_b, 254), fog, fk))), swap16(gfx::rgb565(mix_rgb(scale_rgb(L.floor_a, 254), fog, fk)))};
            int32_t u = (int32_t)(r.ux / CELL * 4096) + (1 << 28), v = (int32_t)(r.uz / CELL * 4096) + (1 << 28);
            int32_t du = (int32_t)(r.dux / CELL * 4096), dv = (int32_t)(r.duz / CELL * 4096);
            int stripe_cells = (int)(STRIPE / CELL);
            if (ppx > STRIPE * 0.5f) { uint16_t m = swap16(gfx::rgb565(mix_rgb(mix_rgb(L.floor_a, L.floor_b, 128), fog, fk))); for (int x = 0; x < SCR_W; x++) out[x] = m; break; }
            if (ppx > CELL * 0.9f) {
                for (int x = 0; x < SCR_W; x++, u += du) out[x] = avg[((u >> 12) / stripe_cells) & 1];
                break;
            }
            for (int x = 0; x < SCR_W; x++, u += du, v += dv) {
                int cu = u >> 12, cv = v >> 12;
                out[x] = sh[(cu / stripe_cells) & 1][hash2(cu, cv) & 3];
            }
            break;
        }
        default: {   // paving slabs
            const float T = 1.0f;
            uint16_t sh[4], joint = swap16(gfx::rgb565(mix_rgb(scale_rgb(L.floor_b, 220), fog, fk)));
            for (int k = 0; k < 4; k++) sh[k] = swap16(gfx::rgb565(mix_rgb(scale_rgb(k & 1 ? L.floor_a : L.floor_b, 240 + k * 8), fog, fk)));
            if (ppx > T * 0.5f) { uint16_t m = swap16(gfx::rgb565(mix_rgb(mix_rgb(L.floor_a, L.floor_b, 128), fog, fk))); for (int x = 0; x < SCR_W; x++) out[x] = m; break; }
            int32_t u = (int32_t)(r.ux / T * 65536) + (1 << 28), v = (int32_t)(r.uz / T * 65536) + (1 << 28);
            int32_t du = (int32_t)(r.dux / T * 65536), dv = (int32_t)(r.duz / T * 65536);
            int g = ppx < T * 0.03f ? 6 : ppx < T * 0.08f ? 10 : 0;
            for (int x = 0; x < SCR_W; x++, u += du, v += dv) {
                int fu = (u >> 8) & 255, fv = (v >> 8) & 255;
                int row_ = v >> 16;
                int col_ = (u + ((row_ & 1) << 15)) >> 16;   // staggered like bricks
                int fu2 = ((u + ((row_ & 1) << 15)) >> 8) & 255;
                (void)fu;
                out[x] = (fu2 < g || fv < g) ? joint : sh[hash2(col_, row_) & 3];
            }
        }
    }
}
}  // namespace

static const World *g_world;
void gfx_set_world(const World *w) { g_world = w; }

// ================================================================ the patterns (su, tu: pattern cells, 16.16)
namespace {
inline uint32_t ph1(int32_t x) { uint32_t h = (uint32_t)x * 0x9E3779B1u; h ^= h >> 15; h *= 0x85EBCA6Bu; return h ^ (h >> 13); }
inline uint32_t ph2(int32_t x, int32_t y) { return ph1(x * 73856093 ^ y * 19349663); }
template <int K> inline int pat(int32_t su, int32_t tu)
{
    switch (K) {
        case PK_GRAIN: {
            // grain lines across t, wobbling slowly along s; every few lines a band a shade off
            // a line every step (an eighth of a step thick), a fainter one between, all wobbling along s
            int32_t w = ((su >> 3) & 0xFFFF) - 0x8000;
            w = w < 0 ? -w : w;
            int32_t v = (tu + (w >> 1) + (int32_t)(ph1(tu >> 18) & 0x3FFF)) >> 13;
            int sub = v & 7;
            return sub == 0 ? 1 : sub == 4 ? 2 : 0;
        }
        case PK_WEAVE: {
            int cu = su >> 16, cv = tu >> 16, fu = (su >> 13) & 7, fv = (tu >> 13) & 7;
            if ((cu ^ cv) & 1) return fu == 0 ? 1 : (fv == 3 || fv == 4) ? 2 : 0;
            return fv == 0 ? 1 : (fu == 3 || fu == 4) ? 2 : 0;
        }
        case PK_STREAK: { uint32_t h = ph1(tu >> 14) & 7; return h == 0 ? 1 : h == 1 ? 2 : 0; }
        case PK_SPECK: { uint32_t h = ph2(su >> 16, tu >> 16) & 31; return h == 0 ? 3 : h < 4 ? 1 : h < 7 ? 2 : 0; }
        case PK_DOTS: {
            int row = tu >> 16;
            int32_t fu = su + ((row & 1) << 15);
            int dx = (((fu & 0xFFFF) - 0x8000) >> 8), dy = (((tu & 0xFFFF) - 0x8000) >> 8);
            return dx * dx + dy * dy < 48 * 48 ? 3 : 0;
        }
        case PK_STRIPE: return ((su >> 16) & 1) ? 3 : 0;
        case PK_CHECK: { int a = (su >> 16) & 1, b = (tu >> 16) & 1; return (a & b) ? 3 : (a | b) ? 2 : 0; }
        case PK_LINES: {
            int fv = (tu >> 13) & 7;
            if (fv >= 5 || ((su >> 16) & 31) >= 28) return 0;
            return (ph2(su >> 17, tu >> 16) & 7) == 0 ? 0 : 1;
        }
        case PK_GROUT: {
            int fu = (su >> 11) & 31, fv = (tu >> 11) & 31;
            if (fu < 1 || fv < 1) return 1;
            return (((su >> 16) ^ (tu >> 16)) & 1) ? 2 : 0;
        }
        default: {   // wallpaper: two thin stripes a repeat and a small diamond between
            int band = (su >> 12) & 15;
            int dx = (su & 0xFFFF) - 0x8000, dy = ((tu + ((su >> 16) & 1) * 0x8000) & 0xFFFF) - 0x8000;
            dx = dx < 0 ? -dx : dx; dy = dy < 0 ? -dy : dy;
            if (((dx + dy) >> 8) < 10) return 3;
            return band < 3 ? 2 : band == 4 ? 1 : 0;
        }
    }
}
// a row of a patterned triangle: exact (perspective) every 8 pixels, straight lines between
template <int K>
void tex_row(uint16_t *cp, uint32_t *zp, int n, int32_t z, int32_t dz, float zf, float A, float sf, float As, float tf, float At, const uint16_t *c4)
{
    if (zf < 1) zf = 1;
    float inv = 1 / zf;
    float s0 = sf * inv, t0 = tf * inv;
    static const float RCP[9] = {0, 1, 0.5f, 1 / 3.0f, 0.25f, 0.2f, 1 / 6.0f, 1 / 7.0f, 0.125f};
    while (n > 0) {
        int m = n < 8 ? n : 8;
        float zf2 = zf + A * m, sf2 = sf + As * m, tf2 = tf + At * m;
        float inv2 = 1 / (zf2 < 1 ? 1 : zf2);
        float s1 = sf2 * inv2, t1 = tf2 * inv2;
        int32_t su = (int32_t)(s0 * 65536), tu = (int32_t)(t0 * 65536);
        int32_t dsu = (int32_t)((s1 - s0) * 65536 * RCP[m]), dtu = (int32_t)((t1 - t0) * 65536 * RCP[m]);
        for (int k = 0; k < m; k++) {
            if ((uint32_t)z > *zp) { *zp = (uint32_t)z; *cp = c4[pat<K>(su, tu)]; }
            z += dz; su += dsu; tu += dtu;
            zp++; cp++;
        }
        zf = zf2; sf = sf2; tf = tf2; s0 = s1; t0 = t1;
        n -= m;
    }
}
// a stretch of a floor row with a pattern on it (the floor is flat: the pattern steps evenly)
template <int K>
void floor_span(uint16_t *row, int a, int b, int32_t su, int32_t dsu, int32_t tu, int32_t dtu, const uint16_t *c4)
{
    su += dsu * a; tu += dtu * a;
    for (int x = a; x < b; x++, su += dsu, tu += dtu) row[x] = c4[pat<K>(su, tu)];
}
typedef void (*FloorFn)(uint16_t *, int, int, int32_t, int32_t, int32_t, int32_t, const uint16_t *);
const FloorFn FLOOR_SPAN[10] = {floor_span<0>, floor_span<1>, floor_span<2>, floor_span<3>, floor_span<4>, floor_span<5>, floor_span<6>, floor_span<7>, floor_span<8>, floor_span<9>};
typedef void (*TexRowFn)(uint16_t *, uint32_t *, int, int32_t, int32_t, float, float, float, float, float, float, const uint16_t *);
const TexRowFn TEX_ROW[10] = {tex_row<0>, tex_row<1>, tex_row<2>, tex_row<3>, tex_row<4>, tex_row<5>, tex_row<6>, tex_row<7>, tex_row<8>, tex_row<9>};
}  // namespace

void gfx::band(uint16_t *col, uint32_t *zb, int y0, int y1)
{
    const LevelDef &L = *s_L;
    const int W = SCR_W;
    // ---- the ground and the sky
    for (int y = y0; y < y1; y++) {
        uint16_t *row = col + (y - y0) * W;
        uint32_t *zr = zb + (y - y0) * W;
        memset(zr, 0, W * 4);
        const Row &r = s_row[y];
        if (!r.ground) { for (int x = 0; x < W; x++) row[x] = r.sky; continue; }
        if (r.fogk >= 250) { uint16_t c = swap16(rgb565(L.fog)); for (int x = 0; x < W; x++) row[x] = c; continue; }
        ground_row(row, r, L);
        if (g_world) {
            // what is painted on the ground, then outside the edge, then the shadows
            float xa = fminf(r.ux, r.ux + r.dux * W), xb = fmaxf(r.ux, r.ux + r.dux * W);
            float za = fminf(r.uz, r.uz + r.duz * W), zb2 = fmaxf(r.uz, r.uz + r.duz * W);
            Span sp[2];
            for (int k = 0; k < g_world->ndec; k++) {
                const Decal &d = g_world->dec[k];
                float bx0, bx1, bz0, bz1;
                if (d.kind == D_RECT) { bx0 = d.x0 * 0.001f; bx1 = d.x1 * 0.001f; bz0 = d.z0 * 0.001f; bz1 = d.z1 * 0.001f; }
                else { float rr = d.x1 * 0.001f; bx0 = d.x0 * 0.001f - rr; bx1 = d.x0 * 0.001f + rr; bz0 = d.z0 * 0.001f - rr; bz1 = d.z0 * 0.001f + rr; }
                if (bx1 < xa || bx0 > xb || bz1 < za || bz0 > zb2) continue;
                int n = row_spans(r, d, sp, 0.001f);
                if (!n) continue;
                uint32_t base = sat_rgb(d.rgb, 300);
                uint16_t c = swap16(rgb565(mix_rgb(base, L.fog, r.fogk)));
                float ppx = sqrtf(r.dux * r.dux + r.duz * r.duz);
                if (d.mat && s_textures) {
                    const MatDef &md = MATS[d.mat];
                    float cpx = md.cell / fmaxf(ppx, 1e-9f), mn = PK_MINPX[md.kind];
                    if (cpx >= mn * 0.5f) {
                        uint16_t c4[4];
                        int qk = (int)(clampf((cpx - mn * 0.5f) / (mn * 0.5f), 0, 1) * 256);
                        c4[0] = c;
                        c4[1] = swap16(rgb565(mix_rgb(mix_rgb(base, scale_rgb(base, md.k1 * 2), qk), L.fog, r.fogk)));
                        c4[2] = swap16(rgb565(mix_rgb(mix_rgb(base, scale_rgb(base, md.k2 * 2), qk), L.fog, r.fogk)));
                        c4[3] = swap16(rgb565(mix_rgb(mix_rgb(base, md.accent ? sat_rgb(md.accent, 300) : scale_rgb(base, 300), qk), L.fog, r.fogk)));
                        float ic = 65536 / md.cell;
                        int32_t su = (int32_t)(r.ux * ic), tu = (int32_t)(r.uz * ic), dsu = (int32_t)(r.dux * ic), dtu = (int32_t)(r.duz * ic);
                        for (int j = 0; j < n; j++) {
                            int a = sp[j].a < 0 ? 0 : sp[j].a, b = sp[j].b > W ? W : sp[j].b;
                            if (b > a) FLOOR_SPAN[md.kind](row, a, b, su, dsu, tu, dtu, c4);
                        }
                        continue;
                    }
                }
                for (int j = 0; j < n; j++) fill_span(row, sp[j], c);
            }
            // beyond the edge: the sea round the island (with a sandy shore), lawn round the town
            float H = L.half * 0.001f;
            if (L.floor == FL_ISLAND) {
                Decal sand = {D_RING, 0xEAD8A0, 0, 0, (int32_t)L.half, (int32_t)(L.half * 92 / 100)};
                int n = row_spans(r, sand, sp, 0.001f);
                uint16_t sc = swap16(rgb565(mix_rgb(0xEAD8A0, L.fog, r.fogk)));
                for (int j = 0; j < n; j++) fill_span(row, sp[j], sc);
                Decal isl = {D_DISC, 0, 0, 0, (int32_t)L.half, 0};
                Span in;
                int ni = row_spans(r, isl, &in, 0.001f);
                uint32_t sea = 0x3A8ED0;
                uint16_t wc = swap16(rgb565(mix_rgb(sea, L.fog, r.fogk))), wl = swap16(rgb565(mix_rgb(0x6AB8E8, L.fog, r.fogk)));
                int wave = (int)(s_t * 3) + y;
                if (!ni) { for (int x = 0; x < W; x++) row[x] = ((x + wave * 7) % 53 < 2) ? wl : wc; }
                else {
                    for (int x = 0; x < (in.a < W ? in.a : W); x++) row[x] = ((x + wave * 7) % 53 < 2) ? wl : wc;
                    for (int x = in.b < 0 ? 0 : in.b; x < W; x++) row[x] = ((x + wave * 7) % 53 < 2) ? wl : wc;
                }
            } else if (!L.wall_h && (xa < -H || xb > H || za < -H || zb2 > H)) {
                Decal inner = {D_RECT, 0, -(int32_t)L.half, -(int32_t)L.half, (int32_t)L.half, (int32_t)L.half};
                Span in;
                int ni = row_spans(r, inner, &in, 0.001f);
                uint16_t gc = swap16(rgb565(mix_rgb(0x74B458, L.fog, r.fogk)));
                if (!ni) { for (int x = 0; x < W; x++) row[x] = gc; }
                else { for (int x = 0; x < (in.a < W ? in.a : W); x++) row[x] = gc; for (int x = in.b < 0 ? 0 : in.b; x < W; x++) row[x] = gc; }
            }
            for (int k = 0; k < s_nshadow; k++) {
                const Shadow &s = s_shadow[k];
                Decal d = {D_DISC, 0, (int32_t)(s.x * 1000), (int32_t)(s.z * 1000), (int32_t)(s.r * 1000), 0};
                if (s.x + s.r < xa || s.x - s.r > xb || s.z + s.r < za || s.z - s.r > zb2) continue;
                Span spn;
                if (!row_spans(r, d, &spn, 0.001f)) continue;
                int a = spn.a < 0 ? 0 : spn.a, b = spn.b > W ? W : spn.b;
                // soft-ish: darkest in the middle
                int keep = 256 - s.k;
                for (int x = a; x < b; x++) row[x] = dark565(row[x], keep);
            }
        }
    }
    // ---- the triangles
    for (int i = 0; i < s_nt; i++) {
        const STri &t = s_tri[i];
        int ymn = t.y[0] < t.y[1] ? t.y[0] : t.y[1], ymx = t.y[0] > t.y[1] ? t.y[0] : t.y[1];
        if (t.y[2] < ymn) ymn = t.y[2];
        if (t.y[2] > ymx) ymx = t.y[2];
        int ty0 = (ymn + 7) >> 4, ty1 = ((ymx + 7) >> 4) - 1;
        if (ty1 < y0 || ty0 >= y1) continue;
        // sort by y
        int a = 0, b = 1, c = 2;
        if (t.y[a] > t.y[b]) { int k = a; a = b; b = k; }
        if (t.y[b] > t.y[c]) { int k = b; b = c; c = k; }
        if (t.y[a] > t.y[b]) { int k = a; a = b; b = k; }
        float ax = t.x[a] * (1 / 16.0f), ay = t.y[a] * (1 / 16.0f), bx = t.x[b] * (1 / 16.0f), by = t.y[b] * (1 / 16.0f), cx = t.x[c] * (1 / 16.0f), cy = t.y[c] * (1 / 16.0f);
        float az = t.z[a], bz = t.z[b], cz = t.z[c];
        float e1x = bx - ax, e1y = by - ay, e2x = cx - ax, e2y = cy - ay;
        float det = e1x * e2y - e2x * e1y;
        if (fabsf(det) < 1e-4f) continue;
        float id = 1 / det;
        float A = ((bz - az) * e2y - (cz - az) * e1y) * id;
        float B = ((cz - az) * e1x - (bz - az) * e2x) * id;
        float C = az - A * ax - B * ay;
        float sac = (cy - ay) > 1e-6f ? (cx - ax) / (cy - ay) : 0;
        float sab = (by - ay) > 1e-6f ? (bx - ax) / (by - ay) : 0;
        float sbc = (cy - by) > 1e-6f ? (cx - bx) / (cy - by) : 0;
        int r0 = ty0 > y0 ? ty0 : y0, r1 = ty1 < y1 - 1 ? ty1 : y1 - 1;
        int32_t dz = (int32_t)A;
        uint16_t colr = t.col;
        if (t.tex != 0xFFFF) {
            // patterned: the pattern's coordinates times 1/z are flat across the screen, like 1/z itself
            const TexTri &tx = s_tex[t.tex];
            float sa = tx.s[a] * az, sb = tx.s[b] * bz, sc = tx.s[c] * cz;
            float ta = tx.t[a] * az, tb = tx.t[b] * bz, tc = tx.t[c] * cz;
            float As = ((sb - sa) * e2y - (sc - sa) * e1y) * id, Bs = ((sc - sa) * e1x - (sb - sa) * e2x) * id, Cs = sa - As * ax - Bs * ay;
            float At = ((tb - ta) * e2y - (tc - ta) * e1y) * id, Bt = ((tc - ta) * e1x - (tb - ta) * e2x) * id, Ct = ta - At * ax - Bt * ay;
            TexRowFn fn = TEX_ROW[tx.kind < 10 ? tx.kind : 0];
            for (int y = r0; y <= r1; y++) {
                float yc = y + 0.5f;
                float xl = ax + (yc - ay) * sac;
                float xr = yc < by ? ax + (yc - ay) * sab : bx + (yc - by) * sbc;
                if (xl > xr) { float k = xl; xl = xr; xr = k; }
                int x0 = (int)ceilf(xl - 0.5f), x1 = (int)ceilf(xr - 0.5f);
                if (x0 < 0) x0 = 0;
                if (x1 > W) x1 = W;
                if (x1 <= x0) continue;
                float xc = x0 + 0.5f;
                float zs = A * xc + B * yc + C;
                fn(col + (y - y0) * W + x0, zb + (y - y0) * W + x0, x1 - x0, (int32_t)(zs < 1 ? 1 : zs), dz, zs, A,
                   As * xc + Bs * yc + Cs, As, At * xc + Bt * yc + Ct, At, tx.c);
            }
            continue;
        }
        for (int y = r0; y <= r1; y++) {
            float yc = y + 0.5f;
            float xl = ax + (yc - ay) * sac;
            float xr = yc < by ? ax + (yc - ay) * sab : bx + (yc - by) * sbc;
            if (xl > xr) { float k = xl; xl = xr; xr = k; }
            int x0 = (int)ceilf(xl - 0.5f), x1 = (int)ceilf(xr - 0.5f);
            if (x0 < 0) x0 = 0;
            if (x1 > W) x1 = W;
            if (x1 <= x0) continue;
            float zs = A * (x0 + 0.5f) + B * yc + C;
            if (zs < 1) zs = 1;
            int32_t z = (int32_t)zs;
            uint32_t *zp = zb + (y - y0) * W + x0;
            uint16_t *cp = col + (y - y0) * W + x0;
            for (int n = x1 - x0; n > 0; n--) {
                if ((uint32_t)z > *zp) { *zp = (uint32_t)z; *cp = colr; }
                z += dz;
                zp++; cp++;
            }
        }
    }
    // ---- dots and sparks
    for (int i = 0; i < s_nspark; i++) {
        const Spark &s = s_spark[i];
        int sz = s.size, x0 = (int)(s.x - sz * 0.5f + 0.5f), yy0 = (int)(s.y - sz * 0.5f + 0.5f);
        if (yy0 + sz <= y0 || yy0 >= y1) continue;
        for (int y = yy0; y < yy0 + sz; y++) {
            if (y < y0 || y >= y1) continue;
            for (int x = x0; x < x0 + sz; x++) {
                if ((unsigned)x >= (unsigned)W) continue;
                uint32_t *zp = zb + (y - y0) * W + x;
                if (s.z >= *zp) { *zp = s.z; col[(y - y0) * W + x] = s.col; }
            }
        }
    }
}
