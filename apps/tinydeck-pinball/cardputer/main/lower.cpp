#include "lower.h"
#include "lcd.h"
#include "gfx.h"
#include "board.h"
#include "pbdraw.h"
#include "art_bot.h"
#include "esp_heap_caps.h"
#include <math.h>
#include <string.h>

namespace lower {
namespace {

const float K = PB_BOT_PX;   // pixels per world unit
const int W = BOT_W, H = BOT_H;
const float BALLR = PB_BALL_R * K;
uint16_t *s_buf[2];
// The table as it looks now (the art with its lamps lit and the general light), in internal RAM: a frame
// copies from here, and only the parts whose lamps change are worked out again from the art in flash
// (reading the art from flash for every pixel of every frame made the screen slow while the sound played).
uint16_t *s_base;
uint8_t s_base_lamp[LAMP_COUNT], s_base_gi = 255;
const int BUFPX = 240 * 40;
int s_cur;
bool s_full = true;
View s_last;
bool s_have_last;
char s_t1[40], s_t2[40];
bool s_text_dirty;

struct DB { float x, y, a; };   // a ball to draw: screen pixels, opacity (trails are faint)
DB s_db[PB_MAXBALLS * 3], s_db_old[PB_MAXBALLS * 3];
int s_ndb, s_ndb_old;
uint32_t s_px;

struct Rect { int x0, y0, x1, y1; };
Rect s_rects[24];
int s_nr;

void add_rect(int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W) x1 = W;
    if (y1 > H) y1 = H;
    if (x1 <= x0 || y1 <= y0) return;
    Rect r = {x0, y0, x1, y1};
    // merge with any it touches (repeat until it stands alone)
    for (bool again = true; again;) {
        again = false;
        for (int i = 0; i < s_nr; i++) {
            Rect &o = s_rects[i];
            if (r.x0 <= o.x1 && o.x0 <= r.x1 && r.y0 <= o.y1 && o.y0 <= r.y1) {
                r.x0 = r.x0 < o.x0 ? r.x0 : o.x0; r.y0 = r.y0 < o.y0 ? r.y0 : o.y0;
                r.x1 = r.x1 > o.x1 ? r.x1 : o.x1; r.y1 = r.y1 > o.y1 ? r.y1 : o.y1;
                s_rects[i] = s_rects[--s_nr];
                again = true;
                break;
            }
        }
    }
    if (s_nr < 24) s_rects[s_nr++] = r;
    else { s_rects[0] = {0, 0, W, H}; s_nr = 1; }
}

// a flipper in screen pixels
struct Fp { float px, py, dx, dy, len, r0, r1; };
Fp flip_px(int i, float a)
{
    const pb_flipper_def_t &d = PB_FLIPPERS[i];
    return {d.px * K, d.py * K, cosf(a), sinf(a), d.len * K, d.r0 * K, d.r1 * K};
}
void flip_box(const Fp &f, int *x0, int *y0, int *x1, int *y1)
{
    float tx = f.px + f.dx * f.len, ty = f.py + f.dy * f.len;
    *x0 = (int)floorf(fminf(f.px - f.r0, tx - f.r1)) - 2;
    *y0 = (int)floorf(fminf(f.py - f.r0, ty - f.r1)) - 2;
    *x1 = (int)ceilf(fmaxf(f.px + f.r0, tx + f.r1)) + 5;   // the shadow falls right and down
    *y1 = (int)ceilf(fmaxf(f.py + f.r0, ty + f.r1)) + 6;
}
// distance from a pixel to the flipper's tapered body: returns signed distance (negative inside), the
// radius there, and the offset from the spine
inline float flip_dist(const Fp &f, float x, float y, float *rr, float *ex, float *ey)
{
    float rx = x - f.px, ry = y - f.py;
    float t = rx * f.dx + ry * f.dy;
    t = t < 0 ? 0 : t > f.len ? f.len : t;
    float qx = f.px + f.dx * t, qy = f.py + f.dy * t;
    *rr = f.r0 + (f.r1 - f.r0) * (t / f.len);
    *ex = x - qx; *ey = y - qy;
    return sqrtf(*ex * *ex + *ey * *ey) - *rr;
}

// the table with these lamps, into s_base (rows y0..y1, columns x0..x1)
void base_rect(const View &v, int x0, int y0, int x1, int y1)
{
    int lk[LAMP_COUNT];
    for (int i = 0; i < LAMP_COUNT; i++) lk[i] = v.lamp[i] * 32 / 15;
    int gk = 8 + v.gi * 24 / 15;
    for (int y = y0; y < y1; y++) {
        const uint16_t *bg = BOT_BG + y * W, *li = BOT_LIT + y * W;
        const uint8_t *mp = BOT_MAP + y * W;
        uint16_t *o = s_base + y * W;
        for (int x = x0; x < x1; x++) {
            uint16_t c = bg[x];
            int m = mp[x];
            if (m && lk[m]) c = pb_mix(c, li[x], lk[m]);
            if (gk < 32) c = pb_scale(c, gk);
            o[x] = c;
        }
    }
}
// bring s_base up to date with the lamps: returns true if it all changed (the light), else adds the lamps' rects
bool base_update(const View &v)
{
    if (v.gi != s_base_gi) {
        base_rect(v, 0, 0, W, H);
        memcpy(s_base_lamp, v.lamp, sizeof s_base_lamp);
        s_base_gi = v.gi;
        return true;
    }
    for (int l = 1; l < LAMP_COUNT; l++) {
        if (v.lamp[l] == s_base_lamp[l]) continue;
        s_base_lamp[l] = v.lamp[l];
        const uint16_t *r = BOT_LAMP_RECT[l];
        if (!r[2]) continue;
        base_rect(v, r[0], r[1], r[2], r[3]);
    }
    return false;
}

void compose(const View &v, int x0, int y0, int w, int h, uint16_t *out)
{
    for (int y = 0; y < h; y++) memcpy(out + y * w, s_base + (y0 + y) * W + x0, w * 2);
    Fp fp[2] = {flip_px(0, v.fa[0]), flip_px(1, v.fa[1])};
    // shadows first (flippers and balls), then the things themselves
    for (int i = 0; i < 2; i++) {
        int bx0, by0, bx1, by1;
        flip_box(fp[i], &bx0, &by0, &bx1, &by1);
        int ax = bx0 > x0 ? bx0 : x0, ay = by0 > y0 ? by0 : y0, bx = bx1 < x0 + w ? bx1 : x0 + w, by = by1 < y0 + h ? by1 : y0 + h;
        for (int y = ay; y < by; y++)
            for (int x = ax; x < bx; x++) {
                float rr, ex, ey;
                float d = flip_dist(fp[i], x + 0.5f - 2.5f, y + 0.5f - 3.5f, &rr, &ex, &ey);
                if (d < 2) {
                    float k = d < -1 ? 1 : (2 - d) / 3;
                    uint16_t &o = out[(y - y0) * w + (x - x0)];
                    o = pb_scale(o, 32 - (int)(k * 13));
                }
            }
    }
    for (int b = 0; b < s_ndb; b++) {
        if (s_db[b].a < 0.99f) continue;
        float cx = s_db[b].x + 0.25f * BALLR, cy = s_db[b].y + 0.4f * BALLR;
        int ax = (int)(cx - BALLR * 1.2f), ay = (int)(cy - BALLR * 1.2f), bx = (int)(cx + BALLR * 1.2f) + 2, by = (int)(cy + BALLR * 1.2f) + 2;
        if (ax < x0) ax = x0;
        if (ay < y0) ay = y0;
        if (bx > x0 + w) bx = x0 + w;
        if (by > y0 + h) by = y0 + h;
        for (int y = ay; y < by; y++)
            for (int x = ax; x < bx; x++) {
                int k = pb_shadow(x + 0.5f - cx, y + 0.5f - cy, BALLR);
                if (k) { uint16_t &o = out[(y - y0) * w + (x - x0)]; o = pb_scale(o, 32 - k); }
            }
    }
    // the flippers: white plastic with a red rubber ring, lit from the top left
    for (int i = 0; i < 2; i++) {
        int bx0, by0, bx1, by1;
        flip_box(fp[i], &bx0, &by0, &bx1, &by1);
        int ax = bx0 > x0 ? bx0 : x0, ay = by0 > y0 ? by0 : y0, bx = bx1 < x0 + w ? bx1 : x0 + w, by = by1 < y0 + h ? by1 : y0 + h;
        for (int y = ay; y < by; y++)
            for (int x = ax; x < bx; x++) {
                float rr, ex, ey;
                float d = flip_dist(fp[i], x + 0.5f, y + 0.5f, &rr, &ex, &ey);
                float cov = 0.5f - d;
                if (cov <= 0) continue;
                if (cov > 1) cov = 1;
                float s = (d + rr) / rr;   // 0 on the spine .. 1 at the edge
                if (s > 1) s = 1;
                float el = sqrtf(ex * ex + ey * ey) + 1e-4f;
                float nx = ex / el * s, ny = ey / el * s, nz = sqrtf(fmaxf(0, 1 - s * s));
                float lit = 0.38f + 0.62f * fmaxf(0, -0.45f * nx - 0.6f * ny + 0.66f * nz);
                float spec = fmaxf(0, -0.3f * nx - 0.5f * ny + 0.81f * nz);
                spec = spec > 0.93f ? (spec - 0.93f) * 12 : 0;
                int r, g, bb;
                if (s > 0.7f) { r = (int)(220 * lit); g = (int)(36 * lit); bb = (int)(58 * lit); }          // rubber
                else if (s > 0.62f) { r = (int)(90 * lit); g = (int)(30 * lit); bb = (int)(40 * lit); }    // its groove
                else { r = (int)(238 * lit); g = (int)(236 * lit); bb = (int)(244 * lit); }                // plastic
                r += (int)(spec * 200); g += (int)(spec * 200); bb += (int)(spec * 210);
                // the pivot's chrome bolt
                float px = x + 0.5f - fp[i].px, py = y + 0.5f - fp[i].py, pd = sqrtf(px * px + py * py), br = fp[i].r0 * 0.42f;
                if (pd < br) {
                    float t = pd / br;
                    int c = (int)(120 + 120 * (1 - t) - 60 * (px + py) / br);
                    r = g = c; bb = c + 12;
                }
                uint16_t &o = out[(y - y0) * w + (x - x0)];
                o = pb_mix(o, pb_rgb(r, g, bb), (int)(cov * 32));
            }
    }
    for (int b = 0; b < s_ndb; b++) {
        float cx = s_db[b].x, cy = s_db[b].y, al = s_db[b].a;
        int ax = (int)(cx - BALLR) - 1, ay = (int)(cy - BALLR) - 1, bx = (int)(cx + BALLR) + 2, by = (int)(cy + BALLR) + 2;
        if (ax < x0) ax = x0;
        if (ay < y0) ay = y0;
        if (bx > x0 + w) bx = x0 + w;
        if (by > y0 + h) by = y0 + h;
        for (int y = ay; y < by; y++)
            for (int x = ax; x < bx; x++) {
                uint16_t c;
                int k = pb_ball_pixel(x + 0.5f - cx, y + 0.5f - cy, BALLR, &c);
                if (k) { uint16_t &o = out[(y - y0) * w + (x - x0)]; o = pb_mix(o, c, (int)(k * al)); }
            }
    }
}

// the screen-fitting pattern: a vertical line through the middle and a slanted one, matched on the CYD
void cal_overlay(int x0, int y0, int w, int h, uint16_t *out)
{
    const float cx = PB_BOT_W / 2 * K, cy = PB_BOT_H / 2 * K;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float px = x0 + x + 0.5f, py = y0 + y + 0.5f;
            float d1 = fabsf(px - cx);
            float d2 = fabsf((px - cx) * 0.83205f + (py - cy) * 0.5547f);   // slope: up 1.5 for every 1 across
            uint16_t &o = out[y * w + x];
            if (d1 < 1.0f) o = 0xFFE0;
            else if (d2 < 1.0f) o = 0x07FF;
        }
}

void push_rect(const View &v, int x0, int y0, int x1, int y1)
{
    int w = x1 - x0;
    int rows = BUFPX / w;
    for (int y = y0; y < y1; y += rows) {
        int h = y + rows > y1 ? y1 - y : rows;
        uint16_t *b = s_buf[s_cur];
        compose(v, x0, y, w, h, b);
        if (v.cal) cal_overlay(x0, y, w, h, b);
        for (int i = 0; i < w * h; i++) b[i] = (uint16_t)(b[i] >> 8 | b[i] << 8);
        LGFX_Device &d = lcd::dev();
        d.waitDMA();
        d.pushImageDMA(x0, y, w, h, (const lgfx::swap565_t *)b);
        s_px += w * h;
        s_cur ^= 1;
    }
}

}  // namespace

void init()
{
    for (auto &b : s_buf) b = (uint16_t *)heap_caps_malloc(BUFPX * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    s_base = (uint16_t *)heap_caps_malloc(W * H * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_full = true;
}
void redraw() { s_full = true; }

void text(const char *a, const char *b)
{
    strncpy(s_t1, a ? a : "", sizeof s_t1 - 1);
    strncpy(s_t2, b ? b : "", sizeof s_t2 - 1);
    s_text_dirty = true;
    s_full = true;
}

int frame(const View &v)
{
    // the balls on this screen, with a faint trail behind a fast one
    s_ndb = 0;
    for (int b = 0; b < PB_MAXBALLS; b++) {
        if (!v.bon[b]) continue;
        float x = (v.bx[b] - v.ox) * K, y = (v.by[b] - v.oy) * K;
        float sp = sqrtf(v.bvx[b] * v.bvx[b] + v.bvy[b] * v.bvy[b]);
        if (sp > 900) {
            for (int k = 2; k >= 1; k--) {
                float tt = k * 0.004f;
                s_db[s_ndb++] = {x - v.bvx[b] * tt * K, y - v.bvy[b] * tt * K, k == 2 ? 0.2f : 0.42f};
            }
        }
        s_db[s_ndb++] = {x, y, 1.0f};
    }
    // a ball that hasn't moved (since it was last drawn) needs no redraw
    bool same = s_ndb == s_ndb_old;
    for (int i = 0; same && i < s_ndb; i++) same = fabsf(s_db[i].x - s_db_old[i].x) < 0.05f && fabsf(s_db[i].y - s_db_old[i].y) < 0.05f;
    s_nr = 0;
    bool all_new = base_update(v);   // (the lamps into the table copy first)
    if (all_new || s_full || !s_have_last || v.cal != s_last.cal || v.gi != s_last.gi || v.ox != s_last.ox || v.oy != s_last.oy) {
        add_rect(0, 0, W, H);
        s_full = false;
    } else {
        for (int i = 0; i < 2; i++)
            if (v.fa[i] != s_last.fa[i]) {
                int a0, b0, a1, b1, c0, d0, c1, d1;
                flip_box(flip_px(i, v.fa[i]), &a0, &b0, &a1, &b1);
                flip_box(flip_px(i, s_last.fa[i]), &c0, &d0, &c1, &d1);
                add_rect(a0 < c0 ? a0 : c0, b0 < d0 ? b0 : d0, a1 > c1 ? a1 : c1, b1 > d1 ? b1 : d1);
            }
        if (!same) for (int i = 0; i < s_ndb_old; i++) add_rect((int)(s_db_old[i].x - BALLR) - 2, (int)(s_db_old[i].y - BALLR) - 2, (int)(s_db_old[i].x + BALLR * 1.5f) + 4, (int)(s_db_old[i].y + BALLR * 1.6f) + 4);
        if (!same) for (int i = 0; i < s_ndb; i++) add_rect((int)(s_db[i].x - BALLR) - 2, (int)(s_db[i].y - BALLR) - 2, (int)(s_db[i].x + BALLR * 1.5f) + 4, (int)(s_db[i].y + BALLR * 1.6f) + 4);
        for (int l = 1; l < LAMP_COUNT; l++)
            if (v.lamp[l] != s_last.lamp[l] && BOT_LAMP_RECT[l][2]) add_rect(BOT_LAMP_RECT[l][0], BOT_LAMP_RECT[l][1], BOT_LAMP_RECT[l][2], BOT_LAMP_RECT[l][3]);
    }
    s_last = v;
    s_have_last = true;
    // where the balls are drawn now: only when they were (a ball creeping under the threshold, checked a
    // thousand times a second, was never drawn; then its old place was taken for where it last was, and the
    // image it left behind stayed)
    if (!same || s_nr) {
        memcpy(s_db_old, s_db, sizeof s_db);
        s_ndb_old = s_ndb;
    }
    s_px = 0;
    if (!s_nr) return 0;
    lcd::lock();
    LGFX_Device &d = lcd::dev();
    d.startWrite();
    for (int i = 0; i < s_nr; i++) push_rect(v, s_rects[i].x0, s_rects[i].y0, s_rects[i].x1, s_rects[i].y1);
    d.waitDMA();
    // a message box over the table (menus, high score entry)
    if (s_t1[0] || s_t2[0]) {
        d.fillRoundRect(20, 34, 200, 66, 8, 0x0841);
        d.drawRoundRect(20, 34, 200, 66, 8, 0x8C7F);
        d.setTextDatum(lgfx::middle_center);
        d.setFont(&lgfx::fonts::FreeSansBold9pt7b);
        d.setTextColor(0xFFFF);
        d.drawString(s_t1, 120, 56);
        d.setFont(&lgfx::fonts::Font2);
        d.setTextColor(0xBDFF);
        d.drawString(s_t2, 120, 82);
    }
    d.endWrite();
    lcd::unlock();
    return (int)s_px;
}

}  // namespace lower
