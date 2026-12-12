// TinyDeck Maps, the CYD: the map, 320 x 240. The Cardputer has the SD card and the keys; this side
// holds the view, draws it, and asks for the tiles it lacks.
//
// A frame is drawn whole into an 8-bit buffer (77 KB) by the shared renderer, then sent to the panel
// in double-buffered DMA bands through the palette: the panel never shows a half-drawn map.
//
// Touch, as on a phone: drag to move (it glides on when let go), pinch to zoom (two fingers, the CYD-S3),
// double-tap to zoom in there, two-finger tap to zoom out, hold to drop a pin. Controls down the right
// (cities, day / night, zoom, back to the pin) and search top left; the cities and search results come up
// as lists to tap (the Cardputer sends them: ML_LIST; what a tap asks of it goes back as ML_DO).
#include "tdk_return_cyd.h"
#include "lgfx_cyd.h"
#include "maplink.h"
#include "maprender.h"
#include "tilecache.h"
#include "mapui.h"
#include "esp_heap_caps.h"

using namespace mrender;

static const int W = 320, H = 240, BAND = 10;
static uint8_t *s_fb;
static uint16_t *s_band[2];
static uint16_t s_pal[256];   // panel byte order
static Renderer s_r;
static mcache::Cache s_cache;
static Pack s_pack;
static uint32_t s_pack_id;

// the view
static double s_cx, s_cy;
static float s_z = 13, s_zt = 13;
static float s_zmin = 9;           // the furthest out: the whole city just fills the screen
static double s_ax, s_ay;          // zoom anchor (world) and where it is on screen
static float s_asx = W / 2, s_asy = H / 2;
static float s_vx, s_vy;           // px/s
static uint8_t s_held;
static uint32_t s_held_at;
static bool s_fly;
static double s_fx, s_fy;
static bool s_pin;
static double s_px, s_py;
static bool s_night;
static bool s_dirty = true, s_dragging;
static uint32_t s_moved_at, s_heard, s_hello_at, s_view_at, s_want_at;
static char s_street[48], s_hood[48];
static bool s_near_stale = true;
static bool s_scale_shown;
static bool s_debug;            // Ctrl+D on the Cardputer: frame time, memory, tiles
static uint32_t s_render_us, s_push_us;
static mapui::List s_list;      // what the Cardputer has open over the map (cities, search results)
static int s_list_scroll;       // px the list's rows are moved up
static int s_pressed = -1;      // the control under a finger
static int s_list_pressed = -1; // the row under a finger

static float th_approach(float v, float t, float rate, float dt) { return v + (t - v) * (1 - expf(-rate * dt)); }

// ---------------------------------------------------------------- the link
static void send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[112];
    if (n > 104) return;
    Serial.write(buf, ml_frame(buf, type, p, n));
}

static void keep_corners_clear()
{
    s_r.clear_bl_w = 100, s_r.clear_bl_h = 26;   // the scale
    s_r.clear_br_w = 96, s_r.clear_br_h = 14;    // the credit
}

static void set_palette()
{
    mstyle::palette(s_pal, s_night);
    for (auto &c : s_pal) c = (uint16_t)((c >> 8) | (c << 8));
}

static void clamp_view()
{
    if (!s_pack.ok) return;
    const Header &h = s_pack.hdr;
    if (s_cx < h.x0) s_cx = h.x0;
    if (s_cx > h.x1) s_cx = h.x1;
    if (s_cy < h.y0) s_cy = h.y0;
    if (s_cy > h.y1) s_cy = h.y1;
    if (s_zt < s_zmin) s_zt = s_zmin;
    if (s_zt > 18.5f) s_zt = 18.5f;
}

static void zoom_by(float dz, float sx, float sy)
{
    double ppu = ppu_of(s_z);
    s_ax = s_cx + (sx - W / 2) / ppu;
    s_ay = s_cy + (sy - H / 2) / ppu;
    s_asx = sx, s_asy = sy;
    s_zt = roundf((s_zt + dz) * 4) / 4;
    s_fly = false;
    clamp_view();
    s_dirty = true;
}

static void on_frame(uint8_t type, const uint8_t *p, int len)
{
    s_heard = millis();
    switch (type) {
        case ML_PACK: {
            if (len < 4) return;
            uint32_t id = ml_get32(p);
            if (id == s_pack_id && s_pack.ok) return;
            s_cache.clear();
            s_pack_id = id;
            s_pack.ok = false;
            if (id && len >= 4 + (int)sizeof(Header)) {
                memcpy(&s_pack.hdr, p + 4, sizeof(Header));
                s_pack.nlv = s_pack.hdr.nlevels > MAX_LEVELS ? MAX_LEVELS : s_pack.hdr.nlevels;
                if (len >= 4 + (int)sizeof(Header) + s_pack.nlv * (int)sizeof(Level)) {
                    memcpy(s_pack.lv, p + 4 + sizeof(Header), s_pack.nlv * sizeof(Level));
                    s_pack.ok = true;
                    s_cx = s_pack.hdr.cx, s_cy = s_pack.hdr.cy;
                    {
                        double w = (double)s_pack.hdr.x1 - s_pack.hdr.x0, h = (double)s_pack.hdr.y1 - s_pack.hdr.y0;
                        double fit = 24 + fmin(log2(W / fmax(w, 1)), log2(H / fmax(h, 1)));
                        s_zmin = (float)fmin(fmax(ceil(fit * 4) / 4, 8.0), 13.0);
                    }
                    s_z = s_zt = s_pack.hdr.zoom / 256.0f;
                    s_pin = false;
                }
            }
            s_street[0] = s_hood[0] = 0;
            s_dirty = true;
            break;
        }
        case ML_INPUT:
            if (len >= 1) { s_held = p[0]; s_held_at = millis(); if (s_held) s_fly = false; }
            break;
        case ML_GOTO: {
            if (len < 11) return;
            uint8_t fl = p[10];
            double x = ml_get32(p), y = ml_get32(p + 4);
            float z = ml_get16(p + 8) / 256.0f;
            if (fl & MG_UNPIN) s_pin = false;
            if (fl & MG_PIN) { s_pin = true; s_px = x, s_py = y; }
            if (!(fl & MG_NOMOVE)) {
                if (!(fl & MG_KEEP_ZOOM)) s_zt = z;
                s_asx = W / 2, s_asy = H / 2;
                if (fl & MG_FLY) { s_fly = true; s_fx = x, s_fy = y; }
                else { s_cx = x, s_cy = y; s_z = s_zt; }
                clamp_view();
            }
            s_dirty = true;
            break;
        }
        case ML_TILE: {
            if (len < 13 || ml_get32(p) != s_pack_id || !s_pack.ok) return;
            int li = p[4], tx = ml_get16(p + 5), ty = ml_get16(p + 7);
            uint32_t size = ml_get16(p + 9), off = ml_get16(p + 11);
            if (li >= s_pack.nlv) return;
            if (s_cache.piece(li, tx, ty, size, off, p + 13, len - 13, millis())) s_dirty = true, s_near_stale = true;
            break;
        }
        case ML_SET:
            if (len >= 3 && (p[2] != 0) != s_debug) { s_debug = p[2]; s_dirty = true; }
            if (len >= 2) {
                if ((p[0] != 0) != s_night) { s_night = p[0]; set_palette(); s_r.night = s_night; s_dirty = true; }
                tft.setBrightness(p[1] ? p[1] : 160);
            }
            break;
        case ML_ZOOM:
            if (len >= 1) zoom_by((int8_t)p[0] / 4.0f, W / 2, H / 2);
            break;
        case ML_LIST: {
            uint8_t kind_before = s_list.kind;
            if (!mapui::list_unpack(s_list, p, len)) break;
            if (s_list.kind != kind_before) s_list_scroll = 0;
            // the picked row on show
            int i = s_list.sel - s_list.first, ry = mapui::list_rows_y(s_list);
            if (i >= 0 && i < s_list.n) {
                int y = ry + i * mapui::ROW_H - s_list_scroll;
                if (y < ry) s_list_scroll = i * mapui::ROW_H;
                if (y + mapui::ROW_H > H) s_list_scroll = ry + (i + 1) * mapui::ROW_H - H + 4;
            }
            int ms = mapui::list_max_scroll(s_list, H);
            if (s_list_scroll > ms) s_list_scroll = ms;
            if (s_list_scroll < 0) s_list_scroll = 0;
            s_dirty = true;
            break;
        }
    }
}

static uint32_t s_rx_total, s_acked;   // bytes read off the link, and what the Cardputer was last told

static void poll_link()
{
    static ml_parser_t ps;
    int budget = 24576;   // a frame's worth of tile traffic and more, without holding the frame up for long
    while (Serial.available() && budget-- > 0) {
        uint8_t c = (uint8_t)Serial.read(), type;
        s_rx_total++;
        tdk_home_feed(c);
        const uint8_t *p;
        int len;
        if (ml_feed(&ps, c, &type, &p, &len)) {
#ifdef CYD_S3
            s3link.heard();
#endif
            on_frame(type, p, len);
        }
    }
    if (s_rx_total != s_acked) {   // room again: the Cardputer may send more
        uint8_t m[4];
        ml_put32(m, s_rx_total);
        send(ML_ACK, m, 4);
        s_acked = s_rx_total;
    }
}

// the tiles still missing, most wanted first
static void ask_for_tiles(uint32_t now)
{
    if (!s_pack.ok || now - s_want_at < 60) return;
    uint8_t m[4 + 8 * 5];
    ml_put32(m, s_pack_id);
    int n = 0;
    for (int i = 0; i < s_r.nneed && n < 8; i++) {
        const Need &q = s_r.need[i];
        if (s_cache.known(q.li, q.tx, q.ty, now)) continue;
        s_cache.asked(q.li, q.tx, q.ty, now);
        uint8_t *e = m + 4 + 5 * n++;
        e[0] = q.li;
        ml_put16(e + 1, q.tx);
        ml_put16(e + 3, q.ty);
    }
    if (!n) return;
    send(ML_WANT, m, 4 + 5 * n);
    s_want_at = now;
}

static void send_view(uint32_t now, bool moving)
{
    uint8_t m[11 + 2 + 2 * 40];
    ml_put32(m, (uint32_t)s_cx);
    ml_put32(m + 4, (uint32_t)s_cy);
    ml_put16(m + 8, (uint16_t)(s_z * 256));
    m[10] = (moving ? MV_MOVING : 0) | (s_r.nneed ? MV_LOADING : 0) | (s_pin ? MV_PIN : 0);
    int k = 11;
    int a = (int)strnlen(s_street, 40), b = (int)strnlen(s_hood, 40);
    m[k++] = (uint8_t)a; memcpy(m + k, s_street, a); k += a;
    m[k++] = (uint8_t)b; memcpy(m + k, s_hood, b); k += b;
    send(ML_VIEW, m, k);
    s_view_at = now;
}

// ---------------------------------------------------------------- touch
static void send_do(uint8_t what, const uint8_t *args = nullptr, int n = 0)
{
    uint8_t m[16] = {what};
    if (n > 15) n = 15;
    if (n) memcpy(m + 1, args, n);
    send(ML_DO, m, 1 + n);
}

static void do_control(int b)
{
    switch (b) {
        case mapui::B_SEARCH: send_do(DO_SEARCH); break;
        case mapui::B_CITIES: send_do(DO_CITIES); break;
        case mapui::B_NIGHT: send_do(DO_NIGHT); break;
        case mapui::B_ZIN: zoom_by(1, W / 2, H / 2); break;
        case mapui::B_ZOUT: zoom_by(-1, W / 2, H / 2); break;
        case mapui::B_PIN: if (s_pin) { s_fly = true; s_fx = s_px, s_fy = s_py; s_asx = W / 2, s_asy = H / 2; } break;
    }
}

// up to two fingers (the classic CYD's resistive panel gives one)
static int fingers(int *x, int *y)
{
#ifdef CYD_S3
    cyds3::Touch t = cyds3::read_touch(tft);
    for (int i = 0; i < t.n; i++) x[i] = t.x[i], y[i] = t.y[i];
    return t.n;
#else
    return touchXY(&x[0], &y[0]) ? 1 : 0;
#endif
}

static void poll_touch(float dt)
{
    enum { ON_MAP, ON_CONTROL, ON_LIST };
    static int prev, most, target, sx, sy, lx, ly, tap_x, tap_y, scroll0;
    static bool moved, long_done, two_moved;
    static uint32_t t0, last_tap;
    static float fvx, fvy, d0, z0, mx0, my0, mx, my;
    static double wx, wy;
    int x[2], y[2];
    int n = fingers(x, y);
    uint32_t now = millis();
    if (n > 0 && prev == 0) {   // a finger down: on a list, a control, or the map
        sx = lx = x[0], sy = ly = y[0], t0 = now, most = 1;
        moved = long_done = two_moved = false;
        fvx = fvy = 0;
        target = ON_MAP;
        send(ML_TOUCH, nullptr, 0);
        int h = mapui::hit_list(s_list, sx, sy, W, s_list_scroll);
        if (h != -1) {
            target = ON_LIST;
            s_list_pressed = h >= 0 ? h - s_list.first : -1;
            scroll0 = s_list_scroll;
        } else if (s_list.kind != LK_CITIES && s_pack.ok) {
            int b = mapui::hit_control(sx, sy, W, s_pin);
            if (b >= 0) target = ON_CONTROL, s_pressed = b;
        }
        if (target == ON_MAP) { s_vx = s_vy = 0; s_fly = false; }
        s_dirty = true;
    }
    if (n > most) most = n;
    if (n == 2 && target == ON_MAP && s_pack.ok) {   // a pinch: zoom round the point between the fingers, and move with it
        mx = (x[0] + x[1]) * 0.5f, my = (y[0] + y[1]) * 0.5f;
        float d = hypotf((float)(x[0] - x[1]), (float)(y[0] - y[1]));
        if (d < 1) d = 1;
        if (prev < 2) {
            d0 = d, z0 = s_z, mx0 = mx, my0 = my;
            double ppu = ppu_of(s_z);
            wx = s_cx + (mx - W / 2) / ppu, wy = s_cy + (my - H / 2) / ppu;
            s_vx = s_vy = 0, s_fly = false;
        }
        if (fabsf(d - d0) > 10 || fabsf(mx - mx0) > 10 || fabsf(my - my0) > 10) two_moved = true;
        float z = z0 + log2f(d / d0);
        z = z < s_zmin ? s_zmin : z > 18.5f ? 18.5f : z;
        s_z = s_zt = z;
        double ppu = ppu_of(s_z);
        s_cx = wx - (mx - W / 2) / ppu, s_cy = wy - (my - H / 2) / ppu;
        clamp_view();
        s_dragging = true;
        s_dirty = true;
    }
    if (n == 1 && prev == 2) { lx = x[0], ly = y[0], moved = true, fvx = fvy = 0; }   // one finger left: it carries on moving
    else if (n == 1 && prev >= 1) {
        if (abs(x[0] - sx) > 8 || abs(y[0] - sy) > 8) moved = true;
        if (target == ON_MAP && moved && s_pack.ok) {
            double ppu = ppu_of(s_z);
            s_cx -= (x[0] - lx) / ppu;
            s_cy -= (y[0] - ly) / ppu;
            if (dt > 0) { fvx = fvx * 0.6f + 0.4f * (x[0] - lx) / dt; fvy = fvy * 0.6f + 0.4f * (y[0] - ly) / dt; }
            clamp_view();
            s_dragging = true;
            s_dirty = true;
        } else if (target == ON_LIST && moved) {   // the list follows the finger
            int ms = mapui::list_max_scroll(s_list, H);
            s_list_scroll = scroll0 - (y[0] - sy);
            s_list_scroll = s_list_scroll < 0 ? 0 : s_list_scroll > ms ? ms : s_list_scroll;
            s_list_pressed = -1;
            s_dirty = true;
        } else if (target == ON_CONTROL) {   // slid off the control: it won't fire
            int b = mapui::hit_control(x[0], y[0], W, s_pin);
            int keep = b == s_pressed || (s_pressed >= 0 && b == s_pressed) ? s_pressed : -1;
            if (keep != s_pressed && moved) { s_pressed = -1; s_dirty = true; }
        }
        if (target == ON_MAP && most == 1 && !moved && !long_done && now - t0 > 600 && s_pack.ok) {   // held: a pin here
            double ppu = ppu_of(s_z);
            s_px = s_cx + (sx - W / 2) / ppu, s_py = s_cy + (sy - H / 2) / ppu;
            s_pin = true;
            uint8_t a[10];
            ml_put32(a, (uint32_t)s_px);
            ml_put32(a + 4, (uint32_t)s_py);
            ml_put16(a + 8, (uint16_t)(s_z * 256));
            send_do(DO_PIN, a, 10);
            long_done = true;
            s_dirty = true;
        }
        lx = x[0], ly = y[0];
    }
    if (n == 0 && prev > 0) {   // let go
        if (target == ON_MAP) {
            if (most == 2) {
                if (!two_moved && now - t0 < 350) zoom_by(-1, mx, my);   // a two-finger tap: out
            } else if (moved) s_vx = -fvx, s_vy = -fvy;   // glide on
            else if (!long_done && now - t0 < 350) {
                if (now - last_tap < 320 && abs(sx - tap_x) < 30 && abs(sy - tap_y) < 30) { zoom_by(1, sx, sy); last_tap = 0; }   // a double tap: in
                else last_tap = now, tap_x = sx, tap_y = sy;
            }
        } else if (target == ON_CONTROL) {
            if (s_pressed >= 0) do_control(s_pressed);
            s_pressed = -1;
        } else if (target == ON_LIST) {
            if (!moved) {
                int h = mapui::hit_list(s_list, sx, sy, W, s_list_scroll);
                if (h == -2) send_do(DO_BACK);
                else if (h >= 0) { uint8_t i = (uint8_t)h; send_do(DO_PICK, &i, 1); s_list.sel = (uint8_t)h; }
            }
            s_list_pressed = -1;
        }
        s_dragging = false;
        s_dirty = true;
    }
    prev = n;
}

// ---------------------------------------------------------------- moving
// true while something is still moving
static bool step(float dt)
{
    uint32_t now = millis();
    if (s_held && now - s_held_at > 400) s_held = 0;   // the Cardputer went quiet
    bool moving = false;
    double ppu = ppu_of(s_z);
    // keys: a speed to reach, quickly
    float speed = (s_held & MI_FAST) ? 620 : 260;
    float tvx = ((s_held & MI_RIGHT) ? speed : 0) - ((s_held & MI_LEFT) ? speed : 0);
    float tvy = ((s_held & MI_DOWN) ? speed : 0) - ((s_held & MI_UP) ? speed : 0);
    if (s_held) {
        s_vx = th_approach(s_vx, tvx, 12, dt);
        s_vy = th_approach(s_vy, tvy, 12, dt);
    } else if (!s_dragging) {
        s_vx = th_approach(s_vx, 0, 4.5f, dt);   // glide to a stop
        s_vy = th_approach(s_vy, 0, 4.5f, dt);
        if (fabsf(s_vx) < 6 && fabsf(s_vy) < 6) s_vx = s_vy = 0;
    }
    if (!s_dragging && (s_vx || s_vy)) {
        s_cx += s_vx * dt / ppu;
        s_cy += s_vy * dt / ppu;
        moving = true;
    }
    // flying to a place
    if (s_fly) {
        double k = 1 - exp(-6.0 * dt);
        s_cx += (s_fx - s_cx) * k;
        s_cy += (s_fy - s_cy) * k;
        double d = hypot(s_fx - s_cx, s_fy - s_cy) * ppu;
        if (d < 0.5) { s_cx = s_fx, s_cy = s_fy; s_fly = false; }
        moving = true;
    }
    // zoom, around its anchor
    if (s_z != s_zt) {
        float nz = th_approach(s_z, s_zt, 10, dt);
        if (fabsf(nz - s_zt) < 0.004f) nz = s_zt;
        if (!s_fly && (s_asx != W / 2 || s_asy != H / 2)) {
            double np = ppu_of(nz);
            s_cx = s_ax - (s_asx - W / 2) / np;
            s_cy = s_ay - (s_asy - H / 2) / np;
        }
        s_z = nz;
        moving = true;
    }
    if (moving) clamp_view();
    return moving || s_dragging;
}

// ---------------------------------------------------------------- drawing
static void push_frame()
{
    tft.startWrite();
    for (int b = 0; b < H / BAND; b++) {
        uint16_t *o = s_band[b & 1];
        const uint8_t *in = s_fb + b * BAND * W;
        for (int i = 0; i < BAND * W; i++) o[i] = s_pal[in[i]];
        tft.pushImageDMA(0, b * BAND, W, BAND, (const lgfx::swap565_t *)o);
    }
    tft.endWrite();
}

static void draw(bool moving, uint32_t now)
{
    raster::Frame &f = s_r.fr;
    if (!s_pack.ok) {
        f.px = s_fb, f.w = W, f.h = H;
        f.clip_all();
        f.clear(mstyle::C_LAND);
        if (s_list.kind != LK_NONE) { mapui::draw_list(f, s_list, s_list_scroll, s_list_pressed); push_frame(); return; }
        const char *t = now - s_heard < 3000 ? "Pick a map on the Cardputer" : "Waiting for the Cardputer";
        mtext::Label &l = *new_label();
        if (l.make(t, (int)strlen(t), mtext::M)) mtext::put(f, l, W / 2, H / 2, 0, mstyle::R_HOOD);
        push_frame();
        return;
    }
    s_cache.frame++;
    View v = {s_cx, s_cy, s_z};
    uint32_t t0 = micros();
    s_r.render(s_fb, W, H, v, s_pack, s_cache);
    s_render_us = micros() - t0;
    if (s_pin) {
        float x, y;
        s_r.to_screen(s_px, s_py, &x, &y);
        if (x > -20 && x < W + 20 && y > -5 && y < H + 30) pin(f, x, y);
    }
    s_scale_shown = moving || now - s_moved_at < 2500;
    if (s_scale_shown) scale_bar(f, s_cy, s_z, s_pack.hdr.units, 10, H - 10);
    attribution(f);
    if (s_list.kind != LK_CITIES) mapui::draw_controls(f, s_night, s_pin, s_pressed);
    mapui::draw_list(f, s_list, s_list_scroll, s_list_pressed);
    if (s_debug) {
        char d[96];
        snprintf(d, sizeof d, "draw %u ms  send %u ms  z %.2f", (unsigned)(s_render_us / 1000), (unsigned)(s_push_us / 1000), s_z);
        f.rect(0, 0, W, 30, mstyle::C_SCALE_HALO);
        mtext::draw8(f, 4, 12, d, mtext::S, mstyle::R_UI);
        snprintf(d, sizeof d, "tiles %d (%u/%u KB)  free %u KB  big %u KB  %d missing", s_cache.ready(), (unsigned)(s_cache.bytes / 1024),
                 (unsigned)(s_cache.budget / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) / 1024), s_r.nneed);
        mtext::draw8(f, 4, 25, d, mtext::S, mstyle::R_UI);
    }
    uint32_t t1 = micros();
    push_frame();
    s_push_us = micros() - t1;
}

void setup()
{
    setCpuFrequencyMhz(240);
#ifdef CYD_S3
    s3link.begin(Serial, ML_BAUD, 12288);   // the UART connector, the way round that worked last time
#else
    Serial.setRxBufferSize(12288);
    Serial.begin(ML_BAUD);
    pinMode(T_CLK, OUTPUT); pinMode(T_MOSI, OUTPUT); pinMode(T_CS, OUTPUT); pinMode(T_MISO, INPUT); pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    prefs.begin("groove", true);   // the touch calibration TinyDeck stored on this CYD
    calOk = prefs.getBytes("cal", cal, sizeof cal) == sizeof cal;
    prefs.end();
#endif
    s_fb = (uint8_t *)heap_caps_malloc(W * H, MALLOC_CAP_8BIT);
    s_band[0] = (uint16_t *)heap_caps_malloc(W * BAND * 2, MALLOC_CAP_DMA);
    s_band[1] = (uint16_t *)heap_caps_malloc(W * BAND * 2, MALLOC_CAP_DMA);
#ifdef CYD_S3
    cyds3::begin(tft, 160);   // the maker's panel values, this panel's VCOM, the right way up
#else
    tft.init();
    tft.setRotation(3);
    tft.setBrightness(160);
#endif
    pickDisplaySpeed();
    set_palette();
    keep_corners_clear();
    // what's left holds tiles (with some kept back for the rest)
    size_t free_now = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    s_cache.budget = free_now > 48 * 1024 ? free_now - 26 * 1024 : 22 * 1024;
    if (s_cache.budget > 2u << 20) s_cache.budget = 2u << 20;   // the S3's PSRAM: plenty, but not all of it
    s_cache.pk = &s_pack;
    send(ML_HELLO, nullptr, 0);
    s_hello_at = millis();
}

void loop()
{
    static uint32_t last = millis();
    static bool was_moving;
    poll_link();
    uint32_t now = millis();
    float dt = (now - last) / 1000.0f;
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    poll_touch(dt);
    // nobody there (or the Cardputer restarted): say hello again
    if ((!s_pack.ok || now - s_heard > 2000) && now - s_hello_at > 700) { s_hello_at = now; send(ML_HELLO, nullptr, 0); }
#ifdef CYD_S3
    if (!s_heard) s3link.try_other(Serial, ML_BAUD);
#endif
    bool moving = step(dt);
    if (moving) { s_moved_at = now; s_dirty = true; s_near_stale = true; }
    bool scale_gone = s_scale_shown && !moving && now - s_moved_at >= 2500;   // the scale goes once all is still
    if (s_dirty || scale_gone) {
        s_dirty = false;
        draw(moving, now);
        ask_for_tiles(now);
    } else if (s_r.nneed) ask_for_tiles(now);   // asked before but nothing came: ask again
    if (s_pack.ok) {
        if (s_near_stale && (!moving || now - s_view_at > 250)) {
            s_r.nearest(s_cache, s_pack, W / 2, H / 2, 36, s_street, sizeof s_street, s_hood, sizeof s_hood);
            s_near_stale = false;
            send_view(now, moving);
        } else if (moving && now - s_view_at > 90) send_view(now, true);
        else if (!moving && was_moving) send_view(now, false);
        else if (now - s_view_at > 1000) send_view(now, false);
    }
    was_moving = moving;
    if (!moving && !s_dirty) delay(4);
}
