// SUNCOAST, the CYD's 3D. See render.h.
//
// The triangle pipeline (clipping, the 12.4 fixed-point triangles, the patterned triangles, the band
// rasterizer) is CLUMP's; the city, its ground, its voxel models and its light are new.
#include "render.h"
#include "city.h"
#include "vmath.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <initializer_list>
#if !defined(ESP_PLATFORM)
#include <chrono>
#endif

#if defined(ESP_PLATFORM)
#include "esp_attr.h"
#define HOT IRAM_ATTR
#else
#define HOT
#endif

namespace rnd {
#if !defined(ESP_PLATFORM)
long g_cnt[8];   // ground px, tri-band setups, tri rows, px tested, px written, patterned px written, tris looked at
#define CNT(i, v) (g_cnt[i] += (v))
#else
#define CNT(i, v)
#endif
namespace {
using namespace city;

// ================================================================ colours (0xRRGGBB in, big-endian 565 out)
inline uint16_t c565(uint32_t c) { return (uint16_t)(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)); }
inline uint16_t swap16(uint16_t c) { return (uint16_t)(c << 8 | c >> 8); }
inline uint16_t be(uint32_t c) { return swap16(c565(c)); }
inline uint32_t mix_rgb(uint32_t a, uint32_t b, int k)   // k 0..256 toward b
{
    int r = ((a >> 16) & 255) + ((((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * k) >> 8);
    int g = ((a >> 8) & 255) + ((((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * k) >> 8);
    int bl = (a & 255) + ((((int)(b & 255) - (int)(a & 255)) * k) >> 8);
    return (uint32_t)(r << 16 | g << 8 | bl);
}
inline uint32_t scale_rgb(uint32_t a, int k)   // k 0..256 (more: brighter)
{
    int r = (((a >> 16) & 255) * k) >> 8, g = (((a >> 8) & 255) * k) >> 8, b = ((a & 255) * k) >> 8;
    r = r > 255 ? 255 : r; g = g > 255 ? 255 : g; b = b > 255 ? 255 : b;
    return (uint32_t)(r << 16 | g << 8 | b);
}
inline uint16_t dark_be(uint16_t c, int keep)   // big-endian in and out, keep 0..256
{
    uint16_t n = swap16(c);
    int r = ((n >> 11) * keep) >> 8, g = (((n >> 5) & 63) * keep) >> 8, b = ((n & 31) * keep) >> 8;
    return swap16((uint16_t)(r << 11 | g << 5 | b));
}

// the evening: a low sun in the west-south-west, a warm haze on the horizon
const uint32_t SKY_TOP = 0x3A7FC4, SKY_MID = 0x8EC3E2, SKY_LOW = 0xF7D6AE, HAZE = 0xF0D9BC, SUN = 0xFFF1C8;

// ================================================================ the camera, the frame
struct Cam {
    V3 eye, f, r, u;
    float F, nearz, farz, fog0, fog1;
    V3 to_view(const V3 &p) const { V3 d = p - eye; return V3(dot(d, r), dot(d, u), dot(d, f)); }
};
struct STri { int16_t x[3], y[3]; uint32_t z[3]; uint16_t col, tex; };
struct TexTri { float s[3], t[3]; uint16_t c[4]; uint8_t kind; };
struct VV { V3 v; float s, t; };
struct Row {
    int32_t X, Z, dX, dZ;      // the ground under the row's first pixel and the step (1/16384 m: 1/64 m and 8 bits more)
    float dist, ppx;           // how far, metres per pixel
    uint16_t sky;
    uint8_t ground, fogk;
};
struct Shadow { float x, z, r; uint8_t k; };
struct Spark { int16_t x, y; uint32_t z; uint16_t col; uint8_t size; };

constexpr int MAXTRI = 2300, MAXTEX = 1100, MAXSHADOW = 40, MAXSPARK = 64;
STri *s_tri;
int s_nt, s_drop, s_maxtri;
TexTri *s_tex;
int s_ntex, s_maxtex;
Spark s_spark[MAXSPARK];
int s_nspark;
Shadow s_shadow[MAXSHADOW];
int s_nshadow;
Row s_row[SCR_H];
Cam s_cam;
float s_t, s_detail = 1;
V3 s_light;
float s_sun_sx, s_sun_sy;
bool s_sun_vis;
uint8_t s_glow[70 * 70 / 16 + 1];       // squared distance / 16 -> glow level 0..16
int16_t s_surf[256];                    // the surf's line along the beach (1/64 m), this frame
uint8_t s_be[NB][NB], s_bt[NB][NB];   // each block's road edges (1 W 2 E 4 S 8 N 16 S causeway 32 N causeway) and type

const float GUARD = 1800;
// the ESP32's FPU has no divide or rounding of its own: these stay in registers
inline float frcp(float x)
{
    union { float f; int32_t i; } u{x};
    u.i = 0x7EF311C3 - u.i;            // a first guess at 1/x, then two Newton steps
    float y = u.f;
    y = y * (2 - x * y);
    y = y * (2 - x * y);
    return y;
}
inline int iround(float v) { return (int)(v + 8192.5f) - 8192; }   // floor(v + 0.5) for |v| < 8192
inline int ifloor(float v) { return (int)(v + 8192.0f) - 8192; }
inline uint32_t zq(float z) { float k = s_cam.nearz * 1073741824.0f / z; return (uint32_t)(k > 1073741824.0f ? 1073741824.0f : k < 2 ? 2 : k); }

void emit(const VV *pv, int n, uint16_t col, const TexTri *tt)
{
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
        if (xmax - xmin < 0.5f && r1 == r0 && (int)ceilf(xmin - 0.5f) == (int)ceilf(xmax - 0.5f)) continue;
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
void poly_vv(const VV *in, int n, uint16_t col, const TexTri *tt)
{
    float g = GUARD / s_cam.F;
    bool need = false;
    for (int i = 0; i < n; i++) {
        const V3 &v = in[i].v;
        if (v.z < s_cam.nearz || fabsf(v.x) > g * v.z || fabsf(v.y) > g * v.z) { need = true; break; }
    }
    if (!need) { emit(in, n, col, tt); return; }
    bool all_behind = true;
    for (int i = 0; i < n; i++) if (in[i].v.z >= s_cam.nearz) all_behind = false;
    if (all_behind) return;
    VV A[10], B[10];
    memcpy(A, in, sizeof(VV) * n);
    for (int pl = 0; pl < 5 && n >= 3; pl++) {
        n = clip_plane(A, n, B, pl);
        memcpy(A, B, sizeof(VV) * n);
    }
    if (n >= 3) emit(A, n, col, tt);
}

// ================================================================ light and fog
inline float fogk(float dist) { float k = (dist - s_cam.fog0) / (s_cam.fog1 - s_cam.fog0); k = k < 0 ? 0 : k > 1 ? 1 : k; return k * k; }
// a face's colour: the sun (warm), the sky from above (cool), a little bounce; then the haze
uint32_t lit(uint32_t base, const V3 &n)
{
    float ld = dot(n, s_light);
    float k = 0.50f + 0.62f * (ld > 0 ? ld : 0) + 0.16f * (n.y > 0 ? n.y : 0) - 0.08f * (n.y < 0 ? -n.y : 0);
    uint32_t c = scale_rgb(base, (int)(k * 256));
    if (ld > 0) c = mix_rgb(c, 0xFFC890, (int)(ld * 34));        // the evening sun's warmth on the faces it reaches
    else c = mix_rgb(c, 0x6A8CC0, 18);                           // the shade is bluish
    return c;
}
inline uint16_t fin(uint32_t c, float dist) { return be(mix_rgb(c, HAZE, (int)(fogk(dist) * 256))); }

// ================================================================ the patterns on walls (su, tu: 16.16 in bays and floors)
enum Kind : uint8_t { K_DECO, K_TOWER, K_OFFICE, K_HOUSE, K_SHOP, K_CORR, K_HOTEL, K_N };
// the size of a bay and a floor (m) for each kind
const float BAY[K_N] = {2.3f, 1.6f, 1.9f, 3.2f, 3.3f, 0.4f, 2.6f};
const float FLOOR[K_N] = {3.3f, 3.7f, 3.4f, 3.3f, 3.4f, 50.0f, 3.3f};
inline uint32_t ph2(int32_t x, int32_t y) { uint32_t h = (uint32_t)(x * 73856093 ^ y * 19349663); h ^= h >> 13; h *= 0x5bd1e995u; return h ^ (h >> 15); }
template <int K> inline int pat(int32_t su, int32_t tu)
{
    int fu = su & 0xFFFF, fv = tu & 0xFFFF, fl = tu >> 16, bay = su >> 16;
    switch (K) {
        case K_DECO:
            if (fl == 0) {
                if (fv < 0x1400) return 2;
                return (fu > 0x2400 && fu < 0xDC00 && fv < 0xC800) ? 1 : 0;
            }
            if (fv > 0xEC00) return 2;                                    // the ledge between floors
            if (fu > 0x4C00 && fu < 0xB400 && fv > 0x5000 && fv < 0xC400) return 1;
            return (fu > 0x4400 && fu < 0xBC00 && fv > 0xC400 && fv < 0xD400) ? 2 : 0;   // a brow over each window
        case K_HOTEL:
            if (fv > 0xEC00 && fl > 0) return 2;
            if ((bay % 3) == 0 && fu < 0x2800) return 2;                  // pilasters
            if (fl == 0) return (fu > 0x1800 && fv < 0xC000 && fv > 0x1000) ? 1 : (fv < 0x1000 ? 2 : 0);
            return (fu > 0x3800 && fu < 0xC800 && fv > 0x4800 && fv < 0xC800) ? 1 : 0;
        case K_TOWER:
            if (fu < 0x0C00) return 2;                                    // mullions
            if (fv < 0x2400) return 2;                                    // spandrels
            return (ph2(bay, fl) & 7) == 0 ? 3 : (ph2(bay + 5, fl) & 3) == 0 ? 1 : 0;   // the sky in some panes
        case K_OFFICE:
            if (fv > 0xF000) return 2;
            if (fv > 0x5800 && fv < 0xD400) return fu < 0x1400 ? 2 : 1;   // ribbon windows
            return 0;
        case K_HOUSE:
            if (fu > 0x5400 && fu < 0xAC00 && fv > 0x5400 && fv < 0xB800) return 1;
            if (fu > 0x4C00 && fu < 0xB400 && fv > 0x4C00 && fv < 0xC000) return 2;   // the frame
            return 0;
        case K_SHOP:
            if (fl == 0) {
                if (fv < 0x1000) return 2;
                if (fv > 0xC800 && fv < 0xF000) return 3;                 // the sign band
                return (fu > 0x0E00 && fv < 0xB800) ? 1 : 0;
            }
            return (fu > 0x5000 && fu < 0xB000 && fv > 0x5000 && fv < 0xB800) ? 1 : 0;
        default:   // corrugated metal
            return fu < 0x7000 ? 0 : 2;
    }
}
// a row of a patterned triangle: exact (perspective) every 8 pixels, straight lines between
template <int K>
HOT void tex_row(uint16_t *cp, uint32_t *zp, int n, int32_t z, int32_t dz, float zf, float A, float sf, float As, float tf, float At, const uint16_t *c4)
{
    if (zf < 1) zf = 1;
    float inv = frcp(zf);
    float s0 = sf * inv, t0 = tf * inv;
    static const float RCP[9] = {0, 1, 0.5f, 1 / 3.0f, 0.25f, 0.2f, 1 / 6.0f, 1 / 7.0f, 0.125f};
    while (n > 0) {
        int m = n < 8 ? n : 8;
        float zf2 = zf + A * m, sf2 = sf + As * m, tf2 = tf + At * m;
        float inv2 = frcp(zf2 < 1 ? 1 : zf2);
        float s1 = sf2 * inv2, t1 = tf2 * inv2;
        int32_t su = (int32_t)(s0 * 65536), tu = (int32_t)(t0 * 65536);
        int32_t dsu = (int32_t)((s1 - s0) * 65536 * RCP[m]), dtu = (int32_t)((t1 - t0) * 65536 * RCP[m]);
        for (int k = 0; k < m; k++) {
            CNT(3, 1);
            if ((uint32_t)z > *zp) { *zp = (uint32_t)z; *cp = c4[pat<K>(su, tu)]; CNT(5, 1); }
            z += dz; su += dsu; tu += dtu;
            zp++; cp++;
        }
        zf = zf2; sf = sf2; tf = tf2; s0 = s1; t0 = t1;
        n -= m;
    }
}
typedef void (*TexRowFn)(uint16_t *, uint32_t *, int, int32_t, int32_t, float, float, float, float, float, float, const uint16_t *);
const TexRowFn TEX_ROW[K_N] = {tex_row<0>, tex_row<1>, tex_row<2>, tex_row<3>, tex_row<4>, tex_row<5>, tex_row<6>};

// ================================================================ drawing things
// a flat face (3 or 4 corners, world), its outward normal, a colour; a pattern if kind >= 0
// pattern: s runs along the wall (world x or z), t up it (world y)
void face(const V3 *w, int n, const V3 &nrm, uint32_t base, int kind = -1, const uint32_t *pc = nullptr, bool along_x = true)
{
    V3 mid = w[0];
    for (int i = 1; i < n; i++) mid += w[i];
    mid *= 1.0f / n;
    if (dot(nrm, mid - s_cam.eye) >= 0) return;   // facing away
    float dist = len(mid - s_cam.eye);
    uint32_t c = lit(base, nrm);
    uint16_t col = fin(c, dist);
    VV vv[4];
    for (int i = 0; i < n; i++) { vv[i].v = s_cam.to_view(w[i]); vv[i].s = vv[i].t = 0; }
    if (kind >= 0 && s_ntex + 2 <= s_maxtex) {
        float bay = BAY[kind], fl = FLOOR[kind];
        // how big a bay looks: no pattern when it would only shimmer
        float d_near = dist;
        for (int i = 0; i < n; i++) d_near = fminf(d_near, len(w[i] - s_cam.eye));
        float px = fminf(bay, fl) * s_cam.F / fmaxf(d_near, s_cam.nearz);
        float q = (px - 2.2f) / 2.5f;
        if (q > 0 && s_detail > 0.55f) {
            q = q > 1 ? 1 : q;
            int qk = (int)(q * 256);
            float fk = fogk(dist);
            TexTri tt;
            auto f2 = [&](uint32_t x) { return be(mix_rgb(x, HAZE, (int)(fk * 256))); };
            uint32_t l1 = lit(pc[0], nrm), l2 = lit(pc[1], nrm), l3 = pc[2];
            tt.c[0] = col;
            tt.c[1] = f2(mix_rgb(c, l1, qk));
            tt.c[2] = f2(mix_rgb(c, l2, qk));
            tt.c[3] = f2(mix_rgb(c, l3, qk));
            tt.kind = (uint8_t)kind;
            for (int i = 0; i < n; i++) { vv[i].s = (along_x ? w[i].x : w[i].z) / bay; vv[i].t = w[i].y / fl; }
            poly_vv(vv, n, col, &tt);
            return;
        }
        // far: the wall's colour with a little of the glass in it
        col = fin(mix_rgb(c, lit(pc[0], nrm), kind == K_TOWER ? 40 : 70), dist);
    }
    poly_vv(vv, n, col, nullptr);
}
// an axis-aligned box (no bottom)
void abox(float x0, float y0, float z0, float x1, float y1, float z1, uint32_t wall, uint32_t top, int kind = -1, const uint32_t *pc = nullptr)
{
    const V3 &e = s_cam.eye;
    if (e.x < x0) { V3 w[4] = {V3(x0, y0, z1), V3(x0, y0, z0), V3(x0, y1, z0), V3(x0, y1, z1)}; face(w, 4, V3(-1, 0, 0), wall, kind, pc, false); }
    if (e.x > x1) { V3 w[4] = {V3(x1, y0, z0), V3(x1, y0, z1), V3(x1, y1, z1), V3(x1, y1, z0)}; face(w, 4, V3(1, 0, 0), wall, kind, pc, false); }
    if (e.z < z0) { V3 w[4] = {V3(x0, y0, z0), V3(x1, y0, z0), V3(x1, y1, z0), V3(x0, y1, z0)}; face(w, 4, V3(0, 0, -1), wall, kind, pc, true); }
    if (e.z > z1) { V3 w[4] = {V3(x1, y0, z1), V3(x0, y0, z1), V3(x0, y1, z1), V3(x1, y1, z1)}; face(w, 4, V3(0, 0, 1), wall, kind, pc, true); }
    if (e.y > y1) { V3 w[4] = {V3(x0, y1, z0), V3(x1, y1, z0), V3(x1, y1, z1), V3(x0, y1, z1)}; face(w, 4, V3(0, 1, 0), top); }
}
// a box in any orientation: centre c, unit axes ax ay az, half sizes
void obox(const V3 &c, const V3 &ax, const V3 &ay, const V3 &az, float hx, float hy, float hz, uint32_t col, bool bottom = false)
{
    V3 X = ax * hx, Y = ay * hy, Z = az * hz;
    V3 p[8];
    for (int i = 0; i < 8; i++) p[i] = c + X * ((i & 1) ? 1.0f : -1.0f) + Y * ((i & 2) ? 1.0f : -1.0f) + Z * ((i & 4) ? 1.0f : -1.0f);
    // faces as corner indices (outward winding not needed: we test the normal against the eye)
    static const uint8_t F[6][4] = {{0, 2, 6, 4}, {1, 5, 7, 3}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 6, 7, 5}};
    const V3 N[6] = {ax * -1, ax, ay * -1, ay, az * -1, az};
    for (int f = 0; f < 6; f++) {
        if (f == 2 && !bottom) continue;
        V3 w[4] = {p[F[f][0]], p[F[f][1]], p[F[f][2]], p[F[f][3]]};
        face(w, 4, N[f], col);
    }
}
// a box from a to b (its long axis), w wide and t thick; up is kept as near up as it can
void beam(const V3 &a, const V3 &b, float w, float t, uint32_t col)
{
    V3 d = b - a;
    float l = len(d);
    if (l < 1e-4f) return;
    V3 az = d * (1 / l);
    V3 ax = cross(V3(0, 1, 0), az);
    if (len2(ax) < 1e-6f) ax = V3(1, 0, 0);
    ax = norm(ax);
    V3 ay = cross(az, ax);
    obox((a + b) * 0.5f, ax, ay, az, w * 0.5f, t * 0.5f, l * 0.5f, col);
}

// is a box (world) worth drawing: inside the view and not beyond the fog
bool visible(float x0, float y0, float z0, float x1, float y1, float z1)
{
    float gx = (SCR_W * 0.5f + 4) / s_cam.F, gy = (SCR_H * 0.5f + 4) / s_cam.F;
    int out[5] = {0, 0, 0, 0, 0};
    for (int i = 0; i < 8; i++) {
        V3 v = s_cam.to_view(V3(i & 1 ? x1 : x0, i & 2 ? y1 : y0, i & 4 ? z1 : z0));
        out[0] += v.z < s_cam.nearz;
        out[1] += v.x < -gx * v.z;
        out[2] += v.x > gx * v.z;
        out[3] += v.y < -gy * v.z;
        out[4] += v.y > gy * v.z;
    }
    for (int k = 0; k < 5; k++) if (out[k] == 8) return false;
    return true;
}

// ================================================================ the city's buildings
const uint32_t GLASS_DECO = 0x2E5A6C, GLASS_HOUSE = 0x3A4E60, GLASS_OFFICE = 0x35587A, MULLION = 0xA8B4BE, SKY_PANE = 0xC4E4F2;
void building(const Bld &b, float dist)
{
    uint32_t wall = WALL_COL[b.col], trim = TRIM_COL[b.trim], roof = ROOF_COL[b.roof];
    float x0 = b.x0, z0 = b.z0, x1 = b.x1, z1 = b.z1, y0 = b.y0, y1 = b.y0 + b.h;
    int kind;
    uint32_t pc[3];
    uint32_t h = (uint32_t)(x0 * 7 + z0 * 13);
    switch (b.style) {
        case ST_DECO: kind = K_DECO; pc[0] = GLASS_DECO; pc[1] = trim; pc[2] = trim; break;
        case ST_HOTEL: kind = K_HOTEL; pc[0] = GLASS_DECO; pc[1] = trim; pc[2] = trim; break;
        case ST_TOWER: kind = K_TOWER; pc[0] = wall; pc[1] = MULLION; pc[2] = SKY_PANE; wall = mix_rgb(wall, 0x1C3448, 60); break;
        case ST_OFFICE: kind = K_OFFICE; pc[0] = GLASS_OFFICE; pc[1] = scale_rgb(wall, 220); pc[2] = trim; break;
        case ST_HOUSE: kind = K_HOUSE; pc[0] = GLASS_HOUSE; pc[1] = 0xFFFFFF; pc[2] = trim; break;
        case ST_SHOP: kind = K_SHOP; pc[0] = GLASS_OFFICE; pc[1] = scale_rgb(wall, 200); pc[2] = WALL_COL[h % 6]; break;
        case ST_WAREHOUSE: case ST_CONTAINER: kind = K_CORR; pc[0] = wall; pc[1] = scale_rgb(wall, 205); pc[2] = wall; break;
        default: kind = -1; pc[0] = pc[1] = pc[2] = wall; break;
    }
    abox(x0, y0, z0, x1, y1, z1, wall, roof, kind, pc);
    if (dist > 170 * s_detail) return;
    // the voxel details
    switch (b.style) {
        case ST_DECO: case ST_HOTEL: {
            abox(x0 - 0.25f, y1, z0 - 0.25f, x1 + 0.25f, y1 + 0.5f, z1 + 0.25f, trim, trim);   // the parapet's cap
            if (b.style == ST_HOTEL || (h & 3) == 0) {
                // a fin above the entrance, taller than the roof
                bool along_x = (x1 - x0) >= (z1 - z0);
                float c = along_x ? (x0 + x1) * 0.5f : (z0 + z1) * 0.5f;
                if (along_x) abox(c - 0.7f, y1 * 0.35f, z0 - 0.9f, c + 0.7f, y1 + 3.5f, z0, trim, trim);
                else abox(x0 - 0.9f, y1 * 0.35f, c - 0.7f, x0, y1 + 3.5f, c + 0.7f, trim, trim);
            }
            break;
        }
        case ST_HOUSE:
            abox(x0 - 0.5f, y1, z0 - 0.5f, x1 + 0.5f, y1 + 0.35f, z1 + 0.5f, roof, roof);
            abox(x0 + 1.0f, y1 + 0.35f, z0 + 1.0f, x1 - 1.0f, y1 + 1.0f, z1 - 1.0f, scale_rgb(roof, 230), scale_rgb(roof, 230));
            abox(x0 + 2.2f, y1 + 1.0f, z0 + 2.2f, x1 - 2.2f, y1 + 1.5f, z1 - 2.2f, scale_rgb(roof, 210), scale_rgb(roof, 210));
            break;
        case ST_SHOP: {
            uint32_t aw = WALL_COL[(h >> 3) % 6];
            abox(x0 + 0.6f, 2.9f, z0 - 1.5f, x1 - 0.6f, 3.2f, z0, aw, aw);
            abox(x0 + 0.6f, 2.9f, z1, x1 - 0.6f, 3.2f, z1 + 1.5f, aw, aw);
            abox(x0 - 0.2f, y1, z0 - 0.2f, x1 + 0.2f, y1 + 0.35f, z1 + 0.2f, trim, trim);
            break;
        }
        case ST_TOWER: {
            abox(x0 + 2, y1, z0 + 2, x1 - 2, y1 + 4.5f, z1 - 2, scale_rgb(wall, 200), roof, K_TOWER, pc);
            if (b.h > 100) abox((x0 + x1) * 0.5f - 0.25f, y1 + 4.5f, (z0 + z1) * 0.5f - 0.25f, (x0 + x1) * 0.5f + 0.25f, y1 + 18, (z0 + z1) * 0.5f + 0.25f, 0xD0D0D0, 0xFF5040);
            break;
        }
        case ST_OFFICE:
            abox(x0 - 0.2f, y1, z0 - 0.2f, x1 + 0.2f, y1 + 0.6f, z1 + 0.2f, trim, roof);
            if (dist < 90 * s_detail) abox(x0 + 3, y1 + 0.6f, z0 + 3, x0 + 6, y1 + 2.4f, z0 + 5, 0xB0B0B0, 0xC8C8C8);   // a roof unit
            break;
        default: break;
    }
}

// ================================================================ things on the sidewalks
void palm(const PropI &p, float dist)
{
    float s = p.size;
    float lean_a = p.seed * 0.0246f, lean = 0.5f + (p.seed & 7) * 0.12f;
    float lx = sinf(lean_a) * lean, lz = cosf(lean_a) * lean;
    const float H = 7.5f * s;
    const uint32_t BARK = 0x8C7050, BARK2 = 0x765C40, FROND = 0x3E8C3A, FROND2 = 0x5AA846;
    int segs = dist < 45 * s_detail ? 5 : 2;
    V3 prev(p.x, 0, p.z);
    for (int i = 1; i <= segs; i++) {
        float u = (float)i / segs;
        V3 q(p.x + lx * u * u * 2, H * u, p.z + lz * u * u * 2);
        float w = 0.42f * s * (1 - 0.3f * u);
        beam(prev, q, w, w, (i & 1) ? BARK : BARK2);
        prev = q;
    }
    // the crown: fronds out and drooping
    int nf = dist < 45 * s_detail ? 7 : dist < 110 * s_detail ? 5 : 3;
    for (int k = 0; k < nf; k++) {
        float a = k * 6.2831853f / nf + p.seed * 0.1f;
        float ca = cosf(a), sa = sinf(a);
        V3 m(prev.x + ca * 1.7f * s, prev.y + 0.35f * s, prev.z + sa * 1.7f * s);
        beam(prev, m, 0.62f * s, 0.12f, FROND2);
        if (nf > 3) {
            V3 e(m.x + ca * 1.5f * s, m.y - 1.15f * s, m.z + sa * 1.5f * s);
            beam(m, e, 0.5f * s, 0.1f, FROND);
        }
    }
    if (dist < 45 * s_detail) obox(prev + V3(0, -0.25f, 0), V3(1, 0, 0), V3(0, 1, 0), V3(0, 0, 1), 0.32f * s, 0.25f * s, 0.32f * s, 0x6A5030);
}
void tree(const PropI &p, float dist)
{
    float s = p.size;
    obox(V3(p.x, 1.3f * s, p.z), V3(1, 0, 0), V3(0, 1, 0), V3(0, 0, 1), 0.25f * s, 1.3f * s, 0.25f * s, 0x6E5034);
    obox(V3(p.x, 3.6f * s, p.z), V3(1, 0, 0), V3(0, 1, 0), V3(0, 0, 1), 1.9f * s, 1.3f * s, 1.9f * s, 0x3C7A34);
    if (dist < 70 * s_detail) obox(V3(p.x + 0.3f, 5.1f * s, p.z - 0.2f), V3(1, 0, 0), V3(0, 1, 0), V3(0, 0, 1), 1.2f * s, 0.7f * s, 1.2f * s, 0x4C9040);
}
void lamp(const PropI &p, float dist)
{
    if (dist > 80 * s_detail) return;
    obox(V3(p.x, 3, p.z), V3(1, 0, 0), V3(0, 1, 0), V3(0, 0, 1), 0.09f, 3, 0.09f, 0x3A4048);
    // the arm reaches over the nearer road
    float lx = p.x - floorf(p.x / P + 0.5f) * P, lz = p.z - floorf(p.z / P + 0.5f) * P;
    float dx = fabsf(lx) < fabsf(lz) ? (lx > 0 ? -1.0f : 1.0f) : 0, dz = dx == 0 ? (lz > 0 ? -1.0f : 1.0f) : 0;
    beam(V3(p.x, 6, p.z), V3(p.x + dx * 2.2f, 6.1f, p.z + dz * 2.2f), 0.12f, 0.12f, 0x3A4048);
    obox(V3(p.x + dx * 2.3f, 5.95f, p.z + dz * 2.3f), V3(1, 0, 0), V3(0, 1, 0), V3(0, 0, 1), 0.3f, 0.1f, 0.3f, 0xFFF4D0);
}

void city_blocks()
{
    const V3 &e = s_cam.eye;
    float R = s_cam.farz;
    int bx0 = (int)floorf((e.x - R) / P), bx1 = (int)floorf((e.x + R) / P);
    int bz0 = (int)floorf((e.z - R) / P), bz1 = (int)floorf((e.z + R) / P);
    // the visible blocks, nearest first (when the triangles run out, the far ones go)
    struct BI { int16_t bx, bz; float d; } list[200];
    int n = 0;
    for (int bz = bz0; bz <= bz1; bz++)
        for (int bx = bx0; bx <= bx1; bx++) {
            float cx = (bx + 0.5f) * P, cz = (bz + 0.5f) * P;
            float d = hypotf(cx - e.x, cz - e.z);
            if (d > R + P * 0.71f) continue;
            if (block(bx, bz) == B_WATER && !(causeway_h(bz, bx) || causeway_h(bz + 1, bx))) continue;
            if (!visible(bx * (float)P - 2, 0, bz * (float)P - 2, (bx + 1) * (float)P + 2, 170, (bz + 1) * (float)P + 2)) continue;
            if (n >= 200) break;
            int k = n++;
            while (k > 0 && list[k - 1].d > d) { list[k] = list[k - 1]; k--; }
            list[k] = {(int16_t)bx, (int16_t)bz, d};
        }
    Bld bl[MAX_BLD];
    PropI pr[MAX_PROP];
    for (int i = 0; i < n; i++) {
        int bx = list[i].bx, bz = list[i].bz;
        int nb = buildings(bx, bz, bl);
        for (int k = 0; k < nb; k++) {
            const Bld &b = bl[k];
            float cx = (b.x0 + b.x1) * 0.5f, cz = (b.z0 + b.z1) * 0.5f;
            float d = hypotf(cx - e.x, cz - e.z) - 0.5f * fmaxf(b.x1 - b.x0, b.z1 - b.z0);
            if (d > R) continue;
            if (b.style == ST_CONTAINER && d > 120 * s_detail) continue;
            if (!visible(b.x0 - 1, b.y0, b.z0 - 1, b.x1 + 1, b.y0 + b.h + 4, b.z1 + 1)) continue;
            building(b, d);
        }
        if (list[i].d > 170 * s_detail + 45) continue;
        int np = props(bx, bz, pr);
        for (int k = 0; k < np; k++) {
            const PropI &p = pr[k];
            float d = hypotf(p.x - e.x, p.z - e.z);
            if (d > 150 * s_detail) continue;
            if (!visible(p.x - 4, 0, p.z - 4, p.x + 4, 10, p.z + 4)) continue;
            switch (p.kind) {
                case PR_PALM: palm(p, d); break;
                case PR_TREE: tree(p, d); break;
                case PR_LAMP: lamp(p, d); break;
                default:
                    if (d < 50 * s_detail) obox(V3(p.x, 0.45f, p.z), V3(1, 0, 0), V3(0, 1, 0), V3(0, 0, 1), 0.9f, 0.22f, 0.3f, 0x9A6A3A);
                    break;
            }
        }
    }
}

// ================================================================ cars and people
const uint32_t SKIN[4] = {0xF1C7A5, 0xD49A6A, 0xA86A40, 0x6A4028};
const uint32_t HAIR[8] = {0x1E1612, 0x3A2416, 0x6A4424, 0xC89A48, 0xE8D8B0, 0x8A2A1A, 0x101010, 0x707070};
const uint32_t SHIRT[16] = {0xF2F2F2, 0xE84A5F, 0x2BB3B0, 0xF7C548, 0x3A6EA5, 0xF28AB3, 0x56B870, 0xF08A3C,
                            0x7A4FA0, 0x22252A, 0x9ED3F0, 0xC8283A, 0xEDE0C4, 0x2F8F6F, 0xFF6F61, 0x4A4A8A};
const uint32_t PANTS[8] = {0x2B3A55, 0x3A3A3A, 0xC8B48A, 0x5A6E8A, 0xF2F2F2, 0x6A4A30, 0x22252A, 0x8A3A3A};
// a car's frame from its pose
struct Frame { V3 o, r, u, f; V3 at(float x, float y, float z) const { return o + r * x + u * y + f * z; } };
Frame car_frame(const ScCar &c)
{
    float y = c.yaw * 0.000174533f, p = c.pitch * 0.000174533f, q = c.roll * 0.000174533f;
    V3 f(sinf(y), 0, cosf(y)), r(cosf(y), 0, -sinf(y)), u(0, 1, 0);
    V3 f2 = f * cosf(p) + u * sinf(p), u2 = u * cosf(p) - f * sinf(p);
    V3 r3 = r * cosf(q) - u2 * sinf(q), u3 = u2 * cosf(q) + r * sinf(q);
    return {V3(c.x, c.y_cm * 0.01f, c.z), r3, u3, f2};
}
// a box in the car's own frame: [x0,x1] x [y0,y1] x [z0,z1]
inline void cbox(const Frame &F, float x0, float y0, float z0, float x1, float y1, float z1, uint32_t col)
{
    obox(F.at((x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (z0 + z1) * 0.5f), F.r, F.u, F.f, (x1 - x0) * 0.5f, (y1 - y0) * 0.5f, (z1 - z0) * 0.5f, col);
}
void car(const ScCar &c, float dist)
{
    Frame F = car_frame(c);
    const CarDims &cd = CAR_DIMS[c.model < CM_COUNT ? c.model : 0];
    float w = cd.hw, l = cd.hl;
    uint32_t paint = CAR_COL[c.color % 12];
    const uint32_t GLASS = 0x26343E, TIRE = 0x1A1A1C, DARK = 0x2A2C30, CHROME = 0xC8CCD0;
    uint32_t tail = (c.flags & CF_BRAKE) ? 0xFF2A20 : 0xA02420, head = 0xFFF6DC;
    if (s_nshadow + 2 <= MAXSHADOW) {
        s_shadow[s_nshadow++] = {F.o.x + F.f.x * l * 0.45f, F.o.z + F.f.z * l * 0.45f, w * 1.25f, 120};
        s_shadow[s_nshadow++] = {F.o.x - F.f.x * l * 0.45f, F.o.z - F.f.z * l * 0.45f, w * 1.25f, 120};
    }
    if (dist > 70 * s_detail) {
        // far: the body and the cabin
        cbox(F, -w, 0.25f, -l, w, 0.8f, l, paint);
        cbox(F, -w * 0.85f, 0.8f, -l * 0.45f, w * 0.85f, cd.h, l * 0.35f, c.model == CM_CONVERT ? paint : GLASS);
        return;
    }
    // the wheels (the front ones turn)
    float st = c.steer * 0.01745f;
    for (int k = 0; k < 4; k++) {
        float wx = (k & 1) ? w - 0.12f : -w + 0.12f, wz = (k < 2) ? l * 0.62f : -l * 0.6f;
        V3 r = F.r, f = F.f;
        if (k < 2 && st != 0) { r = F.r * cosf(st) - F.f * sinf(st); f = F.f * cosf(st) + F.r * sinf(st); }
        obox(F.at(wx, 0.32f, wz), r, F.u, f, 0.13f, 0.32f, 0.32f, TIRE);
        if (dist < 25 * s_detail) obox(F.at(wx + ((k & 1) ? 0.12f : -0.12f), 0.32f, wz), r, F.u, f, 0.02f, 0.16f, 0.16f, CHROME);
    }
    switch (c.model) {
        case CM_SPORT:
            cbox(F, -w, 0.22f, -l, w, 0.68f, l, paint);
            cbox(F, -w + 0.06f, 0.68f, 0.5f, w - 0.06f, 0.78f, l - 0.15f, paint);            // the long bonnet
            cbox(F, -w * 0.78f, 0.68f, -0.9f, w * 0.78f, cd.h - 0.08f, 0.5f, GLASS);
            cbox(F, -w * 0.72f, cd.h - 0.08f, -0.7f, w * 0.72f, cd.h, 0.2f, paint);
            cbox(F, -w, 0.95f, -l + 0.05f, w, 1.02f, -l + 0.4f, DARK);                      // the wing
            cbox(F, -w + 0.2f, 0.68f, -l + 0.2f, -w + 0.3f, 0.95f, -l + 0.3f, DARK);
            cbox(F, w - 0.3f, 0.68f, -l + 0.2f, w - 0.2f, 0.95f, -l + 0.3f, DARK);
            break;
        case CM_PICKUP:
            cbox(F, -w, 0.38f, -l, w, 1.0f, l, paint);
            cbox(F, -w * 0.9f, 1.0f, 0.05f, w * 0.9f, cd.h - 0.1f, 1.25f, GLASS);
            cbox(F, -w * 0.86f, cd.h - 0.1f, 0.15f, w * 0.86f, cd.h, 1.15f, paint);
            cbox(F, -w * 0.86f, 0.98f, -l + 0.15f, w * 0.86f, 1.0f, -0.05f, DARK);           // the bed floor
            break;
        case CM_VAN:
            cbox(F, -w, 0.35f, -l, w, cd.h, l - 0.9f, paint);
            cbox(F, -w, 0.35f, l - 0.9f, w, 1.1f, l, paint);
            cbox(F, -w * 0.94f, 1.1f, l - 0.9f, w * 0.94f, cd.h - 0.12f, l - 0.6f, GLASS);
            cbox(F, -w - 0.01f, 1.25f, -l + 0.6f, w + 0.01f, 1.7f, l - 1.1f, GLASS);          // side windows
            break;
        case CM_CONVERT:
            cbox(F, -w, 0.28f, -l, w, 0.8f, l, paint);
            cbox(F, -w * 0.82f, 0.8f, 0.55f, w * 0.82f, 1.12f, 0.65f, GLASS);               // the windscreen
            cbox(F, -w * 0.78f, 0.55f, -1.0f, w * 0.78f, 0.82f, 0.5f, 0x8A3A2A);            // the seats
            cbox(F, -w * 0.7f, 0.82f, -1.0f, w * 0.7f, 1.05f, -0.75f, 0x8A3A2A);
            break;
        default:   // sedan, taxi
            cbox(F, -w, 0.3f, -l, w, 0.82f, l, paint);
            cbox(F, -w * 0.96f, 0.82f, 0.9f, w * 0.96f, 0.92f, l - 0.08f, paint);          // the bonnet
            cbox(F, -w * 0.88f, 0.82f, -1.15f, w * 0.88f, cd.h - 0.12f, 0.88f, GLASS);
            cbox(F, -w * 0.84f, cd.h - 0.12f, -1.0f, w * 0.84f, cd.h, 0.7f, paint);
            if (c.model == CM_TAXI) {
                cbox(F, -0.3f, cd.h, -0.25f, 0.3f, cd.h + 0.22f, 0.15f, 0xFFFFFF);
                cbox(F, -w - 0.005f, 0.55f, -0.6f, w + 0.005f, 0.66f, 0.6f, 0x22252A);    // the checker band
            }
            break;
    }
    // bumpers, lights
    cbox(F, -w + 0.04f, 0.22f, l - 0.02f, w - 0.04f, 0.45f, l + 0.1f, c.model == CM_PICKUP || c.model == CM_VAN ? CHROME : DARK);
    cbox(F, -w + 0.04f, 0.22f, -l - 0.1f, w - 0.04f, 0.45f, -l + 0.02f, DARK);
    float ly = c.model == CM_SPORT ? 0.52f : c.model == CM_VAN || c.model == CM_PICKUP ? 0.78f : 0.6f;
    for (int sx : {-1, 1}) {
        cbox(F, sx > 0 ? w - 0.45f : -w + 0.12f, ly, l, sx > 0 ? w - 0.12f : -w + 0.45f, ly + 0.14f, l + 0.06f, head);
        cbox(F, sx > 0 ? w - 0.42f : -w + 0.1f, ly, -l - 0.06f, sx > 0 ? w - 0.1f : -w + 0.42f, ly + 0.15f, -l, tail);
    }
    if ((c.flags & CF_STALLED) && ((int)(s_t * 2.5f) & 1))
        for (int sx : {-1, 1}) cbox(F, sx * w - 0.08f, ly + 0.17f, -l - 0.05f, sx * w + 0.08f, ly + 0.27f, -l + 0.05f, 0xFFA020);
    // the driver
    if ((c.flags & CF_DRIVER) && dist < 40 * s_detail) {
        float hy = c.model == CM_SPORT ? 0.9f : c.model == CM_CONVERT ? 1.0f : 1.05f;
        cbox(F, -0.5f, hy, -0.4f, -0.22f, hy + 0.28f, -0.12f, SKIN[c.look & 3]);
        cbox(F, -0.51f, hy + 0.2f, -0.41f, -0.21f, hy + 0.32f, -0.11f, HAIR[(c.look >> 2) & 7]);
    }
}

void person(const ScPed &p, float dist)
{
    uint16_t lk = p.look;
    uint32_t skin = SKIN[lk & 3], hair = HAIR[(lk >> 2) & 7], shirt = SHIRT[(lk >> 5) & 15], pants = PANTS[(lk >> 9) & 7];
    bool hat = (lk >> 12) & 1;
    float wide = ((lk >> 13) & 1) ? 1.15f : 1.0f;
    bool player = p.state & PS_PLAYER;
    if (player) { shirt = 0xF7F2E6; pants = 0x3A4A6A; }
    int st = p.state & 0x7F;
    float yaw = p.yaw * 0.000174533f;
    V3 f(sinf(yaw), 0, cosf(yaw)), r(cosf(yaw), 0, -sinf(yaw)), u(0, 1, 0);
    // falling: the whole body tips over backwards about the feet
    float lean = p.lean / 255.0f * 1.5f;
    if (lean > 0) { V3 u2 = u * cosf(lean) - f * sinf(lean), f2 = f * cosf(lean) + u * sinf(lean); u = u2; f = f2; }
    V3 o(p.x, p.y_cm * 0.01f, p.z);
    if (s_nshadow < MAXSHADOW) s_shadow[s_nshadow++] = {p.x, p.z, 0.42f, 110};
    auto at = [&](float x, float y, float z) { return o + r * x + u * y + f * z; };
    if (dist > 45 * s_detail) {
        obox(at(0, 0.45f, 0), r, u, f, 0.16f * wide, 0.45f, 0.11f, pants);
        obox(at(0, 1.18f, 0), r, u, f, 0.22f * wide, 0.3f, 0.13f, shirt);
        obox(at(0, 1.6f, 0), r, u, f, 0.12f, 0.13f, 0.12f, skin);
        return;
    }
    float ph = p.anim / 255.0f * 6.2831853f;
    float amp = st == PS_RUN ? 0.85f : st == PS_WALK ? 0.5f : 0;
    float sw = sinf(ph) * amp;
    // legs and arms swing about the hips and shoulders
    for (int side : {-1, 1}) {
        float a = sw * side;
        V3 lf = f * cosf(a) - u * sinf(a), lu = u * cosf(a) + f * sinf(a);
        V3 hip = at(side * 0.1f * wide, 0.86f, 0);
        obox(hip - lu * 0.43f, r, lu, lf, 0.085f, 0.43f, 0.095f, pants);
        obox(hip - lu * 0.84f + lf * 0.05f, r, lu, lf, 0.09f, 0.05f, 0.14f, 0x2A2420);   // shoes
        float b = -sw * side * 0.8f;
        V3 af = f * cosf(b) - u * sinf(b), au = u * cosf(b) + f * sinf(b);
        V3 sh = at(side * 0.29f * wide, 1.42f, 0);
        obox(sh - au * 0.27f, r, au, af, 0.07f, 0.27f, 0.075f, shirt);
        obox(sh - au * 0.6f, r, au, af, 0.06f, 0.07f, 0.065f, skin);
    }
    obox(at(0, 1.16f, 0), r, u, f, 0.22f * wide, 0.31f, 0.12f, shirt);
    obox(at(0, 1.6f, 0), r, u, f, 0.12f, 0.13f, 0.12f, skin);
    obox(at(0, 1.72f, -0.01f), r, u, f, 0.13f, 0.04f, 0.13f, hair);
    if (hat) obox(at(0, 1.78f, 0.03f), r, u, f, 0.18f, 0.03f, 0.2f, 0xEDE0C4);
    if (player) obox(at(0, 1.26f, 0.125f), r, u, f, 0.14f, 0.16f, 0.005f, 0x2BB3B0);   // the print on your shirt
}

// ================================================================ the ground, a row at a time
enum GC : uint8_t { G_ASPH, G_ASPH2, G_YEL, G_WHITE, G_CURB, G_WALK, G_JOINT, G_GRASS, G_GRASS2, G_SAND, G_SAND2, G_PLAZA, G_PLAZA2,
                    G_LOT, G_LOTLINE, G_WATER, G_WATER2, G_FOAM, G_PROM, G_PROM2, G_DECO, G_PATH, G_N };
const uint32_t GROUND[G_N] = {0x46484E, 0x3E4046, 0xE8B828, 0xE8E8E2, 0xD4D0C6, 0xCBC3B3, 0xA8A090, 0x5C9A44, 0x4E8A3A, 0xE9D6A6, 0xDCC690,
                              0xC2BAAA, 0xB2A998, 0x55575C, 0xD8C040, 0x2A9CB0, 0x5CC4D4, 0xF4F6F0, 0xEAA6B6, 0xF6E8E0, 0xE8DCD4, 0xD2C2A0};
inline uint32_t hh(int32_t x, int32_t z) { uint32_t h = (uint32_t)x * 73856093u ^ (uint32_t)z * 19349663u; h ^= h >> 13; h *= 0x5bd1e995u; return h ^ (h >> 15); }

HOT void ground_row(uint16_t *out, const uint32_t *zr, const Row &r)
{
    uint16_t pal[G_N];
    for (int i = 0; i < G_N; i++) pal[i] = be(mix_rgb(GROUND[i], HAZE, r.fogk));
    // what the row is fine enough to show: lines need a few centimetres a pixel, joints fewer
    bool lines = r.ppx < 0.16f, joints = r.ppx < 0.06f, speck = r.ppx < 0.05f;
    int32_t XF = r.X, ZF = r.Z;
    const int32_t dX = r.dX, dZ = r.dZ;
    int tw = (int)(s_t * 24);
    // far rows: every other pixel (each covers more than the detail there is to see)
    const int step = r.ppx > 0.12f ? 2 : 1;
    const int32_t sX = dX * step, sZ = dZ * step;
    for (int x = 0; x < SCR_W; x += step, XF += sX, ZF += sZ) {
        // only where nothing stands in front (the triangles are drawn first)
        bool c0 = zr[x] != 0, c1 = step == 1 || x + 1 >= SCR_W || zr[x + 1] != 0;
        if (c0 && c1) continue;
        CNT(0, 1);
        int32_t X = XF >> 8, Z = ZF >> 8;   // 1/64 m
        uint8_t g;
        if ((uint32_t)X >= (uint32_t)(NB * P * 64) || (uint32_t)Z >= (uint32_t)(NB * P * 64)) {
            g = ((hh(X >> 7, (Z >> 7) + (tw >> 3)) & 31) == 0) ? G_WATER2 : G_WATER;
            if (!c0) out[x] = pal[g];
            if (!c1) out[x + 1] = pal[g];
            continue;
        }
        int bx = X >> 12, bz = Z >> 12, lx = X & 4095, lz = Z & 4095;
        uint8_t e = s_be[bz][bx];
        int dv, dh;
        bool rv, rh, cw;
        if (lx < 2048) { dv = lx; rv = e & 1; } else { dv = 4096 - lx; rv = e & 2; }
        if (lz < 2048) { dh = lz; rh = e & 4; cw = e & 16; } else { dh = 4096 - lz; rh = e & 8; cw = e & 32; }
        int d = 1 << 20;
        bool onv = false;
        if (rv) { d = dv; onv = true; }
        if (rh && dh < d) { d = dh; onv = false; }
        if (d < 448) {
            bool water_blk = (s_bt[bz][bx] & 0x7F) == B_WATER;
            if (d < 256) {
                g = (speck && (hh(X >> 3, Z >> 3) & 7) == 0) ? G_ASPH2 : G_ASPH;
                bool junction = rv && rh && dv < 256 && dh < 256;
                if (lines && !junction) {
                    int across = onv ? (lx < 2048 ? lx : lx - 4096) : (lz < 2048 ? lz : lz - 4096);
                    int a = across < 0 ? -across : across;
                    int other = onv ? dh : dv;
                    bool rother = onv ? rh : rv;
                    if (rother && other >= 288 && other < 420 && a < 236) { if (((across + 4096) >> 5) & 1) g = G_WHITE; }   // the crossing
                    else if (a >= 4 && a < 11 && !(rother && other < 420)) g = G_YEL;                                        // two yellow lines
                    else if (a >= 222 && a < 230) g = G_WHITE;                                                                // the edges
                }
            } else if (water_blk && cw && !onv) {
                g = d < 333 ? G_CURB : (((hh(X >> 7, (Z >> 7) + (tw >> 3)) & 31) == 0) ? G_WATER2 : G_WATER);
            } else if (d < 272) g = G_CURB;
            else {
                g = G_WALK;
                if (joints && (((X & 127) < 3) || ((Z & 127) < 3))) g = G_JOINT;
            }
        } else {
            switch (s_bt[bz][bx] & 0x7F) {
                case B_WATER: g = ((hh(X >> 7, (Z >> 7) + (tw >> 3)) & 31) == 0) ? G_WATER2 : G_WATER; break;
                case B_RES:
                    g = (hh(X >> 8, Z >> 8) & 3) == 0 ? G_GRASS2 : G_GRASS;
                    break;
                case B_PARK: {
                    int cx = lx - 2048, cz = lz - 2048;
                    if ((cx > -80 && cx < 80) || (cz > -80 && cz < 80)) g = G_PATH;   // the paths across it
                    else g = (hh(X >> 8, Z >> 8) & 3) == 0 ? G_GRASS2 : G_GRASS;
                    break;
                }
                case B_PORT: g = (lines && ((lx & 1023) < 8 || (lz & 2047) < 8)) ? G_LOTLINE : G_LOT; break;
                case B_DOWN: g = (joints && (((X & 255) < 4) || ((Z & 255) < 4))) ? G_PLAZA2 : G_PLAZA; break;
                case B_DECO: g = (joints && (((X & 127) < 3) || ((Z & 127) < 3))) ? G_JOINT : G_DECO; break;
                case B_BEACH: {
                    if (lx < 640) {
                        // the promenade: a wavy two-colour paving
                        int w = (lz >> 6) & 15, wv = w < 8 ? w : 15 - w;
                        g = lines ? ((((lx >> 5) + wv) & 7) < 2 ? G_PROM : G_PROM2) : G_PROM2;
                    } else {
                        // the sand, then the surf (it comes and goes), then the sea
                        int surf = s_surf[(Z >> 9) & 255];
                        if (lx < surf - 40) g = (speck && (hh(X >> 2, Z >> 2) & 7) == 0) ? G_SAND2 : G_SAND;
                        else if (lx < surf + 40) g = G_FOAM;
                        else g = ((hh(X >> 7, (Z >> 7) + (tw >> 3)) & 31) == 0) ? G_WATER2 : G_WATER;
                    }
                    break;
                }
                default: {
                    bool lot = s_bt[bz][bx] & 0x80;
                    if (lot) g = (lines && ((lx & 255) < 6) && ((lz & 1023) > 160)) ? G_WHITE : G_LOT;
                    else g = (joints && ((((X >> 6) ^ (Z >> 6)) & 1))) ? G_PLAZA2 : G_PLAZA;
                    break;
                }
            }
        }
        if (!c0) out[x] = pal[g];
        if (!c1) out[x + 1] = pal[g];
    }
}

}  // namespace

// ================================================================ the API
bool init()
{
    city::init();
    for (s_maxtri = MAXTRI; s_maxtri >= 600; s_maxtri -= 200) if ((s_tri = (STri *)malloc(sizeof(STri) * s_maxtri))) break;
    for (s_maxtex = MAXTEX; s_maxtex >= 128; s_maxtex -= 128) if ((s_tex = (TexTri *)malloc(sizeof(TexTri) * s_maxtex))) break;
    if (!s_tri) s_maxtri = 0;
    if (!s_tex) s_maxtex = 0;
    for (int i = 0; i < (int)sizeof s_glow; i++) {
        float d = sqrtf(i * 16.0f);
        float k = 1 - d / 70;
        s_glow[i] = (uint8_t)(d < 9 ? 16 : k <= 0 ? 0 : (int)(k * 15.99f));
    }
    for (int bz = 0; bz < NB; bz++)
        for (int bx = 0; bx < NB; bx++) {
            uint8_t e = 0;
            if (road_v(bx, bz)) e |= 1;
            if (road_v(bx + 1, bz)) e |= 2;
            if (road_h(bz, bx)) e |= 4;
            if (road_h(bz + 1, bx)) e |= 8;
            if (causeway_h(bz, bx)) e |= 16;
            if (causeway_h(bz + 1, bx)) e |= 32;
            s_be[bz][bx] = e;
            s_bt[bz][bx] = (uint8_t)(block(bx, bz) | ((block(bx, bz) == B_MID && (hash(bx, bz, 3) & 3) == 0) ? 0x80 : 0));
        }
    return s_tri && s_tex;
}
void detail(float d) { s_detail = d < 0.45f ? 0.45f : d > 1 ? 1 : d; }
int tris() { return s_nt; }
int dropped() { return s_drop; }
int capacity() { return s_maxtri; }

void frame(const ScState &st, const ScCar *cars, const ScPed *peds, float t)
{
    s_t = t;
    s_nt = s_drop = s_ntex = s_nshadow = s_nspark = 0;
    Cam &c = s_cam;
    c.eye = V3(st.eye[0], st.eye[1], st.eye[2]);
    V3 at(st.at[0], st.at[1], st.at[2]);
    c.f = norm(at - c.eye);
    c.r = cross(V3(0, 1, 0), c.f);
    if (len2(c.r) < 1e-8f) c.r = V3(1, 0, 0);
    c.r = norm(c.r);
    c.u = cross(c.f, c.r);
    c.F = (st.fov > 0.3f ? st.fov : 0.85f) * SCR_W;
    c.nearz = 0.2f;
    c.farz = 150 + 140 * s_detail;
    c.fog0 = c.farz * 0.32f;
    c.fog1 = c.farz;
    for (int i = 0; i < 256; i++) s_surf[i] = (int16_t)(3328 + sinf(t * 0.9f + i * 0.7f) * 64);
    // the sun: low in the west-south-west
    float az = 250 * 0.0174533f, el = 17 * 0.0174533f;
    s_light = norm(V3(sinf(az) * cosf(el), sinf(el), cosf(az) * cosf(el)));
    V3 sv = c.to_view(c.eye + s_light * 1000);
    s_sun_vis = sv.z > 0;
    if (s_sun_vis) { s_sun_sx = SCR_W * 0.5f + sv.x / sv.z * c.F; s_sun_sy = SCR_H * 0.5f - sv.y / sv.z * c.F; }
    // the rows: where each meets the ground, the sky above
    for (int y = 0; y < SCR_H; y++) {
        Row &r = s_row[y];
        V3 d0 = c.f + c.u * ((SCR_H * 0.5f - (y + 0.5f)) / c.F);
        float el2 = d0.y / len(d0);
        uint32_t sky = el2 > 0.25f ? mix_rgb(SKY_MID, SKY_TOP, (int)(fminf(1, (el2 - 0.25f) * 2.2f) * 256)) : mix_rgb(SKY_LOW, SKY_MID, (int)(fmaxf(0, el2 / 0.25f) * 256));
        if (el2 < 0.03f) sky = mix_rgb(HAZE, SKY_LOW, (int)(fmaxf(0, el2 / 0.03f) * 256));
        r.sky = be(sky);
        r.ground = 0;
        if (d0.y < -1e-5f && c.eye.y > 0) {
            float tt = -c.eye.y / d0.y;
            float dist = tt * len(d0);
            if (dist < c.farz * 1.6f) {
                V3 g = c.eye + d0 * tt;
                float k = tt / c.F;
                float dux = c.r.x * k, duz = c.r.z * k;
                float ux = g.x - dux * (SCR_W * 0.5f - 0.5f), uz = g.z - duz * (SCR_W * 0.5f - 0.5f);
                r.X = (int32_t)(ux * 16384); r.Z = (int32_t)(uz * 16384);
                r.dX = (int32_t)(dux * 16384); r.dZ = (int32_t)(duz * 16384);
                r.dist = dist;
                r.ppx = sqrtf(dux * dux + duz * duz);
                r.fogk = (uint8_t)(fogk(dist) * 255);
                r.ground = 1;
            }
        }
    }
    // near things first: when the triangles run out it is the far city that goes
    for (int i = 0; i < st.ncar; i++) {
        float d = hypotf(cars[i].x - c.eye.x, cars[i].z - c.eye.z);
        if (d > c.farz) continue;
        float hl = CAR_DIMS[cars[i].model % CM_COUNT].hl + 0.5f;
        if (!visible(cars[i].x - hl, cars[i].y_cm * 0.01f, cars[i].z - hl, cars[i].x + hl, cars[i].y_cm * 0.01f + 2.2f, cars[i].z + hl)) continue;
        car(cars[i], d);
    }
    for (int i = 0; i < st.nped; i++) {
        float d = hypotf(peds[i].x - c.eye.x, peds[i].z - c.eye.z);
        if (d > 90 * s_detail) continue;
        if (!visible(peds[i].x - 1, 0, peds[i].z - 1, peds[i].x + 1, 2, peds[i].z + 1)) continue;
        person(peds[i], d);
    }
    city_blocks();
}

#if !defined(ESP_PLATFORM)
double g_prof[4];

static double pnow() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
#define PROF(i, t) g_prof[i] += pnow() - t
#else
#define PROF(i, t)
static inline double pnow() { return 0; }
#endif
HOT void band(uint16_t *col, uint32_t *zb, int y0, int y1)
{
    const int W = SCR_W;
    double pt0 = pnow();
    memset(zb, 0, (size_t)W * (y1 - y0) * 4);
    PROF(0, pt0);
    double pt1 = pnow();
    // ---- the triangles
    for (int i = 0; i < s_nt; i++) {
        const STri &t = s_tri[i];
        int ymn = t.y[0] < t.y[1] ? t.y[0] : t.y[1], ymx = t.y[0] > t.y[1] ? t.y[0] : t.y[1];
        if (t.y[2] < ymn) ymn = t.y[2];
        if (t.y[2] > ymx) ymx = t.y[2];
        int ty0 = (ymn + 7) >> 4, ty1 = ((ymx + 7) >> 4) - 1;
        CNT(6, 1);
        if (ty1 < y0 || ty0 >= y1) continue;
        CNT(1, 1);
        int a = 0, b = 1, c = 2;
        if (t.y[a] > t.y[b]) { int k = a; a = b; b = k; }
        if (t.y[b] > t.y[c]) { int k = b; b = c; c = k; }
        if (t.y[a] > t.y[b]) { int k = a; a = b; b = k; }
        float ax = t.x[a] * (1 / 16.0f), ay = t.y[a] * (1 / 16.0f), bx = t.x[b] * (1 / 16.0f), by = t.y[b] * (1 / 16.0f), cx = t.x[c] * (1 / 16.0f), cy = t.y[c] * (1 / 16.0f);
        float az = t.z[a], bz = t.z[b], cz = t.z[c];
        float e1x = bx - ax, e1y = by - ay, e2x = cx - ax, e2y = cy - ay;
        float det = e1x * e2y - e2x * e1y;
        if (fabsf(det) < 1e-4f) continue;
        float id = frcp(det);
        float A = ((bz - az) * e2y - (cz - az) * e1y) * id;
        float B = ((cz - az) * e1x - (bz - az) * e2x) * id;
        float C = az - A * ax - B * ay;
        float sac = (cy - ay) > 1e-6f ? (cx - ax) * frcp(cy - ay) : 0;
        float sab = (by - ay) > 1e-6f ? (bx - ax) * frcp(by - ay) : 0;
        float sbc = (cy - by) > 1e-6f ? (cx - bx) * frcp(cy - by) : 0;
        int r0 = ty0 > y0 ? ty0 : y0, r1 = ty1 < y1 - 1 ? ty1 : y1 - 1;
        int32_t dz = (int32_t)A;
        if (t.tex != 0xFFFF) {
            const TexTri &tx = s_tex[t.tex];
            float sa = tx.s[a] * az, sb = tx.s[b] * bz, sc = tx.s[c] * cz;
            float ta = tx.t[a] * az, tb = tx.t[b] * bz, tc = tx.t[c] * cz;
            float As = ((sb - sa) * e2y - (sc - sa) * e1y) * id, Bs = ((sc - sa) * e1x - (sb - sa) * e2x) * id, Cs = sa - As * ax - Bs * ay;
            float At = ((tb - ta) * e2y - (tc - ta) * e1y) * id, Bt = ((tc - ta) * e1x - (tb - ta) * e2x) * id, Ct = ta - At * ax - Bt * ay;
            TexRowFn fn = TEX_ROW[tx.kind < K_N ? tx.kind : 0];
            for (int y = r0; y <= r1; y++) {
                float yc = y + 0.5f;
                float xl = ax + (yc - ay) * sac;
                float xr = yc < by ? ax + (yc - ay) * sab : bx + (yc - by) * sbc;
                if (xl > xr) { float k = xl; xl = xr; xr = k; }
                int x0 = iround(xl), x1 = iround(xr);
                if (x0 < 0) x0 = 0;
                if (x1 > W) x1 = W;
                if (x1 <= x0) continue;
                float xc = x0 + 0.5f;
                float zs = A * xc + B * yc + C;
                CNT(2, 1);
                fn(col + (y - y0) * W + x0, zb + (y - y0) * W + x0, x1 - x0, (int32_t)(zs < 1 ? 1 : zs), dz, zs, A,
                   As * xc + Bs * yc + Cs, As, At * xc + Bt * yc + Ct, At, tx.c);
            }
            continue;
        }
        uint16_t colr = t.col;
        for (int y = r0; y <= r1; y++) {
            float yc = y + 0.5f;
            float xl = ax + (yc - ay) * sac;
            float xr = yc < by ? ax + (yc - ay) * sab : bx + (yc - by) * sbc;
            if (xl > xr) { float k = xl; xl = xr; xr = k; }
            int x0 = iround(xl), x1 = iround(xr);
            if (x0 < 0) x0 = 0;
            if (x1 > W) x1 = W;
            if (x1 <= x0) continue;
            float zs = A * (x0 + 0.5f) + B * yc + C;
            if (zs < 1) zs = 1;
            int32_t z = (int32_t)zs;
            uint32_t *zp = zb + (y - y0) * W + x0;
            uint16_t *cp = col + (y - y0) * W + x0;
            CNT(2, 1); CNT(3, x1 - x0);
            for (int n = x1 - x0; n > 0; n--) {
                if ((uint32_t)z > *zp) { *zp = (uint32_t)z; *cp = colr; CNT(4, 1); }
                z += dz;
                zp++; cp++;
            }
        }
    }
    PROF(1, pt1);
    double pt2 = pnow();
    // ---- the sky and the ground
    for (int y = y0; y < y1; y++) {
        uint16_t *row = col + (y - y0) * W;
        uint32_t *zr = zb + (y - y0) * W;
        const Row &r = s_row[y];
        if (!r.ground) {
            for (int x = 0; x < W; x++) if (!zr[x]) row[x] = r.sky;
            // the sun and its glow: 16 shades of this row's sky toward the sun, picked by squared distance
            if (s_sun_vis) {
                int dy = y - (int)s_sun_sy;
                const int R = 70;
                if (dy > -R && dy < R) {
                    uint16_t sh[17];
                    uint16_t n = swap16(r.sky);
                    uint32_t base = ((n >> 11) << 19) | (((n >> 5) & 63) << 10) | ((n & 31) << 3);
                    for (int k = 0; k <= 16; k++) sh[k] = be(mix_rgb(base, SUN, k == 16 ? 256 : k * k * 150 / 256));
                    int cx = (int)s_sun_sx, xa = cx - R, xb = cx + R;
                    xa = xa < 0 ? 0 : xa; xb = xb > W ? W : xb;
                    for (int x = xa; x < xb; x++) {
                        int dx = x - cx, d2 = dx * dx + dy * dy;
                        if (d2 >= R * R || zr[x]) continue;
                        row[x] = sh[s_glow[d2 >> 4]];
                    }
                }
            }
            continue;
        }
        if (r.fogk >= 250) { uint16_t hc = be(HAZE); for (int x = 0; x < W; x++) if (!zr[x]) row[x] = hc; continue; }
        ground_row(row, zr, r);
        // the shadows under cars and people
        for (int k = 0; k < s_nshadow; k++) {
            const Shadow &s = s_shadow[k];
            // where the row crosses the disc: x(t) = X/64 + dX/64 t
            float ux = r.X / 16384.0f, uz = r.Z / 16384.0f, dx = r.dX / 16384.0f, dz = r.dZ / 16384.0f;
            float ox = ux - s.x, oz = uz - s.z;
            float A = dx * dx + dz * dz, B = 2 * (ox * dx + oz * dz), C = ox * ox + oz * oz - s.r * s.r;
            float disc = B * B - 4 * A * C;
            if (disc <= 0 || A < 1e-12f) continue;
            float sq = sqrtf(disc);
            float ia = frcp(2 * A);
            int a = ifloor((-B - sq) * ia) + 1, b = ifloor((-B + sq) * ia);
            a = a < 0 ? 0 : a; b = b >= W ? W - 1 : b;
            for (int x = a; x <= b; x++) if (!zr[x]) row[x] = dark_be(row[x], 256 - s.k);
        }
    }
    PROF(0, pt2);
}

}  // namespace rnd
