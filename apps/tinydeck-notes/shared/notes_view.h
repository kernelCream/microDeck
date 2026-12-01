// TinyDeck Notes: both screens' drawing (portable: the PC preview draws them too).
//   CYD (320 x 240)       the note in big type, made to be left up on a desk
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
namespace cyd {
constexpr int W = 320, H = 240, MX = 22, TOP = 34, TEXT_W = W - 2 * MX;

inline ntext::Style style()
{
    ntext::Style s;
    s.width = TEXT_W;
    s.raw = false;
    s.after_title = 24;
    return s;
}

struct View {
    const char *text = "";
    int n = 0;
    const ntext::VLine *lines = nullptr;
    int nl = 0, content_h = 0, title_end = 0;
    float scroll = 0;      // pixels
    NState st = {};
    bool cursor_on = false;
    float hints = 0;       // the key hints at the foot, 0..1
    bool have = false;     // a note to show (or the list is empty)
    bool linked = true;
};

inline int max_scroll(const View &v) { int m = v.content_h + 24 - (H - TOP); return m > 0 ? m : 0; }

inline void draw_line(Gfx &g, const View &v, const ntext::VLine &l, int y)
{
    int x = MX + l.x;
    int fh = nfont::height(l.font);
    switch (l.kind) {
        case ntext::K_BLANK: return;
        case ntext::K_TITLE: text(g, x, y, v.text + l.src, l.len, l.font, th::TEXT); return;
        case ntext::K_HEAD: text(g, x, y, v.text + l.src, l.len, l.font, th::TEXT); return;
        case ntext::K_BULLET:
            if (l.first) g.scircle(MX + 7, y + fh / 2 + 1, 2, th::DIM);
            text(g, x, y, v.text + l.src, l.len, l.font, BODY);
            return;
        case ntext::K_TODO:
        case ntext::K_DONE: {
            bool done = l.kind == ntext::K_DONE;
            if (l.first) checkbox(g, MX + 7, y + fh / 2 + 1, done);
            text(g, x, y, v.text + l.src, l.len, l.font, done ? th::FAINT : BODY);
            return;
        }
        default: text(g, x, y, v.text + l.src, l.len, l.font, BODY); return;
    }
}

inline void draw(Gfx &g, const View &v)
{
    g.fill(0, 0, W, H, th::BG);
    const NState &st = v.st;
    // the top line: the date and the time, quiet
    char t1[40], t2[16];
    if (st.now) {
        fmt_date(st.now, t1, sizeof t1);
        fmt_hm(st.now, t2, sizeof t2);
        text(g, MX, 9, t1, nfont::SMALL, th::FAINT);
        int tx = W - MX;
        if (st.battery >= 0 && (st.battery <= 20 || (st.flags & NS_CHARGING))) { battery(g, tx - 18, 12, st.battery, st.flags & NS_CHARGING); tx -= 26; }
        text(g, tx, 9, t2, nfont::SMALL_B, th::DIM, RIGHT);
    }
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
    if (!v.have) {
        text(g, W / 2, 92, "No notes yet", nfont::TITLE, th::TEXT, CENTER);
        text(g, W / 2, 132, "Start typing on the keyboard", nfont::BODY, th::FAINT, CENTER);
        return;
    }
    // the note: drawn between TOP and the bottom, scrolled
    int sy = (int)(v.scroll + 0.5f);
    g.s->setClipRect(0, TOP - g.oy, W, H - TOP);
    bool empty = v.n == 0 || (v.nl == 1 && v.lines[0].len == 0);
    for (int i = 0; i < v.nl; i++) {
        const ntext::VLine &l = v.lines[i];
        int y = TOP + l.y - sy;
        if (y > H || y + 40 < TOP) continue;
        if (empty) break;
        draw_line(g, v, l, y);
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
        if (st.flags & NS_PINNED) {
            int w = nfont::width(nfont::SMALL, meta, (int)strlen(meta));
            g.scircle(MX + w + 10, my + 8, 3, ACC);
        }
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
    // soft edges where there is more
    int ms = max_scroll(v);
    if (sy > 0) fade(g, TOP, TOP + 14, 0.0f, 1.0f);
    if (sy < ms) fade(g, H - 22, H, 1.0f, 0.0f);
    if (ms > 0) {   // where in the note
        int track = H - TOP - 16, th_ = track * (H - TOP) / (v.content_h + 24);
        if (th_ < 18) th_ = 18;
        int ty = TOP + 8 + (track - th_) * sy / ms;
        g.sround(W - 6, ty, 3, th_, 1, th::CARD2);
    }
    // the keys, for a moment after they were used
    if (v.hints > 0.02f) {
        uint16_t c = th::mix(th::BG, th::FAINT, v.hints);
        const char *h = st.mode == NM_EDIT ? "`  done     Tab  list style     Ctrl Enter  tick"
                                           : "type  new note     Enter  open     Tab  pin     Del  delete";
        fade(g, H - 46, H - 30, 1.0f, 1.0f - 0.9f * v.hints);
        fade(g, H - 30, H, 1.0f - 0.9f * v.hints, 1.0f - 0.9f * v.hints);
        text(g, W / 2, H - 20, h, nfont::SMALL, c, CENTER);
    }
    // delete? (the Cardputer asks too)
    if (st.mode == NM_CONFIRM) {
        fade(g, TOP, H, 1.0f - 0.7f, 1.0f - 0.7f);
        g.sround(46, 78, 228, 86, 16, th::CARD);
        text(g, W / 2, 94, "Delete this note?", nfont::HEAD, th::TEXT, CENTER);
        text(g, W / 2, 130, "Enter deletes it     `  keeps it", nfont::SMALL, th::DIM, CENTER);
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
