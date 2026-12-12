// MicroAI: Markdown, laid out and drawn (portable: both screens and the PC preview use it).
//
// A conversation is a list of messages; each is laid out into lines (wrapped by the fonts' real
// advances). A line keeps where it starts in its message's text and the inline style it starts in, so
// drawing re-reads only the lines on show, and an answer that streams in is laid out again from its
// own first line only.
//
// Blocks: # headings, - * + bullets, 1. lists (nested by indent), > quotes, ``` code blocks, | tables |,
// --- rules, blank lines. Inline: **bold**, *italic* / _italic_, `code`, [links](url) (the text only),
// \escapes. One source line is one paragraph (chat answers use a blank line between paragraphs).
#pragma once
#include "gfx.h"
#include "theme.h"
#include "ai_font.h"
#include "ai_link.h"
#include <stdint.h>
#include <string.h>
#include <ctype.h>

namespace amd {

enum Kind : uint8_t {
    K_TEXT, K_H1, K_H2, K_H3, K_ITEM, K_QUOTE, K_CODE, K_RULE, K_TROW, K_TSEP, K_LABEL, K_EMPTY,
};
enum : uint8_t { S_B = 1, S_I = 2, S_C = 4, S_L = 8 };              // inline style
enum : uint8_t { L_FIRST = 1, L_TOP = 2, L_BOT = 4, L_RAW = 8 };     // FIRST: a paragraph's first line; TOP/BOT: a code block's ends

struct Style {
    int width;                                  // the text column
    int body, bold, ital, mono, h1, h2, h3;     // afont ids
    int label;                                  // the "You" / model line above a message
    int lead;                                   // extra pixels between lines
    int para;                                   // the gap a blank line makes
    int msg_gap;                                // between messages
    int indent;                                 // per list level
    int code_pad;                               // inside a code block, above and below
};

struct Line {
    uint32_t off;      // where the line starts in its message's text
    uint16_t len;
    uint8_t kind;      // Kind
    uint8_t st;        // the inline style it starts in
    int32_t y;         // its top, in the whole conversation
    uint8_t font;      // the block's font
    uint8_t level;     // list / quote nesting
    uint8_t mlen;      // a list item's marker, just before off (first line only)
    uint8_t flags;     // L_
    uint8_t msg;       // its message
    uint8_t role;      // AR_
    int16_t x;         // the text's left edge (in the column)
    int16_t h;         // the line's height
};

struct Msg { const char *t; int n; uint8_t role; };

// ---------------------------------------------------------------- reading inline Markdown
// Walks the visible characters of [i, end), consuming the markers as it goes.
struct Scan {
    const char *t;
    int i, end;                           // end: how far it may look ahead (the paragraph)
    uint8_t st;
    bool raw, table;
    int link_close = -1, link_end = -1;   // a link: where its text ends (the ']'), and after its (url)
    int stop = -1;                        // where the characters it gives end (a line); -1: at end

    Scan(const char *t_, int i_, int end_, uint8_t st_, bool raw_, bool table_) : t(t_), i(i_), end(end_), st(st_), raw(raw_), table(table_) {}

    static bool word(char c) { return isalnum((unsigned char)c) || (unsigned char)c >= 0x80; }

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
            if ((st & S_L) && link_close < 0) {   // a line that starts inside a link's text
                for (int k = i; k + 1 < end; k++) if (t[k] == ']' && t[k + 1] == '(') { link_close = k; break; }
                if (link_close >= 0) { int k = link_close + 2; while (k < end && t[k] != ')') k++; link_end = k < end ? k + 1 : end; }
                else st &= ~S_L;
            }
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
                (void)prev_sp, (void)next_w;
                break;
            }
            if (c == '[' && !(st & S_L)) {   // [text](url): the text, underlined; the url is left out
                int k = i + 1;
                while (k + 1 < end && t[k] != ']') k++;
                if (k + 1 < end && t[k + 1] == '(') {
                    int e = k + 2;
                    while (e < end && t[e] != ')' && t[e] != ' ') e++;
                    if (e < end && t[e] == ')') { st |= S_L; link_close = k; link_end = e + 1; i++; continue; }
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
    int first[AI_MSGS_MAX + 1] = {0};    // each message's first line
    int32_t top[AI_MSGS_MAX + 1] = {0};  // and its top
    int32_t height = 0;
    bool full = false;                   // ran out of lines

    Line *add()
    {
        if (n >= max) { full = true; return nullptr; }
        Line *l = &lines[n++];
        memset(l, 0, sizeof *l);
        return l;
    }

    // one paragraph [a, b) of message m, wrapped into lines from y; returns the new y
    int32_t wrap(const Style &s, const char *t, int a, int b, const Block &bk, int x, int w, int32_t y, int msg, uint8_t role, uint8_t extra_flags)
    {
        int lh = afont::height(bk.font) + s.lead;
        if (bk.kind == K_CODE) lh = afont::height(s.mono) + s.lead - 1;
        int start = a;
        uint8_t st0 = 0;
        bool first_line = true;
        Scan sc = {t, a, b, 0, bk.raw, bk.table};
        do {
            // one line from `start`
            sc.i = start;
            sc.st = st0;
            sc.link_close = sc.link_end = -1;
            int xw = 0, brk = -1, brk_end = -1;
            uint8_t brk_st = 0;
            uint32_t cp;
            int at, bytes, line_end = b;
            uint8_t st_end = sc.st;
            bool cut = false;
            while (true) {
                int before = sc.i;
                uint8_t st_before = sc.st;
                if (!sc.next(&cp, &at, &bytes)) { line_end = b; st_end = sc.st; break; }
                int cw = char_w(s, bk.font, sc.st, bk.kind, cp);
                if (cp == ' ' && !(sc.st & S_C) && !bk.raw) { brk = at; brk_st = sc.st; brk_end = sc.i; }
                else if (cp == ' ' && bk.raw) { brk = at; brk_st = sc.st; brk_end = sc.i; }
                if (xw + cw > w && xw > 0) {
                    cut = true;
                    if (brk > start && cp != ' ') { line_end = brk; st_end = brk_st; sc.i = brk_end; }
                    else { line_end = before; st_end = st_before; sc.i = before; }
                    break;
                }
                xw += cw;
                (void)st_before;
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
            l->msg = (uint8_t)msg;
            l->role = role;
            l->x = (int16_t)x;
            l->h = (int16_t)lh;
            y += lh;
            first_line = false;
            if (!cut) break;
            // the next line starts after the spaces at the break
            start = sc.i;
            while (start < b && t[start] == ' ' && !bk.raw) start++;
            st0 = st_end;
            extra_flags &= ~L_TOP;
        } while (start < b);
        return y;
    }

    // lays out messages from `from` on (the ones before keep their lines)
    void build(const Msg *m, int nm, const Style &s, int from)
    {
        if (from < 0) from = 0;
        if (from > nm) from = nm;
        n = first[from];
        int32_t y = top[from];
        full = false;
        for (int k = from; k < nm; k++) {
            first[k] = n;
            top[k] = y;
            const char *t = m[k].t;
            int len = m[k].n;
            uint8_t role = m[k].role;
            // the label above it ("You", the model)
            if (role != AR_NOTE) {
                Line *l = add();
                if (!l) break;
                l->kind = K_LABEL, l->y = y, l->msg = (uint8_t)k, l->role = role, l->font = (uint8_t)s.label;
                l->h = (int16_t)(afont::height(s.label) + 3);
                y += l->h;
            }
            if (len == 0) {   // an answer still to come: room for "Thinking"
                Line *l = add();
                if (!l) break;
                l->kind = K_EMPTY, l->y = y, l->msg = (uint8_t)k, l->role = role, l->font = (uint8_t)s.body;
                l->h = (int16_t)(afont::height(s.body) + s.lead);
                y += l->h;
            }
            bool code = false, prev_blank = true;
            int code_start_line = -1;
            for (int a = 0; a < len;) {
                int b = a;
                while (b < len && t[b] != '\n') b++;
                int nxt = b < len ? b + 1 : b;
                const char *p = t + a;
                int pn = b - a;
                int sp = 0;
                while (sp < pn && p[sp] == ' ') sp++;
                bool fence = role != AR_USER && pn - sp >= 3 && !strncmp(p + sp, "```", 3);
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
                        l->off = (uint32_t)a, l->kind = K_CODE, l->y = y, l->font = (uint8_t)s.mono, l->flags = (uint8_t)(L_RAW | f), l->msg = (uint8_t)k;
                        l->role = role, l->x = 8, l->h = (int16_t)(afont::height(s.mono) + s.lead - 1);
                        y += l->h;
                    } else y = wrap(s, t, a, b, bk, 8, s.width - 16, y, k, role, f);
                    a = nxt;
                    continue;
                }
                if (sp == pn) {   // a blank line: the gap between paragraphs
                    if (!prev_blank) y += s.para;
                    prev_blank = true;
                    a = nxt;
                    continue;
                }
                Block bk;
                if (role == AR_USER || role == AR_NOTE) {
                    bk = {K_TEXT, 0, 0, (uint8_t)(role == AR_NOTE ? s.ital : s.body), 0, true, false};
                } else bk = classify(s, p, pn);
                int x = 0;
                if (bk.kind == K_RULE) {
                    Line *l = add();
                    if (!l) break;
                    l->off = (uint32_t)a, l->kind = K_RULE, l->y = y, l->msg = (uint8_t)k, l->role = role, l->h = (int16_t)(s.para + 4);
                    y += l->h;
                    prev_blank = false;
                    a = nxt;
                    continue;
                }
                if (bk.kind == K_TSEP) {
                    Line *l = add();
                    if (!l) break;
                    l->off = (uint32_t)a, l->kind = K_TSEP, l->y = y, l->msg = (uint8_t)k, l->role = role, l->h = 5;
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
                // a table row loses its closing bar
                int e = b;
                if (bk.table) { while (e > a + bk.skip && (t[e - 1] == ' ' || t[e - 1] == '|')) e--; }
                y = wrap(s, t, a + bk.skip, e, bk, x, s.width - x, y, k, role, 0);
                if (bk.kind == K_H1 || bk.kind == K_H2) y += 2;
                prev_blank = false;
                a = nxt;
                if (full) break;
            }
            if (code && code_start_line >= 0 && n > code_start_line) { lines[n - 1].flags |= L_BOT; y += s.code_pad; }   // still streaming
            y += s.msg_gap;
            if (full) break;
        }
        first[nm] = n;
        top[nm] = y;
        height = y;
    }
};

// ---------------------------------------------------------------- drawing
struct Colors {
    uint16_t text, user, note, label, dim, code_bg, code, inline_bg, rule, quote;
};
inline Colors colors()
{
    return {th::c565(236, 236, 240), th::c565(170, 170, 178), th::c565(140, 140, 148), th::c565(120, 120, 128), th::c565(150, 150, 158),
            th::c565(24, 24, 27), th::c565(214, 214, 220), th::c565(44, 44, 48), th::c565(60, 60, 64), th::c565(190, 190, 198)};
}

// draws a run of text (bytes) in font f at x, y (top of the line box)
inline void run(Gfx &g, int x, int y, const char *s, int n, int f, uint16_t c)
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

// one line, its top at screen row y, its column's left edge at x0
inline void draw_line(Gfx &g, const Style &s, const Msg *m, const Line &l, int x0, int y, const char *model)
{
    Colors C = colors();
    if (!g.rows(y - 2, l.h + 4)) return;
    const char *t = m[l.msg].t;
    uint16_t base = l.role == AR_USER ? C.user : l.role == AR_NOTE ? C.note : C.text;
    switch (l.kind) {
        case K_LABEL: {
            const char *who = l.role == AR_USER ? "You" : model;
            run(g, x0, y, who, (int)strlen(who), l.font, C.label);
            return;
        }
        case K_EMPTY: return;   // the view draws "Thinking" there
        case K_RULE: g.fill(x0, y + l.h / 2 - 1, s.width, 1, C.rule); return;
        case K_TSEP: g.fill(x0, y + 2, s.width, 1, C.rule); return;
        default: break;
    }
    if (l.kind == K_CODE) {
        int top = (l.flags & L_TOP) ? 4 : 0, bot = (l.flags & L_BOT) ? 4 : 0;
        g.fill(x0, y - top, s.width, l.h + top + bot, C.code_bg);
        base = C.code;
    }
    if (l.kind == K_QUOTE) { g.fill(x0 + 2, y, 2, l.h, C.rule); base = C.quote; }
    int x = x0 + l.x;
    // a list item's marker
    if (l.kind == K_ITEM && (l.flags & L_FIRST) && l.mlen) {
        const char *mk = t + l.off - l.mlen;
        int ly = y + (afont::height(l.font) - afont::height(s.body)) / 2;
        if (l.mlen == 6) {   // a task box
            bool done = mk[3] == 'x' || mk[3] == 'X';
            int bx = x - s.indent + 1, by = ly + afont::height(s.body) / 2 - 5;
            g.frame(bx, by, 10, 10, 2, C.dim);
            if (done) run(g, bx + 1, ly, "\xE2\x9C\x93", 3, s.bold, C.text);
        } else if (l.mlen == 2) {
            int cy = ly + afont::face(s.body).ascent - afont::face(s.body).ascent / 3;
            g.circle(x - s.indent + 4, cy, 2, C.dim);
        } else {
            int k = l.mlen - 1;   // "12." without its space
            run(g, x - 4 - afont::width(s.body, mk, k), ly, mk, k, s.body, C.dim);
        }
    }
    // the text, a run at a time
    int pend = (int)(l.off + l.len);   // the paragraph's end: a link or an emphasis may close on a later line
    while (pend < m[l.msg].n && t[pend] != '\n') pend++;
    Scan sc = {t, (int)l.off, pend, l.st, (l.flags & L_RAW) != 0, l.kind == K_TROW};
    sc.stop = (int)(l.off + l.len);
    uint32_t cp;
    int at, bytes;
    int rs = -1, re = -1, rx = x, rf = -1;
    uint8_t rst = 0;
    auto flush = [&]() {
        if (rs < 0) return;
        int w = afont::width(rf, t + rs, re - rs);
        if (rst & S_C && l.kind != K_CODE) g.fill(rx - 1, y + 1, w + 2, afont::height(rf), C.inline_bg);
        uint16_t c = base;
        if (rst & S_B && l.kind != K_CODE) c = l.role == AR_USER ? C.text : th::TEXT;
        if (rst & S_C && l.kind != K_CODE) c = C.code;
        run(g, rx, y + (afont::height(l.font) - afont::height(rf)) / 2, t + rs, re - rs, rf, c);
        if (rst & S_L) g.fill(rx, y + afont::face(rf).ascent + 2, w, 1, C.dim);
        rx += w;
        rs = -1;
    };
    while (sc.next(&cp, &at, &bytes)) {
        if (cp == 1) {   // a table's column line
            flush();
            g.fill(rx + TABLE_SEP / 2, y, 1, l.h, C.rule);
            rx += TABLE_SEP;
            continue;
        }
        int f = font_for(s, l.font, sc.st, l.kind);
        uint8_t st = sc.st;
        if (rs >= 0 && (f != rf || st != rst || at != re)) flush();
        if (rs < 0) { rs = at; rf = f; rst = st; }
        re = at + bytes;
    }
    flush();
}

}  // namespace amd
