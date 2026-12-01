// SUNCOAST, the Cardputer's screen. See hud.h.
#include "hud.h"
#include "sim.h"
#include "city.h"
#include "ui.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

namespace hud {
int g_cyd_build = -1, g_cyd_frame = -1, g_cyd_detail = -1, g_cyd_tris = -1;
namespace {
using namespace city;

// the map is made of 2 m squares, worked out a block at a time and kept while they are in view
constexpr int TEX = 32;          // squares a block side
struct Tile { int16_t bx, bz; uint32_t used; uint8_t t[TEX * TEX]; };
constexpr int NTILE = 36;
Tile s_tile[NTILE];
uint32_t s_tick;
uint16_t s_pal[96];              // big-endian
float s_scale = 1.4f;

enum : uint8_t { T_WATER, T_ROAD, T_WALK, T_GRASS, T_SAND, T_PLAZA, T_LOT, T_LINE, T_PALM, T_BLD = 16, T_EDGE = 48 };

inline uint16_t be(uint32_t c) { uint16_t v = ui::c565(c); return (uint16_t)(v << 8 | v >> 8); }
inline uint32_t dk(uint32_t c, int k) { return (((c >> 16 & 255) * k >> 8) << 16) | (((c >> 8 & 255) * k >> 8) << 8) | ((c & 255) * k >> 8); }

void build(Tile &T, int bx, int bz)
{
    T.bx = (int16_t)bx; T.bz = (int16_t)bz;
    float ox = bx * (float)P, oz = bz * (float)P;
    for (int j = 0; j < TEX; j++)
        for (int i = 0; i < TEX; i++) {
            float rd;
            uint8_t m = mat_at(ox + i * 2 + 1, oz + j * 2 + 1, &rd);
            uint8_t t;
            switch (m) {
                case M_ROAD: case M_BRIDGE: t = rd < 0.5f ? T_LINE : T_ROAD; break;
                case M_CURB: case M_WALK: t = T_WALK; break;
                case M_GRASS: t = T_GRASS; break;
                case M_SAND: t = T_SAND; break;
                case M_PLAZA: t = T_PLAZA; break;
                case M_LOT: t = T_LOT; break;
                default: t = T_WATER; break;
            }
            T.t[j * TEX + i] = t;
        }
    Bld b[MAX_BLD];
    int n = buildings(bx, bz, b);
    for (int k = 0; k < n; k++) {
        int i0 = (int)((b[k].x0 - ox) / 2 + 0.5f), i1 = (int)((b[k].x1 - ox) / 2 + 0.5f);
        int j0 = (int)((b[k].z0 - oz) / 2 + 0.5f), j1 = (int)((b[k].z1 - oz) / 2 + 0.5f);
        for (int j = j0 < 0 ? 0 : j0; j < (j1 > TEX ? TEX : j1); j++)
            for (int i = i0 < 0 ? 0 : i0; i < (i1 > TEX ? TEX : i1); i++)
                T.t[j * TEX + i] = (uint8_t)((i == i0 || i == i1 - 1 || j == j0 || j == j1 - 1) ? T_EDGE + b[k].col : T_BLD + b[k].col);
    }
    PropI p[MAX_PROP];
    int np = props(bx, bz, p);
    for (int k = 0; k < np; k++) {
        if (p[k].kind != PR_PALM && p[k].kind != PR_TREE) continue;
        int i = (int)((p[k].x - ox) / 2), j = (int)((p[k].z - oz) / 2);
        if (i >= 0 && i < TEX && j >= 0 && j < TEX) T.t[j * TEX + i] = T_PALM;
    }
}
const uint8_t *tile(int bx, int bz)
{
    static const uint8_t WATER[TEX * TEX] = {};
    if ((unsigned)bx >= (unsigned)NB || (unsigned)bz >= (unsigned)NB) return WATER;
    Tile *old = &s_tile[0];
    for (Tile &t : s_tile) {
        if (t.used && t.bx == bx && t.bz == bz) { t.used = ++s_tick; return t.t; }
        if (t.used < old->used) old = &t;
    }
    build(*old, bx, bz);
    old->used = ++s_tick;
    return old->t;
}

void arrow(const Surf &s, float cx, float cy, float a, float sz, uint32_t fill, uint32_t edge)
{
    // a triangle pointing along a (screen radians, 0 = up), filled by scanning its box
    float pts[3][2];
    const float A[3] = {0, 2.5f, -2.5f}, R[3] = {1.0f, 0.75f, 0.75f};
    for (int k = 0; k < 3; k++) { pts[k][0] = cx + sinf(a + A[k]) * sz * R[k]; pts[k][1] = cy - cosf(a + A[k]) * sz * R[k]; }
    uint16_t cf = be(fill), ce = be(edge);
    int x0 = (int)(cx - sz - 2), x1 = (int)(cx + sz + 2), y0 = (int)(cy - sz - 2), y1 = (int)(cy + sz + 2);
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            if (!s.in(x, y)) continue;
            float px = x + 0.5f, py = y + 0.5f, m = 1e9f;
            bool in = true;
            float wind = (pts[1][0] - pts[0][0]) * (pts[2][1] - pts[0][1]) - (pts[1][1] - pts[0][1]) * (pts[2][0] - pts[0][0]) > 0 ? -1.0f : 1.0f;
            for (int k = 0; k < 3; k++) {
                float ax = pts[k][0], ay = pts[k][1], bx = pts[(k + 1) % 3][0], by = pts[(k + 1) % 3][1];
                float ex = bx - ax, ey = by - ay, l = sqrtf(ex * ex + ey * ey);
                float d = wind * ((px - ax) * ey - (py - ay) * ex) / l;   // + inside, either winding
                if (d < 0) in = false;
                if (d < m) m = d;
            }
            if (in) s.px(x, y) = m < 0.9f ? ce : cf;
            else if (m > -0.9f) s.px(x, y) = ce;
        }
}
}  // namespace

void init()
{
    const uint32_t BASE[9] = {0x1C5A84, 0x3A3C44, 0x8C8880, 0x3E7A38, 0xD8C28A, 0x9C978C, 0x4E5056, 0xC8A830, 0x1E5A26};
    for (int i = 0; i < 9; i++) s_pal[i] = be(BASE[i]);
    for (int i = 0; i < 24; i++) { s_pal[T_BLD + i] = be(dk(WALL_COL[i], 215)); s_pal[T_EDGE + i] = be(dk(WALL_COL[i], 120)); }
    memset(s_tile, 0, sizeof s_tile);
}

void draw(uint16_t *fb, int cyd_fps)
{
    using sim::player_x; using sim::player_z; using sim::player_heading; using sim::player_speed;
    Surf S{fb, W, 0, H, true};
    float px = player_x(), pz = player_z(), yaw = player_heading();
    // further out the faster you go
    float want = ::sim::W.p.in_car ? 1.5f + fminf(fabsf(player_speed()), 40) * 0.035f : 1.15f;
    s_scale += (want - s_scale) * 0.08f;
    const float CX = W * 0.5f, CY = H * 0.62f;
    float ca = cosf(yaw), sa = sinf(yaw);
    // screen (x, y) -> world: right is (cos, -sin), up the screen is where you face (sin, cos)
    float rx = ca * s_scale, rz = -sa * s_scale, ux = sa * s_scale, uz = ca * s_scale;
    for (int y = 0; y < H; y++) {
        float fy = CY - (y + 0.5f);
        float wx = px + (0.5f - CX) * rx + fy * ux, wz = pz + (0.5f - CX) * rz + fy * uz;
        uint16_t *row = fb + y * W;
        int lbx = -99, lbz = -99;
        const uint8_t *t = nullptr;
        for (int x = 0; x < W; x++, wx += rx, wz += rz) {
            int bx = (int)floorf(wx * (1.0f / P)), bz = (int)floorf(wz * (1.0f / P));
            if (bx != lbx || bz != lbz) { t = tile(bx, bz); lbx = bx; lbz = bz; }
            int i = (int)((wx - bx * P) * 0.5f), j = (int)((wz - bz * P) * 0.5f);
            i = i < 0 ? 0 : i > TEX - 1 ? TEX - 1 : i;
            j = j < 0 ? 0 : j > TEX - 1 ? TEX - 1 : j;
            row[x] = s_pal[t[j * TEX + i]];
        }
    }
    auto to_screen = [&](float x, float z, float *sx, float *sy) {
        float dx = x - px, dz = z - pz;
        *sx = CX + (dx * ca - dz * sa) / s_scale;
        *sy = CY - (dx * sa + dz * ca) / s_scale;
    };
    // the people, the cars
    for (auto &p : ::sim::W.peds) {
        if (!p.live) continue;
        float sx, sy;
        to_screen(p.x, p.z, &sx, &sy);
        if (S.in((int)sx, (int)sy)) S.px((int)sx, (int)sy) = be(p.state == PS_DOWN || p.state == PS_FALL ? 0xE04040 : 0xF4E4D0);
    }
    for (auto &c : ::sim::W.cars) {
        if (!c.live) continue;
        float sx, sy;
        to_screen(c.x, c.z, &sx, &sy);
        if (sx < -4 || sx > W + 4 || sy < -4 || sy > H + 4) continue;
        // a little oblong along the car
        float a = c.yaw - yaw;
        float fx = sinf(a), fy = -cosf(a);
        uint16_t col = be(c.state == sim::T_PARKED ? 0xB0B0B0 : CAR_COL[c.color % 12]);
        float hl = CAR_DIMS[c.model].hl / s_scale, hw = CAR_DIMS[c.model].hw / s_scale + 0.5f;
        for (float u = -hl; u <= hl; u += 0.5f)
            for (float v = -hw; v <= hw; v += 0.5f) {
                int x = (int)(sx + fx * u - fy * v), y = (int)(sy + fy * u + fx * v);
                if (S.in(x, y)) S.px(x, y) = col;
            }
    }
    // you
    arrow(S, CX, CY, 0, 8.5f, ::sim::W.p.in_car ? 0xFFD04A : 0xFFFFFF, 0x101418);
    // north, on the edge of the screen
    {
        float nx = -sa, ny = -ca;   // where north is from the centre (screen)
        float k = 1e9f;
        if (fabsf(nx) > 1e-4f) k = fminf(k, ((nx > 0 ? W - 10 : 10) - CX) / nx);
        if (fabsf(ny) > 1e-4f) k = fminf(k, ((ny > 0 ? H - 10 : 22) - CY) / ny);
        int x = (int)(CX + nx * k), y = (int)(CY + ny * k);
        ui::disc(S, x, y, 7, 0x101418, 22);
        ui::text_c(S, x, y + 4, "N", 0xFF6A5A, 0);
    }
    // the top bar: where, when
    ui::blend(S, 0, 0, W, 16, 0x0A0E14, 20);
    const sim::World &w = ::sim::W;
    float fade = fminf(1, w.district_t * 3);
    ui::text(S, 5, 12, w.district, 0xFFFFFF, 1, 1, false, (int)(fade * 32));
    char b[48];
    int hh = (int)w.clock, mm = (int)((w.clock - hh) * 60);
    snprintf(b, sizeof b, "%d:%02d %s", hh % 12 == 0 ? 12 : hh % 12, mm, hh < 12 ? "am" : "pm");
    ui::text(S, W - 5 - ui::text_w(b, 1), 12, b, 0xFFE3B0, 1);
    // the bottom: your speed (in a car), what you can do
    if (w.p.in_car) {
        int kmh = (int)lrintf(fabsf(player_speed()) * 3.6f);
        snprintf(b, sizeof b, "%d", kmh);
        ui::rrect(S, 4, H - 34, 70, 30, 8, 0x0A0E14, 22);
        ui::text(S, 10, H - 11, b, 0xFFFFFF, 2);
        ui::text(S, 12 + ui::text_w(b, 2), H - 12, "km/h", 0xB0C4D4, 0);
        ui::text(S, 6, H - 38, CAR_DIMS[w.p.model].name, 0xFFFFFF, 0, 1, true);
    }
    const char *hint = w.p.in_car ? (w.p.splash_t > 0 ? w.hint : "") : w.hint;
    if (w.p.in_car && fabsf(player_speed()) < 4 && w.p.splash_t <= 0) hint = (w.p.car.stuck_time > 1.5f || w.p.car.upside_down) ? "F  Flip it back" : "F  Get out";
    if (!w.p.in_car && !w.near_car) hint = "";
    if (hint[0]) {
        int tw = ui::text_w(hint, 1) + 14;
        ui::rrect(S, W - tw - 4, H - 22, tw, 18, 6, 0x0A0E14, 24);
        ui::text(S, W - tw + 3, H - 9, hint, 0xFFD04A, 1);
    }
    if (cyd_fps >= 0) {
        snprintf(b, sizeof b, "%d fps", cyd_fps);
        ui::text(S, W - 5 - ui::text_w(b, 0), 26, b, 0xA0B0C0, 0, 1, true);
        if (g_cyd_frame >= 0) {
            snprintf(b, sizeof b, "%d/%dms d%d t%d", g_cyd_build, g_cyd_frame, g_cyd_detail, g_cyd_tris);
            ui::text(S, W - 5 - ui::text_w(b, 0), 37, b, 0xA0B0C0, 0, 1, true);
        }
    }
}

}  // namespace hud
