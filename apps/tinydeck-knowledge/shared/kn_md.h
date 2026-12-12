// MicroKnowledge: one Markdown document, laid out and drawn (portable: both chips and the PC use it).
//
// The document is laid out into lines wrapped by the fonts' real advances. A line keeps where it starts
// in the text and the inline style it starts in, so drawing re-reads only the lines on show.
//
// Blocks: # headings, - * + bullets, 1. lists (nested by indent), - [ ] tasks, > quotes, ``` code
// blocks, | tables |, --- rules, blank lines. Inline: **bold**, *italic* / _italic_, `code`, \escapes,
// and links: [text](key) or [[text]] (the key is the text). One source line is one paragraph.
#pragma once
#include "gfx.h"
#include "theme.h"
#include "ai_font.h"
#include <stdint.h>
#include <string.h>
#include <ctype.h>
#include <vector>

namespace kmd {

enum Kind : uint8_t { K_TEXT, K_H1, K_H2, K_H3, K_ITEM, K_QUOTE, K_CODE, K_RULE, K_TROW, K_TSEP };
enum : uint8_t { S_B = 1, S_I = 2, S_C = 4, S_L = 8 };              // inline style
enum : uint8_t { L_FIRST = 1, L_TOP = 2, L_BOT = 4, L_RAW = 8, L_HEAD = 16 };   // FIRST: a paragraph's first line; TOP/BOT: a code block's ends; HEAD: a table's header row

struct Style {
    int width;                                  // the text column
    int body, bold, ital, mono, h1, h2, h3;     // afont ids
    int lead;                                   // extra pixels between lines
    int para;                                   // the gap a blank line makes
    int indent;                                 // per list level
    int code_pad;                               // inside a code block, above and below
    bool center;                                // each line centred (a flash card)
};

struct Line {
    uint32_t off;      // where the line starts in the text
    uint16_t len;
    uint8_t kind;      // Kind
    uint8_t st;        // the inline style it starts in
    int32_t y;         // its top
    uint8_t font;      // the block's font
    uint8_t level;     // list / quote nesting
    uint8_t mlen;      // a list item's marker, just before off (first line only)
    uint8_t flags;     // L_
    int16_t x;         // the text's left edge (in the column)
    int16_t h;         // the line's height
    int16_t w;         // the text's width
    int16_t tab;       // a table whose columns line up: its first column in Layout::cols, -1 none
};

// ---------------------------------------------------------------- reading inline Markdown
// Walks the visible characters of [i, end), consuming the markers as it goes.
struct Scan {
    const char *t;
    int i, end;                           // end: how far it may look ahead (the paragraph)
    uint8_t st;
    bool raw, table;
    int link_close = -1, link_end = -1;   // a link: where its text ends (the ']'), and after its (key) / ']]'
    int link_open = -1;                   // and where it starts (its '['): what names it
    int stop = -1;                        // where the characters it gives end (a line); -1: at end

    Scan(const char *t_, int i_, int end_, uint8_t st_, bool raw_, bool table_) : t(t_), i(i_), end(end_), st(st_), raw(raw_), table(table_) {}

    static bool word(char c) { return isalnum((unsigned char)c) || (unsigned char)c >= 0x80; }

    // a line that starts inside a link's text: where that link closes and where it began
    void resume_link()
    {
        int k = i;
        link_close = -1;
        for (; k + 1 < end; k++) {
            if (t[k] == ']' && (t[k + 1] == '(' || t[k + 1] == ']')) { link_close = k; break; }
        }
        if (link_close < 0) { st &= ~S_L; return; }
        if (t[k + 1] == ']') link_end = k + 2;
        else { int e = k + 2; while (e < end && t[e] != ')') e++; link_end = e < end ? e + 1 : end; }
        int b = i - 1;
        while (b > 0 && t[b] != '[' && t[b] != '\n') b--;
        if (b > 0 && t[b - 1] == '[' && t[link_close + 1] == ']') b--;
        link_open = b;
    }

    // the next visible character: its code point (1: a table's column line), where it starts and how
    // many bytes it takes. False at the end.
    bool next(uint32_t *cp, int *at, int *bytes)
    {
        while (i < end && (stop < 0 || i < stop)) {
            char c = t[i];
            if (raw) break;
            if (st & S_C) {
                if (c == '`') { st &= ~S_C; i++; continue; }
                break;
            }
            if ((st & S_L) && link_close < 0) resume_link();
            if ((st & S_L) && i == link_close) { st &= ~S_L; i = link_end; link_close = link_end = -1; continue; }
            if (c == '\\' && i + 1 < end && ispunct((unsigned char)t[i + 1])) { i++; break; }
            if (c == '`') { st |= S_C; i++; continue; }
            if ((c == '*' || c == '_') && i + 1 < end && t[i + 1] == c) {
                bool prev_w = i > 0 && word(t[i - 1]);
                bool next_sp = i + 2 >= end || t[i + 2] == ' ';
                if (st & S_B) { st &= ~S_B; i += 2; continue; }
                if (!next_sp && (c == '*' || !prev_w)) { st |= S_B; i += 2; continue; }
                break;
            }
            if (c == '*' || c == '_') {
                bool prev_sp = i == 0 || t[i - 1] == ' ', next_sp = i + 1 >= end || t[i + 1] == ' ';
                bool prev_w = i > 0 && word(t[i - 1]), next_w = i + 1 < end && word(t[i + 1]);
                if (st & S_I) {
                    if (!prev_sp && (c == '*' || !next_w)) { st &= ~S_I; i++; continue; }
                } else if (!next_sp && (c == '*' || !prev_w)) {
                    // an opening only if it closes later on the line
                    bool closes = false;
                    for (int k = i + 1; k < end; k++) if (t[k] == c && t[k - 1] != ' ' && (k + 1 >= end || t[k + 1] != c)) { closes = true; break; }
                    if (closes) { st |= S_I; i++; continue; }
                }
                break;
            }
            if (c == '[' && !(st & S_L)) {
                if (i + 1 < end && t[i + 1] == '[') {   // [[text]]
                    int k = i + 2;
                    while (k + 1 < end && !(t[k] == ']' && t[k + 1] == ']') && t[k] != '[') k++;
                    if (k + 1 < end && t[k] == ']' && k > i + 2) { st |= S_L; link_open = i; link_close = k; link_end = k + 2; i += 2; continue; }
                } else {   // [text](key): the text, underlined; the key is left out
                    int k = i + 1;
                    while (k + 1 < end && t[k] != ']') k++;
                    if (k + 1 < end && t[k + 1] == '(') {
                        int e = k + 2;
                        while (e < end && t[e] != ')' && t[e] != ' ') e++;
                        if (e < end && t[e] == ')') { st |= S_L; link_open = i; link_close = k; link_end = e + 1; i++; continue; }
                    }
                }
            }
            break;
        }
        if (i >= end || (stop >= 0 && i >= stop)) return false;
        *at = i;
        if (table && !(st & S_C) && t[i] == '|') { *cp = 1; *bytes = 1; i++; return true; }
        int k;
        *cp = afont::utf8(t + i, end - i, &k);
        *bytes = k;
        i += k;
        return true;
    }
};

// a link's key, from where it starts: [text](key) or [[key]]
inline bool link_key(const char *t, int n, int open, int *a, int *b)
{
    if (open < 0 || open >= n || t[open] != '[') return false;
    if (open + 1 < n && t[open + 1] == '[') {
        int k = open + 2;
        while (k + 1 < n && !(t[k] == ']' && t[k + 1] == ']') && t[k] != '\n') k++;
        if (k + 1 >= n || t[k] != ']') return false;
        *a = open + 2, *b = k;
        return true;
    }
    int k = open + 1;
    while (k + 1 < n && t[k] != ']' && t[k] != '\n') k++;
    if (k + 1 >= n || t[k + 1] != '(') return false;
    int e = k + 2;
    while (e < n && t[e] != ')' && t[e] != '\n') e++;
    if (e >= n || t[e] != ')') return false;
    *a = k + 2, *b = e;
    return true;
}

inline int font_for(const Style &s, int base, uint8_t st, uint8_t kind)
{
    if (kind == K_CODE) return s.mono;
    if (st & S_C) return s.mono;
    if (kind == K_H1 || kind == K_H2 || kind == K_H3) return base;
    if (st & S_B) return s.bold;
    if (st & S_I) return s.ital;
    return base;
}
constexpr int TABLE_SEP = 13;   // a table's column line, with room either side
inline int char_w(const Style &s, int base, uint8_t st, uint8_t kind, uint32_t cp)
{
    if (cp == 1) return TABLE_SEP;
    return afont::advance(font_for(s, base, st, kind), cp);
}

// ---------------------------------------------------------------- the blocks
struct Block { uint8_t kind, level, mlen, font; int skip; bool raw, table; };

inline bool is_rule(const char *s, int n)
{
    int k = 0;
    char c = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] == ' ') continue;
        if (s[i] != '-' && s[i] != '*' && s[i] != '_') return false;
        if (c && s[i] != c) return false;
        c = s[i];
        k++;
    }
    return k >= 3;
}

// what kind of line s is (outside a code block), and how much of its start is markup
inline Block classify(const Style &st, const char *s, int n)
{
    Block b = {K_TEXT, 0, 0, (uint8_t)st.body, 0, false, false};
    int sp = 0;
    while (sp < n && s[sp] == ' ') sp++;
    const char *p = s + sp;
    int m = n - sp;
    if (m >= 3 && is_rule(p, m)) { b.kind = K_RULE; return b; }
    if (m >= 2 && p[0] == '#') {
        int h = 0;
        while (h < m && p[h] == '#') h++;
        if (h <= 6 && h < m && p[h] == ' ') {
            b.kind = h == 1 ? K_H1 : h == 2 ? K_H2 : K_H3;
            b.font = (uint8_t)(h == 1 ? st.h1 : h == 2 ? st.h2 : st.h3);
            b.skip = sp + h + 1;
            return b;
        }
    }
    if (m >= 2 && (p[0] == '-' || p[0] == '*' || p[0] == '+') && p[1] == ' ') {
        b.kind = K_ITEM, b.level = (uint8_t)(sp / 2 > 3 ? 3 : sp / 2), b.mlen = 2, b.skip = sp + 2;
        if (m >= 6 && p[2] == '[' && p[4] == ']' && p[5] == ' ') b.mlen = 6, b.skip = sp + 6;   // a task: - [ ] / - [x]
        return b;
    }
    {
        int d = 0;
        while (d < m && d < 3 && isdigit((unsigned char)p[d])) d++;
        if (d > 0 && d + 1 < m && (p[d] == '.' || p[d] == ')') && p[d + 1] == ' ') {
            b.kind = K_ITEM, b.level = (uint8_t)(sp / 2 > 3 ? 3 : sp / 2), b.mlen = (uint8_t)(d + 2), b.skip = sp + d + 2;
            return b;
        }
    }
    if (m >= 1 && p[0] == '>') {
        b.kind = K_QUOTE, b.level = 1, b.skip = sp + 1 + (m >= 2 && p[1] == ' ');
        return b;
    }
    if (m >= 1 && p[0] == '|') {
        bool sep = true;
        for (int i = 0; i < m; i++) if (!strchr("|-: ", p[i])) { sep = false; break; }
        b.kind = sep ? K_TSEP : K_TROW;
        b.table = true;
        b.skip = sp + 1;
        return b;
    }
    b.skip = sp;
    return b;
}

// ---------------------------------------------------------------- laying out
struct Layout {
    Line *lines = nullptr;
    int max = 0, n = 0;
    int32_t height = 0;
    bool full = false;                   // ran out of lines
    static constexpr int MAX_COLS = 160;
    int16_t cols[MAX_COLS];              // the lined-up tables' column edges (x in the column), each table's run of them
    int ncols = 0;

    // a table starting at line `a` of the text: if its columns fit side by side, where each starts
    // (into cols, returns the first, -1: they don't fit)
    int measure_table(const Style &s, const char *t, int len, int a)
    {
        int16_t w[12] = {0};
        int nc = 0;
        for (int p = a; p < len;) {
            int b = p;
            while (b < len && t[b] != '\n') b++;
            int sp = p;
            while (sp < b && t[sp] == ' ') sp++;
            if (sp >= b || t[sp] != '|') break;
            Block bk = classify(s, t + p, b - p);
            if (bk.kind == K_TROW) {
                int e = b;
                while (e > p + bk.skip && (t[e - 1] == ' ' || t[e - 1] == '|' || t[e - 1] == '\r')) e--;
                bool head = false;
                { int q = b + 1, qb = q; while (qb < len && t[qb] != '\n') qb++; if (q < len) head = classify(s, t + q, qb - q).kind == K_TSEP; }
                Scan sc(t, p + bk.skip, e, 0, false, true);
                uint32_t cp;
                int at, bytes, c = 0, x = 0;
                while (sc.next(&cp, &at, &bytes)) {
                    if (cp == 1) { if (c < 12 && x > w[c]) w[c] = (int16_t)x; c++; x = 0; continue; }
                    x += afont::advance(font_for(s, head ? s.bold : s.body, sc.st, K_TROW), cp);
                }
                if (c < 12 && x > w[c]) w[c] = (int16_t)x;
                if (c + 1 > nc) nc = c + 1;
                // a cell's text that runs into the next column's start: leading spaces are measured, fine
            }
            p = b + 1;
        }
        if (nc < 2 || nc > 12 || ncols + nc > MAX_COLS) return -1;
        int total = 0;
        for (int c = 0; c < nc; c++) total += w[c] + (c ? TABLE_SEP : 0);
        if (total > s.width) return -1;
        int first = ncols, x = 0;
        for (int c = 0; c < nc; c++) { cols[ncols++] = (int16_t)x; x += w[c] + TABLE_SEP; }
        cols[ncols++] = -1;   // the end of this table's columns
        return first;
    }

    Line *add()
    {
        if (n >= max) { full = true; return nullptr; }
        Line *l = &lines[n++];
        memset(l, 0, sizeof *l);
        l->tab = -1;
        return l;
    }

    // one paragraph [a, b), wrapped into lines from y; returns the new y
    int32_t wrap(const Style &s, const char *t, int a, int b, const Block &bk, int x, int w, int32_t y, uint8_t extra_flags)
    {
        int lh = afont::height(bk.font) + s.lead;
        if (bk.kind == K_CODE) lh = afont::height(s.mono) + s.lead - 1;
        int start = a;
        uint8_t st0 = 0;
        bool first_line = true;
        Scan sc(t, a, b, 0, bk.raw, bk.table);
        do {
            sc.i = start;
            sc.st = st0;
            sc.link_close = sc.link_end = -1;
            int xw = 0, brk = -1, brk_end = -1, brk_x = 0, line_w = 0;
            uint8_t brk_st = 0;
            uint32_t cp;
            int at, bytes, line_end = b;
            uint8_t st_end = sc.st;
            bool cut = false;
            while (true) {
                int before = sc.i;
                uint8_t st_before = sc.st;
                if (!sc.next(&cp, &at, &bytes)) { line_end = b; st_end = sc.st; line_w = xw; break; }
                int cw = char_w(s, bk.font, sc.st, bk.kind, cp);
                if (cp == ' ') { brk = at; brk_st = sc.st; brk_end = sc.i; brk_x = xw; }
                if (xw + cw > w && xw > 0) {
                    cut = true;
                    if (brk > start && cp != ' ') { line_end = brk; st_end = brk_st; sc.i = brk_end; line_w = brk_x; }
                    else { line_end = before; st_end = st_before; sc.i = before; line_w = xw; }
                    break;
                }
                xw += cw;
            }
            Line *l = add();
            if (!l) return y;
            l->off = (uint32_t)start;
            l->len = (uint16_t)(line_end - start);
            l->kind = bk.kind;
            l->st = st0;
            l->y = y;
            l->font = bk.font;
            l->level = bk.level;
            l->mlen = first_line ? bk.mlen : 0;
            l->flags = (uint8_t)((first_line ? L_FIRST : 0) | (bk.raw ? L_RAW : 0) | extra_flags);
            l->x = (int16_t)x;
            l->h = (int16_t)lh;
            l->w = (int16_t)line_w;
            y += lh;
            first_line = false;
            if (!cut) break;
            start = sc.i;
            while (start < b && t[start] == ' ' && !bk.raw) start++;
            st0 = st_end;
            extra_flags &= ~L_TOP;
        } while (start < b);
        return y;
    }

    void build(const char *t, int len, const Style &s)
    {
        n = 0;
        ncols = 0;
        full = false;
        int32_t y = 0;
        bool code = false, prev_blank = true, in_table = false;
        int tab = -1;
        int code_start_line = -1;
        for (int a = 0; a < len;) {
            int b = a;
            while (b < len && t[b] != '\n') b++;
            int nxt = b < len ? b + 1 : b;
            const char *p = t + a;
            int pn = b - a;
            if (pn > 0 && p[pn - 1] == '\r') pn--;
            int sp = 0;
            while (sp < pn && p[sp] == ' ') sp++;
            bool fence = pn - sp >= 3 && !strncmp(p + sp, "```", 3);
            if (fence) {
                if (!code) { code = true; y += s.code_pad; code_start_line = n; }
                else {
                    code = false;
                    if (n > code_start_line && code_start_line >= 0) lines[n - 1].flags |= L_BOT;
                    y += s.code_pad + s.para / 2;
                    code_start_line = -1;
                }
                prev_blank = false;
                a = nxt;
                continue;
            }
            if (code) {
                Block bk = {K_CODE, 0, 0, (uint8_t)s.mono, 0, true, false};
                uint8_t f = n == code_start_line ? L_TOP : 0;
                if (pn == 0) {   // an empty line in the code
                    Line *l = add();
                    if (!l) break;
                    l->off = (uint32_t)a, l->kind = K_CODE, l->y = y, l->font = (uint8_t)s.mono, l->flags = (uint8_t)(L_RAW | f);
                    l->x = 8, l->h = (int16_t)(afont::height(s.mono) + s.lead - 1);
                    y += l->h;
                } else y = wrap(s, t, a, a + pn, bk, 8, s.width - 16, y, f);
                a = nxt;
                continue;
            }
            if (sp == pn) {   // a blank line: the gap between paragraphs
                if (!prev_blank) y += s.para;
                prev_blank = true;
                a = nxt;
                continue;
            }
            Block bk = classify(s, p, pn);
            if (bk.table && !in_table) { in_table = true; tab = measure_table(s, t, len, a); }
            if (!bk.table) { in_table = false; tab = -1; }
            int x = 0;
            if (bk.kind == K_RULE) {
                Line *l = add();
                if (!l) break;
                l->off = (uint32_t)a, l->kind = K_RULE, l->y = y, l->h = (int16_t)(s.para + 4);
                y += l->h;
                prev_blank = false;
                a = nxt;
                continue;
            }
            if (bk.kind == K_TSEP) {
                Line *l = add();
                if (!l) break;
                l->off = (uint32_t)a, l->kind = K_TSEP, l->y = y, l->h = 5, l->tab = -1;
                y += 5;
                a = nxt;
                continue;
            }
            if (bk.kind == K_H1 || bk.kind == K_H2 || bk.kind == K_H3) y += prev_blank ? s.para / 2 : s.para;
            if (bk.kind == K_ITEM) {
                int mw = afont::width(s.body, "00.", 3);
                x = bk.level * s.indent + (bk.mlen > 2 && bk.mlen != 6 ? mw + 4 : s.indent);
            }
            if (bk.kind == K_QUOTE) x = 12;
            int e = a + pn;
            if (bk.table) { while (e > a + bk.skip && (t[e - 1] == ' ' || t[e - 1] == '|')) e--; }
            bool head_row = false;
            if (bk.kind == K_TROW) {   // the row above a |---| line is the header
                int q = a + pn;
                while (q < len && t[q] != '\n') q++;
                q++;
                int qb = q;
                while (qb < len && t[qb] != '\n') qb++;
                head_row = q < len && classify(s, t + q, qb - q).kind == K_TSEP;
                if (head_row) bk.font = (uint8_t)s.bold;
            }
            int first_new = n;
            y = wrap(s, t, a + bk.skip, e, bk, x, tab >= 0 ? 30000 : s.width - x, y, head_row ? L_HEAD : 0);
            for (int k = first_new; k < n; k++) lines[k].tab = (int16_t)(bk.kind == K_TROW ? tab : -1);
            if (bk.kind == K_H1 || bk.kind == K_H2) y += 2;
            prev_blank = false;
            a = nxt;
            if (full) break;
        }
        if (code && code_start_line >= 0 && n > code_start_line) { lines[n - 1].flags |= L_BOT; y += s.code_pad; }
        height = y;
    }

    // the line a byte is on (the last that starts at or before it)
    int line_of(uint32_t off) const
    {
        int lo = 0, hi = n - 1, r = 0;
        while (lo <= hi) {
            int m = (lo + hi) / 2;
            if (lines[m].off <= off) { r = m; lo = m + 1; }
            else hi = m - 1;
        }
        return r;
    }
    // the first line whose bottom is below y
    int line_at(int32_t y) const
    {
        int lo = 0, hi = n;
        while (lo < hi) {
            int m = (lo + hi) / 2;
            if (lines[m].y + lines[m].h <= y) lo = m + 1;
            else hi = m;
        }
        return lo;
    }
};

// ---------------------------------------------------------------- a line's pieces
// Each run of text one style, at its x: what drawing, tapping and finding links all walk.
struct Run { int a, b, x, w, font; uint8_t st; int link; };   // link: where its link starts, -1 none

inline int line_end_of_para(const char *t, int n, const Line &l)
{
    int pend = (int)(l.off + l.len);
    while (pend < n && t[pend] != '\n') pend++;
    return pend;
}

// calls f(run) for each run of line l, whose text starts at x (in the column); separators: f with a = -1
template <class F> inline void runs(const Style &s, const char *t, int n, const Line &l, int x, F f, const int16_t *cols = nullptr)
{
    int col = 0;
    const int16_t *tc = cols && l.tab >= 0 ? cols + l.tab : nullptr;
    Scan sc(t, (int)l.off, line_end_of_para(t, n, l), l.st, (l.flags & L_RAW) != 0, l.kind == K_TROW);
    sc.stop = (int)(l.off + l.len);
    uint32_t cp;
    int at, bytes;
    Run r = {-1, -1, x, 0, -1, 0, -1};
    auto flush = [&]() {
        if (r.a < 0) return;
        r.w = afont::width(r.font, t + r.a, r.b - r.a);
        f(r);
        r.x += r.w;
        r.a = -1;
    };
    while (sc.next(&cp, &at, &bytes)) {
        if (cp == 1) {   // a table's column line
            flush();
            if (tc && tc[col + 1] >= 0) {   // lined up: the next column's edge
                col++;
                Run sep = {-1, -1, x + tc[col] - TABLE_SEP, TABLE_SEP, -1, 0, -1};
                f(sep);
                r.x = x + tc[col];
                continue;
            }
            Run sep = {-1, -1, r.x, TABLE_SEP, -1, 0, -1};
            f(sep);
            r.x += TABLE_SEP;
            continue;
        }
        int fo = font_for(s, l.font, sc.st, l.kind);
        int lk = (sc.st & S_L) ? sc.link_open : -1;
        if (r.a >= 0 && (fo != r.font || sc.st != r.st || at != r.b || lk != r.link)) flush();
        if (r.a < 0) { r.a = at; r.font = fo; r.st = sc.st; r.link = lk; }
        r.b = at + bytes;
    }
    flush();
}

inline int line_x(const Style &s, const Line &l) { return s.center ? (s.width - l.w) / 2 : l.x; }

// the links that start on lines [from, to), in order (each once)
inline void links_on(const Style &s, const char *t, int n, const Layout &lay, int from, int to, std::vector<int> &out)
{
    out.clear();
    for (int i = from; i < to && i < lay.n; i++) {
        const Line &l = lay.lines[i];
        if (l.kind == K_RULE || l.kind == K_TSEP) continue;
        runs(s, t, n, l, 0, [&](const Run &r) {
            if (r.link >= 0 && (out.empty() || out.back() != r.link)) {
                for (int k : out) if (k == r.link) return;
                out.push_back(r.link);
            }
        }, lay.cols);
    }
}

// the link under (x, y) in the document's own coordinates (x from the column's left edge), -1 none
inline int link_at(const Style &s, const char *t, int n, const Layout &lay, int x, int32_t y)
{
    int i = lay.line_at(y);
    if (i >= lay.n || lay.lines[i].y > y) return -1;
    const Line &l = lay.lines[i];
    int found = -1, best = 9999;
    runs(s, t, n, l, line_x(s, l), [&](const Run &r) {
        if (r.link < 0) return;
        int d = x < r.x ? r.x - x : x > r.x + r.w ? x - (r.x + r.w) : 0;
        if (d < best && d <= 10) { best = d; found = r.link; }
    }, lay.cols);
    return found;
}

// ---------------------------------------------------------------- drawing
struct Colors {
    uint16_t text, dim, code_bg, code, inline_bg, rule, quote, link, pick_bg;
};
inline Colors colors()
{
    return {th::c565(232, 232, 236), th::c565(150, 150, 158), th::c565(24, 24, 27), th::c565(214, 214, 220), th::c565(44, 44, 48),
            th::c565(60, 60, 64), th::c565(190, 190, 198), th::c565(120, 120, 128), th::c565(58, 58, 64)};
}

// draws a run of text (bytes) in font f at x, y (top of the line box)
inline void text_run(Gfx &g, int x, int y, const char *s, int n, int f, uint16_t c)
{
    if (n <= 0) return;
    char buf[160];
    while (n > 0) {
        int k = n > 159 ? 159 : n;
        memcpy(buf, s, k);
        buf[k] = 0;
        g.s->setFont(afont::get(f));
        g.s->setTextColor(c);
        g.s->setTextDatum(lgfx::top_left);
        g.s->drawString(buf, x, y - g.oy);
        x += afont::width(f, s, k);
        s += k;
        n -= k;
    }
}

// one line, its top at screen row y, its column's left edge at x0; `pick`: the picked link's start
inline void draw_line(Gfx &g, const Style &s, const char *t, int n, const Line &l, int x0, int y, int pick, const int16_t *cols = nullptr)
{
    Colors C = colors();
    if (!g.rows(y - 2, l.h + 4)) return;
    uint16_t base = C.text;
    switch (l.kind) {
        case K_RULE: g.fill(x0, y + l.h / 2 - 1, s.width, 1, C.rule); return;
        case K_TSEP: g.fill(x0, y + 2, s.width, 1, C.rule); return;
        case K_H1: case K_H2: base = th::TEXT; break;
        default: break;
    }
    if (l.kind == K_CODE) {
        int top = (l.flags & L_TOP) ? 4 : 0, bot = (l.flags & L_BOT) ? 4 : 0;
        g.fill(x0, y - top, s.width, l.h + top + bot, C.code_bg);
        base = C.code;
    }
    if (l.kind == K_QUOTE) { g.fill(x0 + 2, y, 2, l.h, C.rule); base = C.quote; }
    int x = x0 + line_x(s, l);
    // a list item's marker
    if (l.kind == K_ITEM && (l.flags & L_FIRST) && l.mlen) {
        const char *mk = t + l.off - l.mlen;
        int ly = y + (afont::height(l.font) - afont::height(s.body)) / 2;
        if (l.mlen == 6) {   // a task box
            bool done = mk[3] == 'x' || mk[3] == 'X';
            int bx = x - s.indent + 1, by = ly + afont::height(s.body) / 2 - 5;
            g.frame(bx, by, 10, 10, 2, C.dim);
            if (done) text_run(g, bx + 1, ly, "\xE2\x9C\x93", 3, s.bold, C.text);
        } else if (l.mlen == 2) {
            int cy = ly + afont::face(s.body).ascent - afont::face(s.body).ascent / 3;
            g.circle(x - s.indent + 4, cy, 2, C.dim);
        } else {
            int k = l.mlen - 1;   // "12." without its space
            text_run(g, x - 4 - afont::width(s.body, mk, k), ly, mk, k, s.body, C.dim);
        }
    }
    runs(s, t, n, l, x, [&](const Run &r) {
        if (r.a < 0) { g.fill(r.x + TABLE_SEP / 2, y, 1, l.h, C.rule); return; }
        int fh = afont::height(r.font);
        bool picked = r.link >= 0 && r.link == pick;
        if (picked) g.fill(r.x - 1, y, r.w + 2, l.h, C.pick_bg);
        else if ((r.st & S_C) && l.kind != K_CODE) g.fill(r.x - 1, y + 1, r.w + 2, fh, C.inline_bg);
        uint16_t c = base;
        if (((r.st & S_B) || (l.flags & L_HEAD)) && l.kind != K_CODE) c = th::TEXT;
        if ((r.st & S_C) && l.kind != K_CODE) c = C.code;
        if (picked) c = th::TEXT;
        text_run(g, r.x, y + (afont::height(l.font) - fh) / 2, t + r.a, r.b - r.a, r.font, c);
        if (r.st & S_L) g.fill(r.x, y + afont::face(r.font).ascent + 2, r.w, 1, picked ? th::TEXT : C.link);
    }, cols);
}

}  // namespace kmd
