// TinyDeck Sky, the CYD-S3: the sky, and a touch UI for it. The Cardputer works out where everything is
// (Astronomy Engine, the GPS's place and clock) and sends the view 30 times a second; this side projects
// the stars, the constellations, the Milky Way, the planets and the Moon (the shared renderer) and draws
// them, with the controls over the top.
//
//   core 1   the link, the finger, the next frame (projection, culling, labels)
//   core 0   draws the prepared frame band by band (the sky, then the controls) and sends each band by DMA
//
// The finger moves the view here, at once: the sky under it stays under it (and glides on when let go),
// two fingers zoom round the point between them, a double tap zooms in there, a two-finger tap out.
// What the finger did goes to the Cardputer (SK_LOOK), which takes it as its own view. A tap picks a star,
// planet or nebula (the Cardputer sends back what it is: SK_INFO, shown at the top; tap that to follow it).
// Along the bottom: Up now (what's above you, to tap and go to), Layers, Time, zoom.
#include "tdk_return_cyd.h"
#include <Arduino.h>
#include <Preferences.h>   // (for the board file: PlatformIO finds libraries from here)
#include "cyd_s3_board.h"
#include "sky.h"
#include "sky_render.h"
#include "sky_data.h"
#include "esp_heap_caps.h"
#include <math.h>

class LGFX : public cyds3::Device {
public:
    LGFX() : cyds3::Device(80000000) {}
};
static LGFX tft;
static cyds3::Link s3link;
namespace F = lgfx::fonts;

namespace col {
static const uint16_t TEXT = 0xEF5D, DIM = 0x9CD3, FAINT = 0x6B4D, LINE = 0x4228;
}
static const int W = SKW, H = SKH, BAR_H = 30, BAR_Y = H - BAR_H;

// ---------------------------------------------------------------- the link
static void send(uint8_t type, const void *p, int n)
{
    uint8_t b[64];
    if (n > 56) return;
    Serial.write(b, sk_frame(b, type, p, n));
}
static void send_cmd(uint8_t cmd, uint8_t arg = 0, uint16_t id = 0)
{
    uint8_t m[4] = {cmd, arg, (uint8_t)id, (uint8_t)(id >> 8)};
    send(SK_CMD, m, 4);
}

static sk_view_t s_view;            // the Cardputer's
static sk_status_t s_status;
static sk_info_t s_info;
static bool s_have_view, s_have_status, s_fresh, s_ui_dirty = true;
static uint32_t s_view_at;

static void poll_link()
{
    static sk_parser_t ps;
    int n = Serial.available();
    while (n-- > 0) {
        uint8_t c = (uint8_t)Serial.read(), type;
        tdk_home_feed(c);
        const uint8_t *p;
        int len;
        if (!sk_feed(&ps, c, &type, &p, &len)) continue;
        s3link.heard();
        if (type == SK_VIEW && len == (int)sizeof(sk_view_t)) { memcpy(&s_view, p, sizeof s_view); s_have_view = s_fresh = true; s_view_at = millis(); }
        else if (type == SK_STATUS && len >= (int)sizeof(sk_status_t)) {
            sk_status_t st;
            memcpy(&st, p, sizeof st);
            if (memcmp(&st, &s_status, sizeof st)) s_ui_dirty = true;
            s_status = st;
            s_have_status = true;
        } else if (type == SK_INFO && len >= (int)sizeof(sk_info_t)) { memcpy(&s_info, p, sizeof s_info); s_ui_dirty = true; }
        else if (type == SK_BRIGHT && len >= 1) tft.setBrightness(p[0] < 20 ? 20 : p[0]);
        if (n <= 0) n = Serial.available();
    }
}

// ---------------------------------------------------------------- the view, as the finger holds it
// The renderer's projection (stereographic, the horizon level), for the finger's sums
struct Cam { V3 fw, rt, up; float scale; };
static Cam cam_of(float az, float alt, float fov)
{
    Cam c;
    c.fw = hor_dir(az, alt);
    float a = az * 0.0174533f;
    c.rt = v3(-sinf(a), -cosf(a), 0);
    c.up = cross(c.rt, c.fw);
    fov = fov < 1 ? 1 : fov > 230 ? 230 : fov;
    c.scale = (W * 0.5f) / (2 * tanf(fov * 0.0174533f / 4));
    return c;
}
static V3 unproject(const Cam &c, float x, float y)
{
    float X = (x - W * 0.5f) / c.scale, Y = (H * 0.5f - y) / c.scale;
    float r2 = X * X + Y * Y, dz = (4 - r2) / (4 + r2), s = (1 + dz) * 0.5f, dx = X * s, dy = Y * s;
    return v3(c.rt.x * dx + c.up.x * dy + c.fw.x * dz, c.rt.y * dx + c.up.y * dy + c.fw.y * dz, c.rt.z * dx + c.up.z * dy + c.fw.z * dz);
}
static inline float wrap180(float d) { d = fmodf(d + 180, 360); return d < 0 ? d + 180 : d - 180; }
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

static float L_az = 180, L_alt = 30, L_fov = 100;   // the view on this screen
static uint32_t s_local_at;                          // when the finger (or a glide, a zoom) last moved it
static bool s_local;                                 // the view is this side's, not yet the Cardputer's again
static bool s_untrack;
static void moved_here(bool untrack)
{
    s_local = true;
    s_local_at = millis();
    if (untrack) s_untrack = true;
}

// turn the view so the direction g lands under (x, y)
static void grab_to(V3 g, float x, float y)
{
    float ga, ge;
    hor_azalt(g, &ga, &ge);
    for (int it = 0; it < 4; it++) {
        V3 p = unproject(cam_of(L_az, L_alt, L_fov), x, y);
        float pa, pe;
        hor_azalt(p, &pa, &pe);
        float daz = clampf(wrap180(ga - pa), -60, 60), dal = ge - pe;
        if (fabsf(daz) < 0.001f && fabsf(dal) < 0.001f) break;
        L_az = fmodf(L_az + daz + 360, 360);
        L_alt = clampf(L_alt + dal, -90, 90);
    }
}

// a glide after a fling, and a fly to a place (double tap, zoom buttons)
static float s_vaz, s_valt;                          // degrees a second
static bool s_fly, s_finger;   // s_finger: a finger is down (no glide then: the finger has the sky)
static float s_taz, s_talt, s_tfov;
static void fly_to(float az, float alt, float fov)
{
    s_fly = true;
    s_taz = az, s_talt = clampf(alt, -90, 90), s_tfov = clampf(fov, 1, 220);
    s_vaz = s_valt = 0;
}
static void motion(float dt)
{
    if (s_fly) {
        float k = 1 - expf(-dt * 11);
        float daz = wrap180(s_taz - L_az);
        L_az = fmodf(L_az + daz * k + 360, 360);
        L_alt += (s_talt - L_alt) * k;
        L_fov *= powf(s_tfov / L_fov, k);
        if (fabsf(daz) < 0.05f && fabsf(s_talt - L_alt) < 0.05f && fabsf(s_tfov / L_fov - 1) < 0.003f) L_az = s_taz, L_alt = s_talt, L_fov = s_tfov, s_fly = false;
        moved_here(true);
    } else if (!s_finger && fabsf(s_vaz) + fabsf(s_valt) > 0.02f * L_fov) {
        L_az = fmodf(L_az + s_vaz * dt + 360, 360);
        L_alt = clampf(L_alt + s_valt * dt, -90, 90);
        float k = expf(-dt * 5.0f);
        s_vaz *= k, s_valt *= k;
        moved_here(true);
    } else s_vaz = s_valt = 0;
}

// ---------------------------------------------------------------- the controls
enum { PN_NONE, PN_UP, PN_LAYERS, PN_TIME };
enum { BT_UP, BT_LAYERS, BT_TIME, BT_ZOUT, BT_ZIN, BT_COUNT };
static const int BT_X[BT_COUNT + 1] = {0, 78, 156, 234, 277, 320};
static const char *const BT_NAME[BT_COUNT] = {"Up now", "Layers", "Time", "-", "+"};
static int s_panel = PN_NONE, s_pressed = -1, s_row_pressed = -1;

struct LayerItem { uint8_t bit; const char *name; };
static const LayerItem LAYERS[] = {
    {0, "Figures"}, {9, "Constellations"}, {1, "Star names"}, {2, "Milky Way"}, {7, "Deep sky"},
    {3, "Grid"}, {8, "Ecliptic"}, {4, "Atmosphere"}, {5, "Ground"}, {6, "Night (red)"},
};
static const int NLAYERS = sizeof LAYERS / sizeof LAYERS[0];
struct TimeItem { uint8_t what; const char *name; };
static const TimeItem TIMES[] = {
    {SKT_NOW, "Now"}, {SKT_PAUSE, "Pause"}, {SKT_HOUR_BACK, "- 1 hour"}, {SKT_HOUR_ON, "+ 1 hour"},
    {SKT_DAY_BACK, "- 1 day"}, {SKT_DAY_ON, "+ 1 day"}, {SKT_SLOWER, "Slower"}, {SKT_FASTER, "Faster"},
};
static const int NTIMES = sizeof TIMES / sizeof TIMES[0];
static const int PANEL_Y = 34, GRID_ROW = 34;   // the two panels of buttons: rows under a title line

// what's above you
struct UpItem { uint8_t kind; uint16_t id; char name[28], where[16], what[16]; float alt; };
static UpItem s_up[48];
static int s_nup, s_up_scroll;
static uint32_t s_up_at;
static const int UP_ROW = 28, UP_TOP = 30;

static void where_of(V3 h, char *out, int n)
{
    float az, alt;
    hor_azalt(h, &az, &alt);
    static const char *const C[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    snprintf(out, n, "%s  %d`", C[(int)((az + 22.5f) / 45) % 8], (int)lroundf(alt));
}

static void make_up_list()
{
    s_nup = 0;
    static const char *const BODY[SB_COUNT] = {"Sun", "Moon", "Mercury", "Venus", "Mars", "Jupiter", "Saturn", "Uranus", "Neptune"};
    auto add = [&](uint8_t kind, uint16_t id, const char *name, const char *what, V3 h) {
        if (s_nup >= (int)(sizeof s_up / sizeof s_up[0])) return;
        UpItem &u = s_up[s_nup++];
        u.kind = kind, u.id = id;
        snprintf(u.name, sizeof u.name, "%s", name);
        snprintf(u.what, sizeof u.what, "%s", what);
        where_of(h, u.where, sizeof u.where);
        float az;
        hor_azalt(h, &az, &u.alt);
    };
    // the Sun, the Moon and the planets above the horizon
    for (int i = 0; i < s_view.nbody; i++) {
        const sk_body_t &b = s_view.body[i];
        if (b.alt < -0.5f || b.id >= SB_COUNT) continue;
        char w[16];
        if (b.id == SB_SUN) snprintf(w, sizeof w, "the Sun");
        else if (b.id == SB_MOON) snprintf(w, sizeof w, "%d%% lit", b.illum * 100 / 255);
        else snprintf(w, sizeof w, "planet, %.1f", b.mag10 / 10.0f);
        add(SK_PLANET, b.id, BODY[b.id], w, hor_dir(b.az, b.alt));
    }
    // the brightest named stars that are up, brightest first (the catalogue is in that order)
    int nstars = 0;
    for (int i = 0; i < SKY_NNAMES && nstars < 24; i++) {
        const SkyName &nm = SKY_NAMES[i];
        if (!nm.name[0] || nm.star >= SKY_NSTARS) continue;
        const SkyStar &s = SKY_STARS[nm.star];
        if (s.mag10 > 25) continue;
        V3 h = mul(s_view.m, eq_dir(s.ra, s.dec));
        if (h.z < 0.05f) continue;
        char w[16];
        snprintf(w, sizeof w, "star, %.1f", s.mag10 / 10.0f);
        add(SK_STAR, nm.star, nm.name, w, h);
        nstars++;
    }
    // the brighter Messier objects that are well up
    int ndso = 0;
    for (int i = 0; i < SKY_NMESSIER && ndso < 8; i++) {
        const SkyDso &d = SKY_DSO[i];
        if (d.mag10 > 65) continue;
        V3 h = mul(s_view.m, eq_dir(d.ra, d.dec));
        if (h.z < 0.3f) continue;
        char nm[28];
        snprintf(nm, sizeof nm, "%s%s%s", d.id, d.name[0] ? " " : "", d.name);
        add(SK_DSO, (uint16_t)i, nm, d.kind == 0 ? "galaxy" : d.kind == 3 ? "nebula" : "cluster", h);
        ndso++;
    }
    s_up_at = millis();
}
static int up_max_scroll() { int m = s_nup * UP_ROW - (BAR_Y - UP_TOP); return m > 0 ? m : 0; }

// ---------------------------------------------------------------- what a frame shows besides the sky
struct Ui {
    sk_status_t st;
    sk_info_t info;
    bool have_status, card;
    int panel, pressed, row_pressed, up_scroll, nup;
    uint16_t flags;
    UpItem up[48];
};
struct Frame {
    SkyFrame sky;
    Ui ui;
};
static Frame *FR[2];
static uint16_t *bands[2];
static LGFX_Sprite *bspr[2];   // each band's pixels, to draw the controls in
static SemaphoreHandle_t s_go, s_done;
static volatile int s_out;
static volatile uint32_t s_out_us;

static bool card_shown() { return s_info.kind != SK_NONE && !s_info.tonight && s_info.title[0]; }
static const int CARD_H = 58;

// dim a rectangle of a band (pixels in panel byte order)
static void darken(uint16_t *band, int y0, int x0, int ry0, int x1, int ry1, int keep /* of 32 */)
{
    int a = ry0 > y0 ? ry0 : y0, b = ry1 < y0 + SK_BAND ? ry1 : y0 + SK_BAND;
    for (int y = a; y < b; y++) {
        uint16_t *row = band + (y - y0) * W;
        for (int x = x0; x < x1; x++) {
            uint16_t c = (uint16_t)(row[x] << 8 | row[x] >> 8);
            uint32_t r = (c >> 11) * keep >> 5, g = ((c >> 5) & 63) * keep >> 5, bl = (c & 31) * keep >> 5;
            c = (uint16_t)(r << 11 | g << 5 | bl);
            row[x] = (uint16_t)(c << 8 | c >> 8);
        }
    }
}

// text (top left), the '`' and 0x7F the Cardputer uses as degree signs drawn as small rings
static int dtext(LGFX_Sprite &s, int x, int y, const char *t, const lgfx::IFont *f, uint16_t c, bool shadow = false)
{
    s.setFont(f);
    s.setTextDatum(lgfx::top_left);
    int ring = s.fontHeight() / 9 > 1 ? s.fontHeight() / 9 : 1;
    char part[64];
    for (;;) {
        const char *q = t;
        while (*q && *q != '`' && *q != 0x7F) q++;
        int n = (int)(q - t) < 63 ? (int)(q - t) : 63;
        memcpy(part, t, n);
        part[n] = 0;
        if (shadow) { s.setTextColor(0x0000); s.drawString(part, x + 1, y + 1); }
        s.setTextColor(c);
        s.drawString(part, x, y);
        x += s.textWidth(part);
        if (!*q) return x;
        if (shadow) s.drawCircle(x + ring + 2, y + ring + 2, ring, 0x0000);
        s.drawCircle(x + ring + 1, y + ring + 1, ring, c);
        x += 2 * ring + 3;
        t = q + 1;
    }
}
static int text_width(LGFX_Sprite &s, const char *t, const lgfx::IFont *f)
{
    s.setFont(f);
    return s.textWidth(t);
}

static void overlay(const Ui &u, uint16_t *band, LGFX_Sprite &s, int y0)
{
    auto T = [&](int x, int y, const char *t, const lgfx::IFont *f, uint16_t c, bool sh = false) { return dtext(s, x, y - y0, t, f, c, sh); };
    auto rows = [&](int a, int b) { return b > y0 && a < y0 + SK_BAND; };
    char b[64];
    // the bar
    if (rows(BAR_Y, H)) {
        darken(band, y0, 0, BAR_Y, W, H, 9);
        if (BAR_Y >= y0 && BAR_Y < y0 + SK_BAND) s.drawFastHLine(0, BAR_Y - y0, W, col::LINE);
        for (int i = 0; i < BT_COUNT; i++) {
            bool on = u.pressed == i || (i == BT_UP && u.panel == PN_UP) || (i == BT_LAYERS && u.panel == PN_LAYERS) || (i == BT_TIME && u.panel == PN_TIME);
            const lgfx::IFont *f = i >= BT_ZOUT ? &F::DejaVu18 : &F::DejaVu12;
            int w = text_width(s, BT_NAME[i], f);
            T((BT_X[i] + BT_X[i + 1] - w) / 2, BAR_Y + (i >= BT_ZOUT ? 6 : 9), BT_NAME[i], f, on ? col::TEXT : col::DIM);
        }
    }
    // a panel over the sky
    if (u.panel != PN_NONE && rows(0, BAR_Y)) {
        darken(band, y0, 0, 0, W, BAR_Y, 7);
        if (u.panel == PN_UP) {
            if (rows(0, UP_TOP)) {
                snprintf(b, sizeof b, "Above you now: %d", u.nup);
                T(12, 8, b, &F::DejaVu12, col::TEXT);
                if (u.have_status) {
                    snprintf(b, sizeof b, "%.2f%c %.2f%c", fabsf(u.st.lat), u.st.lat < 0 ? 'S' : 'N', fabsf(u.st.lon), u.st.lon < 0 ? 'W' : 'E');
                    s.setTextDatum(lgfx::top_right);
                    s.setFont(&F::DejaVu9);
                    s.setTextColor(col::FAINT);
                    s.drawString(b, W - 12, 10 - y0);
                }
            }
            for (int i = 0; i < u.nup; i++) {
                int y = UP_TOP + i * UP_ROW - u.up_scroll;
                if (y + UP_ROW <= UP_TOP || y >= BAR_Y || !rows(y, y + UP_ROW)) continue;
                const UpItem &it = u.up[i];
                bool pr = u.row_pressed == i;
                if (y >= UP_TOP - 2) {
                    T(12, y + 6, it.name, &F::DejaVu12, pr ? col::TEXT : (it.kind == SK_PLANET ? col::TEXT : col::DIM));
                    T(186, y + 8, it.what, &F::DejaVu9, col::FAINT);
                    int w = text_width(s, it.where, &F::DejaVu12) + 4;
                    T(W - 12 - w, y + 6, it.where, &F::DejaVu12, pr ? col::TEXT : col::DIM);
                }
            }
            if (!u.nup && rows(60, 90)) T(12, 64, "nothing bright above the horizon", &F::DejaVu12, col::FAINT);
        } else {
            bool layers = u.panel == PN_LAYERS;
            if (rows(0, PANEL_Y)) {
                if (layers) T(12, 8, "Layers", &F::DejaVu12, col::TEXT);
                else {
                    T(12, 8, "Time", &F::DejaVu12, col::TEXT);
                    if (u.have_status) {
                        if (u.st.paused) snprintf(b, sizeof b, "%s  %s  paused", u.st.time, u.st.date);
                        else if (u.st.rate == 1) snprintf(b, sizeof b, "%s  %s  now", u.st.time, u.st.date);
                        else snprintf(b, sizeof b, "%s  %s  %gx", u.st.time, u.st.date, u.st.rate);
                        T(62, 10, b, &F::DejaVu9, col::DIM);
                    }
                }
            }
            int n = layers ? NLAYERS : NTIMES;
            for (int i = 0; i < n; i++) {
                int x = (i % 2) * (W / 2), y = PANEL_Y + (i / 2) * GRID_ROW;
                if (!rows(y, y + GRID_ROW)) continue;
                bool pr = u.row_pressed == i;
                if (layers) {
                    bool on = u.flags & (1u << LAYERS[i].bit);
                    T(x + 16, y + 9, LAYERS[i].name, &F::DejaVu12, pr ? col::TEXT : on ? col::TEXT : col::FAINT);
                    T(x + W / 2 - 34, y + 11, on ? "on" : "off", &F::DejaVu9, on ? col::DIM : col::FAINT);
                } else {
                    const char *nm = TIMES[i].what == SKT_PAUSE && u.have_status && u.st.paused ? "Run" : TIMES[i].name;
                    T(x + 16, y + 9, nm, &F::DejaVu12, pr ? col::TEXT : col::DIM);
                }
            }
        }
        return;
    }
    // what's picked, along the top (tap it to go there and follow it)
    if (u.card) {
        if (rows(0, CARD_H)) {
            darken(band, y0, 0, 0, W, CARD_H, 10);
            T(12, 6, u.info.title, &F::DejaVu18, col::TEXT);
            T(12, 28, u.info.sub, &F::DejaVu9, col::DIM);
            T(12, 41, u.info.line[0], &F::DejaVu9, col::DIM);
            s.setTextDatum(lgfx::top_right);
            s.setFont(&F::DejaVu9);
            s.setTextColor(col::FAINT);
            s.drawString("tap: go there", W - 10, 10 - y0);
        }
        return;
    }
    // the time and place, in the corner
    if (u.have_status && rows(0, 44)) {
        T(10, 6, u.st.time, &F::DejaVu18, col::TEXT, true);
        int x = text_width(s, u.st.time, &F::DejaVu18) + 18;
        T(x, 12, u.st.date, &F::DejaVu9, col::DIM, true);
        if (u.st.gps == SKG_FIX && u.st.gps_place) snprintf(b, sizeof b, "GPS  %.2f%c %.2f%c  %d sats", fabsf(u.st.lat), u.st.lat < 0 ? 'S' : 'N', fabsf(u.st.lon), u.st.lon < 0 ? 'W' : 'E', u.st.sats);
        else if (u.st.gps == SKG_NOFIX && u.st.gps_place) snprintf(b, sizeof b, "%s   GPS: no fix yet", u.st.place);
        else if (u.st.gps != SKG_NONE && !u.st.gps_place) snprintf(b, sizeof b, "%s     tap here to use the GPS", u.st.place);
        else snprintf(b, sizeof b, "%s", u.st.place);
        T(10, 29, b, &F::DejaVu9, col::DIM, true);
        const char *r = nullptr;
        char rb[24];
        if (!u.st.clock_ok) r = "clock not set";
        else if (u.st.paused) r = "paused";
        else if (u.st.rate != 1) { snprintf(rb, sizeof rb, "%gx", u.st.rate); r = rb; }
        if (r) {
            s.setTextDatum(lgfx::top_right);
            s.setFont(&F::DejaVu12);
            s.setTextColor(0x0000);
            s.drawString(r, W - 9, 9 - y0);
            s.setTextColor(col::TEXT);
            s.drawString(r, W - 10, 8 - y0);
        }
    }
}

static void output_task(void *)
{
    int cur = 0;
    for (;;) {
        xSemaphoreTake(s_go, portMAX_DELAY);
        const Frame &fr = *FR[s_out];
        uint32_t t0 = micros();
        tft.startWrite();
        for (int y = 0; y < H; y += SK_BAND) {
            sky_band(fr.sky, bands[cur], y, y + SK_BAND, true);
            overlay(fr.ui, bands[cur], *bspr[cur], y);
            tft.waitDMA();
            tft.pushImageDMA(0, y, W, SK_BAND, (const lgfx::swap565_t *)bands[cur]);
            cur ^= 1;
        }
        tft.waitDMA();
        tft.endWrite();
        s_out_us = micros() - t0;
        xSemaphoreGive(s_done);
    }
}

// ---------------------------------------------------------------- the finger
static int s_shown = -1;   // the frame on the screen (what a tap picks from)

static void tap_bar(int b)
{
    switch (b) {
        case BT_UP: s_panel = s_panel == PN_UP ? PN_NONE : PN_UP; if (s_panel == PN_UP) { make_up_list(); s_up_scroll = 0; } break;
        case BT_LAYERS: s_panel = s_panel == PN_LAYERS ? PN_NONE : PN_LAYERS; break;
        case BT_TIME: s_panel = s_panel == PN_TIME ? PN_NONE : PN_TIME; break;
        case BT_ZOUT: fly_to(L_az, L_alt, L_fov * 1.6f); break;
        case BT_ZIN: fly_to(L_az, L_alt, L_fov / 1.6f); break;
    }
    s_ui_dirty = true;
}
static int panel_row(int x, int y)
{
    if (s_panel == PN_UP) {
        if (y < UP_TOP || y >= BAR_Y) return -1;
        int i = (y - UP_TOP + s_up_scroll) / UP_ROW;
        return i < s_nup ? i : -1;
    }
    if (y < PANEL_Y || y >= BAR_Y) return -1;
    int i = ((y - PANEL_Y) / GRID_ROW) * 2 + (x >= W / 2);
    return i < (s_panel == PN_LAYERS ? NLAYERS : NTIMES) ? i : -1;
}
static void tap_panel(int i)
{
    if (i < 0) return;
    if (s_panel == PN_UP) {
        send_cmd(SKC_GOTO, s_up[i].kind, s_up[i].id);
        s_panel = PN_NONE;
        s_local = false;   // the Cardputer centres it: take its view
    } else if (s_panel == PN_LAYERS) {
        send_cmd(SKC_FLAG, LAYERS[i].bit);
        s_view.flags ^= (uint16_t)(1u << LAYERS[i].bit);   // at once (the next view says so too)
    } else send_cmd(SKC_TIME, TIMES[i].what);
    s_ui_dirty = true;
}

static void poll_touch(float dt)
{
    enum { ON_SKY, ON_BAR, ON_PANEL, ON_CARD, ON_CORNER };
    static int prev, most, target, sx, sy, lx, ly, tap_x, tap_y, scroll0;
    static bool moved, two_moved, grabbing;
    static uint32_t t0, last_tap, last_move;
    static V3 grab;
    static float d0, fov0, maz, malt;
    cyds3::Touch t = cyds3::read_touch(tft);
    int n = t.n;
    s_finger = n > 0;
    uint32_t now = millis();
    if (n > 0 && prev == 0) {   // down: on the bar, a panel, the card, or the sky
        sx = lx = t.x[0], sy = ly = t.y[0], t0 = now, most = 1;
        moved = two_moved = grabbing = false;
        target = ON_SKY;
        if (sy >= BAR_Y) {
            target = ON_BAR;
            for (int i = 0; i < BT_COUNT; i++) if (sx >= BT_X[i] && sx < BT_X[i + 1]) s_pressed = i;
        } else if (s_panel != PN_NONE) {
            target = ON_PANEL;
            s_row_pressed = panel_row(sx, sy);
            scroll0 = s_up_scroll;
        } else if (card_shown() && sy < CARD_H) target = ON_CARD;
        else if (s_have_status && s_status.gps != SKG_NONE && !s_status.gps_place && sy < 44 && sx < 240) target = ON_CORNER;   // a city picked by hand: back to the GPS
        else { s_vaz = s_valt = 0; s_fly = false; }
        s_ui_dirty = true;
    }
    if (n > most) most = n;
    if (n == 2 && target == ON_SKY) {   // a pinch: zoom round the point between the fingers, and move with it
        float mx = (t.x[0] + t.x[1]) * 0.5f, my = (t.y[0] + t.y[1]) * 0.5f;
        float d = hypotf((float)(t.x[0] - t.x[1]), (float)(t.y[0] - t.y[1]));
        if (d < 8) d = 8;
        if (prev < 2) { d0 = d, fov0 = L_fov, grab = unproject(cam_of(L_az, L_alt, L_fov), mx, my), maz = mx, malt = my; }
        if (fabsf(d - d0) > 10 || fabsf(mx - maz) > 10 || fabsf(my - malt) > 10) two_moved = true;
        L_fov = clampf(fov0 * d0 / d, 1, 220);
        grab_to(grab, mx, my);
        s_vaz = s_valt = 0;
        moved = true;
        moved_here(true);
    }
    if (n == 1 && prev == 2 && target == ON_SKY) {   // one finger left: it carries on moving the sky
        lx = t.x[0], ly = t.y[0];
        grab = unproject(cam_of(L_az, L_alt, L_fov), lx, ly);
        grabbing = true;
    } else if (n == 1 && prev >= 1) {
        int x = t.x[0], y = t.y[0];
        if (abs(x - sx) > 7 || abs(y - sy) > 7) moved = true;
        if (target == ON_CORNER && moved) target = ON_SKY;   // a drag from there moves the sky after all
        if (target == ON_SKY && moved) {
            if (!grabbing) { grab = unproject(cam_of(L_az, L_alt, L_fov), lx, ly); grabbing = true; last_move = now; }
            if (x != lx || y != ly) {   // (the panel reports less often than this runs)
                float az0 = L_az, al0 = L_alt;
                grab_to(grab, x, y);
                float span = (now - last_move) / 1000.0f;
                if (span > 0.004f && span < 0.2f) {   // how fast it turns, for the glide
                    s_vaz = s_vaz * 0.4f + 0.6f * wrap180(L_az - az0) / span;
                    s_valt = s_valt * 0.4f + 0.6f * (L_alt - al0) / span;
                }
                last_move = now;
                moved_here(true);
            }
        } else if (target == ON_PANEL && moved && s_panel == PN_UP) {   // the list follows the finger
            s_up_scroll = (int)clampf((float)(scroll0 - (y - sy)), 0, (float)up_max_scroll());
            s_row_pressed = -1;
            s_ui_dirty = true;
        } else if (moved && (target == ON_BAR || target == ON_PANEL)) {
            if (s_pressed >= 0 || s_row_pressed >= 0) s_ui_dirty = true;
            s_pressed = s_row_pressed = -1;   // slid off: it won't fire
        }
        lx = x, ly = y;
    }
    if (n == 0 && prev > 0) {   // let go
        if (target == ON_SKY) {
            if (most == 2) {
                if (!two_moved && now - t0 < 350) fly_to(L_az, L_alt, L_fov * 2);   // a two-finger tap: out
                s_vaz = s_valt = 0;
            } else if (moved) {
                // a glide only after a quick flick: not when it had stopped, nor after a slow drag
                float sp = hypotf(s_vaz, s_valt), lim = L_fov * 1.5f;
                if (now - last_move > 70 || sp < L_fov * 0.5f) s_vaz = s_valt = 0;
                else if (sp > lim) s_vaz *= lim / sp, s_valt *= lim / sp;
            } else if (now - t0 < 350) {
                V3 h = unproject(cam_of(L_az, L_alt, L_fov), sx, sy);
                if (now - last_tap < 320 && abs(sx - tap_x) < 30 && abs(sy - tap_y) < 30) {   // a double tap: zoom in there
                    float az, alt;
                    hor_azalt(h, &az, &alt);
                    fly_to(az, alt, L_fov / 2.2f);
                    last_tap = 0;
                } else {
                    last_tap = now, tap_x = sx, tap_y = sy;
                    uint16_t id = 0;
                    int kind = s_shown >= 0 ? sky_pick(FR[s_shown]->sky, sx, sy, &id) : SK_NONE;
                    uint8_t m[3] = {(uint8_t)kind, (uint8_t)id, (uint8_t)(id >> 8)};
                    send(SK_PICK, m, 3);
                }
            }
        } else if (target == ON_BAR) {
            if (s_pressed >= 0) tap_bar(s_pressed);
        } else if (target == ON_PANEL) {
            if (!moved) tap_panel(panel_row(sx, sy));
        } else if (target == ON_CORNER) {
            if (!moved) { send_cmd(SKC_GPS_PLACE); s_status.gps_place = 1; }
        } else if (target == ON_CARD) {
            if (!moved) { send_cmd(SKC_GOTO, s_info.kind, s_info.id); s_local = false; }
        }
        s_pressed = s_row_pressed = -1;
        s_ui_dirty = true;
    }
    prev = n;
}

// ---------------------------------------------------------------- before the Cardputer speaks
static void waiting_view(sk_view_t &v, uint32_t now)
{
    memset(&v, 0, sizeof v);
    float a = now * 0.00004f, la = 40 * 0.0174533f;   // the sky turning about the pole at 40 deg north
    float c = cosf(a), s = sinf(a), cl = cosf(la), sl = sinf(la);
    float m[9] = {-sl * c, -sl * s, cl, s, -c, 0, cl * c, cl * s, sl};
    memcpy(v.m, m, sizeof m);
    v.az = 180, v.alt = 35, v.fov = 140;
    v.flags = VF_LINES | VF_MILKY | VF_CONNAMES | VF_GROUND;
}

void setup()
{
    setCpuFrequencyMhz(240);
    s3link.begin(Serial, SK_BAUD_S3, 8192);
    cyds3::begin(tft, 190);
    for (int i = 0; i < 2; i++) {
        bands[i] = (uint16_t *)heap_caps_malloc(W * SK_BAND * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        FR[i] = (Frame *)heap_caps_malloc(sizeof(Frame), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!FR[i]) FR[i] = (Frame *)heap_caps_malloc(sizeof(Frame), MALLOC_CAP_SPIRAM);
        bspr[i] = new LGFX_Sprite();
        if (bands[i]) bspr[i]->setBuffer(bands[i], W, SK_BAND, 16);
    }
    sky_init();
    if (!FR[0] || !FR[1] || !bands[0] || !bands[1]) {
        tft.fillScreen(0xF800);   // red: out of memory
        for (;;) delay(1000);
    }
    s_go = xSemaphoreCreateBinary();
    s_done = xSemaphoreCreateBinary();
    xTaskCreatePinnedToCore(output_task, "out", 6144, nullptr, 6, nullptr, 0);
    send(SK_REQ, nullptr, 0);
}

void loop()
{
    static uint32_t last_us = micros(), last_req, last_look, fps_at, frames, prep_us;
    static int k = 0;
    static bool busy, ready;
    static float sent_az = -1, sent_alt, sent_fov;
    uint32_t us = micros();
    float dt = (us - last_us) / 1e6f;
    last_us = us;
    if (dt > 0.1f) dt = 0.1f;
    poll_link();
    uint32_t now = millis();
    bool waiting = !s_have_view || now - s_view_at > 1500;
    if (waiting) {
        s3link.try_other(Serial, SK_BAUD_S3);   // nothing heard: maybe the wires are the other way round
        if (now - last_req > 700) { last_req = now; send(SK_REQ, nullptr, 0); }
    }
    poll_touch(dt);
    motion(dt);
    // the view: this side's while the finger has it (and a moment after), else the Cardputer's
    if (s_local && now - s_local_at > 700 && !s_fly) s_local = false;
    if (!s_local && s_have_view) {
        if (L_az != s_view.az || L_alt != s_view.alt || L_fov != s_view.fov) s_fresh = true;
        L_az = s_view.az, L_alt = s_view.alt, L_fov = s_view.fov;
    }
    if (s_local && now - last_look >= 30 && (L_az != sent_az || L_alt != sent_alt || L_fov != sent_fov)) {
        sk_look_t l = {L_az, L_alt, L_fov, (uint8_t)s_untrack, {0, 0, 0}};
        send(SK_LOOK, &l, sizeof l);
        s_untrack = false;
        last_look = now;
        sent_az = L_az, sent_alt = L_alt, sent_fov = L_fov;
    }
    static float drawn_az = -1, drawn_alt, drawn_fov;
    bool view_moved = L_az != drawn_az || L_alt != drawn_alt || L_fov != drawn_fov;
    if (s_panel == PN_UP && now - s_up_at > 2000) { make_up_list(); s_ui_dirty = true; }
    // the frames: one prepared while the last is drawn
    if (busy && xSemaphoreTake(s_done, 0) == pdTRUE) busy = false;
    if (!ready && (s_fresh || view_moved || s_ui_dirty || waiting)) {
        uint32_t t0 = micros();
        Frame &f = *FR[k];
        sk_view_t v;
        if (waiting) waiting_view(v, now);
        else { v = s_view; v.az = L_az, v.alt = L_alt, v.fov = L_fov; }
        sky_prepare(f.sky, v, now / 1000.0f);
        Ui &u = f.ui;
        u.st = s_status;
        u.have_status = s_have_status && !waiting;
        u.info = s_info;
        u.card = card_shown() && !waiting;
        u.panel = waiting ? PN_NONE : s_panel;
        u.pressed = s_pressed, u.row_pressed = s_row_pressed, u.up_scroll = s_up_scroll;
        u.flags = s_view.flags;
        u.nup = s_nup;
        if (s_panel == PN_UP) memcpy(u.up, s_up, sizeof(UpItem) * s_nup);
        if (waiting) { u.have_status = false; u.card = false; }
        prep_us = micros() - t0;
        drawn_az = L_az, drawn_alt = L_alt, drawn_fov = L_fov;
        s_fresh = s_ui_dirty = false;
        ready = true;
    }
    if (ready && !busy) {
        s_out = k;
        s_shown = k;
        xSemaphoreGive(s_go);
        busy = true;
        ready = false;
        k ^= 1;
        frames++;
    }
    if (now - fps_at >= 2000) {
        uint8_t m[3] = {(uint8_t)(frames * 1000 / (now - fps_at)), (uint8_t)(prep_us / 1000), (uint8_t)(s_out_us / 1000)};
        send(SK_FPS, m, 3);
        fps_at = now, frames = 0;
    }
    delay(1);
}
