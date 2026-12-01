// The sky: stereographic projection (as Stellarium does it), stars by magnitude and colour, the
// Milky Way, constellations, deep-sky objects, the Sun, Moon and planets, the atmosphere's colour by
// the Sun's altitude, the ground and the compass.
#include "sky_render.h"
#include "sky_data.h"
#include "sky_font.h"
#ifdef SKY_LEAN
#define FONT_BIG FONT_M   // the CYD has no room for the large font
#else
#define FONT_BIG FONT_L
#endif
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define SK_DATA DRAM_ATTR
#else
#define SK_DATA
#endif

static int16_t *s_dir;   // the stars' J2000 directions, x/y/z * 32767
static const uint8_t SK_DATA BAYER[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

static inline uint16_t pk(int r, int g, int b)
{
    r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
}
static inline uint16_t blend(uint16_t fg, uint16_t bg, int a)
{
    uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81F, b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81F;
    uint32_t r = (b + (((f - b) * (uint32_t)a) >> 5)) & 0x07E0F81F;
    return (uint16_t)(r | (r >> 16));
}
static inline uint16_t add565(uint16_t a, uint16_t b, int k)   // a + b*k/256
{
    int r = (a >> 11) + (((b >> 11) * k) >> 8), g = ((a >> 5) & 63) + ((((b >> 5) & 63) * k) >> 8), bl = (a & 31) + (((b & 31) * k) >> 8);
    return (uint16_t)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (bl > 31 ? 31 : bl));
}
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static inline float smooth(float a, float b, float x) { float t = clampf((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }

// star colour from B-V
static uint16_t bv_color(int bv50)
{
    float bv = bv50 / 50.0f;
    static const float K[7][4] = {{-0.4f, 155, 176, 255}, {0.0f, 196, 210, 255}, {0.4f, 245, 245, 255}, {0.6f, 255, 244, 232},
                                  {1.0f, 255, 214, 168}, {1.5f, 255, 182, 110}, {2.0f, 255, 160, 80}};
    int i = 0;
    while (i < 5 && bv > K[i + 1][0]) i++;
    float t = clampf((bv - K[i][0]) / (K[i + 1][0] - K[i][0]), 0, 1);
    return pk((int)(K[i][1] + (K[i + 1][1] - K[i][1]) * t), (int)(K[i][2] + (K[i + 1][2] - K[i][2]) * t), (int)(K[i][3] + (K[i + 1][3] - K[i][3]) * t));
}

void sky_init()
{
    if (s_dir) return;
    s_dir = (int16_t *)malloc(SKY_NSTARS * 3 * sizeof(int16_t));
    if (!s_dir) return;
    for (int i = 0; i < SKY_NSTARS; i++) {
        V3 d = eq_dir(SKY_STARS[i].ra, SKY_STARS[i].dec);
        s_dir[i * 3] = (int16_t)(d.x * 32767); s_dir[i * 3 + 1] = (int16_t)(d.y * 32767); s_dir[i * 3 + 2] = (int16_t)(d.z * 32767);
    }
}

// ---------------------------------------------------------------- projection
bool sky_project(const SkyFrame &f, V3 h, float *x, float *y)
{
    float dz = dot(h, f.fw);
    if (dz < -0.6f) return false;   // well behind
    float k = 2 / (1 + dz);
    *x = SKW * 0.5f + dot(h, f.rt) * k * f.scale;
    *y = SKH * 0.5f - dot(h, f.up) * k * f.scale;
    return true;
}
static V3 unproject(const SkyFrame &f, float x, float y)
{
    float X = (x - SKW * 0.5f) / f.scale, Y = (SKH * 0.5f - y) / f.scale;
    float r2 = X * X + Y * Y;
    float dz = (4 - r2) / (4 + r2);
    float s = (1 + dz) * 0.5f;
    float dx = X * s, dy = Y * s;
    return v3(f.rt.x * dx + f.up.x * dy + f.fw.x * dz, f.rt.y * dx + f.up.y * dy + f.fw.y * dz, f.rt.z * dx + f.up.z * dy + f.fw.z * dz);
}
// apparent (refracted) horizon direction of a J2000 direction
static inline V3 apparent(const SkyFrame &f, V3 eq)
{
    V3 h = mul(f.v.m, eq);
    if (h.z > -0.03f && h.z < 0.35f && (f.v.flags & VF_ATMOS)) {
        float alt = asinf(h.z) * 57.29578f, R = refraction(alt) * 0.0174533f;
        float c = sqrtf(h.x * h.x + h.y * h.y) + 1e-6f;
        float na = asinf(h.z) + R;
        float cn = cosf(na);
        h = v3(h.x / c * cn, h.y / c * cn, sinf(na));
    }
    return h;
}

// the Milky Way's brightness (0..255) in a J2000 direction
static int milky(V3 e)
{
    float ax = fabsf(e.x), ay = fabsf(e.y), az = fabsf(e.z);
    int face;
    float u, v;
    if (ax >= ay && ax >= az) { if (e.x > 0) { face = 0; u = -e.z / ax; v = -e.y / ax; } else { face = 1; u = e.z / ax; v = -e.y / ax; } }
    else if (ay >= az) { if (e.y > 0) { face = 2; u = e.x / ay; v = e.z / ay; } else { face = 3; u = e.x / ay; v = -e.z / ay; } }
    else { if (e.z > 0) { face = 4; u = e.x / az; v = -e.y / az; } else { face = 5; u = -e.x / az; v = -e.y / az; } }
    float fi = (u + 1) * 0.5f * SKY_CUBE - 0.5f, fj = (v + 1) * 0.5f * SKY_CUBE - 0.5f;
    int i = (int)floorf(fi), j = (int)floorf(fj);
    float tx = fi - i, ty = fj - j;
    auto at = [&](int a, int b) { a = a < 0 ? 0 : a >= SKY_CUBE ? SKY_CUBE - 1 : a; b = b < 0 ? 0 : b >= SKY_CUBE ? SKY_CUBE - 1 : b; return (float)SKY_MW[face * SKY_CUBE * SKY_CUBE + b * SKY_CUBE + a]; };
    float r = (at(i, j) * (1 - tx) + at(i + 1, j) * tx) * (1 - ty) + (at(i, j + 1) * (1 - tx) + at(i + 1, j + 1) * tx) * ty;
    return (int)r;
}

// ---------------------------------------------------------------- the sky's colour
static void sky_color(const SkyFrame &f, V3 h, V3 eq, float *R, float *G, float *B)
{
    float alt = h.z;
    float r = 3, g = 5, b = 14;   // a clear dark night
    // the atmosphere: blue by day, glowing toward the Sun at dusk
    if (f.v.flags & VF_ATMOS) {
        float hz = 1 - clampf(alt, 0, 1);
        hz = hz * hz * hz;
        float cs = dot(h, f.sun);
        if (f.dayk > 0) {
            float dr = 40 + 120 * hz, dg = 95 + 105 * hz, db = 190 + 50 * hz;
            float near = cs > 0 ? cs * cs * cs * cs : 0;
            dr += near * 90; dg += near * 70; db += near * 30;
            r += (dr - r) * f.dayk; g += (dg - g) * f.dayk; b += (db - b) * f.dayk;
        }
        if (f.twil > 0) {
            float toward = clampf(cs * 0.5f + 0.5f, 0, 1);
            toward = toward * toward;
            float k = f.twil * hz * (0.25f + 0.75f * toward);
            r += 190 * k; g += 80 * k * (0.6f + 0.4f * toward); b += 40 * k * (1 - toward) + 20 * k;
            // the deep blue above, before the night
            b += 40 * f.twil * (1 - hz) * (1 - f.dayk);
            g += 12 * f.twil * (1 - hz) * (1 - f.dayk);
        }
        // a faint glow low down, even at night (airglow, distant lights)
        r += 6 * hz * (1 - f.dayk); g += 7 * hz * (1 - f.dayk); b += 12 * hz * (1 - f.dayk);
    }
    if ((f.v.flags & VF_MILKY) && f.dayk < 0.5f) {
        float k = milky(eq) / 255.0f * (1 - f.dayk * 2) * (1 - f.twil * 0.8f) * (0.5f + 0.5f * smooth(-0.05f, 0.3f, alt));
        r += 42 * k; g += 44 * k; b += 52 * k;
    }
    *R = r; *G = g; *B = b;
}

// ---------------------------------------------------------------- frame
static void add_seg(SkyFrame &f, float x0, float y0, float x1, float y1, uint16_t col, int a, int dash = 0)
{
    if (f.nseg >= SK_MAXSEG) return;
    if ((x0 < -60 && x1 < -60) || (x0 > SKW + 60 && x1 > SKW + 60) || (y0 < -60 && y1 < -60) || (y0 > SKH + 60 && y1 > SKH + 60)) return;
    if (fabsf(x1 - x0) > 400 || fabsf(y1 - y0) > 400) return;   // a jump across the projection's edge
    f.seg[f.nseg++] = {(int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1, col, (uint8_t)a, (uint8_t)dash};
}
static Lab *add_lab(SkyFrame &f, float x, float y, const char *t, uint16_t col, int font)
{
    if (f.nlab >= SK_MAXLAB || x < -40 || x > SKW + 10 || y < -10 || y > SKH + 10) return nullptr;
    // keep labels from piling up
    for (int i = 0; i < f.nlab; i++)
        if (fabsf(f.lab[i].x - x) < 26 && fabsf(f.lab[i].y - y) < 9) return nullptr;
    Lab &l = f.lab[f.nlab++];
    l.x = (int16_t)x; l.y = (int16_t)y; l.txt = t; l.col = col; l.font = (uint8_t)font; l.shadow = 1;
    return &l;
}
// a polyline in the horizon frame, sampled from a function
template <typename F>
static void curve(SkyFrame &f, int n, F pt, uint16_t col, int a, int dash = 0)
{
    float px = 0, py = 0;
    bool have = false;
    for (int i = 0; i <= n; i++) {
        V3 h = pt(i);
        float x, y;
        bool ok = sky_project(f, h, &x, &y) && !((f.v.flags & VF_GROUND) && h.z < -0.005f);
        if (ok && have) add_seg(f, px, py, x, y, col, a, dash ? (i & 1) : 0);
        have = ok;
        px = x; py = y;
    }
}

static const char *const BODY_NAME[SB_COUNT] = {"Sun", "Moon", "Mercury", "Venus", "Mars", "Jupiter", "Saturn", "Uranus", "Neptune"};
static const uint16_t BODY_COL[SB_COUNT] = {0xFFDC, 0xEF7C, 0xC638, 0xFFBC, 0xFC6B, 0xF6D8, 0xEE94, 0xB73E, 0x851F};

void sky_prepare(SkyFrame &f, const sk_view_t &v, float t)
{
    sky_init();
    f.v = v;
    f.t = t;
    f.nst = 0; f.nseg = 0; f.nlab = 0; f.ndso = 0;
    // the view
    f.fw = hor_dir(v.az, v.alt);
    float a = v.az * 0.0174533f;
    f.rt = v3(-sinf(a), -cosf(a), 0);
    f.up = cross(f.rt, f.fw);
    float fov = clampf(v.fov, 1, 230);
    f.scale = (SKW * 0.5f) / (2 * tanf(fov * 0.0174533f / 4));
    // the Sun sets the sky's brightness
    float salt = -30;
    f.sun = v3(0, 0, -1);
    for (int i = 0; i < v.nbody; i++)
        if (v.body[i].id == SB_SUN) { salt = v.body[i].alt; f.sun = hor_dir(v.body[i].az, v.body[i].alt); }
    bool atm = v.flags & VF_ATMOS;
    f.dayk = atm ? smooth(-4, 6, salt) : 0;
    f.twil = atm ? smooth(-18, -4, salt) * (1 - smooth(-2, 8, salt)) : 0;
    // the faintest star you could see: 6.2 in a dark sky, nothing but the brightest by day
    f.limmag = atm ? 6.3f - 2.6f * smooth(-18, -9, salt) - 2.5f * smooth(-9, -2, salt) - 2.8f * smooth(-2, 6, salt) : 6.5f;
    // zoomed in, a telescope's worth more
    if (fov < 60) f.limmag += (60 - fov) / 60 * 1.2f;
    // the sky's colour on the grid
    for (int j = 0; j < SK_GH; j++)
        for (int i = 0; i < SK_GW; i++) {
            V3 h = unproject(f, i * 8.0f, j * 8.0f);
            V3 eq = mulT(v.m, h);
            float R, G, B;
            sky_color(f, h, eq, &R, &G, &B);
            f.grid[j][i][0] = (uint8_t)clampf(R, 0, 255); f.grid[j][i][1] = (uint8_t)clampf(G, 0, 255); f.grid[j][i][2] = (uint8_t)clampf(B, 0, 255);
            f.galt[j][i] = (int16_t)clampf(asinf(clampf(h.z, -1, 1)) * 57.29578f * 100, -9000, 9000);
        }
    bool ground = v.flags & VF_GROUND;
    // stars
    float lim = f.limmag;
    for (int i = 0; i < SKY_NSTARS && f.nst < SK_MAXVIS; i++) {
        const SkyStar &s = SKY_STARS[i];
        float mag = s.mag10 * 0.1f;
        if (mag > lim) break;   // sorted by brightness
        V3 eq = v3(s_dir[i * 3] * (1 / 32767.0f), s_dir[i * 3 + 1] * (1 / 32767.0f), s_dir[i * 3 + 2] * (1 / 32767.0f));
        V3 h = mul(v.m, eq);
        if (ground && h.z < -0.01f) continue;
        if (dot(h, f.fw) < -0.3f) continue;
        if (h.z < 0.3f) h = apparent(f, eq);
        float x, y;
        if (!sky_project(f, h, &x, &y) || x < -6 || x > SKW + 6 || y < -6 || y > SKH + 6) continue;
        float d = lim - mag;   // how far above the limit
        float r = 0.55f + d * 0.42f;
        if (r > 4.2f) r = 4.2f;
        int al = (int)clampf(d * 120, 0, 255);
        // a little twinkle low in the sky
        if (h.z < 0.35f && atm) al = (int)(al * (0.8f + 0.2f * sinf(t * 9 + i * 1.7f)));
        // dimmed near the horizon (extinction)
        if (atm && h.z < 0.2f) al = (int)(al * (0.45f + 0.55f * h.z / 0.2f));
        f.st[f.nst++] = {(int16_t)lrintf(x * 4), (int16_t)lrintf(y * 4), (uint8_t)clampf(r * 16, 0, 255), (uint8_t)al, bv_color(s.bv), (uint16_t)i};
    }
    // by band (counting sort on the centre row)
    {
        static uint16_t cnt[SK_NBANDS + 1];
        static VStar tmp[SK_MAXVIS];
        memset(cnt, 0, sizeof cnt);
        for (int i = 0; i < f.nst; i++) { int b = (f.st[i].y >> 2) / SK_BAND; b = b < 0 ? 0 : b >= SK_NBANDS ? SK_NBANDS - 1 : b; cnt[b + 1]++; }
        for (int b = 0; b < SK_NBANDS; b++) cnt[b + 1] += cnt[b];
        memcpy(f.band_first, cnt, sizeof f.band_first);
        for (int i = 0; i < f.nst; i++) { int b = (f.st[i].y >> 2) / SK_BAND; b = b < 0 ? 0 : b >= SK_NBANDS ? SK_NBANDS - 1 : b; tmp[cnt[b]++] = f.st[i]; }
        memcpy(f.st, tmp, f.nst * sizeof(VStar));
    }
    float night = 1 - f.dayk;
    // constellation figures
    if (v.flags & VF_LINES) {
        uint16_t lc = pk(70, 110, 190);
        int la = (int)(150 * night);
        for (int p = 0; p < SKY_NPOLY && la > 8; p++) {
            const SkyPoly &pl = SKY_POLY[p];
            float px = 0, py = 0;
            bool have = false;
            for (int k = 0; k < pl.n; k++) {
                const SkyPt &q = SKY_CPTS[pl.first + k];
                V3 h = apparent(f, eq_dir(q.ra, q.dec));
                float x, y;
                bool ok = sky_project(f, h, &x, &y) && !(ground && h.z < -0.02f);
                if (ok && have) add_seg(f, px, py, x, y, lc, la);
                have = ok; px = x; py = y;
            }
        }
    }
    // the ecliptic
    if (v.flags & VF_ECLIPTIC) {
        const float ce = cosf(23.4393f * 0.0174533f), se = sinf(23.4393f * 0.0174533f);
        curve(f, 144, [&](int i) { float l = i * (6.2831853f / 144); return mul(v.m, v3(cosf(l), sinf(l) * ce, sinf(l) * se)); }, pk(200, 170, 80), (int)(110 * night + 40), 1);
    }
    // the alt-az grid
    if (v.flags & VF_GRID) {
        uint16_t gc = pk(60, 140, 120);
        for (int alt = 10; alt < 90; alt += 10)
            curve(f, 72, [&](int i) { return hor_dir(i * 5.0f, (float)alt); }, gc, 70);
        for (int az = 0; az < 360; az += 30)
            curve(f, 18, [&](int i) { return hor_dir((float)az, i * 5.0f); }, gc, 70);
    }
    // the horizon line
    if (ground) curve(f, 120, [&](int i) { return hor_dir(i * 3.0f, 0); }, pk(140, 150, 120), 140);
    // constellation names
    if (v.flags & VF_CONNAMES && night > 0.3f) {
        for (int c = 0; c < SKY_NCONS; c++) {
            const SkyCon &k = SKY_CONS[c];
            if (v.fov > 120 && k.rank > 1) continue;
            V3 h = mul(v.m, eq_dir(k.ra, k.dec));
            if (ground && h.z < 0.02f) continue;
            float x, y;
            if (!sky_project(f, h, &x, &y)) continue;
            Lab *l = add_lab(f, x, y, k.name, pk(110, 140, 200), 0);
            if (l) l->shadow = 0;
        }
    }
    // deep-sky objects
    if ((v.flags & VF_DSO) && night > 0.4f) {
        for (int i = 0; i < SKY_NMESSIER && f.ndso < 120; i++) {
            const SkyDso &d = SKY_DSO[i];
            if (d.mag10 / 10.0f > lim + 3.0f) continue;
            V3 h = apparent(f, eq_dir(d.ra, d.dec));
            if (ground && h.z < 0) continue;
            float x, y;
            if (!sky_project(f, h, &x, &y) || x < -10 || x > SKW + 10 || y < -10 || y > SKH + 10) continue;
            float px_per_deg = f.scale * 0.0349f;
            int r = (int)clampf(d.size_am / 60.0f * px_per_deg * 0.5f, 3, 30);
            f.dso[f.ndso++] = {(int16_t)x, (int16_t)y, (uint8_t)r, d.kind, (uint16_t)i};
            if (v.fov < 90 || d.mag10 < 50) add_lab(f, x + r + 2, y - 5, d.id, pk(150, 190, 160), 0);
        }
    }
    // star names (more as you zoom)
    if ((v.flags & VF_NAMES) && night > 0.2f) {
        float name_lim = v.fov > 150 ? 0.9f : v.fov > 90 ? 1.6f : v.fov > 45 ? 2.3f : v.fov > 20 ? 3.2f : 4.5f;
        for (int n = 0; n < SKY_NNAMES; n++) {
            const SkyName &nm = SKY_NAMES[n];
            if (!nm.name[0]) continue;
            const SkyStar &s = SKY_STARS[nm.star];
            if (s.mag10 * 0.1f > name_lim || s.mag10 * 0.1f > lim) continue;
            V3 h = apparent(f, eq_dir(s.ra, s.dec));
            if (ground && h.z < 0) continue;
            float x, y;
            if (!sky_project(f, h, &x, &y)) continue;
            add_lab(f, x + 4, y - 3, nm.name, pk(190, 190, 170), 0);
        }
    }
    // the Sun, Moon and planets
    for (int i = 0; i < SB_COUNT; i++) f.body[i].vis = false;
    for (int i = 0; i < v.nbody; i++) {
        const sk_body_t &b = v.body[i];
        VBody &o = f.body[b.id];
        V3 h = hor_dir(b.az, b.alt);
        float x, y;
        if (ground && b.alt < -1.5f) continue;
        if (!sky_project(f, h, &x, &y) || x < -40 || x > SKW + 40 || y < -40 || y > SKH + 40) continue;
        if (b.id >= SB_MERCURY && b.mag10 / 10.0f > lim + 1) continue;
        o.vis = true;
        o.x = (int16_t)x; o.y = (int16_t)y; o.id = b.id; o.illum = b.illum;
        float px_per_deg = f.scale * 0.0349f;   // near the centre
        float r = b.size * 0.5f * px_per_deg;
        if (b.id == SB_SUN || b.id == SB_MOON) o.r = r < 3 ? 3 : r;
        else o.r = clampf(1.0f + (2 - b.mag10 / 10.0f) * 0.45f, 1.2f, 3.2f) + r;
        // which way the Sun lies (for the Moon's lit side)
        V3 t2 = v3(f.sun.x - h.x * dot(f.sun, h), f.sun.y - h.y * dot(f.sun, h), f.sun.z - h.z * dot(f.sun, h));
        float tl = sqrtf(dot(t2, t2)) + 1e-6f;
        V3 p2 = v3(h.x + t2.x / tl * 0.01f, h.y + t2.y / tl * 0.01f, h.z + t2.z / tl * 0.01f);
        float x2, y2;
        if (sky_project(f, p2, &x2, &y2)) { float dx = x2 - x, dy = y2 - y, dl = sqrtf(dx * dx + dy * dy) + 1e-6f; o.lx = dx / dl; o.ly = dy / dl; }
        else { o.lx = 1; o.ly = 0; }
        add_lab(f, x + o.r + 3, y - 4, BODY_NAME[b.id], BODY_COL[b.id], 1);
    }
    // the compass round the horizon
    if (ground) {
        static const char *const P[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
        for (int k = 0; k < 8; k++) {
            float x, y;
            if (!sky_project(f, hor_dir(k * 45.0f, 0), &x, &y)) continue;
            Lab *l = add_lab(f, x - 4, y - (k % 2 ? 11 : 15), P[k], k == 0 ? pk(255, 110, 90) : pk(230, 220, 180), k % 2 ? 0 : 1);
            (void)l;
        }
    }
    // the selection
    f.sel_r = 0;
    if (v.sel_kind != SK_NONE) {
        V3 h = v3(0, 0, 0);
        bool ok = false;
        if (v.sel_kind == SK_STAR && v.sel_id < SKY_NSTARS) { h = apparent(f, eq_dir(SKY_STARS[v.sel_id].ra, SKY_STARS[v.sel_id].dec)); ok = true; }
        else if (v.sel_kind == SK_DSO && v.sel_id < SKY_NMESSIER) { h = apparent(f, eq_dir(SKY_DSO[v.sel_id].ra, SKY_DSO[v.sel_id].dec)); ok = true; }
        else if (v.sel_kind == SK_CON && v.sel_id < SKY_NCONS) { h = mul(v.m, eq_dir(SKY_CONS[v.sel_id].ra, SKY_CONS[v.sel_id].dec)); ok = true; }
        else if (v.sel_kind == SK_PLANET)
            for (int i = 0; i < v.nbody; i++) if (v.body[i].id == v.sel_id) { h = hor_dir(v.body[i].az, v.body[i].alt); ok = true; }
        float x, y;
        if (ok && sky_project(f, h, &x, &y)) {
            f.sel_x = (int16_t)x; f.sel_y = (int16_t)y;
            f.sel_r = (int16_t)(v.sel_kind == SK_PLANET && v.sel_id <= SB_MOON ? f.body[v.sel_id].r + 6 : 9);
        }
    }
}

// ---------------------------------------------------------------- drawing
struct Band {
    uint16_t *buf;
    int y0, y1;
    inline bool in(int x, int y) const { return (unsigned)x < SKW && y >= y0 && y < y1; }
    inline uint16_t &px(int x, int y) const { return buf[(y - y0) * SKW + x]; }
};

static void text(const Band &b, int x, int y, const char *s, uint16_t col, const SkyFont &fn, bool shadow)
{
    for (; *s; s++) {
        int c = (uint8_t)*s;
        int gi = c >= 32 && c <= 127 ? c - 32 : c >= 128 && c < 152 ? 96 + (c - 128) : '?' - 32;
        const SkyGlyph &g = fn.g[gi];
        if (y + g.yo + g.h >= b.y0 && y + g.yo < b.y1)
            for (int j = 0; j < g.h; j++) {
                int yy = y + g.yo + j;
                if (yy < b.y0 || yy >= b.y1) continue;
                for (int i = 0; i < g.w; i++) {
                    int k = j * g.w + i;
                    int a = (fn.bits[g.off + (k >> 1)] >> ((k & 1) ? 0 : 4)) & 15;
                    if (!a) continue;
                    int xx = x + g.xo + i;
                    if (shadow && b.in(xx + 1, yy + 1)) b.px(xx + 1, yy + 1) = blend(0, b.px(xx + 1, yy + 1), a * 2);
                    if (b.in(xx, yy)) b.px(xx, yy) = blend(col, b.px(xx, yy), a * 2 + (a >> 3));
                }
            }
        x += g.adv;
    }
}

static void line(const Band &b, int x0, int y0, int x1, int y1, uint16_t col, int a, bool dash)
{
    float dx = (float)(x1 - x0), dy = (float)(y1 - y0);
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.5f) return;
    if ((y0 < b.y0 - 1 && y1 < b.y0 - 1) || (y0 >= b.y1 + 1 && y1 >= b.y1 + 1)) return;
    int n = (int)len + 1;
    float sx = dx / n, sy = dy / n;
    // only the steps inside this band
    int i0 = 0, i1 = n;
    if (fabsf(sy) > 1e-4f) {
        float ta = (b.y0 - 2 - y0) / sy, tb = (b.y1 + 1 - y0) / sy;
        if (ta > tb) { float t = ta; ta = tb; tb = t; }
        i0 = ta > 0 ? (int)ta : 0;
        i1 = tb < n ? (int)tb + 1 : n;
    }
    float x = x0 + sx * i0, y = y0 + sy * i0;
    for (int i = i0; i <= i1; i++, x += sx, y += sy) {
        if (dash && ((i >> 2) & 1)) continue;
        int iy = (int)floorf(y), ix = (int)floorf(x);
        if (iy < b.y0 - 1 || iy >= b.y1) continue;
        float fx = x - ix, fy = y - iy;
        int w00 = (int)(a * (1 - fx) * (1 - fy)) >> 3, w10 = (int)(a * fx * (1 - fy)) >> 3, w01 = (int)(a * (1 - fx) * fy) >> 3, w11 = (int)(a * fx * fy) >> 3;
        if (b.in(ix, iy)) b.px(ix, iy) = blend(col, b.px(ix, iy), w00 > 32 ? 32 : w00);
        if (b.in(ix + 1, iy)) b.px(ix + 1, iy) = blend(col, b.px(ix + 1, iy), w10 > 32 ? 32 : w10);
        if (b.in(ix, iy + 1)) b.px(ix, iy + 1) = blend(col, b.px(ix, iy + 1), w01 > 32 ? 32 : w01);
        if (b.in(ix + 1, iy + 1)) b.px(ix + 1, iy + 1) = blend(col, b.px(ix + 1, iy + 1), w11 > 32 ? 32 : w11);
    }
}

static void star(const Band &b, const VStar &s)
{
    float cx = s.x * 0.25f, cy = s.y * 0.25f, r = s.r16 / 16.0f;
    float R = r + 1.5f;   // a soft halo past the core
    int y0 = (int)floorf(cy - R), y1 = (int)ceilf(cy + R);
    if (y0 < b.y0) y0 = b.y0;
    if (y1 > b.y1 - 1) y1 = b.y1 - 1;
    float inv = 1 / R;
    for (int y = y0; y <= y1; y++)
        for (int x = (int)floorf(cx - R); x <= (int)ceilf(cx + R); x++) {
            if ((unsigned)x >= SKW) continue;
            float dx = (x + 0.5f - cx) * inv, dy = (y + 0.5f - cy) * inv;
            float d2 = dx * dx + dy * dy;
            if (d2 >= 1) continue;
            float core = r / R;
            float k = d2 < core * core * 0.35f ? 1.0f : (1 - d2) * (1 - d2) * 0.8f;
            int a = (int)(s.a * k);
            if (a > 2) b.px(x, y) = add565(b.px(x, y), s.col, a);
        }
}

static void body(const Band &b, const SkyFrame &f, const VBody &o)
{
    float cx = o.x, cy = o.y, R = o.r;
    if (cy + R + 12 < b.y0 || cy - R - 12 >= b.y1) return;
    uint16_t col = BODY_COL[o.id];
    if (o.id == SB_SUN) {   // the Sun's glare
        int G = (int)(R * 5 + 10);
        for (int y = (int)cy - G; y <= (int)cy + G; y++)
            for (int x = (int)cx - G; x <= (int)cx + G; x++) {
                if (!b.in(x, y)) continue;
                float d = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) / G;
                if (d < 1) b.px(x, y) = add565(b.px(x, y), pk(255, 240, 200), (int)((1 - d) * (1 - d) * 220));
            }
    }
    if (o.id == SB_MOON && R > 2) {
        // the Moon's disc, lit on the Sun's side by its phase
        float cosi = o.illum / 255.0f * 2 - 1;
        for (int y = (int)(cy - R - 1); y <= (int)(cy + R + 1); y++)
            for (int x = (int)(cx - R - 1); x <= (int)(cx + R + 1); x++) {
                if (!b.in(x, y)) continue;
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                float d2 = dx * dx + dy * dy;
                if (d2 > (R + 0.5f) * (R + 0.5f)) continue;
                float u = dx * o.lx + dy * o.ly, w = -dx * o.ly + dy * o.lx;   // u toward the Sun
                float half = sqrtf(fmaxf(0, R * R - w * w));
                bool lit = u > -half * cosi;
                float cov = clampf(R + 0.5f - sqrtf(d2), 0, 1);
                // a few maria
                int mare = ((int)((dx / R + 1) * 5) * 7 + (int)((dy / R + 1) * 5) * 13) % 11;
                uint16_t c = lit ? (mare < 3 ? pk(185, 185, 175) : pk(238, 236, 225)) : pk(28, 30, 38);
                b.px(x, y) = blend(c, b.px(x, y), (int)(cov * 32));
            }
        // earthshine glow
        return;
    }
    // a disc with a soft edge, and a glow for the bright ones
    float G = R + 2.5f;
    for (int y = (int)(cy - G); y <= (int)(cy + G); y++)
        for (int x = (int)(cx - G); x <= (int)(cx + G); x++) {
            if (!b.in(x, y)) continue;
            float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
            if (d < R + 0.5f) b.px(x, y) = blend(col, b.px(x, y), (int)(clampf(R + 0.5f - d, 0, 1) * 32));
            else if (d < G) b.px(x, y) = add565(b.px(x, y), col, (int)((1 - (d - R) / (G - R)) * 90));
        }
    // Saturn's rings
    if (o.id == SB_SATURN)
        for (int k = 0; k < 40; k++) {
            float a = k * 0.157f;
            int x = (int)(cx + cosf(a) * (R + 2.5f)), y = (int)(cy + sinf(a) * (R + 2.5f) * 0.35f);
            if (b.in(x, y)) b.px(x, y) = blend(pk(220, 200, 150), b.px(x, y), 24);
        }
}

static void dso(const Band &b, const VDso &d)
{
    if (d.y + d.r + 1 < b.y0 || d.y - d.r - 1 >= b.y1) return;
    uint16_t col = d.kind == 0 ? pk(220, 150, 110) : d.kind == 1 ? pk(220, 220, 140) : d.kind == 2 ? pk(240, 230, 120) : pk(120, 220, 180);
    int n = 6 + d.r * 4;
    for (int k = 0; k < n; k++) {
        float a = k * 6.2831853f / n;
        float ry = d.kind == 0 ? 0.55f : 1.0f;
        int x = (int)(d.x + cosf(a) * d.r), y = (int)(d.y + sinf(a) * d.r * ry);
        if (d.kind == 2 && (k & 1)) continue;   // open clusters: dotted
        if (b.in(x, y)) b.px(x, y) = blend(col, b.px(x, y), 22);
    }
}

void sky_band(const SkyFrame &f, uint16_t *out, int y0, int y1, bool swap)
{
    Band b{out, y0, y1};
    const bool ground = f.v.flags & VF_GROUND;
    const float night = 1 - f.dayk;
    // ground colour (lit a little by the sky)
    int gr = (int)(10 + 50 * f.dayk + 14 * f.twil), gg = (int)(13 + 60 * f.dayk + 10 * f.twil), gb = (int)(12 + 40 * f.dayk + 6 * f.twil);
    // 1. the sky: the grid, smoothly stepped across (fixed point), the ground below the horizon
    for (int y = y0; y < y1; y++) {
        uint16_t *row = out + (y - y0) * SKW;
        int j = y >> 3, fy = (y & 7) * 32;   // /256
        const uint8_t *d = BAYER + (y & 3) * 4;
        for (int i = 0; i < SK_GW - 1; i++) {
            const uint8_t *a0 = f.grid[j][i], *a1 = f.grid[j][i + 1], *b0 = f.grid[j + 1 < SK_GH ? j + 1 : j][i], *b1 = f.grid[j + 1 < SK_GH ? j + 1 : j][i + 1];
            int L[3], Rr[3];
            for (int c = 0; c < 3; c++) {
                L[c] = (a0[c] * (256 - fy) + b0[c] * fy);     // 8.8
                Rr[c] = (a1[c] * (256 - fy) + b1[c] * fy);
            }
            int la = f.galt[j][i] * (256 - fy) + f.galt[j + 1 < SK_GH ? j + 1 : j][i] * fy;
            int ra = f.galt[j][i + 1] * (256 - fy) + f.galt[j + 1 < SK_GH ? j + 1 : j][i + 1] * fy;
            int r = L[0] << 3, g = L[1] << 3, bl = L[2] << 3, al = la << 3;   // 8.11 for stepping by eighths
            int dr = Rr[0] - L[0], dg = Rr[1] - L[1], db = Rr[2] - L[2], da = ra - la;
            for (int k = 0; k < 8; k++) {
                int x = i * 8 + k;
                if (ground && al < 0) {
                    // the ground: darker further down, a haze at the horizon
                    int depth = -al >> 11;   // altitude x100
                    int hz = depth < 300 ? 300 - depth : 0;
                    row[x] = pk(gr + (hz * (int)(40 * night + 30)) / 900, gg + (hz * (int)(42 * night + 30)) / 900, gb + (hz * (int)(50 * night + 30)) / 900);
                } else {
                    int dd = d[x & 3];
                    row[x] = pk((r >> 11) + (dd >> 2), (g >> 11) + (dd >> 3), (bl >> 11) + (dd >> 2));
                }
                r += dr; g += dg; bl += db; al += da;
            }
        }
    }
    // 2. lines (figures, grid, ecliptic, horizon)
    for (int i = 0; i < f.nseg; i++) {
        const Seg &s = f.seg[i];
        line(b, s.x0, s.y0, s.x1, s.y1, s.col, s.a, s.dash);
    }
    // 3. deep-sky objects
    for (int i = 0; i < f.ndso; i++) dso(b, f.dso[i]);
    // 4. stars (this band's, and its neighbours' that spill over)
    int bi = y0 / SK_BAND;
    int s0 = f.band_first[bi > 0 ? bi - 1 : 0], s1 = f.band_first[bi + 2 <= SK_NBANDS ? bi + 2 : SK_NBANDS];
    for (int i = s0; i < s1; i++) star(b, f.st[i]);
    // 5. the Sun, Moon and planets
    for (int i = 0; i < SB_COUNT; i++) if (f.body[i].vis) body(b, f, f.body[i]);
    // 6. the selection: a ring
    if (f.sel_r) {
        int n = 48;
        for (int k = 0; k < n; k++) {
            if ((k >> 2) & 1) continue;
            float a = k * 6.2831853f / n + f.t * 0.6f;
            int x = (int)(f.sel_x + cosf(a) * f.sel_r), y = (int)(f.sel_y + sinf(a) * f.sel_r);
            if (b.in(x, y)) b.px(x, y) = pk(255, 210, 90);
        }
    }
    // 7. words
    for (int i = 0; i < f.nlab; i++) {
        const Lab &l = f.lab[i];
        if (l.y + 14 < y0 || l.y - 4 >= y1) continue;
        text(b, l.x, l.y, l.txt, l.col, l.font == 2 ? FONT_BIG : l.font ? FONT_M : FONT_S, l.shadow);
    }
    // 8. out: red only for dark-adapted eyes, byte-swapped for the panel
    bool red = f.v.flags & VF_NIGHT;
    for (int y = y0; y < y1; y++) {
        uint16_t *row = out + (y - y0) * SKW;
        for (int x = 0; x < SKW; x++) {
            uint16_t c = row[x];
            if (red) {
                int l = ((c >> 11) * 2 + ((c >> 5) & 63) + (c & 31) * 2) >> 2;   // ~luma, 0..31
                c = (uint16_t)((l > 31 ? 31 : l) << 11);
            }
            row[x] = swap ? (uint16_t)(c << 8 | c >> 8) : c;
        }
    }
}

int sky_pick(const SkyFrame &f, int x, int y, uint16_t *id)
{
    float best = 16 * 16;
    int kind = SK_NONE;
    for (int i = 0; i < SB_COUNT; i++) {
        const VBody &o = f.body[i];
        if (!o.vis) continue;
        float d = (o.x - x) * (o.x - x) + (o.y - y) * (o.y - y) - o.r * o.r - 30;
        if (d < best) { best = d; kind = SK_PLANET; *id = o.id; }
    }
    for (int i = 0; i < f.nst; i++) {
        const VStar &s = f.st[i];
        float dx = s.x * 0.25f - x, dy = s.y * 0.25f - y;
        float d = dx * dx + dy * dy - s.r16 / 16.0f * 6;   // brighter stars are easier to hit
        if (d < best) { best = d; kind = SK_STAR; *id = s.idx; }
    }
    for (int i = 0; i < f.ndso; i++) {
        const VDso &o = f.dso[i];
        float d = (o.x - x) * (o.x - x) + (o.y - y) * (o.y - y) - 20;
        if (d < best) { best = d; kind = SK_DSO; *id = o.idx; }
    }
    return kind;
}
