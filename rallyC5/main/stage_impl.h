// TinyDeck Rally: the stages' code. Included by exactly one .cpp in each firmware (and the host tests).
#include "stage.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

// The championship: eight stages, each harder than the last. Medal times come from the bot
// (tools/host/medals); a stage with zeros gets times from its length until then.
const StageDef STAGES[] = {
    {"Lakeside Sprint", "Finland", TH_FOREST, 1101, 2600, 0, {182, 158, 140, 129}},
    {"Pine Ridge", "Finland", TH_FOREST, 1207, 3800, 1, {311, 271, 240, 221}},
    {"Red Canyon", "Morocco", TH_DESERT, 3301, 3600, 1, {292, 254, 225, 208}},
    {"Frozen Pass", "Sweden", TH_SNOW, 2203, 3400, 1, {338, 295, 262, 241}},
    {"Col de Turini", "France", TH_TARMAC, 4409, 4200, 2, {372, 324, 288, 265}},
    {"Dune Sea", "Morocco", TH_DESERT, 3511, 4800, 2, {433, 377, 334, 308}},
    {"Glacier Run", "Norway", TH_SNOW, 2617, 4600, 3, {367, 320, 284, 262}},
    {"Thousand Hairpins", "Italy", TH_TARMAC, 4723, 5400, 3, {483, 420, 373, 344}},
};
const int NSTAGES = sizeof STAGES / sizeof STAGES[0];

Stage g_stage;

const char *surface_name(int s)
{
    static const char *const N[] = {"gravel", "tarmac", "snow", "dirt", "grass", "sand", "rock", "ice"};
    return s >= 0 && s < SF_COUNT ? N[s] : "?";
}
const char *theme_name(int t)
{
    static const char *const N[] = {"Forest", "Snow", "Desert", "Tarmac"};
    return t >= 0 && t < TH_COUNT ? N[t] : "?";
}

namespace {

uint8_t SN[128 * 128];

inline uint32_t sh2(int x, int z, uint32_t seed)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)z * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
inline int sfl(float v) { int i = (int)v; return (v < i) ? i - 1 : i; }
inline float sclamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float ssmooth(float a, float b, float x) { float t = sclamp((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
inline float sridge(float n) { float r = 1 - fabsf(2 * n - 1); return r * r; }

struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 1) {}
    uint32_t u() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float f() { return (u() >> 8) * (1.0f / 16777216.0f); }        // 0..1
    float r(float a, float b) { return a + (b - a) * f(); }
};

}  // namespace

void stage_noise_init()
{
    uint32_t s = 0x1234567u;
    for (auto &v : SN) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        v = (uint8_t)(s >> 24);
    }
}

float stage_noise(float x, float z)
{
    int ix = sfl(x), iz = sfl(z);
    float fx = x - ix, fz = z - iz;
    fx = fx * fx * (3 - 2 * fx);
    fz = fz * fz * (3 - 2 * fz);
    int x0 = ix & 127, z0 = iz & 127, x1 = (ix + 1) & 127, z1 = (iz + 1) & 127;
    float a = SN[z0 * 128 + x0], b = SN[z0 * 128 + x1], c = SN[z1 * 128 + x0], d = SN[z1 * 128 + x1];
    float top = a + (b - a) * fx, bot = c + (d - c) * fx;
    return (top + (bot - top) * fz) * (1.0f / 255.0f);
}

float Stage::natural(float x, float z) const
{
    float n1 = stage_noise(x * (1 / 190.0f) + 11.3f, z * (1 / 190.0f) + 7.1f);
    float n2 = stage_noise(x * (1 / 61.0f) + 37.7f, z * (1 / 61.0f) + 11.9f);
    float n3 = stage_noise(x * (1 / 17.0f) + 5.3f, z * (1 / 17.0f) + 91.1f);
    switch (theme) {
        case TH_SNOW: return 95 * sridge(n1) + 22 * n2 + 1.6f * n3;
        case TH_DESERT: {
            // mesas: terraced plateaus with soft cliffs, and sand ripples on the low ground
            float t = 70 * n1 + 12 * n2;
            float step = 11;
            float k = t / step, f = k - sfl(k);
            float terr = (sfl(k) + ssmooth(0.72f, 1.0f, f)) * step;
            return terr + 0.7f * n3 + 0.5f * sinf(x * 0.21f + z * 0.07f);
        }
        case TH_TARMAC: return 75 * n1 + 20 * n2 + 1.2f * n3;
        default: return 26 * n1 + 7 * n2 + 1.4f * n3;
    }
}

bool Stage::build(int index)
{
    release();
    def = &STAGES[index];
    theme = def->theme;
    half_w = theme == TH_DESERT ? 4.2f : theme == TH_TARMAC ? 3.5f : theme == TH_SNOW ? 3.8f : 3.4f;
    Rng rng(def->seed);
    // ---- 1. control points: a random walk of headings that never comes back near itself
    const int MAXCP = 220;
    float cx[MAXCP], cz[MAXCP];
    int ncp = 0;
    float target = def->length + 200;   // lead-in and run-out
    float tw = def->twist;
    float gentle = (14 + 6 * tw) * 0.0174533f;
    float p_sharp = 0.10f + 0.06f * tw, p_hair = theme == TH_TARMAC ? 0.05f + 0.04f * tw : 0.015f * tw;
    float hd = 0;
    cx[0] = 0, cz[0] = -60;
    cx[1] = 0, cz[1] = 0;
    ncp = 2;
    float total = 60;
    int stuck = 0;
    int hair_left = 0;
    float hair_dir = 1;
    while (total < target && ncp < MAXCP - 1) {
        bool ok = false;
        for (int attempt = 0; attempt < 40 && !ok; attempt++) {
            float step = 46, dh;
            if (hair_left) { dh = hair_dir * rng.r(78, 92) * 0.0174533f; step = 24; }
            else {
                float r = rng.f();
                dh = rng.r(-1, 1) * gentle;
                if (r < p_sharp) dh = (rng.f() < 0.5f ? -1 : 1) * rng.r(35, 70) * 0.0174533f;
                else if (r < p_sharp + p_hair) {
                    hair_dir = rng.f() < 0.5f ? -1 : 1;
                    hair_left = 2;
                    dh = hair_dir * rng.r(78, 92) * 0.0174533f;
                    step = 24;
                }
            }
            if (attempt > 25) dh = rng.r(-1, 1) * 1.2f;   // getting stuck: try anything
            float nh = hd + dh;
            float nx = cx[ncp - 1] + step * sinf(nh), nz = cz[ncp - 1] + step * cosf(nh);
            if (fabsf(nx) > 1700 || fabsf(nz) > 1700) continue;
            bool clear = true;
            // switchbacks may run 60 m from their other leg; anything else keeps 95 m away
            for (int k = 0; k < ncp - 3 && clear; k++) {
                float dx = nx - cx[k], dz = nz - cz[k];
                float need = k >= ncp - 10 ? 58.0f : 95.0f;
                if (dx * dx + dz * dz < need * need) clear = false;
            }
            if (!clear) continue;
            cx[ncp] = nx, cz[ncp] = nz;
            ncp++;
            total += step;
            hd = nh;
            if (hair_left) hair_left--;
            ok = true;
        }
        if (!ok) {
            // back up and try again from a few points earlier
            int back = ncp > 6 ? 3 : 0;
            for (int k = 0; k < back; k++) {
                float dx = cx[ncp - 1] - cx[ncp - 2], dz = cz[ncp - 1] - cz[ncp - 2];
                total -= sqrtf(dx * dx + dz * dz);
                ncp--;
            }
            float dx = cx[ncp - 1] - cx[ncp - 2], dz = cz[ncp - 1] - cz[ncp - 2];
            hd = atan2f(dx, dz);
            hair_left = 0;
            if (++stuck > 60) break;
        }
    }
    // ---- 2. a Catmull-Rom spline through them, a point every ROAD_STEP metres
    int maxn = (int)(total / ROAD_STEP) + 64;
    pt = (RoadPt *)malloc(sizeof(RoadPt) * maxn);
    if (!pt) return false;
    n = 0;
    float acc = 0, px = cx[0], pz = cz[0];
    pt[n++] = {px, pz, 0, 0};
    for (int i = 0; i + 1 < ncp && n < maxn; i++) {
        int i0 = i > 0 ? i - 1 : 0, i3 = i + 2 < ncp ? i + 2 : ncp - 1;
        for (int k = 1; k <= 48; k++) {
            float t = k / 48.0f, t2 = t * t, t3 = t2 * t;
            float x = 0.5f * (2 * cx[i] + (-cx[i0] + cx[i + 1]) * t + (2 * cx[i0] - 5 * cx[i] + 4 * cx[i + 1] - cx[i3]) * t2 + (-cx[i0] + 3 * cx[i] - 3 * cx[i + 1] + cx[i3]) * t3);
            float z = 0.5f * (2 * cz[i] + (-cz[i0] + cz[i + 1]) * t + (2 * cz[i0] - 5 * cz[i] + 4 * cz[i + 1] - cz[i3]) * t2 + (-cz[i0] + 3 * cz[i] - 3 * cz[i + 1] + cz[i3]) * t3);
            float dx = x - px, dz = z - pz;
            float seg = sqrtf(dx * dx + dz * dz);
            while (acc + seg >= ROAD_STEP && n < maxn) {
                float u = (ROAD_STEP - acc) / seg;
                px += dx * u, pz += dz * u;
                dx = x - px, dz = z - pz;
                seg = sqrtf(dx * dx + dz * dz);
                acc = 0;
                pt[n++] = {px, pz, 0, 0};
            }
            acc += seg;
            px = x, pz = z;
        }
    }
    length = (n - 1) * ROAD_STEP;
    start_s = 60;
    finish_s = length - 60;
    split_s[0] = start_s + (finish_s - start_s) / 3;
    split_s[1] = start_s + 2 * (finish_s - start_s) / 3;
    // ---- 3. the height profile: the land, smoothed, gentle grades, then crests and jumps
    float *h = (float *)malloc(sizeof(float) * n), *t = (float *)malloc(sizeof(float) * n);
    if (!h || !t) { free(h); free(t); return false; }
    for (int i = 0; i < n; i++) h[i] = natural(pt[i].x, pt[i].z) * 0.85f;
    for (int pass = 0; pass < 4; pass++) {
        const int R = 7;
        for (int i = 0; i < n; i++) {
            float s = 0;
            int c = 0;
            for (int k = i - R; k <= i + R; k++) { s += h[k < 0 ? 0 : k >= n ? n - 1 : k]; c++; }
            t[i] = s / c;
        }
        memcpy(h, t, sizeof(float) * n);
    }
    const float maxg = (theme == TH_TARMAC ? 0.10f : 0.12f) * ROAD_STEP;
    for (int i = 1; i < n; i++) h[i] = sclamp(h[i], h[i - 1] - maxg, h[i - 1] + maxg);
    for (int i = n - 2; i >= 0; i--) h[i] = sclamp(h[i], h[i + 1] - maxg, h[i + 1] + maxg);
    // heading and curvature (for banking, crests and the pace notes)
    float *hdg = t;
    for (int i = 0; i < n; i++) {
        int a = i > 0 ? i - 1 : 0, b = i + 1 < n ? i + 1 : n - 1;
        hdg[i] = atan2f(pt[b].x - pt[a].x, pt[b].z - pt[a].z);
    }
    auto curv = [&](int i) {
        int a = i > 1 ? i - 2 : 0, b = i + 2 < n ? i + 2 : n - 1;
        float d = hdg[b] - hdg[a];
        while (d > 3.14159265f) d -= 6.2831853f;
        while (d < -3.14159265f) d += 6.2831853f;
        return d / ((b - a) * ROAD_STEP);   // rad/m, + = turning right
    };
    // crests and jumps on the straighter bits (not near the start or the finish)
    float next_bump = start_s + rng.r(180, 320);
    struct Bump { float s, amp; };
    Bump bumps[48];
    int nb = 0;
    for (int i = 0; i < n && nb < 48; i++) {
        float s = i * ROAD_STEP;
        if (s < next_bump || s > finish_s - 120) continue;
        bool straight = true;
        for (int k = i - 6; k <= i + 6 && straight; k++)
            if (k >= 0 && k < n && fabsf(curv(k)) > 1 / 160.0f) straight = false;
        if (!straight) continue;
        float amp = rng.r(1.0f, theme == TH_TARMAC ? 1.6f : 2.6f);
        int half = 3 + (int)rng.r(0, 3);
        for (int k = -half; k <= half; k++) {
            int j = i + k;
            if (j < 0 || j >= n) continue;
            float c = cosf(k / (float)half * 1.5707963f);
            h[j] += amp * c * c;
        }
        bumps[nb++] = {s, amp};
        next_bump = s + rng.r(220, 480);
    }
    for (int i = 0; i < n; i++) {
        float k = curv(i);
        float bank = k * (theme == TH_TARMAC ? 9.0f : 5.0f);   // + = the right side lower: the inside of a right-hander
        bank = sclamp(bank, -0.07f, 0.07f);
        pt[i].h = h[i];
        pt[i].bank = bank;
    }
    // ---- 4. pace notes
    notes = (PaceNote *)malloc(sizeof(PaceNote) * 300);
    nnotes = 0;
    if (notes) {
        int i = (int)(start_s / ROAD_STEP);
        int end = (int)(finish_s / ROAD_STEP);
        while (i < end && nnotes < 290) {
            float k = curv(i);
            if (fabsf(k) < 1 / 260.0f) { i++; continue; }
            int dir = k > 0 ? 1 : -1;
            int j = i;
            float kmax = 0, k1 = 0, k2 = 0;
            while (j < end && fabsf(curv(j)) >= 1 / 300.0f && (curv(j) > 0 ? 1 : -1) == dir) {
                float a = fabsf(curv(j));
                if (a > kmax) kmax = a;
                j++;
            }
            int len = j - i;
            for (int q = i; q < i + len / 2; q++) k1 = fmaxf(k1, fabsf(curv(q)));
            for (int q = i + len / 2; q < j; q++) k2 = fmaxf(k2, fabsf(curv(q)));
            float R = 1 / kmax;
            uint8_t grade = R < 19 ? 0 : R < 30 ? 1 : R < 45 ? 2 : R < 66 ? 3 : R < 96 ? 4 : R < 145 ? 5 : 6;
            uint8_t fl = 0;
            if (len * ROAD_STEP > 70) fl |= NF_LONG;
            if (k2 > k1 * 1.35f) fl |= NF_TIGHTENS;
            else if (k1 > k2 * 1.35f) fl |= NF_OPENS;
            if (grade <= 2) fl |= NF_DONTCUT * (rng.f() < 0.3f);
            notes[nnotes++] = {i * ROAD_STEP, (int8_t)dir, grade, fl, len * ROAD_STEP};
            i = j;
        }
        // crests and jumps, merged in order
        for (int b = 0; b < nb && nnotes < 299; b++) {
            float s = bumps[b].s - 12;
            uint8_t fl = bumps[b].amp > 1.8f ? NF_JUMP : NF_CREST;
            int at = nnotes;
            for (int q = 0; q < nnotes; q++)
                if (notes[q].s > s) { at = q; break; }
            memmove(notes + at + 1, notes + at, sizeof(PaceNote) * (nnotes - at));
            notes[at] = {s, 0, 7, fl, 20};
            nnotes++;
        }
        if (nnotes < 300) notes[nnotes++] = {finish_s, 0, 7, NF_FINISH, 0};
    }
    free(h);
    free(t);
    // ---- 5. the segment grid
    minx = minz = 1e9f, maxx = maxz = -1e9f;
    for (int i = 0; i < n; i++) {
        minx = fminf(minx, pt[i].x), maxx = fmaxf(maxx, pt[i].x);
        minz = fminf(minz, pt[i].z), maxz = fmaxf(maxz, pt[i].z);
    }
    const float GC = 64;
    gx0 = minx - ROAD_REACH - GC, gz0 = minz - ROAD_REACH - GC;
    gw = (int)((maxx + ROAD_REACH + GC - gx0) / GC) + 1;
    gh = (int)((maxz + ROAD_REACH + GC - gz0) / GC) + 1;
    if (gw <= 0 || gh <= 0 || gw * gh > 60000) return false;
    pq = (int16_t *)malloc(sizeof(int16_t) * 2 * n);
    if (!pq) return false;
    for (int i = 0; i < n; i++) pq[i * 2] = (int16_t)lrintf(pt[i].x * 4), pq[i * 2 + 1] = (int16_t)lrintf(pt[i].z * 4);
    gstart = (uint16_t *)calloc((size_t)(gw * gh + 1), sizeof(uint16_t));
    if (!gstart) return false;
    auto cells_of = [&](int i, int *x0, int *z0, int *x1, int *z1) {
        float ax = fminf(pt[i].x, pt[i + 1].x) - ROAD_REACH, bx = fmaxf(pt[i].x, pt[i + 1].x) + ROAD_REACH;
        float az = fminf(pt[i].z, pt[i + 1].z) - ROAD_REACH, bz = fmaxf(pt[i].z, pt[i + 1].z) + ROAD_REACH;
        *x0 = (int)((ax - gx0) / GC), *x1 = (int)((bx - gx0) / GC);
        *z0 = (int)((az - gz0) / GC), *z1 = (int)((bz - gz0) / GC);
    };
    int total_refs = 0;
    for (int i = 0; i + 1 < n; i++) {
        int x0, z0, x1, z1;
        cells_of(i, &x0, &z0, &x1, &z1);
        for (int zz = z0; zz <= z1; zz++)
            for (int xx = x0; xx <= x1; xx++) { gstart[zz * gw + xx + 1]++; total_refs++; }
    }
    for (int c = 0; c < gw * gh; c++) gstart[c + 1] += gstart[c];
    if (total_refs > 65000) return false;
    glist = (uint16_t *)malloc(sizeof(uint16_t) * (total_refs + 1));
    uint16_t *fill = (uint16_t *)malloc(sizeof(uint16_t) * gw * gh);
    if (!glist || !fill) { free(fill); return false; }
    memcpy(fill, gstart, sizeof(uint16_t) * gw * gh);
    for (int i = 0; i + 1 < n; i++) {
        int x0, z0, x1, z1;
        cells_of(i, &x0, &z0, &x1, &z1);
        for (int zz = z0; zz <= z1; zz++)
            for (int xx = x0; xx <= x1; xx++) glist[fill[zz * gw + xx]++] = (uint16_t)i;
    }
    free(fill);
    return true;
}

void Stage::release()
{
    free(pt), free(notes), free(gstart), free(glist), free(pq);
    pt = nullptr, notes = nullptr, gstart = nullptr, glist = nullptr, pq = nullptr;
    n = nnotes = 0;
}

static void fill_hit(const Stage &st, int bi, float bt, float x, float z, RoadHit *r)
{
    const RoadPt &a = st.pt[bi], &b = st.pt[bi + 1];
    float ex = (b.x - a.x) * (1 / ROAD_STEP), ez = (b.z - a.z) * (1 / ROAD_STEP);
    r->near = true;
    r->s = (bi + bt) * ROAD_STEP;
    r->d = (x - a.x) * ez - (z - a.z) * ex;
    r->h = a.h + (b.h - a.h) * bt;
    r->bank = a.bank + (b.bank - a.bank) * bt;
    r->hx = ex, r->hz = ez;
}

bool Stage::road2(float x, float z, RoadHit *r, RoadHit *r2) const
{
    r->near = r2->near = false;
    if (!gstart) return false;
    int cxi = (int)((x - gx0) * (1 / 64.0f)), czi = (int)((z - gz0) * (1 / 64.0f));
    if (cxi < 0 || czi < 0 || cxi >= gw || czi >= gh) return false;
    int c = czi * gw + cxi;
    float best = ROAD_REACH * ROAD_REACH, best2 = best;
    int bi = -1, bi2 = -1;
    float bt = 0, bt2 = 0;
    // a segment whose start is farther than the reach plus its length, along either axis, can't be
    // within reach: an integer test skips it (no FPU on the C5: every float operation counts)
    const int qx = (int)(x * 4), qz = (int)(z * 4), QR = (int)((ROAD_REACH + ROAD_STEP + 1) * 4);
    for (int k = gstart[c]; k < gstart[c + 1]; k++) {
        int i = glist[k];
        int ddx = qx - pq[i * 2], ddz = qz - pq[i * 2 + 1];
        if (ddx > QR || ddx < -QR || ddz > QR || ddz < -QR) continue;
        const RoadPt &a = pt[i], &b = pt[i + 1];
        float ex = b.x - a.x, ez = b.z - a.z;
        float px = x - a.x, pz = z - a.z;
        float t = (px * ex + pz * ez) * (1 / (ROAD_STEP * ROAD_STEP));
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        float qx = px - ex * t, qz = pz - ez * t;
        float d2 = qx * qx + qz * qz;
        if (d2 < best) {
            if (bi >= 0 && abs(i - bi) > 12) { best2 = best; bi2 = bi; bt2 = bt; }
            best = d2; bi = i; bt = t;
        } else if (d2 < best2 && abs(i - bi) > 12) { best2 = d2; bi2 = i; bt2 = t; }
    }
    if (bi2 >= 0 && abs(bi2 - bi) <= 12) bi2 = -1;
    if (bi < 0) return false;
    fill_hit(*this, bi, bt, x, z, r);
    if (bi2 >= 0) fill_hit(*this, bi2, bt2, x, z, r2);
    return true;
}

bool Stage::road(float x, float z, RoadHit *r) const
{
    RoadHit r2;
    return road2(x, z, r, &r2);
}

bool Stage::road_old(float x, float z, RoadHit *r) const
{
    r->near = false;
    if (!gstart) return false;
    int cxi = (int)((x - gx0) * (1 / 64.0f)), czi = (int)((z - gz0) * (1 / 64.0f));
    if (cxi < 0 || czi < 0 || cxi >= gw || czi >= gh) return false;
    int c = czi * gw + cxi;
    float best = ROAD_REACH * ROAD_REACH;
    int bi = -1;
    float bt = 0;
    for (int k = gstart[c]; k < gstart[c + 1]; k++) {
        int i = glist[k];
        const RoadPt &a = pt[i], &b = pt[i + 1];
        float ex = b.x - a.x, ez = b.z - a.z;
        float px = x - a.x, pz = z - a.z;
        float t = (px * ex + pz * ez) * (1 / (ROAD_STEP * ROAD_STEP));
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        float qx = px - ex * t, qz = pz - ez * t;
        float d2 = qx * qx + qz * qz;
        if (d2 < best) { best = d2; bi = i; bt = t; }
    }
    if (bi < 0) return false;
    const RoadPt &a = pt[bi], &b = pt[bi + 1];
    float ex = (b.x - a.x) * (1 / ROAD_STEP), ez = (b.z - a.z) * (1 / ROAD_STEP);
    r->near = true;
    r->s = (bi + bt) * ROAD_STEP;
    r->d = (x - a.x) * ez - (z - a.z) * ex;
    r->h = a.h + (b.h - a.h) * bt;
    r->bank = a.bank + (b.bank - a.bank) * bt;
    r->hx = ex, r->hz = ez;
    return true;
}

// The land shaped by one stretch of road: on it, its ditch, then a slope back to the land.
static float shape(const Stage &st, const RoadHit &r, float g)
{
    float d = fabsf(r.d), w = st.half_w;
    if (d < w) return r.h - r.bank * r.d - 0.012f * r.d * r.d;
    float edge = r.h - r.bank * (r.d > 0 ? w : -w) - 0.012f * w * w;
    if (d < w + 2.2f) return edge - 0.38f * sinf((d - w) / 2.2f * 3.14159265f);
    float tb = ssmooth(w + 2.2f, w + 26.0f, d);
    return edge + (g - edge) * tb;
}

float Stage::ground(float x, float z) const
{
    if (test_surface >= 0) return 0;
    float nat = natural(x, z);
    RoadHit r, r2;
    if (!road2(x, z, &r, &r2)) return nat;
    // where two stretches pass close (switchbacks) the farther shapes the land first
    if (r2.near) nat = shape(*this, r2, nat);
    return shape(*this, r, nat);
}

void Stage::sample(float x, float z, GroundSample *g) const
{
    RoadHit r;
    bool nearr = road(x, z, &r);
    float h = ground(x, z);
    g->h = h;
    g->road_d = nearr ? fabsf(r.d) : 99;
    float hx = ground(x + 1.0f, z) - h, hz = ground(x, z + 1.0f) - h;
    // light from the sun (upper south-west): the slope facing it is lit
    float nx = -hx, nz = -hz, ny = 1;
    float inv = 1 / sqrtf(nx * nx + ny * ny + nz * nz);
    float l = (nx * -0.45f + ny * 0.78f + nz * -0.43f) * inv;
    g->shade = sclamp(0.42f + 0.75f * l, 0.45f, 1.2f);
    float slope = sqrtf(hx * hx + hz * hz);
    if (nearr && g->road_d < half_w) {
        g->surf = theme == TH_TARMAC ? SF_TARMAC : theme == TH_SNOW ? SF_SNOW : SF_GRAVEL;
        return;
    }
    if (nearr && g->road_d < half_w + 2.2f) {
        g->surf = theme == TH_SNOW ? SF_SNOW : theme == TH_DESERT ? SF_SAND : SF_DIRT;
        return;
    }
    if (slope > 0.75f) { g->surf = theme == TH_SNOW && slope < 1.1f ? SF_SNOW : SF_ROCK; return; }
    g->surf = theme == TH_SNOW ? SF_SNOW : theme == TH_DESERT ? SF_SAND : SF_GRASS;
}

RoadPt Stage::at(float s) const
{
    float f = s / ROAD_STEP;
    int i = (int)f;
    if (i < 0) return pt[0];
    if (i >= n - 1) return pt[n - 1];
    float t = f - i;
    const RoadPt &a = pt[i], &b = pt[i + 1];
    return {a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t, a.h + (b.h - a.h) * t, a.bank + (b.bank - a.bank) * t};
}

float Stage::heading_at(float s) const
{
    RoadPt a = at(s - 2), b = at(s + 2);
    float d = atan2f(b.x - a.x, b.z - a.z) * 57.29578f;
    return d < 0 ? d + 360 : d;
}

int Stage::objects(int cx, int cz, Obj *out) const
{
    if (test_surface >= 0) return 0;
    int k = 0;
    uint32_t hsh = sh2(cx, cz, def ? def->seed : 1);
    float x = (cx + 0.15f + 0.7f * ((hsh & 255) / 255.0f)) * OBJ_CELL;
    float z = (cz + 0.15f + 0.7f * (((hsh >> 8) & 255) / 255.0f)) * OBJ_CELL;
    float roll = ((hsh >> 16) & 1023) / 1023.0f;
    RoadHit r;
    bool nearr = road(x, z, &r);
    float d = nearr ? fabsf(r.d) : 99;
    // marker poles along the edges (snow and forest stages)
    if (nearr && d < 14 && (theme == TH_SNOW || theme == TH_FOREST || theme == TH_TARMAC)) {
        float s0 = floorf(r.s / 32.0f) * 32.0f;
        for (float ss = s0; ss <= s0 + 32 && k < 2; ss += 32) {
            RoadPt p = at(ss);
            RoadPt q = at(ss + 1);
            float ex = q.x - p.x, ez = q.z - p.z;
            float inv = 1 / sqrtf(ex * ex + ez * ez + 1e-6f);
            ex *= inv, ez *= inv;
            float side = ((int)(ss / 32)) & 1 ? 1.0f : -1.0f;
            float px = p.x + ez * side * (half_w + 1.6f), pz = p.z - ex * side * (half_w + 1.6f);
            if (px >= cx * OBJ_CELL && px < (cx + 1) * OBJ_CELL && pz >= cz * OBJ_CELL && pz < (cz + 1) * OBJ_CELL)
                out[k++] = {px, pz, ground(px, pz), OB_POLE, 1.0f, 0.06f};
        }
    }
    if (k >= 2) return k;
    float clear = half_w + (roll < 0.08f ? 3.6f : 6.5f);   // now and then a tree right by the road
    if (d < clear) return k;
    float dens = theme == TH_FOREST ? 0.78f : theme == TH_SNOW ? 0.55f : theme == TH_TARMAC ? 0.42f : 0.10f;
    if (d > 40) dens *= 0.9f;
    float pick = ((hsh >> 26) & 63) / 63.0f;
    if (pick > dens) {
        if (theme == TH_DESERT && pick < dens + 0.08f && d < 30) {
            out[k++] = {x, z, ground(x, z), OB_ROCK, 0.8f + roll * 1.6f, 0.9f + roll};
        }
        return k;
    }
    uint8_t kind = OB_PINE;
    float size = 7 + roll * 9;
    float cr = 0.35f;
    if (theme == TH_SNOW) kind = OB_SNOWPINE;
    else if (theme == TH_DESERT) { kind = OB_CACTUS; size = 2.5f + roll * 3; cr = 0.3f; }
    else if (theme == TH_FOREST && ((hsh >> 4) & 3) == 0) { kind = OB_BIRCH; size = 8 + roll * 6; cr = 0.22f; }
    out[k++] = {x, z, ground(x, z), kind, size, cr};
    return k;
}
