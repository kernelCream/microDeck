// MicroKnowledge: drawing helpers both screens use (text in the Ubuntu fonts, fitting, the battery).
// Grey on black; what is picked is white on a lighter grey; colour only for trouble.
#pragma once
#include "gfx.h"
#include "theme.h"
#include "ai_font.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <math.h>

namespace kui {

constexpr uint16_t SEL_BG = th::c565(44, 44, 48);
constexpr uint16_t RULE = th::c565(30, 30, 33);
constexpr uint16_t BAR = th::c565(70, 70, 74);
constexpr uint16_t TRACK = th::c565(36, 36, 40);

enum Align { LEFT, RIGHT, CENTER };
inline void text(Gfx &g, int x, int y, const char *s, int n, int font, uint16_t c, Align a = LEFT)
{
    int h = afont::height(font);
    if (!g.rows(y - 2, h + 4) || n <= 0) return;
    char buf[200];
    if (n > 199) n = 199;
    memcpy(buf, s, n);
    buf[n] = 0;
    g.s->setFont(afont::get(font));
    g.s->setTextColor(c);
    g.s->setTextDatum(a == LEFT ? lgfx::top_left : a == RIGHT ? lgfx::top_right : lgfx::top_center);
    g.s->drawString(buf, x, y - g.oy);
}
inline void text(Gfx &g, int x, int y, const char *s, int font, uint16_t c, Align a = LEFT) { text(g, x, y, s, (int)strlen(s), font, c, a); }
inline int width(int font, const char *s) { return afont::width(font, s, (int)strlen(s)); }

// as much of s as fits in w, with an ellipsis when cut
inline void fit(char *out, int on, const char *s, int font, int w)
{
    int n = (int)strlen(s);
    if (afont::width(font, s, n) <= w) { snprintf(out, on, "%s", s); return; }
    int ell = afont::advance(font, 0x2026), k = 0, x = 0;
    while (k < n) {
        int len;
        int a = afont::advance(font, afont::utf8(s + k, n - k, &len));
        if (x + a + ell > w) break;
        x += a;
        k += len;
    }
    while (k > 0 && s[k - 1] == ' ') k--;
    if (k > on - 5) k = on - 5;
    snprintf(out, on, "%.*s\xE2\x80\xA6", k, s);
}
inline void text_fit(Gfx &g, int x, int y, const char *s, int font, uint16_t c, int w, Align a = LEFT)
{
    char b[200];
    fit(b, sizeof b, s, font, w);
    text(g, x, y, b, font, c, a);
}

inline void fmt_hm(uint32_t t, char *o, int n)
{
    time_t tt = t;
    struct tm tm;
    gmtime_r(&tt, &tm);
    snprintf(o, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
}

inline void battery(Gfx &g, int x, int y, int pct, bool charging)   // x, y: top left, 18 x 9
{
    uint16_t edge = th::FAINT, c = charging ? th::GOOD : pct <= 15 ? th::BAD : th::DIM;
    g.sround(x, y, 16, 9, 3, edge);
    g.sround(x + 1, y + 1, 14, 7, 2, th::BG);
    g.fill(x + 17, y + 3, 1, 3, edge);
    if (pct > 0) g.fill(x + 2, y + 2, 3 + 9 * (pct > 100 ? 100 : pct) / 100, 5, c);
}

// a thin bar: how far along
inline void progress(Gfx &g, int x, int y, int w, int pct, uint16_t c)
{
    g.fill(x, y, w, 2, TRACK);
    if (pct > 0) g.fill(x, y, w * (pct > 100 ? 100 : pct) / 100, 2, c);
}

// a paragraph of plain text wrapped into w from (x, y), at most `max` lines; returns the y after it
inline int para(Gfx &g, int x, int y, int w, const char *s, int font, uint16_t c, int lh, int max)
{
    int n = (int)strlen(s), a = 0, k = 0;
    while (a < n && k < max) {
        int b = a, last = -1, xw = 0;
        while (b < n && s[b] != '\n') {
            int len;
            uint32_t cp = afont::utf8(s + b, n - b, &len);
            int cw = afont::advance(font, cp);
            if (xw + cw > w) break;
            if (cp == ' ') last = b;
            xw += cw;
            b += len;
        }
        if (b < n && s[b] != '\n' && last > a) b = last;
        if (b == a && a < n && s[a] != '\n') { int len; afont::utf8(s + a, n - a, &len); b = a + len; }
        if (k == max - 1 && b < n) {   // the last line it may use: an ellipsis
            char t[200];
            int m = n - a < 190 ? n - a : 190;
            memcpy(t, s + a, m);
            t[m] = 0;
            char *nl = strchr(t, '\n');
            if (nl) *nl = 0;
            text_fit(g, x, y, t, font, c, w);
        } else text(g, x, y, s + a, b - a, font, c);
        y += lh;
        k++;
        a = b;
        while (a < n && (s[a] == ' ' || s[a] == '\n')) a++;
    }
    return y;
}

}  // namespace kui
