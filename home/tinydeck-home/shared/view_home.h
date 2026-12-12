// The home screens: the Cardputer's carousel, and the CYD's showcase of the same selection.
// The time and the weather sit at the top of both.
#pragma once
#include "ui_common.h"
#include "icons.h"
#include "view_weather.h"

// ---------------------------------------------------------------- the Cardputer (240 x 135)
inline void cp_status_bar(Gfx &g, const Status &st, const char *title, uint16_t accent)
{
    char hm[8];
    fmt_clock(st, hm, sizeof hm, nullptr, 0);
    g.text(6, 7, hm, th::f_small(), th::TEXT, lgfx::middle_left);
    if (title) g.text(120, 7, title, th::f_small(), th::DIM, lgfx::middle_center);
    int x = 240 - 6;
    char b[8];
    if (st.battery >= 0) {
        snprintf(b, sizeof b, "%d%%", st.battery);
        int w = g.textw(b, th::f_small());
        g.text(x, 7, b, th::f_small(), th::DIM, lgfx::middle_right);
        x -= w + 24;
    } else x -= 22;
    battery_glyph(g, x, 2, st.battery, st.charging);
    x -= 10;
    wifi_glyph(g, x, 12, st.wifi == 2 ? rssi_bars(st.rssi) : 0, st.wifi == 2 ? th::TEXT : th::FAINT, th::LINE);
    x -= 13;
    g.scircle(x, 7, 2, st.link_ok ? accent : th::LINE);   // the CYD answers
}

// the weather, small, for a status bar: its picture and the temperature, centred on cx
inline void cp_weather_chip(Gfx &g, const Status &st, int cx, int cy, uint16_t bg)
{
    const Weather &w = st.wx;
    if (w.state != WX_OK) return;
    char b[8];
    wx::fmt_temp(b, sizeof b, w.t10, w.fahrenheit);
    int tw = g.textw(b, th::f_small()) + 4;
    int x = cx - (14 + tw) / 2;
    wx::wx_icon(g, w.code, w.is_day, x + 6, cy, 13, bg);
    wx::temp_text(g, x + 15, cy, w.t10, w.fahrenheit, th::f_small(), th::TEXT, false);
}

// pos: the animated carousel position (an app index, fractional while moving)
inline void cp_draw_home(Gfx &g, const Status &st, float pos, int sel)
{
    uint16_t acc = th::ACCENTS[st.accent % 6];
    const HomeApp &a = home_app(sel);
    // a wash of the chosen app's colour from the top, fading to black
    g.vgrad(0, 0, 240, 135, th::mix(th::BG, a.accent, 0.20f), th::BG);
    cp_status_bar(g, st, nullptr, acc);
    cp_weather_chip(g, st, 120, 7, th::mix(th::BG, a.accent, 0.2f));
    // the category, with a hairline either side
    const char *cat = CATEGORY_NAMES[a.cat];
    int cw = g.textw(cat, th::f_small());
    uint16_t cat_c = th::mix(th::TEXT, a.accent, 0.6f);
    g.text(120, 23, cat, th::f_small(), cat_c, lgfx::middle_center);
    g.hline(120 - cw / 2 - 30, 23, 22, th::mix(th::LINE, a.accent, 0.4f));
    g.hline(120 + cw / 2 + 8, 23, 22, th::mix(th::LINE, a.accent, 0.4f));
    // the tiles, far ones first so the near ones overlap them
    const int CY = 62;
    for (int ring = 3; ring >= 0; ring--)
        for (int i = 0; i < home_list().n; i++) {
            float d = i - pos;
            float ad = fabsf(d);
            if ((int)(ad + 0.5f) != ring || ad > 3.2f) continue;
            float k = ad > 2 ? 2 + (ad - 2) : ad;
            float off = k <= 1 ? k * 64 : k <= 2 ? 64 + (k - 1) * 44 : 108 + (k - 2) * 34;
            float size = ad <= 1 ? 56 - ad * 18 : ad <= 2 ? 38 - (ad - 1) * 10 : 28 - (ad - 2) * 6;
            float bright = ad <= 1 ? 1 - ad * 0.35f : ad <= 2 ? 0.65f - (ad - 1) * 0.25f : 0.4f - (ad - 2) * 0.3f;
            int x = (int)(120 + (d < 0 ? -off : off));
            if (ad < 0.5f) g.sround(x - (int)size / 2 + 2, CY - (int)size / 2 + 4, (int)size - 4, (int)size, (int)size / 4, 0);
            draw_tile(g, i, x, CY, (int)size, home_app(i).accent, bright);
        }
    // the name and what it is
    g.text(120, 104, a.name, th::f_title(), th::TEXT, lgfx::middle_center);
    g.text(120, 121, a.tagline, th::f_small(), th::mix(th::DIM, a.accent, 0.35f), lgfx::middle_center);
    // where in the list: a row of dots
    int n = home_list().n, w = n * 6;
    for (int i = 0; i < n; i++) g.scircle(120 - w / 2 + i * 6 + 3, 131, i == sel ? 2 : 1, i == sel ? a.accent : th::LINE);
}

// ---------------------------------------------------------------- the CYD (320 x 240)
struct CydHomeAnim {
    float pos = 0;     // follows the selection
    float t = 0;       // seconds, for the slow background motion
};

// a black backdrop with a faint wash of one colour from the top (no rings, no glow)
inline void cyd_background(Gfx &g, uint16_t accent, float t, int gx, int gy)
{
    (void)t, (void)gx, (void)gy;
    g.vgrad(0, 0, 320, 180, th::mix(th::BG, th::gray(accent, 0.3f), 0.11f), th::BG);
    g.fill(0, 180, 320, 60, th::BG);
}

// idle time on the CYD's home: have the big tile's masks ready for the apps either side of the choice,
// and the dock's resting and chosen sizes for all of them, so the next move never waits on one
inline void cyd_home_prewarm(int sel)
{
    static int done_sel = -1, done_gen = -1;
    static bool dock_done = false;
    if (home_list().gen != done_gen) done_gen = home_list().gen, done_sel = -1, dock_done = false;   // a new list
    if (sel == done_sel) return;
    for (int d : {1, -1}) {
        int i = sel + d;
        if (i >= 0 && i < home_list().n) prewarm_tile(home_app(i).icon, 92);
    }
    if (!dock_done) {
        for (int i = 0; i < home_list().n; i++) { prewarm_tile(home_app(i).icon, 18); prewarm_tile(home_app(i).icon, 22); }
        dock_done = true;
    }
    done_sel = sel;
}

// all of home's masks, one per call (false once there are none left): the big tile for every app, and the
// dock's every size (it grows from 18 to 22 as the choice moves). For a chip that makes masks slowly (the
// CYD-C5) and has the memory to keep them all.
inline bool cyd_home_prewarm_step()
{
    static int k = 0, gen = -1;
    if (home_list().gen != gen) gen = home_list().gen, k = 0;   // a new list: its icons too
    const int per = 6;   // the big tile, then dock sizes 18..22
    if (k >= home_list().n * per) return false;
    int i = k / per, j = k % per;
    prewarm_tile(home_app(i).icon, j == 0 ? 92 : 17 + j);
    k++;
    return true;
}

// the CYD dock's geometry (the touch code uses the same numbers)
constexpr int DOCK_Y = 219;   // icon centre line
// Icons 25 px apart. When they don't all fit (more than 11), the dock scrolls: the chosen one stays in the
// middle and the rest slide past, fading at the ends.
constexpr int DOCK_STEP = 25, DOCK_HALF = 148;
inline int dock_step() { return DOCK_STEP; }
inline bool dock_scrolls() { return home_list().n * DOCK_STEP > 2 * DOCK_HALF; }
inline int dock_x0() { return 160 - (home_list().n * DOCK_STEP) / 2 + DOCK_STEP / 2; }
// where a scrolling dock is centred: on the choice, but stopping at the ends so the shelf stays full
inline float dock_centre(float pos)
{
    int fit = (2 * DOCK_HALF - 20) / DOCK_STEP + 1;   // icons the shelf shows
    float lo = (fit - 1) / 2.0f, hi = home_list().n - 1 - (fit - 1) / 2.0f;
    return pos < lo ? lo : pos > hi ? hi : pos;
}
inline float dock_x_of(int i, float pos) { return dock_scrolls() ? 160 + (i - dock_centre(pos)) * DOCK_STEP : (float)(dock_x0() + i * DOCK_STEP); }
inline int dock_index_at(int x, float pos)
{
    float f = dock_scrolls() ? (x - 160) / (float)DOCK_STEP + dock_centre(pos) : (x - dock_x0() + DOCK_STEP / 2) / (float)DOCK_STEP;
    int i = dock_scrolls() ? (int)lroundf(f) : (int)floorf(f);
    return i >= 0 && i < home_list().n ? i : -1;
}

// The back key on More Apps (the touch code uses the same box)
constexpr int MORE_BACK_W = 120, MORE_BACK_H = 80;
inline void cyd_draw_home(Gfx &g, const Status &st, int sel, const CydHomeAnim &an, bool more = false)
{
    const HomeApp &a = home_app(sel);
    cyd_background(g, a.accent, an.t, 92, 128);
    char hm[8], date[24], b[48];
    if (more) {   // ---- More Apps: back to the home screen, and the title, top left
        int cx = 26, cy = 24;
        g.wline(cx + 4, cy - 7, cx - 3, cy, 2.4f, th::TEXT);
        g.wline(cx - 3, cy, cx + 4, cy + 7, 2.4f, th::TEXT);
        g.text(cx + 12, cy, "Home", th::f_body(), th::DIM, lgfx::middle_left);
        g.text(16, 42, "More Apps", th::f_title(), th::TEXT);
    } else {
    // ---- the clock and the date, top left
    fmt_clock(st, hm, sizeof hm, nullptr, 0);
    fmt_date_short(st, date, sizeof date);
    g.text(16, 8, hm, th::f_huge(), th::TEXT);
    g.text(18, 52, date, th::f_body(), th::mix(th::DIM, a.accent, 0.3f));
    }
    // ---- the weather, top right
    const Weather &w = st.wx;
    uint16_t wbg = th::mix(th::BG, a.accent, 0.10f);
    if (w.state == WX_OK) {
        int tw = 0;
        { char t[8]; wx::fmt_temp(t, sizeof t, w.t10, w.fahrenheit); tw = g.textw(t, th::f_head()) + 8; }
        wx::wx_icon(g, w.code, w.is_day, 306 - tw - 22, 24, 30, wbg);
        wx::temp_text(g, 306, 24, w.t10, w.fahrenheit, th::f_head(), th::TEXT, true);
        g.text(306, 45, w.city, th::f_small(), th::TEXT, lgfx::middle_right);
        char hi[8], lo[8];
        wx::fmt_temp(hi, sizeof hi, w.hi10, w.fahrenheit);
        wx::fmt_temp(lo, sizeof lo, w.lo10, w.fahrenheit);
        snprintf(b, sizeof b, "%s  %s/%s", wx::wx_words(w.code), hi, lo);
        g.text(306, 57, b, th::f_small(), th::DIM, lgfx::middle_right);
    } else {
        g.text(306, 22, w.state == WX_UNSET ? "No weather yet" : w.state == WX_LOADING ? "Getting the" : "No weather", th::f_small(), th::DIM, lgfx::middle_right);
        g.text(306, 34, w.state == WX_UNSET ? "Settings > Weather" : w.state == WX_LOADING ? "weather..." : "right now", th::f_small(), th::FAINT, lgfx::middle_right);
    }
    // Wi-Fi and the battery, small, under it
    int sx = 306;
    if (st.battery >= 0) {
        snprintf(b, sizeof b, "%d%%", st.battery);
        g.text(sx, 72, b, th::f_small(), th::DIM, lgfx::middle_right);
        sx -= g.textw(b, th::f_small()) + 26;
        battery_glyph(g, sx, 67, st.battery, st.charging);
        sx -= 10;
    }
    wifi_glyph(g, sx, 76, st.wifi == 2 ? rssi_bars(st.rssi) : 0, st.wifi == 2 ? th::TEXT : th::FAINT, th::LINE);
    // ---- the selected app: its tile, sliding in from the side it came from
    float d = sel - an.pos;
    int slide = (int)(-d * 40);
    float vis = 1 - fminf(1, fabsf(d) * 0.9f);
    g.sround(92 + slide - 44, 128 - 40, 88, 92, 22, 0);   // its shadow
    draw_tile(g, sel, 92 + slide, 128, 92, a.accent, 0.35f + 0.65f * vis);
    // ---- its name and what it is, centred on the tile
    int x = 152;
    g.text(x, 106, CATEGORY_NAMES[a.cat], th::f_small(), th::mix(th::DIM, a.accent, 0.5f));
    g.text(x, 119, a.name, th::f_big(), th::TEXT);
    const IFont *tf = g.textw(a.tagline, th::f_body()) <= 160 ? th::f_body() : th::f_small();
    g.text(x, 149, a.tagline, tf, th::DIM);
    // ---- the dock: a quiet grey shelf; the icons rest in grey and take their colour when chosen
    const int STEP = DOCK_STEP;
    bool scroll = dock_scrolls();
    int px = scroll ? 160 - DOCK_HALF - 4 : dock_x0() - STEP / 2 - 7, pw = scroll ? 2 * DOCK_HALF + 8 : home_list().n * STEP + 14;
    g.sround(px, DOCK_Y - 17, pw, 35, 13, th::c565(50, 50, 54));          // hairline edge
    g.sround(px + 1, DOCK_Y - 16, pw - 2, 33, 12, th::c565(24, 24, 27));  // the shelf
    for (int i = 0; i < home_list().n; i++) {
        float cxf = dock_x_of(i, an.pos), off = fabsf(cxf - 160);
        if (scroll && off > DOCK_HALF - 10) continue;   // beyond the shelf
        float h = fmaxf(0, 1 - fabsf(i - an.pos));   // 1 on the chosen icon, fading as the choice moves
        h = th::ease_out(h);
        // fading toward an end with more beyond it (never the chosen one)
        float edge = 1;
        if (scroll && h < 0.5f) {
            int fit = (2 * DOCK_HALF - 20) / DOCK_STEP + 1;
            float c = dock_centre(an.pos), first = c - (fit - 1) / 2.0f, last = c + (fit - 1) / 2.0f;
            bool more = cxf < 160 ? first > 0.01f : last < home_list().n - 1.01f;
            if (more) edge = fminf(1, (DOCK_HALF - 10 - off) / 30.0f);
        }
        int sz = 18 + (int)(4 * h + 0.5f);
        draw_tile(g, i, (int)lroundf(cxf), DOCK_Y - (int)(2 * h + 0.5f), sz, home_app(i).accent, (0.70f + 0.30f * h) * (0.25f + 0.75f * edge),
                  0.06f + 0.94f * h);
    }
    // a small dot under the chosen one
    g.scircle((int)lroundf(dock_x_of(sel, an.pos)), DOCK_Y + 13, 1, th::TEXT);
}
