// TinyDeck Notes: what a note's lines mean and how they wrap. A note is plain text; a few line starts
// give it shape (the same marks work in any text editor):
//     # Heading          - bullet   (or * )          [ ] to do        [x] done   (also "- [ ] ...")
// The first line that isn't blank is the note's title.
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "notes_font.h"

namespace ntext {

enum Kind : uint8_t { K_TEXT, K_HEAD, K_BULLET, K_TODO, K_DONE, K_BLANK, K_TITLE };

// what a source line is, and how many bytes of markup it starts with
inline uint8_t classify(const char *s, int n, int *skip)
{
    *skip = 0;
    int i = 0;
    while (i < n && s[i] == ' ') i++;
    if (i == n) return K_BLANK;
    const char *p = s + i;
    int m = n - i;
    auto starts = [&](const char *pre) { int k = (int)strlen(pre); return m >= k && !memcmp(p, pre, k); };
    if (starts("- [ ] ") || starts("* [ ] ")) { *skip = i + 6; return K_TODO; }
    if (starts("- [x] ") || starts("- [X] ") || starts("* [x] ")) { *skip = i + 6; return K_DONE; }
    if (starts("[ ] ") || (m == 3 && starts("[ ]"))) { *skip = i + (m == 3 ? 3 : 4); return K_TODO; }
    if (starts("[x] ") || starts("[X] ") || (m == 3 && (starts("[x]") || starts("[X]")))) { *skip = i + (m == 3 ? 3 : 4); return K_DONE; }
    if (starts("- ") || starts("* ")) { *skip = i + 2; return K_BULLET; }
    if (starts("\xE2\x80\xA2 ")) { *skip = i + 4; return K_BULLET; }   // a pasted bullet
    if (starts("## ")) { *skip = i + 3; return K_HEAD; }
    if (starts("# ")) { *skip = i + 2; return K_HEAD; }
    return K_TEXT;
}

// one line on screen: a piece of one source line ("paragraph")
struct VLine {
    uint16_t src, len;    // bytes of the text shown on this line (no newline)
    uint16_t para;        // where its source line starts (the line a tap on a checkbox toggles)
    int16_t y, x;         // top (content coordinates) and left of the text
    uint8_t font, kind;
    uint8_t first;        // the first line of its paragraph: the bullet or box is drawn here
};

struct Style {
    int width;            // the text column
    bool raw;             // the editor: every line as typed, one font, nothing hidden
    uint8_t font = nfont::BODY, head = nfont::HEAD, title = nfont::TITLE;
    int lh = 25, lh_head = 28, lh_title = 33;   // line heights
    int indent = 22;      // bullets and boxes hang their text here
    int gap_blank = 12;   // a blank line
    int gap_head = 8;     // above a heading
    int after_title = 0;  // room under the title (for the date line)
};

// wraps [s, s + n) at width w in font f: the byte length of the first line, at a space when it can
inline int wrap(const char *s, int n, int w, int f)
{
    int x = 0, i = 0, brk = -1;
    while (i < n) {
        int k;
        uint32_t cp = nfont::utf8(s + i, n - i, &k);
        int a = nfont::advance(f, cp);
        if (cp == ' ') { brk = i + 1; x += a; i += k; continue; }
        if (x + a > w && i > 0) return brk > 0 ? brk : i;
        x += a;
        i += k;
    }
    return n;
}

// lays the text out; returns the lines used, *height the content's height, *title_end the y under the title
inline int layout(const char *t, int n, const Style &st, VLine *out, int max, int *height, int *title_end = nullptr)
{
    int nl = 0, y = 0;
    bool title_done = st.raw;
    if (title_end) *title_end = 0;
    int ps = 0;
    while (ps <= n && nl < max) {
        int pe = ps;
        while (pe < n && t[pe] != '\n') pe++;
        int skip = 0;
        uint8_t kind = st.raw ? (uint8_t)K_TEXT : classify(t + ps, pe - ps, &skip);
        if (!st.raw && kind == K_BLANK && !title_done) { ps = pe + 1; if (pe >= n) break; continue; }   // blanks before the title
        if (!title_done) { kind = K_TITLE; title_done = true; }
        if (kind == K_BLANK) {
            out[nl++] = {(uint16_t)ps, 0, (uint16_t)ps, (int16_t)y, 0, nfont::SMALL, K_BLANK, 1};
            y += st.gap_blank;
        } else {
            uint8_t f = st.raw ? st.font : kind == K_TITLE ? st.title : kind == K_HEAD ? st.head : st.font;
            int lh = st.raw ? st.lh : kind == K_TITLE ? st.lh_title : kind == K_HEAD ? st.lh_head : st.lh;
            int ind = (kind == K_BULLET || kind == K_TODO || kind == K_DONE) ? st.indent : 0;
            if (kind == K_HEAD && nl > 0) y += st.gap_head;
            int s = ps + skip;
            bool first = true;
            do {
                int k = wrap(t + s, pe - s, st.width - ind, f);
                out[nl++] = {(uint16_t)s, (uint16_t)k, (uint16_t)ps, (int16_t)y, (int16_t)ind, f, kind, (uint8_t)first};
                y += lh;
                s += k;
                first = false;
            } while (s < pe && nl < max);
            if (kind == K_TITLE) { y += st.after_title; if (title_end) *title_end = y; }
        }
        if (pe >= n) break;
        ps = pe + 1;
    }
    if (st.raw && nl < max && n > 0 && t[n - 1] == '\n') {   // the empty last line the cursor can sit on
        out[nl++] = {(uint16_t)n, 0, (uint16_t)n, (int16_t)y, 0, st.font, K_TEXT, 1};
        y += st.lh;
    }
    if (nl == 0 && max > 0) { out[nl++] = {0, 0, 0, 0, 0, st.raw ? st.font : st.title, (uint8_t)(st.raw ? K_TEXT : K_TITLE), 1}; y = st.raw ? st.lh : st.lh_title; }
    *height = y;
    return nl;
}

// the line the cursor is on (the last one starting at or before it)
inline int line_of(const VLine *l, int nl, int cur)
{
    int best = 0;
    for (int i = 0; i < nl; i++)
        if (l[i].src <= cur) best = i;
    return best;
}

// the title and a snippet, for the list (markup taken off)
inline void summary(const char *t, int n, char *title, int tn, char *snip, int sn)
{
    title[0] = snip[0] = 0;
    int ps = 0, got = 0;
    while (ps < n && got < 2) {
        int pe = ps;
        while (pe < n && t[pe] != '\n') pe++;
        int skip;
        uint8_t k = classify(t + ps, pe - ps, &skip);
        if (k != K_BLANK) {
            const char *s = t + ps + skip;
            int len = pe - ps - skip;
            if (got == 0) { snprintf(title, tn, "%.*s", len, s); got = 1; }
            else {
                snprintf(snip, sn, "%s%.*s", k == K_DONE ? "Done: " : "", len, s);
                got = 2;
            }
        }
        ps = pe + 1;
    }
}

inline int words(const char *t, int n)
{
    int w = 0;
    bool in = false;
    for (int i = 0; i < n; i++) {
        bool c = t[i] != ' ' && t[i] != '\n' && t[i] != '\t';
        if (c && !in) w++;
        in = c;
    }
    return w;
}

}  // namespace ntext
