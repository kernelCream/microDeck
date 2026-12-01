// Makes shared/meshes.cpp: every kind's mesh, near and far, built from the catalogue's parts and
// stored compactly (int16 vertices, 8-byte triangles) so the CYD reads them straight from flash.
//   mkmesh > shared/meshes.cpp
#include "catalog.h"
#include "gfx.h"
#include <stdio.h>
#include <vector>
#include <string.h>
static uint16_t rgb565(uint32_t c) { return (uint16_t)(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)); }
namespace {
struct FT { int a, b, c; uint16_t col; int8_t n[3]; };
struct FMesh { std::vector<V3> v; std::vector<FT> t; };
struct Builder {
    FMesh M;
    bool ok = true;
    int vert(const V3 &p) { M.v.push_back(p); return (int)M.v.size() - 1; }
    void tri(int a, int b, int c, uint32_t rgb, const V3 &centre)
    {
        const V3 &A = M.v[a], &B = M.v[b], &C = M.v[c];
        V3 n = cross(B - A, C - A);
        float ln = len(n);
        if (ln < 1e-12f) return;
        n = n * (1 / ln);
        V3 mid = (A + B + C) * (1 / 3.0f);
        if (dot(n, mid - centre) < 0) { int k = b; b = c; c = k; n = -n; }
        FT t;
        t.a = a; t.b = b; t.c = c;
        t.col = rgb565(rgb);
        t.n[0] = (int8_t)lrintf(n.x * 127); t.n[1] = (int8_t)lrintf(n.y * 127); t.n[2] = (int8_t)lrintf(n.z * 127);
        M.t.push_back(t);
    }
};

// a primitive in its unit box [-1, 1]^3, then sized, turned and placed
struct Xf {
    V3 c, h;
    M3 rot;
    int axis;   // 0 as made, 1 lie along x, 2 lie along z
    V3 apply(V3 p) const
    {
        if (axis == 1) p = V3(p.y, p.x, p.z);
        else if (axis == 2) p = V3(p.x, p.z, p.y);
        p = V3(p.x * h.x, p.y * h.y, p.z * h.z);
        return c + mmul(rot, p);
    }
};

void prim(Builder &B, int pr, const Xf &x, uint32_t col, bool lo)
{
    const float PI2 = 6.2831853f;
    int base;
    switch (pr) {
        case BOX: {
            base = -1;
            int ix[8];
            for (int k = 0; k < 8; k++) ix[k] = B.vert(x.apply(V3(k & 1 ? 1.f : -1.f, k & 2 ? 1.f : -1.f, k & 4 ? 1.f : -1.f)));
            static const uint8_t F[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 5, 7, 3}};
            for (auto &f : F) { B.tri(ix[f[0]], ix[f[1]], ix[f[2]], col, x.c); B.tri(ix[f[0]], ix[f[2]], ix[f[3]], col, x.c); }
            (void)base;
            break;
        }
        case CYL: case CYLX: case CYLZ: {
            int n = lo ? 5 : 9;
            Xf xx = x;
            xx.axis = pr == CYLX ? 1 : pr == CYLZ ? 2 : 0;
            int b0 = B.vert(xx.apply(V3(1, -1, 0)));
            for (int k = 1; k < n; k++) B.vert(xx.apply(V3(cosf(PI2 * k / n), -1, sinf(PI2 * k / n))));
            for (int k = 0; k < n; k++) B.vert(xx.apply(V3(cosf(PI2 * k / n), 1, sinf(PI2 * k / n))));
            for (int k = 1; k + 1 < n; k++) { B.tri(b0, b0 + k, b0 + k + 1, col, x.c); B.tri(b0 + n, b0 + n + k, b0 + n + k + 1, col, x.c); }
            for (int k = 0; k < n; k++) { int a = b0 + k, b = b0 + (k + 1) % n; B.tri(a, b, b + n, col, x.c); B.tri(a, b + n, a + n, col, x.c); }
            break;
        }
        case CONE: case CONEX: {
            int n = lo ? 4 : 7;
            Xf xx = x;
            xx.axis = pr == CONEX ? 1 : 0;
            int b0 = B.vert(xx.apply(V3(1, -1, 0)));
            for (int k = 1; k < n; k++) B.vert(xx.apply(V3(cosf(PI2 * k / n), -1, sinf(PI2 * k / n))));
            int ap = B.vert(xx.apply(V3(0, 1, 0)));
            for (int k = 1; k + 1 < n; k++) B.tri(b0, b0 + k, b0 + k + 1, col, x.c);
            for (int k = 0; k < n; k++) B.tri(b0 + k, b0 + (k + 1) % n, ap, col, x.c);
            break;
        }
        case WEDGE: {
            int v[6];
            static const float P[6][3] = {{-1, -1, -1}, {1, -1, -1}, {1, -1, 1}, {-1, -1, 1}, {-1, 1, 0}, {1, 1, 0}};
            for (int k = 0; k < 6; k++) v[k] = B.vert(x.apply(V3(P[k][0], P[k][1], P[k][2])));
            B.tri(v[0], v[1], v[2], col, x.c); B.tri(v[0], v[2], v[3], col, x.c);
            B.tri(v[0], v[1], v[5], col, x.c); B.tri(v[0], v[5], v[4], col, x.c);
            B.tri(v[3], v[2], v[5], col, x.c); B.tri(v[3], v[5], v[4], col, x.c);
            B.tri(v[0], v[3], v[4], col, x.c); B.tri(v[1], v[2], v[5], col, x.c);
            break;
        }
        case SPH: case HEMI: {
            bool hemi = pr == HEMI;
            int sl = lo ? 4 : 8, st = lo ? (hemi ? 1 : 2) : (hemi ? 2 : 4);
            // rings from the bottom (a sphere) or the base (a dome) to the top
            int first = -1;
            int bottom = -1;
            if (!hemi) bottom = B.vert(x.apply(V3(0, -1, 0)));
            int rings = hemi ? st : st - 1;
            for (int j = 0; j < rings; j++) {
                float lat = hemi ? (PI2 / 4) * j / st : -PI2 / 4 + (PI2 / 2) * (j + 1) / st;
                float y = hemi ? -1 + 2 * sinf(lat) : sinf(lat), rr = cosf(lat);
                for (int k = 0; k < sl; k++) {
                    float a = PI2 * (k + (j & 1) * 0.5f) / sl;
                    int id = B.vert(x.apply(V3(rr * cosf(a), y, rr * sinf(a))));
                    if (first < 0) first = id;
                }
            }
            int top = B.vert(x.apply(V3(0, 1, 0)));
            if (hemi) {
                for (int k = 1; k + 1 < sl; k++) B.tri(first, first + k, first + k + 1, col, x.c);   // the flat base
            } else {
                for (int k = 0; k < sl; k++) B.tri(bottom, first + k, first + (k + 1) % sl, col, x.c);
            }
            for (int j = 0; j + 1 < rings; j++) {
                int a0 = first + j * sl, b0 = a0 + sl;
                for (int k = 0; k < sl; k++) {
                    int a = a0 + k, a1 = a0 + (k + 1) % sl, b = b0 + k, b1 = b0 + (k + 1) % sl;
                    if (j & 1) { B.tri(a, b1, b, col, x.c); B.tri(a, a1, b1, col, x.c); }
                    else { B.tri(a, a1, b, col, x.c); B.tri(a1, b1, b, col, x.c); }
                }
            }
            int lr = first + (rings - 1) * sl;
            for (int k = 0; k < sl; k++) B.tri(lr + k, lr + (k + 1) % sl, top, col, x.c);
            break;
        }
    }
}

M3 rot_xyz(int rx, int ry, int rz)
{
    const float D2 = 3.14159265f / 90;   // 2-degree steps
    Q4 q = qmul(qaxis(V3(0, 1, 0), ry * D2), qmul(qaxis(V3(1, 0, 0), rx * D2), qaxis(V3(0, 0, 1), rz * D2)));
    return qmat(q);
}

struct PRange { int part, t0, n; };
static std::vector<PRange> g_ranges;
FMesh build_parts(const Part *parts, int np, const V3 &dims, bool lo, const bool *use)
{
    Builder B;
    g_ranges.clear();
    for (int i = 0; i < np; i++) {
        if (use && !use[i]) continue;
        const Part &p = parts[i];
        Xf x;
        x.c = V3(p.x * 0.01f * dims.x, (p.y * 0.01f - 0.5f) * dims.y, p.z * 0.01f * dims.z);
        x.h = V3(p.sx * 0.005f * dims.x, p.sy * 0.005f * dims.y, p.sz * 0.005f * dims.z);
        x.rot = rot_xyz(p.rx, p.ry, p.rz);
        x.axis = 0;
        int t0 = (int)B.M.t.size();
        prim(B, p.prim, x, p.rgb, lo);
        g_ranges.push_back({i, t0, (int)B.M.t.size() - t0});
    }
    return B.M;
}
}  // namespace

static int mat_of(int type, int part)
{
    for (int k = 0; k < N_MAT_ASSIGN; k++)
        if (MAT_ASSIGN[k].type == type && (MAT_ASSIGN[k].part == part || MAT_ASSIGN[k].part == 255)) return MAT_ASSIGN[k].mat;
    return 0;
}
// the material runs of the mesh just built: written out, their count returned
static int emit_runs(FILE *f, const char *name, int type)
{
    int n = 0;
    fprintf(f, "static const MRun %s_m[] = {", name);
    for (auto &r : g_ranges) {
        int mt = type < N_TYPES ? mat_of(type, r.part) : 0;
        if (!mt || !r.n) continue;
        fprintf(f, "%s{%d,%d,%d}", n ? "," : "", r.t0, r.n, mt);
        n++;
    }
    if (!n) fprintf(f, "{0,0,0}");
    fprintf(f, "};\n");
    return n;
}
static float emit(FILE *f, const char *name, const FMesh &m, int &tv, int &tt, int &bad)
{
    if (m.v.size() > 255) { fprintf(stderr, "%s: %d vertices (over 255)\n", name, (int)m.v.size()); bad++; }
    float mx = 1e-6f;
    for (auto &p : m.v) mx = fmaxf(mx, fmaxf(fabsf(p.x), fmaxf(fabsf(p.y), fabsf(p.z))));
    float k = mx / 32000;
    fprintf(f, "static const MV %s_v[] = {", name);
    for (size_t i = 0; i < m.v.size(); i++) fprintf(f, "%s{%d,%d,%d}", i ? "," : "", (int)lrintf(m.v[i].x / k), (int)lrintf(m.v[i].y / k), (int)lrintf(m.v[i].z / k));
    fprintf(f, "};\nstatic const MT %s_t[] = {", name);
    for (size_t i = 0; i < m.t.size(); i++) { const FT &t = m.t[i]; fprintf(f, "%s{%d,%d,%d,{%d,%d,%d},%u}", i ? "," : "", t.a, t.b, t.c, t.n[0], t.n[1], t.n[2], t.col); }
    fprintf(f, "};\n");
    tv += (int)m.v.size(); tt += (int)m.t.size();
    return k;
}

int main()
{
    FILE *f = stdout;
    fprintf(f, "// Made by tools/host/mkmesh from the catalogue: do not edit.\n#include \"gfx.h\"\n\n");
    static const Part BODY[] = {
        {SPH, 0, 30, 0, 100, 60, 90, 0, 0, 0, 0x3EC8B0}, {SPH, 0, 24, 30, 60, 30, 30, 0, 0, 0, 0xF4F0E0},
        {BOX, 46, 34, 26, 18, 10, 46, 0, 0, 0, 0x3EC8B0}, {BOX, -46, 34, 26, 18, 10, 46, 0, 0, 0, 0x3EC8B0},
    };
    static const Part HEAD[] = {
        {SPH, 0, 72, 0, 84, 50, 80, 0, 0, 0, 0x50D8C0}, {SPH, 18, 78, 34, 22, 16, 12, 0, 0, 0, 0xFFFFFF}, {SPH, -18, 78, 34, 22, 16, 12, 0, 0, 0, 0xFFFFFF},
        {SPH, 18, 78, 40, 10, 8, 6, 0, 0, 0, 0x202028}, {SPH, -18, 78, 40, 10, 8, 6, 0, 0, 0, 0x202028},
        {CYL, 0, 96, 0, 6, 16, 6, 0, 0, 0, 0x404048}, {SPH, 0, 100, 0, 20, 10, 20, 0, 0, 0, 0xFFD040},
    };
    static const Part FOOT[] = {{BOX, 0, 50, 0, 100, 100, 100, 0, 0, 0, 0xF08A3A}};
    int tv = 0, tt = 0, bad = 0;
    std::vector<int> nvh, nth, nvl, ntl;
    std::vector<float> kh, kl;
    std::vector<int> nrh;
    char nm[32];
    for (int type = 0; type < MX_COUNT; type++) {
        FMesh hi, lo;
        if (type < N_TYPES) {
            const ObjType &ty = TYPES[type];
            V3 dims(ty.dx * 0.001f, ty.dy * 0.001f, ty.dz * 0.001f);
            hi = build_parts(ty.parts, ty.nparts, dims, false, nullptr);
            bool use[32] = {false};
            float vmax = 0, vol[32];
            int np = ty.nparts < 32 ? ty.nparts : 32;
            for (int i = 0; i < np; i++) { const Part &p = ty.parts[i]; vol[i] = (float)p.sx * p.sy * p.sz; if (vol[i] > vmax) vmax = vol[i]; }
            int n = 0;
            for (int i = 0; i < np && n < 4; i++) if (vol[i] >= vmax * 0.15f) { use[i] = true; n++; }
            lo = build_parts(ty.parts, np, dims, true, use);
        } else {
            const Part *p = type == MX_BODY ? BODY : type == MX_HEAD ? HEAD : FOOT;
            int np = type == MX_BODY ? 4 : type == MX_HEAD ? 7 : 1;
            hi = build_parts(p, np, V3(1, 1, 1), false, nullptr);
            lo = build_parts(p, np, V3(1, 1, 1), true, nullptr);
        }
        snprintf(nm, sizeof nm, "h%d", type); kh.push_back(emit(f, nm, hi, tv, tt, bad));
        // (the hi mesh's ranges are long gone by now: rebuild them)
        if (type < N_TYPES) { const ObjType &ty = TYPES[type]; build_parts(ty.parts, ty.nparts, V3(ty.dx * 0.001f, ty.dy * 0.001f, ty.dz * 0.001f), false, nullptr); }
        else g_ranges.clear();
        nrh.push_back(emit_runs(f, nm, type));
        snprintf(nm, sizeof nm, "l%d", type); kl.push_back(emit(f, nm, lo, tv, tt, bad));
        nvh.push_back((int)hi.v.size()); nth.push_back((int)hi.t.size()); nvl.push_back((int)lo.v.size()); ntl.push_back((int)lo.t.size());
    }
    fprintf(f, "\nconst Mesh MESH_HI[MX_COUNT] = {");
    for (int type = 0; type < MX_COUNT; type++) fprintf(f, "%s{h%d_v, h%d_t, %d, %d, %.9gf, h%d_m, %d}", type ? "," : "", type, type, nvh[type], nth[type], kh[type], type, nrh[type]);
    fprintf(f, "};\nconst Mesh MESH_LO[MX_COUNT] = {");
    for (int type = 0; type < MX_COUNT; type++) fprintf(f, "%s{l%d_v, l%d_t, %d, %d, %.9gf, nullptr, 0}", type ? "," : "", type, type, nvl[type], ntl[type], kl[type]);
    fprintf(f, "};\n");
    fprintf(stderr, "%d vertices, %d triangles: %d KB\n", tv, tt, (tv * 6 + tt * 8) / 1024);
    return bad ? 1 : 0;
}
