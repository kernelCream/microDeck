// TinyDeck Maps: what a finger uses on the CYD, drawn over the map in the 8-bit frame (portable: the PC
// preview draws it too).
//   controls   search (top left); cities, day / night, zoom in / out, back to the pin (down the right)
//   lists      the cities on the card (the whole screen), search results (a sheet over the bottom)
// Cards white by day, dark grey by night; the icons grey, a pressed control a shade darker.
#pragma once
#include "raster.h"
#include "maptext.h"
#include "mapstyle.h"
#include "maplink.h"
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

// ---------------------------------------------------------------- the controls
enum Control { B_NONE = -1, B_SEARCH, B_CITIES, B_NIGHT, B_ZIN, B_ZOUT, B_PIN, B_COUNT };
constexpr int BS = 34, BRAD = 9;   // a button's size and corner (not BR: the chip headers #define it)
struct Box { int x, y, w, h; };
inline Box box_of(int b, int W)
{
    int rx = W - BS - 8;
    switch (b) {
        case B_SEARCH: return {8, 8, BS, BS};
        case B_CITIES: return {rx, 8, BS, BS};
        case B_NIGHT: return {rx, 50, BS, BS};
        case B_ZIN: return {rx, 94, BS, BS};
        case B_ZOUT: return {rx, 94 + BS, BS, BS};
        case B_PIN: return {rx, 180, BS, BS};
        default: return {0, 0, 0, 0};
    }
}

inline void icon(Frame &f, int b, float cx, float cy, bool night, uint8_t bg = mstyle::C_UI_CARD)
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
        case B_PIN:   // where the pin is: a ring and its centre
            raster::disc(f, cx, cy, 7.5f, I);
            raster::disc(f, cx, cy, 5.5f, C_UI_CARD);
            raster::disc(f, cx, cy, 2.6f, I);
            break;
    }
}

// pressed: the control under the finger (drawn a shade darker)
inline void draw_controls(Frame &f, bool night, bool have_pin, int pressed)
{
    using namespace mstyle;
    f.clip_all();
    for (int b = 0; b < B_COUNT; b++) {
        if (b == B_ZOUT) continue;   // with B_ZIN: one card for both
        if (b == B_PIN && !have_pin) continue;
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
        icon(f, b, x.x + BS / 2.0f, x.y + BS / 2.0f, night, pressed == b ? C_UI_SEL : C_UI_CARD);
    }
}
// the control a finger at (x, y) means (a little bigger than drawn: easier to hit)
inline int hit_control(int x, int y, int W, bool have_pin)
{
    for (int b = 0; b < B_COUNT; b++) {
        if (b == B_PIN && !have_pin) continue;
        Box o = box_of(b, W);
        if (x >= o.x - 6 && x < o.x + o.w + 6 && y >= o.y - (b == B_ZOUT ? 0 : 6) && y < o.y + o.h + (b == B_ZIN ? 0 : 6)) return b;
    }
    return B_NONE;
}

// ---------------------------------------------------------------- the lists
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
inline int list_top(const List &l) { return l.kind == LK_SEARCH ? SHEET_Y : 0; }
inline int list_rows_y(const List &l) { return list_top(l) + (l.kind == LK_SEARCH ? 44 : 48); }
constexpr int ROW_H = 34;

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

// a list over the map; scroll: px the rows are moved up; pressed: the row under the finger (-1 none)
inline void draw_list(Frame &f, const List &l, int scroll, int pressed)
{
    using namespace mstyle;
    if (l.kind == LK_NONE) return;
    f.clip_all();
    int top = list_top(l), W = f.w, H = f.h;
    if (l.kind == LK_SEARCH) {
        round_rect(f, 0, top - 1, W, H - top + 14, 14, C_UI_EDGE);
        round_rect(f, 0, top, W, H - top + 14, 14, C_UI_CARD);
        f.rect(W / 2 - 18, top + 6, 36, 4, C_UI_EDGE);   // the sheet's grip
    } else f.rect(0, 0, W, H, C_UI_CARD);
    // the header: what this is, and a close button
    const char *title = l.kind == LK_CITIES ? "Maps" : "Search";
    int ty = top + (l.kind == LK_SEARCH ? 30 : 28);
    int x = mtext::draw8(f, 16, ty, title, mtext::L, R_CARD);
    if (l.header[0]) text_fit(f, x + 10, ty, l.header, mtext::M, R_CARDDIM, W - x - 70);
    if (l.flags & LF_BACK || l.kind == LK_SEARCH) {   // close: a round grey button with an x
        float cx = W - 26, cy = ty - 6;
        raster::disc(f, cx, cy, 12, C_UI_SEL);
        raster::segment(f, {cx - 4.5f, cy - 4.5f}, {cx + 4.5f, cy + 4.5f}, 2, C_UI_ICON, true);
        raster::segment(f, {cx - 4.5f, cy + 4.5f}, {cx + 4.5f, cy - 4.5f}, 2, C_UI_ICON, true);
    }
    int ry = list_rows_y(l);
    f.rect(16, ry - 4, W - 32, 1, C_UI_EDGE);
    f.clip(0, ry - 3, W, H);
    if (l.n == 0) {
        const char *m = l.kind == LK_CITIES ? "No maps on the card" : (l.flags & LF_BUSY) ? "Looking..." : l.header[0] ? "Nothing found" : "Type on the Cardputer to search";
        mtext::draw8(f, 16, ry + 22, m, mtext::M, R_CARDDIM);
    }
    for (int i = 0; i < l.n; i++) {
        int y = ry + i * ROW_H - scroll;
        if (y > H || y + ROW_H < ry - 3) continue;
        bool on = l.first + i == l.sel, down = i == pressed;
        if (on || down) round_rect(f, 8, y + 1, W - 16, ROW_H - 2, 9, C_UI_SEL);
        uint8_t r1 = on || down ? R_SEL : R_CARD;
        bool two = l.detail[i][0] && l.kind == LK_SEARCH;
        text_fit(f, 18, y + (two ? 15 : 22), l.name[i], mtext::M, r1, l.kind == LK_CITIES ? W - 140 : W - 36);
        if (l.detail[i][0]) {
            if (two) text_fit(f, 18, y + 29, l.detail[i], mtext::S, on || down ? R_SEL : R_CARDDIM, W - 36);
            else {
                int dw = mtext::width(mtext::S, l.detail[i]);
                mtext::draw8(f, W - 18 - dw, y + 21, l.detail[i], mtext::S, on || down ? R_SEL : R_CARDDIM);
            }
        }
        if (!on && !down && i + 1 < l.n && l.first + i + 1 != l.sel) f.rect(18, y + ROW_H - 1, W - 36, 1, C_UI_EDGE);
    }
    f.clip_all();
}
inline int list_max_scroll(const List &l, int H)
{
    int m = list_rows_y(l) + l.n * ROW_H + 8 - H;
    return m > 0 ? m : 0;
}
// what a tap means on a list: a row (its index in the list), -2 close, -3 on the list but nothing, -1 not on it
inline int hit_list(const List &l, int x, int y, int W, int scroll)
{
    if (l.kind == LK_NONE) return -1;
    int top = list_top(l);
    if (y < top) return -1;
    int ty = top + (l.kind == LK_SEARCH ? 30 : 28);
    if ((l.flags & LF_BACK || l.kind == LK_SEARCH) && x > W - 56 && y < ty + 14) return -2;
    int ry = list_rows_y(l);
    if (y < ry) return -3;
    int i = (y - ry + scroll) / ROW_H;
    return i >= 0 && i < l.n ? l.first + i : -3;
}

}  // namespace mapui
