// TinyDeck Maps: what a finger uses on the CYD, drawn over the map in the 8-bit frame (portable: the PC
// preview draws it too).
//   controls   search, trails, back to the pin (top left); cities, day / night, zoom in / out, where you are
//              (down the right)
//   lists      the cities on the card (the whole screen), search results (a sheet over the bottom), the
//              trails and camps near here (the whole screen, a tab for each)
//   a trail    its card: a sheet over the bottom (what, how long, how hard, Start), or the whole screen
//              (and all it says about it)
//   a hike     a card at the top (how far along, what's left); tapped: every number, and the end
// Cards white by day, dark grey by night; the icons grey, a pressed control a shade darker; the one thing
// to do on a card is a big green button.
#pragma once
#include "raster.h"
#include "maptext.h"
#include "mapstyle.h"
#include "maplink.h"
#include "maprender.h"
#include "maptrails.h"
#include <string.h>
#include <stdio.h>

namespace mapui {

using raster::Frame;

inline void round_rect(Frame &f, int x, int y, int w, int h, int r, uint8_t c)
{
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    f.rect(x + r, y, w - 2 * r, h, c);
    f.rect(x, y + r, r, h - 2 * r, c);
    f.rect(x + w - r, y + r, r, h - 2 * r, c);
    raster::disc(f, x + r - 0.5f, y + r - 0.5f, (float)r, c);
    raster::disc(f, x + w - r - 0.5f, y + r - 0.5f, (float)r, c);
    raster::disc(f, x + r - 0.5f, y + h - r - 0.5f, (float)r, c);
    raster::disc(f, x + w - r - 0.5f, y + h - r - 0.5f, (float)r, c);
}
// a card: a hairline edge, then the card
inline void card(Frame &f, int x, int y, int w, int h, int r, uint8_t c = mstyle::C_UI_CARD)
{
    round_rect(f, x - 1, y - 1, w + 2, h + 2, r + 1, mstyle::C_UI_EDGE);
    round_rect(f, x, y, w, h, r, c);
}

// ---------------------------------------------------------------- text
// text cut to fit w (an ellipsis-ish ".." when cut)
inline void text_fit(Frame &f, int x, int y, const char *s, int font, uint8_t ramp, int w)
{
    int n = (int)strlen(s);
    if (mtext::width(font, s, n) <= w) { mtext::draw8(f, x, y, s, font, ramp, n); return; }
    int dots = mtext::width(font, "..", 2);
    while (n > 0 && mtext::width(font, s, n) + dots > w) n--;
    x = mtext::draw8(f, x, y, s, font, ramp, n);
    mtext::draw8(f, x, y, "..", font, ramp, 2);
}
// one colour, no blending (white letters on a coloured button): x centre, y baseline
inline void text_solid(Frame &f, int cx, int y, const char *s, int font, uint8_t c)
{
    const mtext::Font &F = mtext::font(font);
    int x = cx - mtext::width(font, s) / 2;
    for (const char *p = s; *p; p++) {
        const mfont::Glyph &g = mtext::glyph(F, (uint8_t)*p);
        for (int yy = 0; yy < g.h; yy++)
            for (int xx = 0; xx < g.w; xx++) {
                int k = yy * g.w + xx;
                if (((F.bits[g.off + (k >> 1)] >> ((k & 1) * 4)) & 15) >= 6) f.dot(x + g.dx + xx, y + g.dy + yy, c);
            }
        x += g.adv;
    }
}
inline void text_right(Frame &f, int x, int y, const char *s, int font, uint8_t ramp) { mtext::draw8(f, x - mtext::width(font, s), y, s, font, ramp); }
inline void text_centre(Frame &f, int x, int y, const char *s, int font, uint8_t ramp) { mtext::draw8(f, x - mtext::width(font, s) / 2, y, s, font, ramp); }

// the next line of s that fits w px (words kept whole): its length; *next: where the one after starts
inline int wrap(const char *s, int font, int w, const char **next)
{
    int n = 0, last_space = -1;
    while (s[n] && s[n] != '\n') {
        if (s[n] == ' ') last_space = n;
        if (mtext::width(font, s, n + 1) > w) break;
        n++;
    }
    if (s[n] && s[n] != '\n' && last_space > 0) n = last_space;
    const char *p = s + n;
    while (*p == ' ' || *p == '\n') p++;
    *next = p;
    return n;
}

// ---------------------------------------------------------------- numbers, in the pack's units
inline void dist_text(char *o, int n, double m, bool imperial)
{
    if (imperial) {
        double mi = m / 1609.344;
        if (mi < 0.1) snprintf(o, n, "%d ft", (int)(m * 3.2808 / 10) * 10);
        else snprintf(o, n, mi < 10 ? "%.1f mi" : "%.0f mi", mi);
    } else {
        if (m < 1000) snprintf(o, n, "%d m", (int)(m / 5) * 5);
        else snprintf(o, n, m < 10000 ? "%.1f km" : "%.0f km", m / 1000);
    }
}
inline void height_text(char *o, int n, double m, bool imperial)
{
    if (imperial) snprintf(o, n, "%d ft", (int)lround(m * 3.2808));
    else snprintf(o, n, "%d m", (int)lround(m));
}
// "1 h 05 min", "35 min"
inline void minutes_text(char *o, int n, uint32_t min)
{
    if (min >= 60) snprintf(o, n, "%u h %02u min", (unsigned)(min / 60), (unsigned)(min % 60));
    else snprintf(o, n, "%u min", (unsigned)(min ? min : 1));
}
// "1:05:09", "5:09"
inline void clock_text(char *o, int n, uint32_t s)
{
    if (s >= 3600) snprintf(o, n, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    else snprintf(o, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}
// minutes a mile (or a km) at kmh: "18:30 /mi"
inline void pace_text(char *o, int n, float kmh, bool imperial)
{
    if (kmh < 0.5f) { snprintf(o, n, "--"); return; }
    float s = (imperial ? 1.609344f : 1.0f) / kmh * 3600;
    if (s > 99 * 60) { snprintf(o, n, "--"); return; }
    snprintf(o, n, "%d:%02d /%s", (int)s / 60, (int)s % 60, imperial ? "mi" : "km");
}
inline void speed_text(char *o, int n, float kmh, bool imperial)
{
    if (imperial) snprintf(o, n, "%.1f mph", kmh / 1.609344f);
    else snprintf(o, n, "%.1f km/h", kmh);
}
// a time of day (seconds of the day): "3:42 PM" in miles country, "15:42" elsewhere
inline void day_text(char *o, int n, uint32_t s, bool imperial)
{
    int h = (int)(s / 3600 % 24), m = (int)(s / 60 % 60);
    if (imperial) snprintf(o, n, "%d:%02d %s", h % 12 ? h % 12 : 12, m, h < 12 ? "AM" : "PM");
    else snprintf(o, n, "%02d:%02d", h, m);
}

// ---------------------------------------------------------------- the controls
enum Control { B_NONE = -1, B_SEARCH, B_CITIES, B_NIGHT, B_ZIN, B_ZOUT, B_PIN, B_LOCATE, B_TRAILS, B_COUNT };
constexpr int BS = 34, BRAD = 9;   // a button's size and corner (not BR: the chip headers #define it)
struct Box { int x, y, w, h; };
inline Box box_of(int b, int W)
{
    int rx = W - BS - 8;
    switch (b) {
        case B_SEARCH: return {8, 8, BS, BS};
        case B_TRAILS: return {8, 50, BS, BS};
        case B_PIN: return {8, 92, BS, BS};
        case B_CITIES: return {rx, 8, BS, BS};
        case B_NIGHT: return {rx, 50, BS, BS};
        case B_ZIN: return {rx, 94, BS, BS};
        case B_ZOUT: return {rx, 94 + BS, BS, BS};
        case B_LOCATE: return {rx, 176, BS, BS};
        default: return {0, 0, 0, 0};
    }
}

inline void icon(Frame &f, int b, float cx, float cy, bool night, uint8_t bg = mstyle::C_UI_CARD, bool lit = false)
{
    using namespace mstyle;
    const uint8_t I = C_UI_ICON, C_UI_CARD = bg;   // cut-outs in the button's own shade
    switch (b) {
        case B_SEARCH:   // a lens and its handle
            raster::disc(f, cx - 2, cy - 2, 6.5f, I);
            raster::disc(f, cx - 2, cy - 2, 4.5f, C_UI_CARD);
            raster::segment(f, {cx + 2.2f, cy + 2.2f}, {cx + 7, cy + 7}, 2.4f, I, true);
            break;
        case B_CITIES:   // a folded map: three panels
            for (int k = 0; k < 3; k++) {
                float x0 = cx - 8 + k * 5.6f;
                raster::P p[4] = {{x0, cy - 6 + (k & 1) * 2.0f}, {x0 + 5, cy - 6 + ((k + 1) & 1) * 2.0f}, {x0 + 5, cy + 7 + ((k + 1) & 1) * 2.0f - 2}, {x0, cy + 7 + (k & 1) * 2.0f - 2}};
                raster::fill_convex(f, p, 4, I);
            }
            f.rect((int)(cx - 2.6f), (int)(cy - 5), 1, 11, C_UI_CARD);
            f.rect((int)(cx + 3.0f), (int)(cy - 5), 1, 11, C_UI_CARD);
            break;
        case B_NIGHT:
            if (!night) {   // a crescent: night is a tap away
                raster::disc(f, cx, cy, 7, I);
                raster::disc(f, cx + 4, cy - 3, 6.2f, C_UI_CARD);
            } else {   // a sun
                raster::disc(f, cx, cy, 4, I);
                for (int k = 0; k < 8; k++) {
                    float a = k * 0.7854f, ca = cosf(a), sa = sinf(a);
                    raster::segment(f, {cx + ca * 6.5f, cy + sa * 6.5f}, {cx + ca * 9, cy + sa * 9}, 1.8f, I, true);
                }
            }
            break;
        case B_ZIN:
            f.rect((int)cx - 7, (int)cy - 1, 14, 2, I);
            f.rect((int)cx - 1, (int)cy - 7, 2, 14, I);
            break;
        case B_ZOUT: f.rect((int)cx - 7, (int)cy - 1, 14, 2, I); break;
        case B_PIN:   // where the pin is: a drop
            raster::disc(f, cx, cy - 2.5f, 5.5f, I);
            {
                raster::P t[3] = {{cx - 4.6f, cy}, {cx + 4.6f, cy}, {cx, cy + 7.5f}};
                raster::fill_convex(f, t, 3, I);
            }
            raster::disc(f, cx, cy - 2.5f, 2.2f, C_UI_CARD);
            break;
        case B_LOCATE: {   // where you are: a ring with four ticks; its centre filled in blue while the map follows you
            uint8_t c = lit ? C_ME : I;
            raster::disc(f, cx, cy, 7, c);
            raster::disc(f, cx, cy, 5.2f, C_UI_CARD);
            f.rect((int)cx - 1, (int)cy - 11, 2, 5, c);
            f.rect((int)cx - 1, (int)cy + 7, 2, 5, c);
            f.rect((int)cx - 11, (int)cy - 1, 5, 2, c);
            f.rect((int)cx + 7, (int)cy - 1, 5, 2, c);
            if (lit) raster::disc(f, cx, cy, 3.4f, C_ME);
            break;
        }
        case B_TRAILS: {   // two peaks and a path winding up to them; green while a hike is on
            uint8_t c = lit ? (uint8_t)C_TRAIL_MARK : I;
            raster::P a[3] = {{cx - 9, cy + 6}, {cx + 3, cy + 6}, {cx - 3, cy - 6}};
            raster::P b[3] = {{cx - 1, cy + 6}, {cx + 9, cy + 6}, {cx + 4, cy - 2}};
            raster::fill_convex(f, a, 3, c);
            raster::fill_convex(f, b, 3, c);
            raster::P s[3] = {{cx - 3, cy - 6}, {cx - 5.2f, cy - 2.4f}, {cx - 0.8f, cy - 2.4f}};
            raster::fill_convex(f, s, 3, C_UI_CARD);   // snow on the top
            raster::disc(f, cx - 3, cy - 2.4f, 2.2f, c);
            break;
        }
    }
}

// pressed: the control under the finger (drawn a shade darker); have_gps: the locate button shows,
// following: lit; hiking: the trails button lit
inline void draw_controls(Frame &f, bool night, bool have_pin, int pressed, bool have_gps = false, bool following = false, bool hiking = false)
{
    using namespace mstyle;
    f.clip_all();
    for (int b = 0; b < B_COUNT; b++) {
        if (b == B_ZOUT) continue;   // with B_ZIN: one card for both
        if (b == B_PIN && !have_pin) continue;
        if (b == B_LOCATE && !have_gps) continue;
        Box x = box_of(b, f.w);
        if (b == B_ZIN) {
            card(f, x.x, x.y, BS, BS * 2, BRAD);
            if (pressed == B_ZIN) round_rect(f, x.x, x.y, BS, BS, BRAD, C_UI_SEL), f.rect(x.x, x.y + BRAD, BS, BS - BRAD, C_UI_SEL);
            if (pressed == B_ZOUT) round_rect(f, x.x, x.y + BS, BS, BS, BRAD, C_UI_SEL), f.rect(x.x, x.y + BS, BS, BS - BRAD, C_UI_SEL);
            f.rect(x.x + 6, x.y + BS, BS - 12, 1, C_UI_EDGE);
            icon(f, B_ZIN, x.x + BS / 2.0f, x.y + BS / 2.0f, night, pressed == B_ZIN ? C_UI_SEL : C_UI_CARD);
            icon(f, B_ZOUT, x.x + BS / 2.0f, x.y + BS * 1.5f, night, pressed == B_ZOUT ? C_UI_SEL : C_UI_CARD);
            continue;
        }
        card(f, x.x, x.y, BS, BS, BRAD, pressed == b ? C_UI_SEL : C_UI_CARD);
        icon(f, b, x.x + BS / 2.0f, x.y + BS / 2.0f, night, pressed == b ? C_UI_SEL : C_UI_CARD,
             (b == B_LOCATE && following) || (b == B_TRAILS && hiking));
    }
}
// the control a finger at (x, y) means (a little bigger than drawn: easier to hit)
inline int hit_control(int x, int y, int W, bool have_pin, bool have_gps = false)
{
    for (int b = 0; b < B_COUNT; b++) {
        if (b == B_PIN && !have_pin) continue;
        if (b == B_LOCATE && !have_gps) continue;
        Box o = box_of(b, W);
        if (x >= o.x - 6 && x < o.x + o.w + 6 && y >= o.y - (b == B_ZOUT || b == B_TRAILS || b == B_PIN ? 3 : 6) &&
            y < o.y + o.h + (b == B_ZIN || b == B_SEARCH || b == B_TRAILS ? 3 : 6))
            return b;
    }
    return B_NONE;
}

// ---------------------------------------------------------------- buttons on cards
enum Tap {
    T_NONE = -1,
    T_CLOSE = 100,   // the round x
    T_CARD,          // on a card, nothing in particular
    T_PRIMARY,       // the green button (start a hike, the hike's numbers...)
    T_SECONDARY,     // the grey one (more / less; change the trail)
    T_END,           // the red one (end the hike)
    T_HUD,           // the hike's card at the top
    T_TAB_TRAILS, T_TAB_CAMPS,
};
// a button: green (primary), grey, red; pressed a shade darker (drawn as the card's edge colour)
enum { BTN_GREEN, BTN_GREY, BTN_RED };
inline void button(Frame &f, int x, int y, int w, int h, const char *label, int kind, bool pressed)
{
    using namespace mstyle;
    uint8_t bg = kind == BTN_GREEN ? (uint8_t)C_TRAIL_MARK : kind == BTN_RED ? (uint8_t)C_WARN : (uint8_t)C_UI_SEL;
    if (pressed) round_rect(f, x - 2, y - 2, w + 4, h + 4, 12, C_UI_EDGE);
    round_rect(f, x, y, w, h, 10, bg);
    int base = y + h / 2 + 5;
    if (kind == BTN_GREY) text_centre(f, x + w / 2, base, label, mtext::M, R_SEL);
    else text_solid(f, x + w / 2, base, label, mtext::M, C_MARK_EDGE);
}
inline bool in_box(int x, int y, int bx, int by, int bw, int bh, int slop = 4)
{
    return x >= bx - slop && x < bx + bw + slop && y >= by - slop && y < by + bh + slop;
}
inline void close_button(Frame &f, float cx, float cy)
{
    using namespace mstyle;
    raster::disc(f, cx, cy, 12, C_UI_SEL);
    raster::segment(f, {cx - 4.5f, cy - 4.5f}, {cx + 4.5f, cy + 4.5f}, 2, C_UI_ICON, true);
    raster::segment(f, {cx - 4.5f, cy + 4.5f}, {cx + 4.5f, cy - 4.5f}, 2, C_UI_ICON, true);
}
// a little rounded label ("2.4 mi", "Easy"); returns its width (0: no room left before max_x)
inline int chip(Frame &f, int x, int y, const char *s, int max_x, uint8_t bg = mstyle::C_UI_SEL, uint8_t ramp = mstyle::R_SEL)
{
    int w = mtext::width(mtext::SB, s) + 16;
    if (x + w > max_x) return 0;
    round_rect(f, x, y, w, 22, 11, bg);
    mtext::draw8(f, x + 8, y + 15, s, mtext::SB, ramp);
    return w;
}
inline void progress_bar(Frame &f, int x, int y, int w, int h, float k, bool warn)
{
    using namespace mstyle;
    k = k < 0 ? 0 : k > 1 ? 1 : k;
    round_rect(f, x, y, w, h, h / 2, C_UI_SEL);
    int fw = (int)(w * k);
    if (fw >= h) round_rect(f, x, y, fw, h, h / 2, warn ? C_WARN : C_TRAIL_MARK);
    else if (fw > 0) raster::disc(f, x + h / 2.0f, y + h / 2.0f, h / 2.0f, warn ? C_WARN : C_TRAIL_MARK);
}

// ---------------------------------------------------------------- the lists
constexpr int T_PAGE = 12;   // trails a list page holds (what fits in one ML_LIST, long names and all)
struct List {
    uint8_t kind = LK_NONE, sel = 0, first = 0, n = 0, flags = 0;
    char header[64] = "";
    char name[20][44], detail[20][40];
};
inline bool list_unpack(List &l, const uint8_t *p, int len)
{
    if (len < 6) return false;
    l.kind = p[0], l.sel = p[1], l.first = p[2], l.n = p[3] > 20 ? 20 : p[3], l.flags = p[4];
    int k = 5, a = p[k++];
    if (k + a > len) return false;
    snprintf(l.header, sizeof l.header, "%.*s", a < 63 ? a : 63, (const char *)p + k);
    k += a;
    for (int i = 0; i < l.n; i++) {
        if (k >= len) { l.n = (uint8_t)i; break; }
        a = p[k++];
        if (k + a > len) { l.n = (uint8_t)i; break; }
        snprintf(l.name[i], sizeof l.name[i], "%.*s", a < 43 ? a : 43, (const char *)p + k);
        k += a;
        a = k < len ? p[k++] : 0;
        if (k + a > len) a = len - k;
        snprintf(l.detail[i], sizeof l.detail[i], "%.*s", a < 39 ? a : 39, (const char *)p + k);
        k += a;
    }
    return true;
}

constexpr int SHEET_Y = 92;              // a search sheet's top (the map shows above it)
constexpr int ROW_H = 34;
inline int list_top(const List &l) { return l.kind == LK_SEARCH ? SHEET_Y : 0; }
inline int list_rows_y(const List &l) { return list_top(l) + (l.kind == LK_SEARCH ? 44 : l.kind == LK_TRAILS ? 78 : 48); }
inline int row_h(const List &l) { return l.kind == LK_TRAILS ? 44 : ROW_H; }
// the trails list's page buttons: a "nearer" row before the rows (after the first page), "more" after them
inline int lead_rows(const List &l) { return l.kind == LK_TRAILS && l.first > 0; }
inline int all_rows(const List &l) { return l.n + lead_rows(l) + (l.kind == LK_TRAILS && (l.flags & LF_MORE)); }
constexpr int TABS_Y = 38, TABS_H = 30;   // the trails list's tabs

// a list over the map; scroll: px the rows are moved up; pressed: the row under the finger (-1 none)
inline void draw_list(Frame &f, const List &l, int scroll, int pressed)
{
    using namespace mstyle;
    if (l.kind == LK_NONE) return;
    f.clip_all();
    int top = list_top(l), W = f.w, H = f.h, RH = row_h(l);
    if (l.kind == LK_SEARCH) {
        round_rect(f, 0, top - 1, W, H - top + 14, 14, C_UI_EDGE);
        round_rect(f, 0, top, W, H - top + 14, 14, C_UI_CARD);
        f.rect(W / 2 - 18, top + 6, 36, 4, C_UI_EDGE);   // the sheet's grip
    } else f.rect(0, 0, W, H, C_UI_CARD);
    // the header: what this is, and a close button
    const char *title = l.kind == LK_CITIES ? "Maps" : l.kind == LK_TRAILS ? (l.flags & LF_CAMPS ? "Camping" : "Trails") : "Search";
    int ty = top + (l.kind == LK_SEARCH ? 30 : 28);
    int x = mtext::draw8(f, 16, ty, title, mtext::L, R_CARD);
    if (l.header[0]) text_fit(f, x + 10, ty, l.header, mtext::M, R_CARDDIM, W - x - 70);
    if (l.flags & LF_BACK || l.kind != LK_CITIES) close_button(f, W - 26, ty - 6);
    if (l.kind == LK_TRAILS) {   // the tabs: trails, camping
        bool camps = l.flags & LF_CAMPS;
        int tw = (W - 32) / 2;
        round_rect(f, 16, TABS_Y, W - 32, TABS_H, 10, C_UI_SEL);
        card(f, 18 + (camps ? tw : 0), TABS_Y + 2, tw - 4, TABS_H - 4, 8);
        const char *t[2] = {"Trails", "Camping"};
        for (int i = 0; i < 2; i++) {
            float ix = 16 + tw * i + tw / 2.0f - mtext::width(mtext::SB, t[i]) / 2.0f - 12;
            mrender::trail_marker(f, ix, TABS_Y + TABS_H / 2.0f, i ? mapfmt::P_CAMP : mapfmt::P_TRAIL, 0.75f);
            mtext::draw8(f, (int)ix + 10, TABS_Y + 20, t[i], mtext::SB, (i == 1) == camps ? R_CARD : R_SEL);
        }
    }
    int ry = list_rows_y(l);
    f.rect(16, ry - 4, W - 32, 1, C_UI_EDGE);
    f.clip(0, ry - 3, W, H);
    if (l.n == 0) {
        const char *m = l.kind == LK_CITIES ? "No maps on the card"
                        : l.kind == LK_TRAILS ? (l.flags & LF_NO_TRAILS ? "No trails in this map yet: build it again" : l.flags & LF_CAMPS ? "No camps on this map" : "No trails on this map")
                        : (l.flags & LF_BUSY) ? "Looking..." : l.header[0] ? "Nothing found" : "Type on the Cardputer to search";
        mtext::draw8(f, 16, ry + 22, m, mtext::M, R_CARDDIM);
    }
    auto page_row = [&](int y, bool down, bool more) {
        if (y > H || y + RH < ry - 3) return;
        round_rect(f, 16, y + 6, W - 32, RH - 12, 10, down ? C_UI_SEL : C_UI_EDGE);
        if (!down) round_rect(f, 17, y + 7, W - 34, RH - 14, 9, C_UI_CARD);
        const char *t = more ? (l.flags & LF_CAMPS ? "More camps, farther" : "More trails, farther") : (l.flags & LF_CAMPS ? "Nearer camps" : "Nearer trails");
        int tw = mtext::width(mtext::SB, t), tx = W / 2 - tw / 2 + 8;
        mtext::draw8(f, tx, y + RH / 2 + 5, t, mtext::SB, down ? R_SEL : R_CARD);
        float ax = tx - 12, ay = y + RH / 2.0f;   // an arrow: down for more, up for nearer
        for (int k = 0; k < 5; k++) f.rect((int)ax - k, (int)ay + (more ? 2 - k : k - 2), 2 * k + 1, 1, C_UI_ICON);
    };
    if (lead_rows(l)) page_row(ry - scroll, pressed == -7, false);
    ry += lead_rows(l) * RH;
    if (l.kind == LK_TRAILS && (l.flags & LF_MORE)) page_row(ry + l.n * RH - scroll, pressed == -6, true);
    for (int i = 0; i < l.n; i++) {
        int y = ry + i * RH - scroll;
        if (y > H || y + RH < ry - 3) continue;
        bool on = l.first + i == l.sel, down = i == pressed;
        if (on || down) round_rect(f, 8, y + 1, W - 16, RH - 2, 9, C_UI_SEL);
        uint8_t r1 = on || down ? R_SEL : R_CARD, r2 = on || down ? R_SEL : R_CARDDIM;
        if (l.kind == LK_TRAILS) {
            mrender::trail_marker(f, 28, y + RH / 2.0f, l.flags & LF_CAMPS ? mapfmt::P_CAMP : mapfmt::P_TRAIL, 1.15f);
            text_fit(f, 46, y + 19, l.name[i], mtext::M, r1, W - 62);
            text_fit(f, 46, y + 35, l.detail[i], mtext::S, r2, W - 62);
        } else {
            bool two = l.detail[i][0] && l.kind == LK_SEARCH;
            text_fit(f, 18, y + (two ? 15 : 22), l.name[i], mtext::M, r1, l.kind == LK_CITIES ? W - 140 : W - 36);
            if (l.detail[i][0]) {
                if (two) text_fit(f, 18, y + 29, l.detail[i], mtext::S, r2, W - 36);
                else text_right(f, W - 18, y + 21, l.detail[i], mtext::S, r2);
            }
        }
        if (!on && !down && i + 1 < l.n && l.first + i + 1 != l.sel) f.rect(18, y + RH - 1, W - 36, 1, C_UI_EDGE);
    }
    f.clip_all();
}
inline int list_max_scroll(const List &l, int H)
{
    int m = list_rows_y(l) + all_rows(l) * row_h(l) + 8 - H;
    return m > 0 ? m : 0;
}
// what a tap means on a list: a row (its index in the list), -2 close, -3 on the list but nothing, -1 not on
// it, -4 / -5 the trails / camping tab, -6 / -7 the trails list's more / nearer button
inline int hit_list(const List &l, int x, int y, int W, int scroll)
{
    if (l.kind == LK_NONE) return -1;
    int top = list_top(l);
    if (y < top) return -1;
    int ty = top + (l.kind == LK_SEARCH ? 30 : 28);
    if ((l.flags & LF_BACK || l.kind != LK_CITIES) && x > W - 56 && y < ty + 14) return -2;
    if (l.kind == LK_TRAILS && y >= TABS_Y - 4 && y < TABS_Y + TABS_H + 4) return x < W / 2 ? -4 : -5;
    int ry = list_rows_y(l);
    if (y < ry) return -3;
    int i = (y - ry + scroll) / row_h(l) - lead_rows(l);
    if (i == -1 && lead_rows(l)) return -7;
    if (i == l.n && l.kind == LK_TRAILS && (l.flags & LF_MORE)) return -6;
    return i >= 0 && i < l.n ? l.first + i : -3;
}

// ---------------------------------------------------------------- a trail's card
struct TrailCard {
    MlTrail t;
    char name[64], detail[64], desc[608];
    bool open = false, expanded = false;
};
inline bool trail_unpack(TrailCard &c, const uint8_t *p, int len)
{
    if (len < (int)sizeof(MlTrail)) return false;
    memcpy(&c.t, p, sizeof c.t);
    int k = sizeof(MlTrail);
    auto take = [&](char *out, int cap, int lb) {
        int n = 0;
        if (k + lb <= len) n = lb == 1 ? p[k] : p[k] | p[k + 1] << 8;
        k += lb;
        if (k + n > len) n = len - k > 0 ? len - k : 0;
        int keep = n < cap - 1 ? n : cap - 1;
        memcpy(out, p + k, keep);
        out[keep] = 0;
        k += n;
    };
    take(c.name, sizeof c.name, 1);
    take(c.detail, sizeof c.detail, 1);
    take(c.desc, sizeof c.desc, 2);
    c.open = c.t.id != NO_TRAIL;
    return true;
}
constexpr int CARD_Y = 104;   // the sheet's top (the trail shows above it)
inline int card_top(const TrailCard &c) { return c.expanded ? 0 : CARD_Y; }
// what's on the buttons: the hike state decides (this trail's hike on: its numbers; another's: switch)
inline const char *primary_label(const TrailCard &c, uint8_t hike_state, uint32_t hike_id)
{
    if (c.t.kind == 2) return nullptr;   // a camp: nothing to start
    if (hike_state == HK_ON && hike_id == c.t.id) return "Hike stats";
    if (hike_state == HK_ON) return "Hike this instead";
    return "Start hike";
}
inline void card_chips(Frame &f, const TrailCard &c, int x, int y, int max_x, bool imperial)
{
    char s[24];
    const MlTrail &t = c.t;
    if (t.kind == 2) {   // a camp: what it has
        static const struct { uint16_t bit; const char *s; } C[] = {{1, "Tents"}, {2, "RV"}, {128, "Power"}, {4, "Toilets"}, {16, "Showers"},
                                                                    {8, "Water"}, {256, "Fires"}, {32, "Fee"}, {64, "Free"}, {512, "Dogs"}};
        for (auto &k : C)
            if (t.facil & k.bit) { int w = chip(f, x, y, k.s, max_x); if (!w) break; x += w + 6; }
        return;
    }
    dist_text(s, sizeof s, t.len_m, imperial);
    if (t.flags & 1) strncat(s, " loop", sizeof s - strlen(s) - 1);
    x += chip(f, x, y, s, max_x) + 6;
    char m[20];
    minutes_text(m, sizeof m, t.est_min);
    snprintf(s, sizeof s, "~%s", m);
    int w = chip(f, x, y, s, max_x);
    if (w) x += w + 6;
    static const uint8_t DIFF_BG[4] = {mstyle::C_TRAIL_MARK, mstyle::C_TRAIL_SEL, mstyle::C_WARN, mstyle::C_WARN};
    if (t.diff < 4) {   // how hard, in its colour (white letters)
        static const char *const D[4] = {"Easy", "Moderate", "Hard", "Expert"};
        int dw = mtext::width(mtext::SB, D[t.diff]) + 16;
        if (x + dw <= max_x) {
            round_rect(f, x, y, dw, 22, 11, DIFF_BG[t.diff]);
            text_solid(f, x + dw / 2, y + 15, D[t.diff], mtext::SB, mstyle::C_MARK_EDGE);
            x += dw + 6;
        }
    }
    if (t.surface) chip(f, x, y, t.surface == 1 ? "Paved" : "Dirt", max_x);
}
// pressed: the T_ button under a finger
inline void draw_trail_card(Frame &f, const TrailCard &c, bool imperial, uint8_t hike_state, uint32_t hike_id, int pressed)
{
    using namespace mstyle;
    if (!c.open) return;
    f.clip_all();
    int W = f.w, H = f.h, top = card_top(c);
    if (!c.expanded) {
        round_rect(f, 0, top - 1, W, H - top + 14, 14, C_UI_EDGE);
        round_rect(f, 0, top, W, H - top + 14, 14, C_UI_CARD);
        f.rect(W / 2 - 18, top + 6, 36, 4, C_UI_EDGE);
    } else f.rect(0, 0, W, H, C_UI_CARD);
    int y = top + (c.expanded ? 30 : 32);
    mrender::trail_marker(f, 26, y - 7, c.t.kind == 2 ? mapfmt::P_CAMP : mapfmt::P_TRAIL, 1.15f);
    text_fit(f, 42, y, c.name, mtext::L, R_CARD, W - 42 - 52);
    close_button(f, W - 26, y - 7);
    // where, and how far from here
    char d[96], a[24] = "";
    if (c.t.away_m != 0xFFFF) {
        dist_text(a, sizeof a, c.t.away_m, imperial);
        strncat(a, " away", sizeof a - strlen(a) - 1);
    }
    snprintf(d, sizeof d, "%s%s%s", c.detail, c.detail[0] && a[0] ? "  \x95  " : "", a);
    text_fit(f, 16, y + 18, d, mtext::S, R_CARDDIM, W - 32);
    card_chips(f, c, 16, y + 26, W - 16, imperial);
    const char *pl = primary_label(c, hike_state, hike_id);
    int by = H - 46, bh = 38;
    if (c.expanded) {   // all it says
        const char *s = c.desc;
        int ly = y + 70;
        while (*s && ly < by - 6) {
            const char *next;
            int n = wrap(s, mtext::M, W - 32, &next);
            if (ly + 18 >= by - 6 && *next) {   // the last line there's room for: cut
                char t[160];
                snprintf(t, sizeof t, "%.*s ...", n < 150 ? n : 150, s);
                text_fit(f, 16, ly, t, mtext::M, R_CARD, W - 32);
                break;
            }
            mtext::draw8(f, 16, ly, s, mtext::M, R_CARD, n);
            ly += 18;
            s = next;
        }
    }
    if (pl) {
        int gw = W - 24 - 96 - 8;
        button(f, 12, by, gw, bh, pl, BTN_GREEN, pressed == T_PRIMARY);
        button(f, 12 + gw + 8, by, 96, bh, c.expanded ? "Less" : "More", BTN_GREY, pressed == T_SECONDARY);
    } else button(f, 12, by, W - 24, bh, c.expanded ? "Less" : "More about it", BTN_GREY, pressed == T_SECONDARY);
}
inline int hit_trail_card(const TrailCard &c, int x, int y, int W, int H, uint8_t hike_state, uint32_t hike_id)
{
    if (!c.open) return T_NONE;
    int top = card_top(c);
    if (y < top) return T_NONE;
    int ty = top + (c.expanded ? 30 : 32);
    if (x > W - 56 && y < ty + 12) return T_CLOSE;
    int by = H - 46, bh = 38;
    if (primary_label(c, hike_state, hike_id)) {
        int gw = W - 24 - 96 - 8;
        if (in_box(x, y, 12, by, gw, bh)) return T_PRIMARY;
        if (in_box(x, y, 12 + gw + 8, by, 96, bh)) return T_SECONDARY;
    } else if (in_box(x, y, 12, by, W - 24, bh)) return T_SECONDARY;
    return T_CARD;
}

// a trail's line in the list: "2.4 mi loop  ·  Easy  ·  0.3 mi away"; a camp's: "Park name  ·  1.2 mi away"
inline void row_detail(char *o, int n, const mtrails::Info &in, float away_m, bool imperial)
{
    char a[20], d[20];
    dist_text(a, sizeof a, away_m, imperial);
    if (in.e.kind == mtrails::TK_CAMP) {
        snprintf(o, n, "%s%s%s away", in.detail, in.detail[0] ? "  \x95  " : "", a);
        return;
    }
    dist_text(d, sizeof d, in.e.len_m, imperial);
    snprintf(o, n, "%s%s  \x95  %s  \x95  %s away", d, in.e.flags & mtrails::TF_LOOP ? " loop" : "", mtrails::difficulty(in.e.diff), a);
}

// the view that shows a trail whole between rows y0 and y1 (the map above a card), clear of the controls
inline void fit_track(const uint32_t *pts, int n, int W, int H, int y0, int y1, double *cx, double *cy, float *z)
{
    if (n < 1) return;
    uint32_t x0 = pts[0], x1 = pts[0], t0 = pts[1], t1 = pts[1];
    for (int i = 1; i < n; i++) {
        uint32_t x = pts[i * 2], y = pts[i * 2 + 1];
        x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, t0 = y < t0 ? y : t0, t1 = y > t1 ? y : t1;
    }
    double bw = (double)x1 - x0 + 1, bh = (double)t1 - t0 + 1;
    double zz = 24 + log2(fmin((W - 112) / bw, (y1 - y0 - 24) / bh));
    zz = zz < 11 ? 11 : zz > 17 ? 17 : zz;
    float zf = n == 1 ? 15.5f : (float)(floor(zz * 4) / 4);   // a camp: a point
    double ppu = exp2(zf - 24.0);
    *cx = ((double)x0 + x1) / 2;
    *cy = ((double)t0 + t1) / 2 + (H / 2.0 - (y0 + y1) / 2.0) / ppu;   // its middle at the middle of y0..y1
    *z = zf;
}

// ---------------------------------------------------------------- the trail picked, on the map
// Its line bold in orange on a white edge, the part walked in blue (a hike: up to segment seg, frac of the
// way along it), a green dot where it starts and a dark one where it ends (a loop: the green one alone).
inline void draw_track(Frame &f, const mrender::Renderer &r, const uint32_t *pts, int n, bool hiking, int seg, float frac)
{
    using namespace mstyle;
    if (n < 1) return;
    f.clip_all();
    float w = 4.2f;
    for (int pass = 0; pass < 3; pass++) {
        if (pass == 2 && !hiking) break;
        uint8_t c = pass == 0 ? C_MARK_EDGE : pass == 1 ? C_TRAIL_SEL : C_TRAIL_DONE;
        float ww = pass == 0 ? w + 3.4f : w;
        float ax = 0, ay = 0;
        int last = pass == 2 ? (seg + 1 < n ? seg + 1 : n - 1) : n - 1;
        for (int i = 0; i <= last; i++) {
            float x, y;
            r.to_screen(pts[i * 2], pts[i * 2 + 1], &x, &y);
            if (pass == 2 && i == last) x = ax + (x - ax) * frac, y = ay + (y - ay) * frac;   // part way along the last
            if (i == 0) raster::disc(f, x, y, ww / 2, c);
            else if (fabsf(x - ax) + fabsf(y - ay) < 4000) raster::segment(f, {ax, ay}, {x, y}, ww, c, true);
            ax = x, ay = y;
        }
    }
    float sx, sy, ex, ey;
    r.to_screen(pts[0], pts[1], &sx, &sy);
    r.to_screen(pts[(n - 1) * 2], pts[(n - 1) * 2 + 1], &ex, &ey);
    if (n > 1 && fabsf(ex - sx) + fabsf(ey - sy) > 14) {
        raster::disc(f, ex, ey, 7.5f, C_MARK_EDGE);
        raster::disc(f, ex, ey, 5.5f, C_UI_ICON);
    }
    raster::disc(f, sx, sy, 7.5f, C_MARK_EDGE);
    raster::disc(f, sx, sy, 5.5f, C_TRAIL_MARK);
}

// ---------------------------------------------------------------- a hike
constexpr int HUD_X = 52, HUD_Y = 8, HUD_W = 216, HUD_H = 54;
inline void draw_hud(Frame &f, const MlHike &h, bool imperial, bool pressed)
{
    using namespace mstyle;
    if (h.state != HK_ON) return;
    f.clip_all();
    card(f, HUD_X, HUD_Y, HUD_W, HUD_H, 12, pressed ? C_UI_SEL : C_UI_CARD);
    uint8_t r1 = pressed ? R_SEL : R_CARD, r2 = pressed ? R_SEL : R_CARDDIM;
    bool off = h.flags & HF_OFF_TRAIL;
    float k = h.total_m ? (float)h.along_m / h.total_m : 0;
    char s[48], a[24], b[24];
    snprintf(s, sizeof s, "%d%%", (int)(k * 100 + 0.5f));
    int pw = mtext::width(mtext::SB, s);
    mtext::draw8(f, HUD_X + HUD_W - 10 - pw, HUD_Y + 17, s, mtext::SB, r1);
    if (off) {
        dist_text(a, sizeof a, h.off_m, imperial);
        snprintf(b, sizeof b, "Off the trail: %s", a);
        text_fit(f, HUD_X + 10, HUD_Y + 17, b, mtext::SB, R_WARN, HUD_W - 30 - pw);
    } else text_fit(f, HUD_X + 10, HUD_Y + 17, h.name, mtext::SB, r2, HUD_W - 30 - pw);
    progress_bar(f, HUD_X + 10, HUD_Y + 23, HUD_W - 20, 7, k, off);
    dist_text(a, sizeof a, h.along_m, imperial);
    dist_text(b, sizeof b, h.total_m, imperial);
    snprintf(s, sizeof s, "%s of %s", a, b);
    mtext::draw8(f, HUD_X + 10, HUD_Y + 46, s, mtext::M, r1);
    minutes_text(a, sizeof a, (h.left_s + 59) / 60);
    snprintf(s, sizeof s, "%s left", a);
    text_right(f, HUD_X + HUD_W - 10, HUD_Y + 46, s, mtext::S, r2);
}
inline bool hit_hud(const MlHike &h, int x, int y) { return h.state == HK_ON && in_box(x, y, HUD_X, HUD_Y, HUD_W, HUD_H, 2); }

// every number: under way (with the end), or the summary when done. end_armed: the end button asks again
inline void draw_stats(Frame &f, const MlHike &h, bool imperial, int pressed, bool end_armed)
{
    using namespace mstyle;
    if (h.state == HK_OFF) return;
    f.clip_all();
    int W = f.w, H = f.h;
    f.rect(0, 0, W, H, C_UI_CARD);
    bool done = h.state == HK_DONE;
    char s[64], a[24], b[24];
    if (done) {
        mrender::trail_marker(f, 26, 21, mapfmt::P_TRAIL, 1.15f);
        mtext::draw8(f, 42, 28, "Hike done!", mtext::L, R_CARD);
        text_fit(f, 16, 46, h.name, mtext::S, R_CARDDIM, W - 70);
    } else {
        text_fit(f, 16, 26, h.name, mtext::L, R_CARD, W - 70);
        close_button(f, W - 26, 20);
        float k = h.total_m ? (float)h.along_m / h.total_m : 0;
        progress_bar(f, 16, 36, W - 32, 9, k, h.flags & HF_OFF_TRAIL);
        minutes_text(a, sizeof a, (h.left_s + 59) / 60);
        if (h.flags & HF_CLOCK) {
            day_text(b, sizeof b, h.eta, imperial);
            snprintf(s, sizeof s, "%d%%  \x95  %s left  \x95  done about %s", (int)(k * 100 + 0.5f), a, b);
        } else snprintf(s, sizeof s, "%d%%  \x95  %s left", (int)(k * 100 + 0.5f), a);
        text_fit(f, 16, 62, s, mtext::S, R_CARDDIM, W - 32);
    }
    // the numbers: three by three
    struct Cell { const char *label; char v[24]; } c[9];
    float avg = h.moving_s > 30 ? h.walked_m / 1000.0f / (h.moving_s / 3600.0f) : 0;
    if (done) {
        c[0].label = "Walked", dist_text(c[0].v, 24, h.walked_m, imperial);
        c[1].label = "Time", clock_text(c[1].v, 24, h.elapsed_s);
        c[2].label = "Moving", clock_text(c[2].v, 24, h.moving_s);
        c[3].label = "Avg pace", pace_text(c[3].v, 24, avg, imperial);
        c[4].label = "Avg speed", speed_text(c[4].v, 24, avg, imperial);
        c[5].label = "Top speed", speed_text(c[5].v, 24, h.max_d10 / 10.0f, imperial);
        c[6].label = "Climbed", height_text(c[6].v, 24, h.up_m, imperial);
        c[7].label = "Descended", height_text(c[7].v, 24, h.down_m, imperial);
        c[8].label = "Calories", snprintf(c[8].v, 24, "~%u", (unsigned)h.kcal);
    } else {
        c[0].label = "Walked", dist_text(c[0].v, 24, h.walked_m, imperial);
        c[1].label = "Left", dist_text(c[1].v, 24, h.total_m > h.along_m ? h.total_m - h.along_m : 0, imperial);
        c[2].label = "Time", clock_text(c[2].v, 24, h.elapsed_s);
        c[3].label = "Moving", clock_text(c[3].v, 24, h.moving_s);
        c[4].label = "Pace", pace_text(c[4].v, 24, avg > 0 ? avg : h.pace_d10 / 10.0f, imperial);
        c[5].label = "Speed", speed_text(c[5].v, 24, h.speed_d10 / 10.0f, imperial);
        c[6].label = "Elevation", height_text(c[6].v, 24, h.alt_m, imperial);
        c[7].label = "Climbed", height_text(c[7].v, 24, h.up_m, imperial);
        c[8].label = "Calories", snprintf(c[8].v, 24, "~%u", (unsigned)h.kcal);
    }
    int gx = 12, gy = 72, cw = (W - 24 - 12) / 3, ch = 38;
    for (int i = 0; i < 9; i++) {
        int x = gx + (i % 3) * (cw + 6), y = gy + (i / 3) * (ch + 4);
        round_rect(f, x, y, cw, ch, 8, C_UI_SEL);
        mtext::draw8(f, x + 8, y + 13, c[i].label, mtext::S, R_SEL);
        text_fit(f, x + 8, y + 31, c[i].v, mtext::M, R_SEL, cw - 12);
    }
    int by = H - 44, bh = 36;
    if (done) button(f, 12, by, W - 24, bh, "Done", BTN_GREEN, pressed == T_PRIMARY);
    else {
        int bw = (W - 24 - 8) / 2;
        button(f, 12, by, bw, bh, "Other trail", BTN_GREY, pressed == T_SECONDARY);
        button(f, 12 + bw + 8, by, bw, bh, end_armed ? "Tap to end" : "End hike", BTN_RED, pressed == T_END);
    }
}
inline int hit_stats(const MlHike &h, int x, int y, int W, int H)
{
    if (h.state == HK_OFF) return T_NONE;
    int by = H - 44, bh = 36;
    if (h.state == HK_DONE) return in_box(x, y, 12, by, W - 24, bh) ? T_PRIMARY : T_CARD;
    if (x > W - 56 && y < 36) return T_CLOSE;
    int bw = (W - 24 - 8) / 2;
    if (in_box(x, y, 12, by, bw, bh)) return T_SECONDARY;
    if (in_box(x, y, 12 + bw + 8, by, bw, bh)) return T_END;
    return T_CARD;
}

}  // namespace mapui
