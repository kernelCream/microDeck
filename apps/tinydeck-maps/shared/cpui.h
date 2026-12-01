// TinyDeck Maps: the Cardputer's screens (portable: the PC preview draws them too).
//   Map      the city, a grey overview with the CYD's view in blue, the street under the map's centre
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

namespace cpui {

static const int CP_W = 240, CP_H = 135;
static const int MY = 18, MH = 80;   // the overview
static const uint16_t ACC = th::INFO;
static const uint16_t SOFT = th::c565(190, 190, 196);

enum Mode { CITIES, MAP, SEARCH, NOSD };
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
    // search
    const char *query = "";
    bool caret = false, searching = false;
    const msearch::Result *res = nullptr;
    int nres = 0, rsel = 0, rtop = 0;
    // cities
    const CityRow *cities = nullptr;
    int ncities = 0, csel = 0;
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
    txt(g, 6, 13, title, mtext::SB, th::DIM);
    int x = CP_W - 6 - 18;
    if (st.battery >= 0) battery(g, x, 4, st.battery, st.charging);
    uint32_t now = st.clock;
    if (now) {
        char c[8];
        snprintf(c, sizeof c, "%02d:%02d", (int)(now / 3600 % 24), (int)(now / 60 % 60));
        txt(g, x - 6, 13, c, mtext::SB, th::DIM, 1);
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
        // soft edges into the black above and below
        g.fill(0, MY, CP_W, 1, th::mix(th::BG, th::CARD, 0.5f));
    }
    // what's under the centre
    const char *street = st.street[0] ? st.street : st.hood[0] ? st.hood : st.city;
    fitted(g, 7, MY + MH + 19, street, mtext::L, th::TEXT, CP_W - 14);
    char line[96] = "";
    if (st.hints) snprintf(line, sizeof line, "Type to search \x95 ; . , / move \x95 = - zoom");
    else if (st.vflags & MV_LOADING) snprintf(line, sizeof line, "Loading\x85");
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

inline void draw(Gfx &g, const State &st)
{
    switch (st.mode) {
        case MAP: draw_map(g, st); break;
        case SEARCH: draw_search(g, st); break;
        case CITIES: draw_cities(g, st); break;
        default: draw_nosd(g, st); break;
    }
}

}  // namespace cpui
