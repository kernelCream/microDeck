// TinyDeck Maps: the Cardputer's screens (portable: the PC preview draws them too).
//   Map      the city, a grey overview with the CYD's view in blue, the street under the map's centre;
//            with a GPS: you on the overview, and how sure, how fast, which way (while the map follows you)
//   Search   the field and the places found (the CYD flies to each one picked)
//   Cities   the maps on the card
// Black and greys; blue only marks the view and the caret (TinyDeck's look).
#pragma once
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "gfx.h"
#include "theme.h"
#include "maptext.h"
#include "maprender.h"
#include "mapsearch.h"
#include "maplink.h"
#include "maptrails.h"
#include "mapui.h"

namespace cpui {

static const int CP_W = 240, CP_H = 135;
static const int MY = 18, MH = 80;   // the overview
static const uint16_t ACC = th::INFO;
static const uint16_t SOFT = th::c565(190, 190, 196);
static const uint16_t TRAIL_GREEN = th::c565(70, 165, 90);

enum Mode { CITIES, MAP, SEARCH, NOSD, TRAILS, TRAIL };
struct CityRow { const char *name, *region; uint32_t bytes; };

struct State {
    int mode = MAP;
    const char *city = "";
    uint32_t clock = 0;            // local time, seconds (0: not set)
    int battery = -1;
    bool charging = false;
    bool imperial = true;
    // map
    const uint8_t *mfb = nullptr;  // the overview, CP_W x MH palette indexes
    const uint16_t *mpal = nullptr;
    double mini_cx = 0, mini_cy = 0;
    float mini_z = 10;
    bool have_view = false;
    double vx = 0, vy = 0;
    float vz = 13;
    uint8_t vflags = 0;
    const char *street = "", *hood = "";
    bool pin = false;
    double px = 0, py = 0;
    bool hints = false;
    // you (the GPS)
    int gps = 0;                   // MGS_*
    int sats = 0;
    bool me = false;               // a fix has come (mx, my: the last)
    double mx = 0, my = 0;
    float acc_m = 0, speed_kmh = 0, course = 0;
    bool moving = false, follow = false;
    // search
    const char *query = "";
    bool caret = false, searching = false;
    const msearch::Result *res = nullptr;
    int nres = 0, rsel = 0, rtop = 0;
    // cities
    const CityRow *cities = nullptr;
    int ncities = 0, csel = 0;
    // trails near here (or camps)
    const char (*tname)[44] = nullptr;
    const char (*tdetail)[40] = nullptr;
    int ntrails = 0, tsel = 0, tfirst = 0;   // tname / tdetail: the page from tfirst (mapui::T_PAGE)
    bool camps = false, from_you = false, no_trails = false;
    // a trail's card
    const mtrails::Info *trail = nullptr;
    float trail_away = -1;
    // a hike (state HK_OFF: none)
    const MlHike *hike = nullptr;
    bool end_armed = false;        // ] once: again to end it
};

// text: x, baseline y; align 0 left, 1 right, 2 centre. Returns the width.
inline int txt(Gfx &g, int x, int y, const char *s, int font, uint16_t c, int align = 0, int track = 0, bool upper = false)
{
    int n = (int)strlen(s);
    int w = mtext::width(font, s, n, track);
    if (align == 1) x -= w;
    if (align == 2) x -= w / 2;
    mtext::draw16((uint16_t *)g.s->getBuffer(), g.s->width(), g.oy, g.s->height(), x, y, s, font, c, n, track, upper);
    return w;
}
inline void fitted(Gfx &g, int x, int y, const char *s, int font, uint16_t c, int maxw, int align = 0)
{
    char b[96];
    mtext::fit(b, sizeof b, s, font, maxw);
    txt(g, x, y, b, font, c, align);
}

inline void battery(Gfx &g, int x, int y, int pct, bool charging)
{
    uint16_t edge = th::FAINT, c = charging ? th::GOOD : pct <= 15 ? th::BAD : th::DIM;
    g.sround(x, y, 16, 9, 3, edge);
    g.sround(x + 1, y + 1, 14, 7, 2, th::BG);
    g.fill(x + 17, y + 3, 1, 3, edge);
    if (pct > 0) g.fill(x + 2, y + 2, 3 + 9 * (pct > 100 ? 100 : pct) / 100, 5, c);
}

inline void status_bar(Gfx &g, const State &st, const char *title)
{
    fitted(g, 6, 13, title, mtext::SB, th::DIM, CP_W - (st.gps != MGS_NONE ? 112 : 70), 0);
    int x = CP_W - 6 - 18;
    if (st.battery >= 0) battery(g, x, 4, st.battery, st.charging);
    uint32_t now = st.clock;
    if (now) {
        char c[8];
        snprintf(c, sizeof c, "%02d:%02d", (int)(now / 3600 % 24), (int)(now / 60 % 60));
        x -= 6 + txt(g, x - 6, 13, c, mtext::SB, th::DIM, 1);
    }
    if (st.gps != MGS_NONE) {   // the GPS: lit with a fix, faint while it looks
        char c[12];
        if (st.gps == MGS_FIX) snprintf(c, sizeof c, "GPS %d", st.sats);
        else snprintf(c, sizeof c, "GPS");
        txt(g, x - 8, 13, c, mtext::SB, st.gps == MGS_FIX ? th::TEXT : th::FAINT, 1);
    }
}

inline void fmt_dist(char *o, int n, float m, bool imperial)
{
    if (imperial) {
        float mi = m / 1609.344f;
        if (mi < 0.1f) snprintf(o, n, "%d ft", (int)(m * 3.2808f / 10) * 10);
        else snprintf(o, n, mi < 10 ? "%.1f mi" : "%.0f mi", mi);
    } else {
        if (m < 1000) snprintf(o, n, "%d m", (int)(m / 10) * 10);
        else snprintf(o, n, m < 10000 ? "%.1f km" : "%.0f km", m / 1000);
    }
}

inline const char *compass8(float deg)
{
    static const char *const C[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return C[(int)floorf(fmodf(deg + 360 + 22.5f, 360) / 45) & 7];
}

inline void draw_map(Gfx &g, const State &st)
{
    status_bar(g, st, st.city);
    // the overview
    if (g.rows(MY, MH)) {
        uint16_t *buf = (uint16_t *)g.s->getBuffer();
        int bh = g.s->height();
        for (int y = MY; y < MY + MH; y++) {
            int r = y - g.oy;
            if (r < 0 || r >= bh) continue;
            uint16_t *o = buf + r * CP_W;
            if (!st.mfb) { memset(o, 0, CP_W * 2); continue; }
            const uint8_t *in = st.mfb + (y - MY) * CP_W;
            for (int x = 0; x < CP_W; x++) o[x] = st.mpal[in[x]];
        }
        // the CYD's view
        float k = exp2f(st.mini_z - st.vz);
        int vw = (int)(320 * k), vh = (int)(240 * k);
        double ppu = mrender::ppu_of(st.mini_z);
        int cx = (int)lround((st.vx - st.mini_cx) * ppu) + CP_W / 2, cy = (int)lround((st.vy - st.mini_cy) * ppu) + MY + MH / 2;
        if (!st.have_view) cx = CP_W / 2, cy = MY + MH / 2;
        if (vw >= 6) {
            g.frame(cx - vw / 2, cy - vh / 2, vw, vh, 2, ACC);
            g.frame(cx - vw / 2 + 1, cy - vh / 2 + 1, vw - 2, vh - 2, 2, th::mix(ACC, th::BG, 0.4f));
        } else g.scircle(cx, cy, 3, ACC);
        if (st.pin) {
            int px = (int)lround((st.px - st.mini_cx) * ppu) + CP_W / 2, py = (int)lround((st.py - st.mini_cy) * ppu) + MY + MH / 2;
            if (px > 0 && px < CP_W && py > MY && py < MY + MH) {
                g.scircle(px, py, 4, th::TEXT);
                g.scircle(px, py, 3, th::BAD);
            }
        }
        if (st.me) {
            int mx = (int)lround((st.mx - st.mini_cx) * ppu) + CP_W / 2, my = (int)lround((st.my - st.mini_cy) * ppu) + MY + MH / 2;
            if (mx > 2 && mx < CP_W - 2 && my > MY + 2 && my < MY + MH - 2) {
                g.scircle(mx, my, 4, th::BG);
                g.scircle(mx, my, 3, st.gps == MGS_FIX ? th::TEXT : th::FAINT);
            }
        }
        // soft edges into the black above and below
        g.fill(0, MY, CP_W, 1, th::mix(th::BG, th::CARD, 0.5f));
    }
    // what's under the centre
    const char *street = st.street[0] ? st.street : st.hood[0] ? st.hood : st.city;
    fitted(g, 7, MY + MH + 19, street, mtext::L, th::TEXT, CP_W - 14);
    char line[96] = "";
    if (st.hints) snprintf(line, sizeof line, st.gps != MGS_NONE ? "Type to search \x95 Space: you \x95 = - zoom" : "Type to search \x95 ; . , / move \x95 = - zoom");
    else if (st.vflags & MV_LOADING) snprintf(line, sizeof line, "Loading\x85");
    else if (st.gps == MGS_NOFIX && (st.follow || !st.me)) snprintf(line, sizeof line, "GPS: looking for satellites\x85");
    else if (st.gps == MGS_FIX && (st.follow || st.pin)) {
        char a[24], b[24] = "", c[32] = "";
        if (st.imperial) snprintf(a, sizeof a, "%.0f ft", st.acc_m * 3.2808f);   // how sure: to the metre / foot
        else snprintf(a, sizeof a, "%.0f m", st.acc_m);
        if (st.moving) {
            if (st.imperial) snprintf(b, sizeof b, " \x95 %.0f mph %s", st.speed_kmh / 1.609344f, compass8(st.course));
            else snprintf(b, sizeof b, " \x95 %.0f km/h %s", st.speed_kmh, compass8(st.course));
        }
        if (st.pin) {   // the pin from you (Web Mercator keeps directions; metres from the scale at your latitude)
            double dx = st.px - st.mx, dy = st.py - st.my;
            double m = hypot(dx, dy) * mrender::metres_per_px(st.my, 20) * mrender::ppu_of(20);
            char d[24];
            fmt_dist(d, sizeof d, (float)m, st.imperial);
            snprintf(c, sizeof c, " \x95 pin %s %s", d, compass8((float)(atan2(dx, -dy) * 57.29578)));
        }
        snprintf(line, sizeof line, "%s\xB1%s%s%s", st.follow ? "You \x95 " : "", a, b, c);
    }
    else {
        char sc[24] = "";
        if (st.have_view) {
            // the width of the CYD's view
            float m = (float)(mrender::metres_per_px(st.vy, st.vz) * 320);
            fmt_dist(sc, sizeof sc, m, st.imperial);
        }
        if (st.street[0] && st.hood[0]) snprintf(line, sizeof line, "%s \x95 %s across", st.hood, sc);
        else snprintf(line, sizeof line, "%s across", sc);
        if (!sc[0]) line[0] = 0;
    }
    fitted(g, 7, MY + MH + 33, line, mtext::S, th::DIM, CP_W - 14);
}

inline void draw_search(Gfx &g, const State &st)
{
    // the field
    g.sround(4, 3, CP_W - 8, 22, 7, th::CARD);
    int x = 12;
    if (st.query[0]) x += txt(g, x, 19, st.query, mtext::M, th::TEXT);
    else {
        char ph[64];
        snprintf(ph, sizeof ph, "Search %s", st.city);
        txt(g, x, 19, ph, mtext::M, th::FAINT);
    }
    if (st.caret) g.fill(x + 1, 8, 2, 13, ACC);
    // results
    const int RY = 29, RH = 26;
    if (!st.nres) {
        if (st.query[0] && !st.searching) txt(g, CP_W / 2, 84, "Nothing here by that name", mtext::S, th::FAINT, 2);
        return;
    }
    for (int i = st.rtop; i < st.nres && i < st.rtop + 4; i++) {
        int y = RY + (i - st.rtop) * RH;
        bool sel = i == st.rsel;
        if (sel) g.sround(4, y, CP_W - 8, RH - 1, 7, th::CARD);
        const msearch::Result &r = st.res[i];
        char d[16];
        fmt_dist(d, sizeof d, r.metres, st.imperial);
        int dw = txt(g, CP_W - 12, y + 12, d, mtext::S, sel ? SOFT : th::FAINT, 1);
        fitted(g, 12, y + 12, r.name, mtext::M, sel ? th::TEXT : SOFT, CP_W - 30 - dw);
        fitted(g, 12, y + 23, r.detail[0] ? r.detail : "Street", mtext::S, sel ? th::DIM : th::FAINT, CP_W - 24);
    }
    // more below / above
    if (st.rtop > 0) g.tri(CP_W - 10, RY + 2, CP_W - 6, RY + 2, CP_W - 8, RY - 1, th::FAINT);
}

inline void draw_cities(Gfx &g, const State &st)
{
    status_bar(g, st, "Maps");
    if (!st.ncities) {
        txt(g, CP_W / 2, 58, "No maps on the card", mtext::M, th::TEXT, 2);
        txt(g, CP_W / 2, 78, "Make one on the PC:", mtext::S, th::DIM, 2);
        txt(g, CP_W / 2, 94, "tools/mkmap.py atlanta", mtext::S, th::DIM, 2);
        txt(g, CP_W / 2, 110, "then push release/sdcard", mtext::S, th::FAINT, 2);
        return;
    }
    const int RY = 22, RH = 28;
    int top = st.csel > 3 ? st.csel - 3 : 0;
    for (int i = top; i < st.ncities && i < top + 4; i++) {
        int y = RY + (i - top) * RH;
        bool sel = i == st.csel;
        if (sel) g.sround(4, y, CP_W - 8, RH - 2, 7, th::CARD);
        const CityRow &c = st.cities[i];
        fitted(g, 12, y + 13, c.name, mtext::M, sel ? th::TEXT : SOFT, CP_W - 24);
        char d[96];
        snprintf(d, sizeof d, "%s \x95 %.1f MB", c.region, c.bytes / 1e6);
        fitted(g, 12, y + 24, d, mtext::S, sel ? th::DIM : th::FAINT, CP_W - 24);
    }
}

inline void draw_nosd(Gfx &g, const State &st)
{
    status_bar(g, st, "Maps");
    txt(g, CP_W / 2, 66, "No SD card", mtext::L, th::TEXT, 2);
    txt(g, CP_W / 2, 86, "The maps live in /maps on the card", mtext::S, th::DIM, 2);
}

// ---------------------------------------------------------------- trails
inline void draw_trails(Gfx &g, const State &st)
{
    status_bar(g, st, st.camps ? "Camping \x95 Tab: trails" : "Trails \x95 Tab: camping");
    if (!st.ntrails) {
        txt(g, CP_W / 2, 64, st.no_trails ? "No trails in this map yet" : st.camps ? "No camps on this map" : "No trails on this map", mtext::M, th::TEXT, 2);
        if (st.no_trails) txt(g, CP_W / 2, 84, "Build it again: tools/mkmap.py", mtext::S, th::DIM, 2);
        return;
    }
    const int RY = 21, RH = 28;
    int end = st.ntrails < st.tfirst + mapui::T_PAGE ? st.ntrails : st.tfirst + mapui::T_PAGE;
    int top = st.tsel > 3 ? st.tsel - 3 : 0;
    if (top < st.tfirst) top = st.tfirst;
    if (top > end - 4 && end - 4 >= st.tfirst) top = end - 4;
    for (int i = top; i < end && i < top + 4; i++) {
        int y = RY + (i - top) * RH;
        bool sel = i == st.tsel;
        if (sel) g.sround(4, y, CP_W - 8, RH - 2, 7, th::CARD);
        g.scircle(13, y + 13, 5, st.camps ? th::c565(220, 120, 64) : TRAIL_GREEN);
        fitted(g, 24, y + 12, st.tname[i - st.tfirst], mtext::M, sel ? th::TEXT : SOFT, CP_W - 32);
        fitted(g, 24, y + 24, st.tdetail[i - st.tfirst], mtext::S, sel ? th::DIM : th::FAINT, CP_W - 32);
    }
}

// wrapped text, at most lines lines from baseline y
inline void para(Gfx &g, int x, int y, const char *s, int font, uint16_t c, int w, int lines, int lh)
{
    for (int k = 0; k < lines && *s; k++) {
        const char *next;
        int n = mapui::wrap(s, font, w, &next);
        char b[128];
        if (k == lines - 1 && *next) {
            snprintf(b, sizeof b, "%.*s\x85", n < 120 ? n : 120, s);
            fitted(g, x, y, b, font, c, w);
        } else {
            snprintf(b, sizeof b, "%.*s", n < 127 ? n : 127, s);
            txt(g, x, y, b, font, c);
        }
        y += lh;
        s = next;
    }
}

inline void draw_trail(Gfx &g, const State &st)
{
    const mtrails::Info &in = *st.trail;
    bool camp = in.e.kind == mtrails::TK_CAMP;
    status_bar(g, st, camp ? "Camp" : "Trail");
    fitted(g, 7, 36, in.name, mtext::L, th::TEXT, CP_W - 14);
    char a[24] = "", d[96], s[96];
    if (st.trail_away >= 0) fmt_dist(a, sizeof a, st.trail_away, st.imperial);
    snprintf(d, sizeof d, "%s%s%s%s", in.detail, in.detail[0] && a[0] ? " \x95 " : "", a, a[0] ? " away" : "");
    fitted(g, 7, 50, d, mtext::S, th::DIM, CP_W - 14);
    if (!camp) {
        char l[20], m[20];
        fmt_dist(l, sizeof l, (float)in.e.len_m, st.imperial);
        mapui::minutes_text(m, sizeof m, in.e.est_min);
        snprintf(s, sizeof s, "%s%s \x95 ~%s \x95 %s%s", l, in.e.flags & mtrails::TF_LOOP ? " loop" : "", m, mtrails::difficulty(in.e.diff),
                 in.surface == 1 ? " \x95 paved" : in.surface == 2 ? " \x95 dirt" : "");
        fitted(g, 7, 65, s, mtext::SB, TRAIL_GREEN, CP_W - 14);
    }
    para(g, 7, camp ? 66 : 80, in.desc, mtext::S, SOFT, CP_W - 14, camp ? 4 : 3, 13);
    bool hiking = st.hike && st.hike->state == HK_ON;
    const char *hint = camp ? "` back" : hiking && st.hike->id == in.id ? "Hiking it \x95 ` back" : hiking ? "Enter: hike this instead \x95 ` back" : "Enter: start the hike \x95 ` back";
    txt(g, 7, 128, hint, mtext::S, th::FAINT);
}

// a hike under way: how far along, what's left, and the numbers
inline void draw_hike(Gfx &g, const State &st)
{
    const MlHike &h = *st.hike;
    status_bar(g, st, h.name);
    float k = h.total_m ? (float)h.along_m / h.total_m : 0;
    k = k > 1 ? 1 : k;
    bool off = h.flags & HF_OFF_TRAIL;
    g.sround(7, 22, CP_W - 14, 7, 3, th::CARD);
    if (k > 0.02f) g.sround(7, 22, (int)((CP_W - 14) * k), 7, 3, off ? th::BAD : TRAIL_GREEN);
    char a[24], b[24], s[64];
    fmt_dist(a, sizeof a, (float)h.along_m, st.imperial);
    int w = txt(g, 7, 56, a, mtext::XL, th::TEXT);
    fmt_dist(b, sizeof b, (float)h.total_m, st.imperial);
    snprintf(s, sizeof s, "of %s", b);
    txt(g, 7 + w + 6, 56, s, mtext::M, th::DIM);
    snprintf(s, sizeof s, "%d%%", (int)(k * 100 + 0.5f));
    txt(g, CP_W - 7, 56, s, mtext::L, off ? th::BAD : TRAIL_GREEN, 1);
    mapui::minutes_text(a, sizeof a, (h.left_s + 59) / 60);
    if (h.flags & HF_CLOCK) {
        mapui::day_text(b, sizeof b, h.eta, st.imperial);
        snprintf(s, sizeof s, "%s left \x95 done about %s", a, b);
    } else snprintf(s, sizeof s, "%s left", a);
    fitted(g, 7, 72, s, mtext::S, SOFT, CP_W - 14);
    // three numbers
    struct { const char *l; char v[20]; } c[3];
    c[0].l = "Time", mapui::clock_text(c[0].v, 20, h.elapsed_s);
    float avg = h.moving_s > 30 ? h.walked_m / 1000.0f / (h.moving_s / 3600.0f) : h.pace_d10 / 10.0f;
    c[1].l = "Pace", mapui::pace_text(c[1].v, 20, avg, st.imperial);
    c[2].l = "Climbed", mapui::height_text(c[2].v, 20, h.up_m, st.imperial);
    for (int i = 0; i < 3; i++) {
        int x = 7 + i * 78;
        txt(g, x, 89, c[i].l, mtext::S, th::FAINT);
        txt(g, x, 106, c[i].v, mtext::M, th::TEXT);
    }
    if (st.end_armed) txt(g, 7, 126, "Press ] again to end the hike", mtext::S, th::BAD);
    else if (off) {
        fmt_dist(a, sizeof a, h.off_m, st.imperial);
        snprintf(s, sizeof s, "Off the trail: %s from it", a);
        txt(g, 7, 126, s, mtext::S, th::BAD);
    } else txt(g, 7, 126, "] end \x95 [ trails \x95 Space: you", mtext::S, th::FAINT);
}

inline void draw_done(Gfx &g, const State &st)
{
    const MlHike &h = *st.hike;
    status_bar(g, st, "Hike done");
    fitted(g, 7, 38, h.name, mtext::L, th::TEXT, CP_W - 14);
    struct { const char *l; char v[20]; } c[6];
    float avg = h.moving_s > 30 ? h.walked_m / 1000.0f / (h.moving_s / 3600.0f) : 0;
    c[0].l = "Walked", fmt_dist(c[0].v, 20, (float)h.walked_m, st.imperial);
    c[1].l = "Time", mapui::clock_text(c[1].v, 20, h.elapsed_s);
    c[2].l = "Pace", mapui::pace_text(c[2].v, 20, avg, st.imperial);
    c[3].l = "Climbed", mapui::height_text(c[3].v, 20, h.up_m, st.imperial);
    c[4].l = "Moving", mapui::clock_text(c[4].v, 20, h.moving_s);
    c[5].l = "Calories", snprintf(c[5].v, 20, "~%u", (unsigned)h.kcal);
    for (int i = 0; i < 6; i++) {
        int x = 7 + (i % 3) * 78, y = 56 + (i / 3) * 34;
        txt(g, x, y, c[i].l, mtext::S, th::FAINT);
        txt(g, x, y + 16, c[i].v, mtext::M, th::TEXT);
    }
    txt(g, 7, 128, "Enter: done", mtext::S, th::FAINT);
}

inline void draw(Gfx &g, const State &st)
{
    bool hike = st.hike && st.hike->state != HK_OFF;
    switch (st.mode) {
        case MAP:
            if (hike && st.hike->state == HK_DONE) draw_done(g, st);
            else if (hike) draw_hike(g, st);
            else draw_map(g, st);
            break;
        case SEARCH: draw_search(g, st); break;
        case CITIES: draw_cities(g, st); break;
        case TRAILS: draw_trails(g, st); break;
        case TRAIL: if (st.trail) draw_trail(g, st); break;
        default: draw_nosd(g, st); break;
    }
}

}  // namespace cpui
