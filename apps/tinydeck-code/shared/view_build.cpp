#include "view_build.h"
#include <algorithm>
#include <ctype.h>
#include <string.h>

uint32_t vb_hash(const uint8_t *p, int n)
{
    uint32_t h = 2166136261u;
    while (n--) { h ^= *p++; h *= 16777619u; }
    return h;
}

static int ifind(const std::string &s, const char *q, bool mc, int from)
{
    int n = (int)s.size(), m = (int)strlen(q);
    if (!m) return -1;
    for (int i = from; i + m <= n; i++) {
        int k = 0;
        while (k < m && (mc ? s[i + k] == q[k] : tolower((unsigned char)s[i + k]) == tolower((unsigned char)q[k]))) k++;
        if (k == m) return i;
    }
    return -1;
}

int vb_row(Buffer &b, int r, const ViewOpts &o, uint8_t *out)
{
    CdRow h;
    memset(&h, 0, sizeof h);
    h.row = (uint8_t)r;
    h.sel0 = h.err0 = h.find0 = 0xFF;
    int line = b.top + r;
    if (line >= b.lines()) {
        memcpy(out, &h, sizeof h);
        return sizeof h;
    }
    const std::string &s = b.line(line);
    int hs = b.hs, len = (int)s.size();
    h.lineno = (uint16_t)(line + 1);
    if (line == b.cur.line) h.flags |= RF_CURRENT;
    if (line == b.err_line) h.flags |= b.err_runtime ? (RF_ERROR | RF_RUNLINE) : RF_ERROR;
    int vis = len - hs;
    if (vis < 0) vis = 0;
    h.n = (uint8_t)(vis > CD_COLS ? CD_COLS + 1 : vis);
    // the selection on this row
    if (b.has_sel()) {
        Pos a, e;
        b.range(a, e);
        if (line >= a.line && line <= e.line) {
            int c0 = (line == a.line ? a.col : 0) - hs;
            int c1 = (line == e.line ? e.col : len + 1) - hs;
            if (c0 < 0) c0 = 0;
            if (c1 > CD_COLS) c1 = CD_COLS;
            if (c1 > c0) { h.sel0 = (uint8_t)c0; h.sel1 = (uint8_t)c1; }
        }
    }
    if (line == b.err_line) {
        int c0 = b.err_c0 - hs, c1 = b.err_c1 - hs;
        if (c1 <= c0) c1 = c0 + 1;
        if (c0 < 0) c0 = 0;
        if (c1 > CD_COLS) c1 = CD_COLS;
        if (c1 > c0) { h.err0 = (uint8_t)c0; h.err1 = (uint8_t)c1; }
    }
    if (o.find && o.find[0]) {
        int i = ifind(s, o.find, o.find_case, hs);
        if (i >= 0) {
            int c0 = i - hs, c1 = c0 + (int)strlen(o.find);
            if (c1 > CD_COLS) c1 = CD_COLS;
            if (c0 < CD_COLS) { h.find0 = (uint8_t)c0; h.find1 = (uint8_t)c1; }
        }
    }
    int gi = b.guide_indent(line);
    h.indent = (uint8_t)(gi > 200 ? 200 : gi);
    memcpy(out, &h, sizeof h);
    static uint8_t st[1024];
    if (len < (int)sizeof st) b.lex_styles(line, st);
    else memset(st, ST_TEXT, sizeof st);
    for (int i = 0; i < h.n; i++) {
        char c = s[hs + i];
        out[sizeof h + i] = (uint8_t)c >= 32 ? (uint8_t)c : '?';
        out[sizeof h + h.n + i] = hs + i < (int)sizeof st ? st[hs + i] : ST_TEXT;
    }
    return sizeof h + 2 * h.n;
}

int vb_state(Buffer *b, Buffer *const *tabs, int ntabs, int active, uint8_t mode, const ViewOpts &o, uint8_t errors, uint8_t warnings, uint8_t seq,
             uint8_t *out)
{
    CdState s;
    memset(&s, 0, sizeof s);
    s.mode = mode;
    s.ntabs = (uint8_t)(ntabs > 8 ? 8 : ntabs);
    s.active = (uint8_t)active;
    for (int t = 0; t < s.ntabs; t++) if (tabs[t]->dirty) s.dirty |= 1 << t;
    s.cur_row = s.cur_col = 0xFF;
    s.br_row[0] = s.br_row[1] = s.br_col[0] = s.br_col[1] = 0xFF;
    s.focus = o.focus;
    s.errors = errors;
    s.warnings = warnings;
    s.running = o.running;
    s.seq = seq;
    if (b) {
        s.top = (uint16_t)b->top;
        s.total = (uint16_t)b->lines();
        s.hscroll = (uint8_t)b->hs;
        int r = b->cur.line - b->top, c = b->cur.col - b->hs;
        if (r >= 0 && r < CD_ROWS && c >= 0 && c <= CD_COLS) { s.cur_row = (uint8_t)r; s.cur_col = (uint8_t)c; }
        Pos pa, pb;
        if (!b->has_sel() && b->bracket_pair(&pa, &pb)) {
            Pos p2[2] = {pa, pb};
            for (int k = 0; k < 2; k++) {
                int rr = p2[k].line - b->top, cc = p2[k].col - b->hs;
                if (rr >= 0 && rr < CD_ROWS && cc >= 0 && cc < CD_COLS) { s.br_row[k] = (uint8_t)rr; s.br_col[k] = (uint8_t)cc; }
            }
        }
    }
    memcpy(out, &s, sizeof s);
    int i = sizeof s;
    for (int t = 0; t < s.ntabs; t++) {
        const std::string &n = tabs[t]->name;
        int k = (int)std::min<size_t>(n.size(), 23);
        out[i++] = (uint8_t)k;
        memcpy(out + i, n.data(), k);
        i += k;
    }
    return i;
}

int vb_mini(Buffer &b, uint8_t *out)
{
    int total = b.lines();
    out[0] = 0; out[1] = 0; out[2] = (uint8_t)CD_MINI_H; out[3] = CD_MINI_H >> 8;
    static uint8_t st[1024];
    int last_line = -1;
    uint8_t lw = 0, ls = 0;
    for (int k = 0; k < CD_MINI_H; k++) {
        int line = total <= CD_MINI_H / 2 ? k / 2 : (int)((int64_t)k * total / CD_MINI_H);
        uint8_t w = 0, sty = 0;
        if (line < total) {
            if (line == last_line) { w = lw; sty = ls; }
            else {
                const std::string &s = b.line(line);
                int ind = b.indent_of(line), len = (int)s.size();
                while (len > ind && s[len - 1] == ' ') len--;
                if (len > ind) {
                    int n = std::min(len, (int)sizeof st - 1);
                    b.lex_styles(line, st);
                    int cnt[ST_COUNT] = {0};
                    for (int i = ind; i < n; i++) if (s[i] != ' ' && st[i] < ST_COUNT) cnt[st[i]]++;
                    int best = ST_TEXT;
                    for (int q = 1; q < ST_COUNT; q++) if (cnt[q] > cnt[best] / 2 && cnt[q] >= cnt[best == ST_TEXT ? 0 : best]) best = q;
                    sty = (uint8_t)best;
                    int off = std::min(ind / 4, 10), ln = std::min((len - ind + 3) / 4, 12 - off);
                    if (ln < 1) ln = 1;
                    w = (uint8_t)(off << 4 | ln);
                }
                if (line == b.err_line) sty = 0xFF;
                last_line = line; lw = w; ls = sty;
            }
            // 2 pixels a line when it fits: leave the second blank for a gap
            if (total <= CD_MINI_H / 2 && (k & 1)) w = 0;
        }
        out[4 + 2 * k] = w;
        out[5 + 2 * k] = sty;
    }
    return 4 + 2 * CD_MINI_H;
}
