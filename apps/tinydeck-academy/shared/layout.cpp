#include "layout.h"
#include "metrics.h"
#include "wr.h"
#include <algorithm>
#include <math.h>

namespace lay {

float obj_z = 0.05f;
float obj_w(const Para &q, int off)
{
    const Obj *o = q.obj_at(off);
    return o ? o->w / obj_z : 0;
}
// a character's advance where the paragraph is known (pictures have their own widths)
static inline float adv_q(const Para &q, const ParaFmt &pf, int i, const CharFmt &f, float x)
{
    uint8_t c = (uint8_t)q.t[i];
    if (c == OBJ_CHAR) return obj_w(q, i);
    return advance(pf, c, f, x);
}

int font_px_size(const CharFmt &f)
{
    int s = f.size * 10;
    return f.pos ? s * 58 / 100 : s;
}
int raise_of(const CharFmt &f)
{
    if (f.pos == POS_SUPER) return f.size * 10 * 33 / 100;
    if (f.pos == POS_SUB) return -(f.size * 10 * 8 / 100);
    return 0;
}
static const FaceMetrics &fm(const CharFmt &f) { return FACE_METRICS[face_of(f.fam < 3 ? f.fam : 0, f.bold, f.italic)]; }
float char_w(const CharFmt &f, uint8_t c)
{
    if (c < 0x20) {
        if (c == 1 || c == 2) c = '0';
        else return 0;
    }
    if (f.caps) c = cp_upper(c);
    const FaceMetrics &m = fm(f);
    return (float)m.adv[c - 0x20] * font_px_size(f) / m.upem;
}
void font_metrics(const CharFmt &f, int *asc, int *desc)
{
    const FaceMetrics &m = fm(f);
    int s = font_px_size(f), r = raise_of(f);
    *asc = (m.ascent + m.gap) * s / m.upem + r;   // the line gap above, as LibreOffice does
    *desc = m.descent * s / m.upem - r;
    if (f.pos) {   // the line keeps the room of the full size font
        int fs = f.size * 10;
        *asc = std::max(*asc, (m.ascent + m.gap) * fs / m.upem);
        *desc = std::max(*desc, m.descent * fs / m.upem);
    }
}
int list_indent(const ParaFmt &pf) { return pf.list ? LIST_STEP * (pf.level + 1) : 0; }
std::string list_label(const ParaFmt &pf, int num)
{
    if (pf.list == LS_BULLET) {
        static const char B[3] = {(char)0x95, (char)0x96, (char)0xB7};   // • – ·
        return std::string(1, B[pf.level % 3]);
    }
    if (pf.list == LS_NUMBER) {
        char b[16];
        if (pf.level % 3 == 1) {   // a. b. c.
            int n = num - 1;
            std::string s;
            do { s.insert(s.begin(), (char)('a' + n % 26)); n = n / 26 - 1; } while (n >= 0);
            return s + ".";
        }
        if (pf.level % 3 == 2) {   // i. ii. iii.
            static const char *R[] = {"", "i", "ii", "iii", "iv", "v", "vi", "vii", "viii", "ix"};
            static const char *X[] = {"", "x", "xx", "xxx", "xl", "l", "lx", "lxx", "lxxx", "xc"};
            int n = num % 100;
            return std::string(X[n / 10]) + R[n % 10] + ".";
        }
        snprintf(b, sizeof b, "%d.", num);
        return b;
    }
    return "";
}

// ---------------------------------------------------------------- walking a paragraph's characters
struct Walk {
    const Doc &d;
    const Para &q;
    int ri = 0, rend = 0;
    uint16_t attr = 0;
    CharFmt f;
    Walk(const Doc &dd, const Para &qq) : d(dd), q(qq) { seek(0); }
    void seek(int off)
    {
        ri = 0;
        int pos = 0;
        while (ri < (int)q.runs.size() && pos + q.runs[ri].len <= off && ri + 1 < (int)q.runs.size()) pos += q.runs[ri++].len;
        rend = pos + (q.runs.empty() ? 0 : q.runs[ri].len);
        attr = q.runs.empty() ? 0 : q.runs[ri].attr;
        f = d.char_fmt(q, attr);
    }
    const CharFmt &at(int off)
    {
        if (off >= rend && ri + 1 < (int)q.runs.size()) {
            while (off >= rend && ri + 1 < (int)q.runs.size()) { ri++; rend += q.runs[ri].len; }
            if (q.runs[ri].attr != attr) { attr = q.runs[ri].attr; f = d.char_fmt(q, attr); }
        }
        return f;
    }
};
// the advance of character i that starts at x (twips from the box's left)
float advance(const ParaFmt &pf, uint8_t c, const CharFmt &f, float x)
{
    if (c == '\t') {
        float rel = x - pf.ind_l;
        float next = (floorf(rel / TAB_STEP) + 1) * TAB_STEP;
        if (next - rel < 40) next += TAB_STEP;
        return next - rel;
    }
    if (c == '\n') return 0;
    return char_w(f, c);
}

static void line_heights(const Doc &d, const Para &q, Line &ln, int line_pct)
{
    Walk w(d, q);
    int asc = 0, desc = 0;
    int e = ln.end > ln.start ? ln.end : ln.start + 1;
    if (q.t.empty() || ln.start >= (int)q.t.size()) {
        font_metrics(d.char_fmt(q, q.attr_before(ln.start)), &asc, &desc);
    } else {
        for (int i = ln.start; i < e && i < (int)q.t.size(); i++) {
            int a, b;
            font_metrics(w.at(i), &a, &b);
            if ((uint8_t)q.t[i] == OBJ_CHAR) {
                if (const Obj *o = q.obj_at(i)) {
                    a = std::max(a, (int)((o->h - o->depth + 1) / obj_z));
                    b = std::max(b, (int)((o->depth + 1) / obj_z));
                }
            }
            asc = std::max(asc, a);
            desc = std::max(desc, b);
        }
    }
    int h = asc + desc;
    int lh = h * line_pct / 100;
    ln.asc = asc + (lh - h);   // proportional spacing: the room goes above the text
    ln.desc = desc;
    ln.h = lh;
}

// ---------------------------------------------------------------- lines
static void break_para(const Doc &d, const Para &q, int W)
{
    q.L.clear();
    q.lw = W;
    ParaFmt pf = d.para_fmt(q);
    int li = list_indent(pf);
    int x_first = pf.ind_l + li + (pf.list ? 0 : pf.ind_f), x_rest = pf.ind_l + li;
    int right = W - pf.ind_r;
    Walk w(d, q);
    const std::string &t = q.t;
    int n = (int)t.size(), s = 0;
    bool first = true;
    while (true) {
        Line ln = {};
        ln.start = s;
        int lx = first ? x_first : x_rest;
        int avail = std::max(200, right - lx);
        float x = 0, brk_w = 0;
        int brk = -1, i = s;
        bool forced = false;
        for (; i < n; i++) {
            uint8_t c = t[i];
            if (c == '\n') { i++; forced = true; break; }
            const CharFmt &f = w.at(i);
            float a = adv_q(q, pf, i, f, lx + x);
            if (c == ' ') {
                if (i == s || t[i - 1] != ' ') brk_w = x;
                brk = i + 1;
                x += a;
                continue;
            }
            if (x + a > avail && i > s) {
                if (brk > s) { i = brk; x = brk_w; }
                break;
            }
            if (c == '-' || c == 0x96 || c == 0x97) { x += a; brk = i + 1; brk_w = x; continue; }
            x += a;
        }
        ln.end = i;
        bool last = i >= n;
        // the width without the spaces it ends with
        float width = x;
        if (!forced && !last && brk == i) width = brk_w;
        else {
            int e = forced ? i - 1 : i;
            while (e > s && t[e - 1] == ' ') { e--; width -= char_w(w.at(e), ' '); }
        }
        ln.width = (int)lroundf(width);
        ln.extra = 0;
        int slack = avail - ln.width;
        switch (pf.align) {
            case AL_CENTER: ln.x = lx + slack / 2; break;
            case AL_RIGHT: ln.x = lx + slack; break;
            case AL_JUSTIFY: {
                ln.x = lx;
                if (!last && !forced && slack > 0) {
                    int e = ln.end;
                    while (e > s && t[e - 1] == ' ') e--;
                    int sp = 0;
                    for (int k = s; k < e; k++) if (t[k] == ' ') sp++;
                    if (sp) ln.extra = (float)slack / sp;
                }
                break;
            }
            default: ln.x = lx;
        }
        line_heights(d, q, ln, pf.line);
        q.L.push_back(ln);
        if (last && !(forced && i == n)) break;
        if (forced && i == n) {   // a line break at the very end: an empty line after it
            Line e2 = ln;
            e2.start = e2.end = n;
            e2.width = 0;
            e2.extra = 0;
            e2.x = x_rest;
            q.L.push_back(e2);
            break;
        }
        s = i;
        first = false;
        if (q.L.size() > 20000) break;
    }
    int y = 0;
    for (auto &l : q.L) { l.y = y; y += l.h; }
    q.h = y;
}

int line_of(const Para &q, int off, bool prefer_prev)
{
    int n = (int)q.L.size();
    for (int i = 0; i < n; i++) {
        const Line &l = q.L[i];
        if (off < l.end || i == n - 1) return i;
        if (off == l.end) {
            // at a soft break the cursor goes to the start of the next line
            bool hard = l.end > l.start && q.t[l.end - 1] == '\n';
            if (hard) continue;
            if (!prefer_prev) continue;
            if (i + 1 < n) return i + 1;
            return i;
        }
    }
    return 0;
}
float x_of(const Doc &d, const Para &q, const Line &ln, int off)
{
    ParaFmt pf = d.para_fmt(q);
    Walk w(d, q);
    w.seek(ln.start);
    float x = (float)ln.x;
    for (int i = ln.start; i < off && i < ln.end; i++) {
        uint8_t c = q.t[i];
        if (c == '\n') break;
        x += adv_q(q, pf, i, w.at(i), x);
        if (c == ' ') x += ln.extra;
    }
    return x;
}
int off_at(const Doc &d, const Para &q, const Line &ln, float tx)
{
    ParaFmt pf = d.para_fmt(q);
    Walk w(d, q);
    w.seek(ln.start);
    float x = (float)ln.x;
    int e = ln.end;
    if (e > ln.start && (q.t[e - 1] == '\n' || (e < (int)q.t.size() && e > ln.start && q.t[e - 1] == ' '))) e--;
    for (int i = ln.start; i < e; i++) {
        uint8_t c = q.t[i];
        float a = adv_q(q, pf, i, w.at(i), x) + (c == ' ' ? ln.extra : 0);
        if (tx < x + a / 2) return i;
        x += a;
    }
    return e;
}

// ---------------------------------------------------------------- pages
static void number_lists(const Doc &d)
{
    int cnt[10] = {0};
    bool in_list = false;
    for (auto &q : d.P) {
        ParaFmt pf = d.para_fmt(q);
        if (pf.list == LS_NUMBER) {
            int lv = std::min((int)pf.level, 9);
            if (!in_list) for (int &c : cnt) c = 0;
            cnt[lv]++;
            for (int k = lv + 1; k < 10; k++) cnt[k] = 0;
            q.num = cnt[lv];
            in_list = true;
        } else if (pf.list == LS_BULLET) {
            q.num = 0;
            in_list = true;
        } else {
            q.num = 0;
            in_list = false;
        }
    }
}

static int header_height(const Doc &d, int style)
{
    Para q;
    q.style = (uint8_t)style;
    CharFmt f = d.char_fmt(q, 0);
    int a, b;
    font_metrics(f, &a, &b);
    return a + b + 142;   // its line, and 0.25 cm to the body
}

void run(Doc &d, bool web, int wrap)
{
    Flow &F = d.F;
    const Page &pg = d.page;
    int TW = web ? wrap : pg.w - pg.ml - pg.mr;
    if (TW < 600) TW = 600;
    bool all = F.web != web || F.wrap != TW;
    if (all) { for (auto &q : d.P) q.drop_layout(); d.changed_from = 0; }
    if (!all && F.version == d.version && d.changed_from >= (int)d.P.size()) return;
    F.web = web;
    F.wrap = TW;
    int hh = pg.header ? header_height(d, S_HEADER) : 0, fh = pg.footer ? header_height(d, S_FOOTER) : 0;
    F.body_top = pg.mt + hh;
    F.body_h = std::max(1000, pg.h - pg.mt - pg.mb - hh - fh);
    F.header_y = pg.mt;
    F.footer_y = pg.h - pg.mb - (fh ? fh - 142 : 0);
    number_lists(d);
    int n = (int)d.P.size();
    int s = std::min(d.changed_from, n - 1);
    if (s > 0) s--;                         // the one before may decide differently (keep with next)
    if (s > 0 && d.P[s].tbl) s = d.table_start(s);
    if (s < 0) s = 0;
    int page = s ? d.P[s].start_pg : 0, y = s ? d.P[s].start_y : 0;
    const int BH = F.body_h;
    for (int i = s; i < n; i++) {
        const Para &q = d.P[i];
        q.start_pg = page;
        q.start_y = y;
        if (q.tbl) {
            // a table: row by row, a row never splits
            const Table *t = d.table_of(q);
            int j = i;
            while (j < n && d.P[j].tbl == q.tbl) j++;
            int cols = t ? t->cols : 1;
            std::vector<int> cw(cols, TW / cols);
            if (t) {
                int sum = 0;
                for (int c = 0; c < cols && c < (int)t->w.size(); c++) sum += t->w[c];
                for (int c = 0; c < cols && c < (int)t->w.size(); c++) cw[c] = sum > TW || web ? t->w[c] * TW / std::max(1, sum) : t->w[c];
            }
            for (int r0 = i; r0 < j; r0 += cols) {
                int rh = 0;
                for (int c = 0; c < cols && r0 + c < j; c++) {
                    const Para &cell = d.P[r0 + c];
                    int w = std::max(300, cw[c] - 2 * CELL_PAD);
                    if (cell.lw != w) break_para(d, cell, w);
                    ParaFmt cf = d.para_fmt(cell);
                    rh = std::max(rh, cell.h + cf.before + cf.after + 2 * CELL_PAD);
                }
                if (!web && y + rh > BH && y > 0) { page++; y = 0; }
                int x = 0;
                for (int c = 0; c < cols && r0 + c < j; c++) {
                    const Para &cell = d.P[r0 + c];
                    ParaFmt cf = d.para_fmt(cell);
                    cell.start_pg = page;
                    cell.start_y = y;
                    cell.left = x + CELL_PAD;
                    cell.box_w = std::max(300, cw[c] - 2 * CELL_PAD);
                    cell.top_sp = cf.before;
                    cell.row_h = rh;
                    for (auto &l : cell.L) { l.pg = page; l.py = y + CELL_PAD + cf.before + l.y; }
                    x += cw[c];
                }
                y += rh;
            }
            i = j - 1;
            continue;
        }
        if (q.lw != TW) break_para(d, q, TW);
        q.left = 0;
        q.box_w = TW;
        ParaFmt pf = d.para_fmt(q);
        if (pf.brk && (i > 0)) {
            if (web) y += WEB_BREAK;
            else if (y > 0) { page++; y = 0; }
        }
        int before = (!web && y == 0 && page > 0) ? 0 : pf.before;
        // keep with the next paragraph: if the next one's first line won't fit after it, both go over
        if (!web && pf.keep && i + 1 < n && y > 0) {
            const Para &nx = d.P[i + 1];
            int need = before + q.h + pf.after;
            if (!nx.tbl) {
                if (nx.lw != TW) break_para(d, nx, TW);
                ParaFmt nf = d.para_fmt(nx);
                need += nf.before + (nx.L.empty() ? 0 : nx.L[0].h * (nx.L.size() > 1 ? 2 : 1));
            }
            if (y + need > BH && need < BH) { page++; y = 0; before = 0; }
        }
        y += before;
        q.top_sp = before;
        int nl = (int)q.L.size();
        int k = 0;
        while (k < nl) {
            // how many of the rest fit on this page
            int fit = 0, yy = y;
            while (k + fit < nl && (web || yy + q.L[k + fit].h <= BH || (yy == 0))) { yy += q.L[k + fit].h; fit++; }
            if (k + fit < nl) {
                int rest = nl - k;
                // orphans and widows: two lines at least on each side
                if (rest >= 2) {
                    if (fit < 2 && y > 0) fit = 0;
                    else if (rest - fit < 2 && fit > 2) fit = rest - 2;
                    else if (rest - fit < 2 && y > 0) fit = 0;
                }
                if (fit == 0 && y == 0) fit = 1;
            }
            for (int m = 0; m < fit; m++) { q.L[k + m].pg = page; q.L[k + m].py = y; y += q.L[k + m].h; }
            k += fit;
            if (k < nl) { page++; y = 0; }
        }
        y += pf.after;
    }
    F.pages = page + 1;
    F.web_h = y;
    F.version = d.version;
    d.changed_from = n;
}

}  // namespace lay
