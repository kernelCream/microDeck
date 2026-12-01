// Small drawing pieces both screens use: status glyphs, wrapped text, the clock.
#pragma once
#include "gfx.h"
#include "theme.h"
#include "model.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

inline void wifi_glyph(Gfx &g, int x, int y, int bars, uint16_t on, uint16_t off)   // x,y = bottom centre
{
    for (int k = 0; k < 3; k++) {
        int r = 3 + k * 3;
        g.arc(x, y, r - 2, r, 225, 315, k < bars ? on : off);
    }
    g.scircle(x, y - 1, 1, bars > 0 ? on : off);
}

inline void battery_glyph(Gfx &g, int x, int y, int pct, bool charging)   // x,y = top left, 21 x 10 (a rounded pill)
{
    uint16_t edge = th::mix(th::TEXT, 0, 0.45f);
    uint16_t c = pct < 0 ? th::FAINT : charging ? th::GOOD : pct <= 20 ? th::BAD : th::TEXT;
    g.sround(x, y, 19, 10, 3, edge);
    g.sround(x + 1, y + 1, 17, 8, 2, th::BG);
    g.sround(x + 20, y + 3, 2, 4, 1, edge);
    if (pct > 0) g.sround(x + 2, y + 2, 1 + (int)(14 * pct / 100.0f + 0.5f), 6, 2, c);
}

inline int rssi_bars(int rssi) { return rssi >= -60 ? 3 : rssi >= -72 ? 2 : rssi >= -85 ? 1 : 0; }

// text broken into lines that fit w; returns the lines used
inline int wrap_text(Gfx &g, const char *t, int x, int y, int w, const IFont *f, uint16_t c, int lh, int maxl)
{
    char line[96];
    int n = 0;
    const char *p = t;
    while (*p && n < maxl) {
        int len = 0, last_space = -1;
        while (p[len] && len < 95) {
            memcpy(line, p, len + 1);
            line[len + 1] = 0;
            if (g.textw(line, f) > w) break;
            if (p[len] == ' ') last_space = len;
            len++;
        }
        int take = p[len] && last_space > 0 ? last_space : len;
        if (n == maxl - 1 && p[take]) {   // the last line: an ellipsis if it doesn't all fit
            while (take > 0) {
                memcpy(line, p, take);
                strcpy(line + take, "...");
                if (g.textw(line, f) <= w) break;
                take--;
            }
        } else {
            memcpy(line, p, take);
            line[take] = 0;
        }
        g.text(x, y + n * lh, line, f, c);
        n++;
        p += take;
        while (*p == ' ') p++;
        if (n == maxl) break;
    }
    return n;
}

inline void fmt_clock(const Status &st, char *hm, int n1, char *date, int n2)
{
    if (!st.epoch) { snprintf(hm, n1, "--:--"); if (date) snprintf(date, n2, "set the clock in Settings"); return; }
    time_t t = st.epoch;
    struct tm tm;
    gmtime_r(&t, &tm);   // epoch is already local time
    snprintf(hm, n1, "%02d:%02d", tm.tm_hour, tm.tm_min);
    static const char *const D[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char *const M[12] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    if (date) snprintf(date, n2, "%s %d %s", D[tm.tm_wday], tm.tm_mday, M[tm.tm_mon]);
}
// the short date, for small spaces: "Mon 23 Nov"
inline void fmt_date_short(const Status &st, char *o, int n)
{
    if (!st.epoch) { snprintf(o, n, "No clock yet"); return; }
    time_t t = st.epoch;
    struct tm tm;
    gmtime_r(&t, &tm);
    static const char *const D[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *const M[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    snprintf(o, n, "%s %d %s", D[tm.tm_wday], tm.tm_mday, M[tm.tm_mon]);
}

// a pill-shaped key hint: [key] label
inline int key_hint(Gfx &g, int x, int y, const char *key, const char *label, uint16_t accent)
{
    int kw = g.textw(key, th::f_small()) + 8;
    g.sround(x, y, kw, 13, 6, th::CARD2);
    g.text(x + kw / 2, y + 7, key, th::f_small(), accent, lgfx::middle_center);
    g.text(x + kw + 4, y + 7, label, th::f_small(), th::DIM, lgfx::middle_left);
    return kw + 8 + g.textw(label, th::f_small());
}
