// TinyDeck Notes: both screens' drawing (portable: the PC preview draws them too).
//   CYD (320 x 240)       the notes to touch: the list, a note in big type, the note being written
//   Cardputer (240 x 135) the list of notes and the editor
// Grey on black; the accent (a warm yellow) only marks what is picked, the cursor and ticked boxes.
#pragma once
#include "gfx.h"
#include "theme.h"
#include "notes_font.h"
#include "notes_text.h"
#include "notes_link.h"
#include <stdio.h>
#include <time.h>

namespace nview {

constexpr uint16_t ACC = th::c565(255, 214, 10);
constexpr uint16_t BODY = th::c565(226, 226, 230);
constexpr uint16_t SOFT = th::c565(190, 190, 196);

// text in one of the notes fonts: n bytes at x, y (top of the line box), datum left / right / centre
enum Align { LEFT, RIGHT, CENTER };
inline void text(Gfx &g, int x, int y, const char *s, int n, int font, uint16_t c, Align a = LEFT)
{
    int h = nfont::height(font);
    if (!g.rows(y - 2, h + 4) || n <= 0) return;
    char buf[256];
    if (n > 255) n = 255;
    memcpy(buf, s, n);
    buf[n] = 0;
    g.s->setFont(nfont::get(font));
    g.s->setTextColor(c);
    g.s->setTextDatum(a == LEFT ? lgfx::top_left : a == RIGHT ? lgfx::top_right : lgfx::top_center);
    g.s->drawString(buf, x, y - g.oy);
}
inline void text(Gfx &g, int x, int y, const char *s, int font, uint16_t c, Align a = LEFT) { text(g, x, y, s, (int)strlen(s), font, c, a); }

// as much of s as fits in w, with an ellipsis when cut
inline void fit(char *out, int on, const char *s, int font, int w)
{
    int n = (int)strlen(s);
    if (nfont::width(font, s, n) <= w) { snprintf(out, on, "%s", s); return; }
    int ell = nfont::advance(font, 0x2026);
    int k = 0, x = 0;
    while (k < n) {
        int len;
        uint32_t cp = nfont::utf8(s + k, n - k, &len);
        int a = nfont::advance(font, cp);
        if (x + a + ell > w) break;
        x += a;
        k += len;
    }
    while (k > 0 && s[k - 1] == ' ') k--;
    snprintf(out, on, "%.*s\xE2\x80\xA6", k, s);
}

// dims rows [y0, y1) of the band toward black, from k0 to k1 (1 = as it is): the soft edge of a scroll
inline void fade(Gfx &g, int y0, int y1, float k0, float k1)
{
    uint16_t *buf = (uint16_t *)g.s->getBuffer();
    if (!buf) return;
    int W = g.s->width(), H = g.s->height();
    for (int y = y0; y < y1; y++) {
        int r = y - g.oy;
        if (r < 0 || r >= H) continue;
        int k = (int)(256 * (k0 + (k1 - k0) * (y - y0) / (float)(y1 - y0)));
        uint16_t *p = buf + r * W;
        for (int x = 0; x < W; x++) {
            uint16_t v = (uint16_t)((p[x] >> 8) | (p[x] << 8));
            if (!v) continue;
            int rr = ((v >> 11) * k) >> 8, gg = (((v >> 5) & 63) * k) >> 8, bb = ((v & 31) * k) >> 8;
            v = (uint16_t)(rr << 11 | gg << 5 | bb);
            p[x] = (uint16_t)((v >> 8) | (v << 8));
        }
    }
}

inline void fmt_hm(uint32_t t, char *o, int n)
{
    time_t tt = t;
    struct tm tm;
    gmtime_r(&tt, &tm);
    snprintf(o, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
}
inline void fmt_date(uint32_t t, char *o, int n)
{
    static const char *const D[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char *const M[12] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    time_t tt = t;
    struct tm tm;
    gmtime_r(&tt, &tm);
    snprintf(o, n, "%s %d %s", D[tm.tm_wday], tm.tm_mday, M[tm.tm_mon]);
}
// when a note changed, said briefly: "14:32", "Yesterday", "Tuesday", "28 Nov", "28 Nov 2025"
inline void fmt_when(uint32_t t, uint32_t now, char *o, int n)
{
    if (!t) { o[0] = 0; return; }
    static const char *const D[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char *const M[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    time_t tt = t;
    struct tm tm;
    gmtime_r(&tt, &tm);
    long days = now ? (long)(now / 86400) - (long)(t / 86400) : 99999;
    if (days == 0) fmt_hm(t, o, n);
    else if (days == 1) snprintf(o, n, "Yesterday");
    else if (days > 1 && days < 7) snprintf(o, n, "%s", D[tm.tm_wday]);
    else if (days >= 0 && days < 300) snprintf(o, n, "%d %s", tm.tm_mday, M[tm.tm_mon]);
    else snprintf(o, n, "%d %s %d", tm.tm_mday, M[tm.tm_mon], tm.tm_year + 1900);
}

inline void battery(Gfx &g, int x, int y, int pct, bool charging)   // x, y: top left, 18 x 9
{
    uint16_t edge = th::FAINT, c = charging ? th::GOOD : pct <= 15 ? th::BAD : th::DIM;
    g.sround(x, y, 16, 9, 3, edge);
    g.sround(x + 1, y + 1, 14, 7, 2, th::BG);
    g.fill(x + 17, y + 3, 1, 3, edge);
    if (pct > 0) g.fill(x + 2, y + 2, 3 + 9 * (pct > 100 ? 100 : pct) / 100, 5, c);
}

// a checkbox: a ring, filled in when ticked
inline void checkbox(Gfx &g, int cx, int cy, bool done, int r = 7)
{
    if (done) {
        g.scircle(cx, cy, r, ACC);
        text(g, cx, cy - nfont::height(nfont::SMALL_B) / 2, "\xE2\x9C\x93", nfont::SMALL_B, th::BG, CENTER);   // a tick
    } else {
        g.scircle(cx, cy, r, th::FAINT);
        g.scircle(cx, cy, r - 1, th::BG);
    }
}

// ================================================================ the CYD
// Three pages, all to touch: the list of notes (tap one to read it, + for a new one), a note in big type
// (tap a box to tick it, tap the text to write there; pin, delete and write in the bar), and the note being
// written (tap to put the cursor there; to do, bullet and heading for its line; Done). The controls and
// the rows are laid out once (box, row_at) for both the drawing and the finger, so the two always agree.
namespace cyd {
constexpr int W = 320, H = 240, MX = 22, BAR = 42, TOP = BAR + 8, TEXT_W = W - 2 * MX;
constexpr int ROW_H = 54;        // a note in the list: a finger and more
constexpr int MAX_ROWS = 256;    // the list this side keeps

inline ntext::Style style()
{
    ntext::Style s;
    s.width = TEXT_W;
    s.raw = false;
    s.after_title = 24;
    return s;
}

// a note in the list (NL_LIST_ROW)
struct ListRow {
    char title[56], snip[56];
    uint32_t mtime;
    uint8_t pinned;
};

enum Page : uint8_t { P_LIST, P_NOTE, P_EDIT };
// what can be tapped: the bar's controls, and the delete dialog's answers
enum Ctl : int8_t { C_NONE = -1, C_BACK, C_NEW, C_PIN, C_DELETE, C_EDIT, C_DONE, C_TODO, C_BULLET, C_HEAD, C_KEEP, C_YES, C_COUNT };
struct Box { int x, y, w, h; };

struct View {
    const char *text = "";
    int n = 0;
    const ntext::VLine *lines = nullptr;
    int nl = 0, content_h = 0, title_end = 0;
    float scroll = 0;      // the note, pixels
    NState st = {};
    bool cursor_on = false;
    float hints = 0;       // the key hints at the foot, 0..1
    bool have = false;     // a note to show (or the list is empty)
    bool linked = true;
    uint8_t page = P_LIST;
    const ListRow *rows = nullptr;
    int nrows = 0;
    float lscroll = 0;     // the list, pixels
    int pressed = C_NONE;  // the control under a finger
    int pressed_row = -1;  // the row under a finger (or tapped, until the Cardputer has it on show)
};

inline int max_scroll(const View &v) { int m = v.content_h + 24 - (H - TOP); return m > 0 ? m : 0; }
inline int list_max_scroll(const View &v) { int m = v.nrows * ROW_H + 8 - (H - BAR); return m > 0 ? m : 0; }

// where each control sits on the page shown (false: not on this page)
inline bool box(const View &v, int c, Box *b)
{
    if (v.st.mode == NM_CONFIRM) {   // the dialog: only its answers
        if (c == C_KEEP) { *b = {40, 138, 120, 46}; return true; }
        if (c == C_YES) { *b = {160, 138, 120, 46}; return true; }
        return false;
    }
    switch (v.page) {
        case P_LIST:
            if (c == C_NEW) { *b = {W - 52, 0, 52, BAR}; return true; }
            return false;
        case P_NOTE:
            switch (c) {
                case C_BACK: *b = {0, 0, 104, BAR}; return true;
                case C_PIN: *b = {W - 156, 0, 52, BAR}; return true;
                case C_DELETE: *b = {W - 104, 0, 52, BAR}; return true;
                case C_EDIT: *b = {W - 52, 0, 52, BAR}; return true;
                default: return false;
            }
        case P_EDIT:
            switch (c) {
                case C_BACK: *b = {0, 0, 104, BAR}; return true;
                case C_TODO: *b = {W - 212, 0, 48, BAR}; return true;
                case C_BULLET: *b = {W - 164, 0, 48, BAR}; return true;
                case C_HEAD: *b = {W - 116, 0, 48, BAR}; return true;
                case C_DONE: *b = {W - 68, 0, 68, BAR}; return true;
                default: return false;
            }
    }
    return false;
}

inline int hit(const View &v, int x, int y)
{
    for (int c = 0; c < C_COUNT; c++) {
        Box b;
        if (box(v, c, &b) && x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) return c;
    }
    return C_NONE;
}

// the list's row under a finger, -1 none
inline int row_at(const View &v, int x, int y)
{
    (void)x;
    if (v.page != P_LIST || v.st.mode == NM_CONFIRM || y < BAR) return -1;
    int i = (y - BAR + (int)(v.lscroll + 0.5f)) / ROW_H;
    return i < v.nrows ? i : -1;
}

// the byte in the note a tap at x, y points at (where the cursor goes): the nearest gap between characters
inline int offset_at(const View &v, int x, int y)
{
    if (v.nl <= 0) return 0;
    int cy = y - TOP + (int)(v.scroll + 0.5f);
    int li = 0;
    for (int i = 0; i < v.nl; i++)
        if (v.lines[i].y <= cy) li = i;
    const ntext::VLine &l = v.lines[li];
    if (li == v.nl - 1 && cy > l.y + nfont::height(l.font) + 8) return v.n;   // under the last line: the end
    if (l.kind == ntext::K_BLANK) return l.src;
    int i = l.src, e = l.src + l.len, px = MX + l.x;
    while (i < e) {
        int k;
        uint32_t cp = nfont::utf8(v.text + i, e - i, &k);
        int a = nfont::advance(l.font, cp);
        if (px + a / 2 > x) break;
        px += a;
        i += k;
    }
    // a wrapped line's last space belongs to the next line: stay before it
    if (i == e && li + 1 < v.nl && v.lines[li + 1].src == e && i > l.src) {
        i--;
        while (i > l.src && ((uint8_t)v.text[i] & 0xC0) == 0x80) i--;
    }
    return i;
}

// the style of the cursor's line (lit in the editor's bar)
inline uint8_t cursor_kind(const View &v)
{
    int c = v.st.cursor > v.n ? v.n : v.st.cursor, ps = c, pe = c, skip;
    while (ps > 0 && v.text[ps - 1] != '\n') ps--;
    while (pe < v.n && v.text[pe] != '\n') pe++;
    return ntext::classify(v.text + ps, pe - ps, &skip);
}

// the bar's little drawings, centred on cx, cy
inline void icon(Gfx &g, int c, int cx, int cy, uint16_t col)
{
    switch (c) {
        case C_NEW:   // a plus
            g.fill(cx - 9, cy - 1, 19, 3, col);
            g.fill(cx - 1, cy - 9, 3, 19, col);
            break;
        case C_BACK:   // a chevron
            g.wline(cx + 3, cy - 8, cx - 4, cy, 2.4f, col);
            g.wline(cx - 4, cy, cx + 3, cy + 8, 2.4f, col);
            break;
        case C_PIN:   // a pushpin (straight strokes as rectangles: exact in any band)
            g.scircle(cx, cy - 4, 6, col);
            g.fill(cx - 1, cy + 1, 2, 10, col);
            break;
        case C_DELETE:   // a bin
            g.fill(cx - 9, cy - 7, 19, 2, col);
            g.fill(cx - 3, cy - 10, 7, 2, col);
            g.fill(cx - 6, cy - 4, 2, 13, col);
            g.fill(cx + 5, cy - 4, 2, 13, col);
            g.fill(cx - 6, cy + 8, 13, 2, col);
            break;
        case C_EDIT:   // a pencil
            g.wline(cx - 5, cy + 5, cx + 7, cy - 7, 4.4f, col);
            g.tri(cx - 10, cy + 10, cx - 8, cy + 3, cx - 3, cy + 8, col);
            break;
        case C_TODO:   // a box
            g.scircle(cx, cy, 8, col);
            g.scircle(cx, cy, 6, th::BG);
            break;
        case C_BULLET:   // a bulleted list
            for (int k = -6; k <= 6; k += 6) {
                g.scircle(cx - 7, cy + k, 2, col);
                g.fill(cx - 2, cy + k - 1, 11, 2, col);
            }
            break;
        case C_HEAD: text(g, cx, cy - nfont::height(nfont::HEAD) / 2, "H", nfont::HEAD, col, CENTER); break;
    }
}

inline void bar_icon(Gfx &g, const View &v, int c, bool on)
{
    Box b;
    if (!box(v, c, &b)) return;
    uint16_t col = v.pressed == c ? th::TEXT : on ? ACC : th::DIM;
    icon(g, c, b.x + b.w / 2, b.y + b.h / 2, col);
}

// "< Notes": back to the list
inline void bar_back(Gfx &g, const View &v)
{
    uint16_t col = v.pressed == C_BACK ? th::TEXT : th::DIM;
    icon(g, C_BACK, 14, BAR / 2, col);
    text(g, 25, BAR / 2 - nfont::height(nfont::BODY) / 2, "Notes", nfont::BODY, col);
}

// soft edges and a thumb where there is more to scroll
inline void scroll_marks(Gfx &g, int y0, int sy, int ms, int content_h)
{
    if (sy > 0) fade(g, y0, y0 + 14, 0.0f, 1.0f);
    if (sy < ms) fade(g, H - 22, H, 1.0f, 0.0f);
    if (ms > 0) {
        int track = H - y0 - 16, th_ = track * (H - y0) / (content_h > 1 ? content_h : 1);
        if (th_ < 18) th_ = 18;
        if (th_ > track) th_ = track;
        int ty = y0 + 8 + (track - th_) * sy / ms;
        g.sround(W - 6, ty, 3, th_, 1, th::CARD2);
    }
}

inline void draw_list(Gfx &g, const View &v)
{
    const NState &st = v.st;
    int ls = (int)(v.lscroll + 0.5f);
    if (!v.nrows) {
        text(g, W / 2, 96, "No notes yet", nfont::TITLE, th::TEXT, CENTER);
        text(g, W / 2, 136, "Tap + or start typing on the keyboard", nfont::SMALL, th::FAINT, CENTER);
    }
    g.s->setClipRect(0, BAR - g.oy, W, H - BAR);
    for (int i = ls / ROW_H; i < v.nrows; i++) {
        int y = BAR + i * ROW_H - ls;
        if (y >= H) break;
        if (!g.rows(y, ROW_H)) continue;
        const ListRow &r = v.rows[i];
        bool on = st.index == i + 1, pressed = v.pressed_row == i;
        if (pressed || on) g.sround(8, y + 3, W - 16, ROW_H - 6, 12, pressed ? th::CARD2 : th::CARD);
        char when[24], t[80];
        fmt_when(r.mtime, st.now, when, sizeof when);
        int ww = nfont::width(nfont::SMALL, when, (int)strlen(when));
        text(g, W - MX, y + 11, when, nfont::SMALL, th::FAINT, RIGHT);
        int tx = MX;
        if (r.pinned) { g.scircle(MX + 3, y + 8 + nfont::height(nfont::BODY) / 2, 3, on ? ACC : th::DIM); tx = MX + 13; }
        fit(t, sizeof t, r.title[0] ? r.title : "Untitled", nfont::BODY, W - MX - ww - 10 - tx);
        text(g, tx, y + 7, t, nfont::BODY, on || pressed ? th::TEXT : SOFT);
        fit(t, sizeof t, r.snip[0] ? r.snip : "No more text", nfont::SMALL, W - 2 * MX);
        text(g, MX, y + 32, t, nfont::SMALL, th::FAINT);
    }
    g.s->clearClipRect();
    scroll_marks(g, BAR, ls, list_max_scroll(v), v.nrows * ROW_H + 8);
    // the bar: the title, how many, the time, a new note
    text(g, MX, BAR / 2 - nfont::height(nfont::HEAD) / 2, "Notes", nfont::HEAD, th::TEXT);
    if (v.nrows) {
        char c[8];
        snprintf(c, sizeof c, "%d", st.count);
        text(g, MX + nfont::width(nfont::HEAD, "Notes", 5) + 8, BAR / 2 - nfont::height(nfont::SMALL) / 2 + 1, c, nfont::SMALL, th::FAINT);
    }
    if (st.now) {
        char t[8];
        fmt_hm(st.now, t, sizeof t);
        text(g, W - 58, BAR / 2 - nfont::height(nfont::SMALL_B) / 2, t, nfont::SMALL_B, th::DIM, RIGHT);
    }
    bar_icon(g, v, C_NEW, false);
}

// the note, laid out big (below the bar), and the cursor while writing
inline void draw_note(Gfx &g, const View &v)
{
    const NState &st = v.st;
    int sy = (int)(v.scroll + 0.5f);
    g.s->setClipRect(0, BAR - g.oy, W, H - BAR);
    bool empty = v.n == 0 || (v.nl == 1 && v.lines[0].len == 0);
    for (int i = 0; i < v.nl; i++) {
        const ntext::VLine &l = v.lines[i];
        int y = TOP + l.y - sy;
        if (y > H || y + 40 < BAR) continue;
        if (empty) break;
        int x = MX + l.x, fh = nfont::height(l.font);
        switch (l.kind) {
            case ntext::K_BLANK: break;
            case ntext::K_TITLE:
            case ntext::K_HEAD: text(g, x, y, v.text + l.src, l.len, l.font, th::TEXT); break;
            case ntext::K_BULLET:
                if (l.first) g.scircle(MX + 7, y + fh / 2 + 1, 2, th::DIM);
                text(g, x, y, v.text + l.src, l.len, l.font, BODY);
                break;
            case ntext::K_TODO:
            case ntext::K_DONE: {
                bool done = l.kind == ntext::K_DONE;
                if (l.first) checkbox(g, MX + 7, y + fh / 2 + 1, done);
                text(g, x, y, v.text + l.src, l.len, l.font, done ? th::FAINT : BODY);
                break;
            }
            default: text(g, x, y, v.text + l.src, l.len, l.font, BODY); break;
        }
    }
    if (empty) text(g, MX, TOP - sy, st.mode == NM_EDIT ? "New note" : "Empty note", nfont::TITLE, th::FAINT);
    // under the title: when it changed, how long it is
    {
        char meta[64], when[24];
        if (st.mtime) {
            fmt_when(st.mtime, st.now, when, sizeof when);
            if (st.now && st.now / 86400 == st.mtime / 86400) snprintf(meta, sizeof meta, "Today %s  \xC2\xB7  %d word%s", when, st.words, st.words == 1 ? "" : "s");
            else snprintf(meta, sizeof meta, "%s  \xC2\xB7  %d word%s", when, st.words, st.words == 1 ? "" : "s");
        } else if (st.flags & NS_SAVED) snprintf(meta, sizeof meta, "%d word%s", st.words, st.words == 1 ? "" : "s");
        else snprintf(meta, sizeof meta, "Not saved yet");
        int my = TOP + (empty ? 33 : v.title_end - 24) + 2 - sy;
        text(g, MX, my, meta, nfont::SMALL, th::FAINT);
    }
    // the cursor
    if (st.mode == NM_EDIT && v.cursor_on && !empty) {
        int li = ntext::line_of(v.lines, v.nl, st.cursor);
        const ntext::VLine &l = v.lines[li];
        int c = st.cursor < l.src ? l.src : st.cursor > l.src + l.len ? l.src + l.len : st.cursor;
        int x = MX + l.x + nfont::width(l.font, v.text + l.src, c - l.src);
        int fh = nfont::height(l.font);
        int y = TOP + l.y - sy;
        if (l.kind == ntext::K_BLANK) fh = nfont::height(nfont::BODY), x = MX;
        g.fill(x, y + 1, 2, fh - 1, ACC);
    } else if (st.mode == NM_EDIT && v.cursor_on && empty) {
        g.fill(MX, TOP + 1 - sy, 2, nfont::height(nfont::TITLE) - 1, ACC);
    }
    g.s->clearClipRect();
    scroll_marks(g, BAR, sy, max_scroll(v), v.content_h + 24);
}

inline void draw(Gfx &g, const View &v)
{
    g.fill(0, 0, W, H, th::BG);
    const NState &st = v.st;
    if (!v.linked) {
        text(g, W / 2, 104, "TinyDeck Notes", nfont::TITLE, th::TEXT, CENTER);
        text(g, W / 2, 142, "waiting for the Cardputer", nfont::SMALL, th::FAINT, CENTER);
        return;
    }
    if (st.mode == NM_NOSD) {
        text(g, W / 2, 96, "No microSD card", nfont::TITLE, th::TEXT, CENTER);
        text(g, W / 2, 136, "Notes are kept in /notes on the card.", nfont::SMALL, th::FAINT, CENTER);
        return;
    }
    if (v.page == P_LIST && st.mode != NM_CONFIRM) { draw_list(g, v); return; }
    draw_note(g, v);
    // the bar
    bar_back(g, v);
    if (v.page == P_EDIT) {
        uint8_t k = cursor_kind(v);
        bar_icon(g, v, C_TODO, k == ntext::K_TODO || k == ntext::K_DONE);
        bar_icon(g, v, C_BULLET, k == ntext::K_BULLET);
        bar_icon(g, v, C_HEAD, k == ntext::K_HEAD);
        Box b;
        box(v, C_DONE, &b);
        text(g, b.x + b.w / 2, BAR / 2 - nfont::height(nfont::BODY) / 2, "Done", nfont::BODY, v.pressed == C_DONE ? ACC : th::TEXT, CENTER);
    } else {
        if (st.now) {
            char t[8];
            fmt_hm(st.now, t, sizeof t);
            int tx = 124;
            text(g, tx, BAR / 2 - nfont::height(nfont::SMALL_B) / 2, t, nfont::SMALL_B, th::FAINT, CENTER);
            if (st.battery >= 0 && (st.battery <= 20 || (st.flags & NS_CHARGING))) battery(g, tx + 21, BAR / 2 - 5, st.battery, st.flags & NS_CHARGING);
        }
        bar_icon(g, v, C_PIN, st.flags & NS_PINNED);
        bar_icon(g, v, C_DELETE, false);
        bar_icon(g, v, C_EDIT, false);
    }
    // the keys, for a moment after they were used
    if (v.hints > 0.02f && st.mode != NM_CONFIRM) {
        uint16_t c = th::mix(th::BG, th::FAINT, v.hints);
        const char *h = st.mode == NM_EDIT ? "`  done     Tab  list style     Ctrl Enter  tick"
                                           : "type  new note     Enter  write     Tab  pin     Del  delete";
        fade(g, H - 46, H - 30, 1.0f, 1.0f - 0.9f * v.hints);
        fade(g, H - 30, H, 1.0f - 0.9f * v.hints, 1.0f - 0.9f * v.hints);
        text(g, W / 2, H - 20, h, nfont::SMALL, c, CENTER);
    }
    // delete? (the Cardputer asks too)
    if (st.mode == NM_CONFIRM) {
        fade(g, 0, H, 0.3f, 0.3f);
        g.sround(40, 58, 240, 126, 16, th::CARD);
        text(g, W / 2, 72, "Delete this note?", nfont::HEAD, th::TEXT, CENTER);
        char title[64], snip[8], t[64];
        ntext::summary(v.text, v.n < 400 ? v.n : 400, title, sizeof title, snip, sizeof snip);
        fit(t, sizeof t, title[0] ? title : "Untitled", nfont::SMALL, 200);
        text(g, W / 2, 104, t, nfont::SMALL, th::DIM, CENTER);
        g.hline(40, 138, 240, th::LINE);
        g.vline(160, 138, 46, th::LINE);
        int ty = 161 - nfont::height(nfont::BODY) / 2;
        text(g, 100, ty, "Keep", nfont::BODY, v.pressed == C_KEEP ? ACC : th::TEXT, CENTER);
        text(g, 220, ty, "Delete", nfont::BODY, v.pressed == C_YES ? th::TEXT : th::BAD, CENTER);
    }
}
}  // namespace cyd

// ================================================================ the Cardputer
namespace cp {
constexpr int W = 240, H = 135;

struct Row {
    char file[48];
    char title[64];
    char snip[64];
    uint32_t mtime;        // local time
    uint8_t pinned;
};

inline void header(Gfx &g, const char *left, int lfont, uint16_t lc, uint32_t now, int battery_pct, bool charging)
{
    text(g, 10, 3, left, lfont, lc);
    int x = W - 9;
    if (battery_pct >= 0) { battery(g, x - 18, 6, battery_pct, charging); x -= 24; }
    if (now) {
        char t[8];
        fmt_hm(now, t, sizeof t);
        text(g, x, 3, t, nfont::SMALL_B, th::DIM, RIGHT);
    }
}

// the list: row 0 makes a new note, the notes follow (pinned first, then the latest)
inline void draw_list(Gfx &g, const Row *rows, int n, int sel, int top, uint32_t now, int battery_pct, bool charging)
{
    g.fill(0, 0, W, H, th::BG);
    char head[24];
    snprintf(head, sizeof head, "Notes");
    header(g, head, nfont::SMALL_B, th::TEXT, now, battery_pct, charging);
    if (n) {
        char c[8];
        snprintf(c, sizeof c, "%d", n);
        text(g, 10 + nfont::width(nfont::SMALL_B, head, (int)strlen(head)) + 6, 3, c, nfont::SMALL, th::FAINT);
    }
    const int Y0 = 21, RH = 38, ROWS = 3;
    for (int r = 0; r < ROWS; r++) {
        int i = top + r;
        if (i > n) break;
        int y = Y0 + r * RH;
        bool on = i == sel;
        if (on) g.sround(4, y, W - 8, RH - 2, 8, th::CARD);
        if (i == 0) {
            uint16_t pc = on ? ACC : th::DIM;
            g.fill(14, y + 17, 11, 2, pc);
            g.fill(18, y + 13, 2, 11, pc);   // a plus
            text(g, 33, y + 4, "New note", nfont::LIST, on ? th::TEXT : SOFT);
            text(g, 33, y + 21, "or just start typing", nfont::SMALL, th::FAINT);
            continue;
        }
        const Row &rw = rows[i - 1];
        char when[24], t[80];
        fmt_when(rw.mtime, now, when, sizeof when);
        int ww = nfont::width(nfont::SMALL, when, (int)strlen(when));
        text(g, W - 12, y + 5, when, nfont::SMALL, th::FAINT, RIGHT);
        int tx = 14;
        if (rw.pinned) { g.scircle(17, y + 13, 3, on ? ACC : th::DIM); tx = 25; }
        fit(t, sizeof t, rw.title[0] ? rw.title : "Untitled", nfont::LIST, W - 12 - ww - 8 - tx);
        text(g, tx, y + 4, t, nfont::LIST, on ? th::TEXT : SOFT);
        fit(t, sizeof t, rw.snip[0] ? rw.snip : "No more text", nfont::SMALL, W - 26);
        text(g, 14, y + 21, t, nfont::SMALL, th::FAINT);
    }
    if (n + 1 > ROWS) {   // where in the list
        int track = H - Y0 - 6, h = track * ROWS / (n + 1);
        if (h < 10) h = 10;
        int y = Y0 + (track - h) * top / (n + 1 - ROWS);
        g.sround(W - 3, y, 2, h, 1, th::CARD2);
    }
}

inline ntext::Style style()
{
    ntext::Style s;
    s.width = W - 20;
    s.raw = true;
    s.font = nfont::EDIT;
    s.lh = 19;
    return s;
}

// the editor: the text as typed, marks in grey, a yellow cursor
inline void draw_edit(Gfx &g, const char *t, int n, const ntext::VLine *l, int nl, int scroll, int cursor, bool cursor_on, const char *title,
                      bool saved, uint32_t now, int battery_pct, bool charging)
{
    g.fill(0, 0, W, H, th::BG);
    char head[64];
    fit(head, sizeof head, title && title[0] ? title : "New note", nfont::SMALL, 150);
    header(g, head, nfont::SMALL, th::DIM, now, battery_pct, charging);
    if (!saved) g.scircle(W - 9 - 24 - 34 - 6, 10, 2, th::FAINT);   // not on the card yet
    const int Y0 = 21, X0 = 10;
    g.s->setClipRect(0, Y0 - 2 - g.oy, W, H - Y0 + 2);
    const ntext::Style st = style();
    int cl = ntext::line_of(l, nl, cursor);
    for (int i = 0; i < nl; i++) {
        int y = Y0 + l[i].y - scroll;
        if (y + st.lh < Y0 - 2 || y > H) continue;
        // the line's marks (# - [ ]) in grey, the rest in white; ticked items dimmed
        int ps = l[i].para, pe = ps;
        while (pe < n && t[pe] != '\n') pe++;
        int skip = 0;
        uint8_t k = ntext::classify(t + ps, pe - ps, &skip);
        int s = l[i].src, e = s + l[i].len, x = X0;
        int m = ps + skip > s ? (ps + skip < e ? ps + skip : e) : s;   // the end of the marks on this line
        if (m > s) {
            text(g, x, y, t + s, m - s, nfont::EDIT, th::FAINT);
            x += nfont::width(nfont::EDIT, t + s, m - s);
        }
        uint16_t c = k == ntext::K_DONE ? th::FAINT : k == ntext::K_HEAD ? th::TEXT : BODY;
        text(g, x, y, t + m, e - m, k == ntext::K_HEAD ? nfont::LIST : nfont::EDIT, c);
        if (i == cl && cursor_on) {
            int cx = X0 + nfont::width(nfont::EDIT, t + s, (cursor < s ? s : cursor > e ? e : cursor) - s);
            if (k == ntext::K_HEAD && cursor > m) cx = x + nfont::width(nfont::LIST, t + m, cursor - m);
            g.fill(cx, y + 1, 2, nfont::height(nfont::EDIT) - 1, ACC);
        }
    }
    if (n == 0) text(g, X0 + 4, Y0, "Write something", nfont::EDIT, th::FAINT);
    g.s->clearClipRect();
}

inline void draw_confirm(Gfx &g, const char *title)
{
    fade(g, 0, H, 0.3f, 0.3f);
    g.sround(18, 28, W - 36, 80, 14, th::CARD);
    text(g, W / 2, 37, "Delete this note?", nfont::LIST, th::TEXT, CENTER);
    char t[64];
    fit(t, sizeof t, title && title[0] ? title : "Untitled", nfont::SMALL, W - 60);
    text(g, W / 2, 58, t, nfont::SMALL, th::DIM, CENTER);
    text(g, W / 2, 82, "Enter delete     `  keep", nfont::SMALL, th::FAINT, CENTER);
}

inline void draw_nosd(Gfx &g, uint32_t now, int battery_pct, bool charging)
{
    g.fill(0, 0, W, H, th::BG);
    header(g, "Notes", nfont::SMALL_B, th::TEXT, now, battery_pct, charging);
    text(g, W / 2, 50, "No microSD card", nfont::LIST, th::TEXT, CENTER);
    text(g, W / 2, 72, "Put one in and restart Notes.", nfont::SMALL, th::FAINT, CENTER);
}
}  // namespace cp

}  // namespace nview
