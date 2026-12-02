#include "view.h"
#include "layout.h"
#include "wr.h"
#include <math.h>
#include <algorithm>
#include <stdio.h>

static const float Z100 = 96.0f / 1440.0f;   // pixels per twip at 100 %
static const int GAP = 8;                     // between pages
static const int PADX = 8, PADY = 6;          // web layout's paper edge
static const int RULER_H = 12;

// ---------------------------------------------------------------- the display list
struct Out {
    std::vector<uint8_t> &b;
    explicit Out(std::vector<uint8_t> &o) : b(o) {}
    void u8(int v) { b.push_back((uint8_t)v); }
    bool full() const { return b.size() > WR_LIST_MAX - 600; }   // the CYD takes no more: the rest is left out
    void i16(int v) { v = std::max(-32000, std::min(32000, v)); b.push_back((uint8_t)v); b.push_back((uint8_t)(v >> 8)); }
    void u16(unsigned v) { b.push_back((uint8_t)v); b.push_back((uint8_t)(v >> 8)); }
    static bool clip(int &x, int &y, int &w, int &h)
    {
        if (x < -4) { w += x + 4; x = -4; }
        if (y < -4) { h += y + 4; y = -4; }
        if (x + w > WR_W + 4) w = WR_W + 4 - x;
        if (y + h > WR_H + 4) h = WR_H + 4 - y;
        return w > 0 && h > 0;
    }
    void rect(int x, int y, int w, int h, uint32_t c)
    {
        if (!clip(x, y, w, h) || full()) return;
        u8(IT_RECT); i16(x); i16(y); i16(w); i16(h); u16(rgb565(c));
    }
    void frame(int x, int y, int w, int h, uint32_t c)
    {
        if (x > WR_W || y > WR_H || x + w < 0 || y + h < 0) return;
        u8(IT_FRAME); i16(x); i16(y); i16(w); i16(h); u16(rgb565(c));
    }
    void shade(int x, int y, int w, int h, uint32_t c, int a)
    {
        if (!clip(x, y, w, h)) return;
        u8(IT_SHADE); i16(x); i16(y); i16(w); i16(h); u16(rgb565(c)); u8(a);
    }
    void image(int x, int y, int w, int h, uint32_t id, uint32_t ink)
    {
        if (full() || y > WR_H || y + h < 0 || x > WR_W || x + w < 0) return;
        u8(IT_IMAGE); i16(x); i16(y); i16(w); i16(h);
        b.push_back((uint8_t)id); b.push_back((uint8_t)(id >> 8)); b.push_back((uint8_t)(id >> 16)); b.push_back((uint8_t)(id >> 24));
        u16(rgb565(ink));
    }
    void dash(int x, int y, int w, uint32_t c) { if (y < 0 || y > WR_H) return; u8(IT_DASH); i16(x); i16(y); i16(w); u16(rgb565(c)); }
    void wave(int x, int y, int w, uint32_t c) { if (y < 0 || y > WR_H + 2) return; u8(IT_WAVE); i16(x); i16(y); i16(w); u16(rgb565(c)); }
    void text(float x, int by, int face, float size_px, uint32_t c, uint8_t flags, float wsp, const char *s, int n)
    {
        if (n <= 0 || size_px < 1 || full()) return;
        if (by - size_px * 1.2f > WR_H || by + size_px * 0.5f < 0 || x > WR_W) return;
        while (n > 0) {
            int k = std::min(n, 250);
            u8(IT_TEXT); i16((int)lroundf(x * 4)); i16(by); u8(face); u16((unsigned)lroundf(size_px * 16)); u16(rgb565(c));
            u8(flags); i16((int)lroundf(wsp * 16)); u8(k);
            b.insert(b.end(), s, s + k);
            s += k;
            n -= k;
            if (n) break;   // the rest of a very long run would need its x: never happens (runs are split earlier)
        }
    }
};

// ---------------------------------------------------------------- geometry
int view_zoom_fit(const Doc &d, int fit)
{
    float zx = (VIEW_W - 2 * GAP) / (d.page.w * Z100);
    if (fit == 1) return std::max(10, (int)(zx * 100));
    float zy = (WR_H - RULER_H - 2 * GAP) / (d.page.h * Z100);
    return std::max(10, (int)(std::min(zx, zy) * 100));
}
static int view_top(const View &v) { return v.ruler ? RULER_H : 0; }
void view_layout(Doc &d, View &v)
{
    if (!v.web && v.fit) v.zoom = view_zoom_fit(d, v.fit);
    v.zoom = std::max(20, std::min(400, v.zoom));
    v.z = v.zoom / 100.0f * Z100;
    v.top = view_top(v);
    int wrap = (int)((VIEW_W - 2 * PADX) / v.z);
    if (lay::obj_z != v.z) {   // the pictures keep their pixels: in twips they change with the zoom
        lay::obj_z = v.z;
        for (auto &q : d.P) if (!q.objs.empty()) q.drop_layout();
        d.F.wrap = -1;
    }
    lay::run(d, v.web, wrap);
    if (v.web) v.doc_h = PADY * 2 + d.F.web_h * v.z;
    else v.doc_h = GAP + d.F.pages * (d.page.h * v.z + GAP);
}
float view_page_px(const Doc &d, const View &v, int page) { return GAP + page * (d.page.h * v.z + GAP); }
static float page_left(const Doc &d, const View &v)
{
    float pw = d.page.w * v.z;
    if (pw + 2 * GAP <= VIEW_W) return (VIEW_W - pw) / 2;
    return GAP - v.sx;
}
// where a paragraph's box starts on screen (x), and a line's top (y)
static float box_x(const Doc &d, const View &v, const Para &q)
{
    if (v.web) return PADX + q.left * v.z;
    return page_left(d, v) + (d.page.ml + q.left) * v.z;
}
static float flow_y(const Doc &d, const View &v, int pg, int py)
{
    if (v.web) return v.top + PADY + py * v.z - v.sy;
    return v.top + view_page_px(d, v, pg) + (d.F.body_top + py) * v.z - v.sy;
}
void view_clamp(View &v)
{
    float vh = WR_H - v.top;
    float maxy = std::max(0.0f, v.doc_h - vh);
    if (v.sy > maxy) v.sy = maxy;
    if (v.sy < 0) v.sy = 0;
    if (v.sx < 0) v.sx = 0;
}

float view_x_of(const Doc &d, const View &v, Pos p)
{
    const Para &q = d.P[p.p];
    if (q.L.empty()) return 0;
    const Line &ln = q.L[lay::line_of(q, p.o)];
    return q.left + lay::x_of(d, q, ln, p.o);
}
void view_cursor(const Doc &d, View &v)
{
    Pos p = d.cur;
    const Para &q = d.P[std::min(p.p, (int)d.P.size() - 1)];
    if (q.L.empty()) return;
    int li = lay::line_of(q, p.o);
    const Line &ln = q.L[li];
    float x = box_x(d, v, q) + lay::x_of(d, q, ln, p.o) * v.z;
    float y = flow_y(d, v, ln.pg, ln.py);
    // the cursor is as tall as the text where it stands
    CharFmt f = d.char_at(p);
    int asc, desc;
    lay::font_metrics(f, &asc, &desc);
    int base = (int)(y + ln.asc * v.z);
    v.cur_x = (int)lroundf(x);
    v.cur_y = base - (int)lroundf((asc - lay::raise_of(f)) * v.z + 0.5f);
    v.cur_h = std::max(4, (int)lroundf((asc + desc) * v.z));
    v.cur_page = ln.pg;
}
void view_follow(Doc &d, View &v, int margin)
{
    view_layout(d, v);
    view_cursor(d, v);
    int vh = WR_H - v.top;
    margin = std::min(margin, vh / 3);
    if (v.cur_y < v.top + margin) v.sy -= v.top + margin - v.cur_y;
    else if (v.cur_y + v.cur_h > WR_H - margin) v.sy += v.cur_y + v.cur_h - (WR_H - margin);
    if (!v.web) {
        float pw = d.page.w * v.z;
        if (pw + 2 * GAP > VIEW_W) {
            if (v.cur_x < 20) v.sx -= 20 - v.cur_x + 40;
            else if (v.cur_x > VIEW_W - 20) v.sx += v.cur_x - (VIEW_W - 20) + 40;
            v.sx = std::max(0.0f, std::min(v.sx, pw + 2 * GAP - VIEW_W));
        } else v.sx = 0;
    }
    view_clamp(v);
    view_cursor(d, v);
}

// ---------------------------------------------------------------- moving
static bool line_pos(const Doc &d, int p, int l, float want, Pos *out)
{
    const Para &q = d.P[p];
    if (q.L.empty()) { *out = Pos{p, 0}; return true; }
    l = std::max(0, std::min(l, (int)q.L.size() - 1));
    *out = Pos{p, lay::off_at(d, q, q.L[l], want - q.left)};
    return true;
}
bool view_line_move(const Doc &d, const View &v, Pos p, int dir, float want, Pos *out)
{
    (void)v;
    const Para &q = d.P[p.p];
    if (q.L.empty()) return false;
    int li = lay::line_of(q, p.o);
    if (dir < 0 && li > 0) return line_pos(d, p.p, li - 1, want, out);
    if (dir > 0 && li + 1 < (int)q.L.size()) return line_pos(d, p.p, li + 1, want, out);
    int np = p.p + dir;
    // in a table: the cell above / below
    if (q.tbl) {
        const Table *t = d.table_of(q);
        int cols = t ? t->cols : 1, s = d.table_start(p.p), row, col;
        d.cell_of(p.p, &row, &col);
        int n = 0;
        while (s + n < (int)d.P.size() && d.P[s + n].tbl == q.tbl) n++;
        int nr = row + dir;
        if (nr < 0) np = s - 1;
        else if (nr * cols >= n) np = s + n;
        else np = s + nr * cols + col;
        if (np < 0 || np >= (int)d.P.size()) return false;
        const Para &nq = d.P[np];
        return line_pos(d, np, dir < 0 ? (int)nq.L.size() - 1 : 0, nq.tbl == q.tbl ? want - q.left + nq.left : want, out);
    }
    if (np < 0 || np >= (int)d.P.size()) return false;
    const Para &nq = d.P[np];
    if (nq.tbl) {   // into a table from outside: its first column (going down) or the last row's first cell
        int s = d.table_start(np), n = 0;
        while (s + n < (int)d.P.size() && d.P[s + n].tbl == nq.tbl) n++;
        const Table *t = d.table_of(nq);
        int cols = t ? t->cols : 1;
        np = dir > 0 ? s : s + (n / cols - 1) * cols;
        const Para &tq = d.P[np];
        return line_pos(d, np, dir < 0 ? (int)tq.L.size() - 1 : 0, want, out);
    }
    return line_pos(d, np, dir < 0 ? (int)nq.L.size() - 1 : 0, want, out);
}

bool view_hit(const Doc &d, const View &v, int x, int y, Pos *out)
{
    if (v.vis.empty()) return false;
    const View::Vis *best = nullptr;
    int bd = 1 << 30;
    for (auto &e : v.vis) {
        int dy = y < e.y0 ? e.y0 - y : y >= e.y1 ? y - e.y1 + 1 : 0;
        // in a table, the column counts too
        const Para &q = d.P[e.p];
        int dx = 0;
        if (q.tbl) {
            float l = e.ox, r = e.ox + q.box_w * v.z;
            dx = x < l ? (int)(l - x) : x > r ? (int)(x - r) : 0;
        }
        int dd = dy * 4 + dx;
        if (dd < bd) { bd = dd; best = &e; }
    }
    const Para &q = d.P[best->p];
    *out = Pos{best->p, lay::off_at(d, q, q.L[best->l], (x - best->ox) / v.z)};
    return true;
}

// ---------------------------------------------------------------- drawing
struct Seg { int a, b; float x0, x1; uint16_t attr; CharFmt f; };

static void draw_line(const Doc &d, View &v, Out &o, int p, int li, const Extras &ex, int sel_a_p, int sel_a_o, int sel_b_p, int sel_b_o, bool has_sel)
{
    const Para &q = d.P[p];
    const Line &ln = q.L[li];
    float z = v.z;
    float ox = box_x(d, v, q);
    float y = flow_y(d, v, ln.pg, ln.py);
    float yb = y + ln.h * z;
    if (yb < v.top - 2 || y > WR_H) return;
    v.vis.push_back({p, li, (int)floorf(y), (int)ceilf(yb), ox});
    ParaFmt pf = d.para_fmt(q);
    // the segments: one formatting, no tabs or fields inside
    std::vector<Seg> segs;
    {
        int ri = 0, pos = 0;
        while (ri + 1 < (int)q.runs.size() && pos + q.runs[ri].len <= ln.start) pos += q.runs[ri++].len;
        int rend = pos + (q.runs.empty() ? 0 : q.runs[ri].len);
        uint16_t attr = q.runs.empty() ? 0 : q.runs[ri].attr;
        CharFmt f = d.char_fmt(q, attr);
        float x = (float)ln.x;
        Seg cur = {ln.start, ln.start, x, x, attr, f};
        for (int i = ln.start; i < ln.end; i++) {
            uint8_t c = q.t[i];
            if (c == '\n') break;
            while (i >= rend && ri + 1 < (int)q.runs.size()) { ri++; rend += q.runs[ri].len; }
            if (!q.runs.empty() && q.runs[ri].attr != attr) {
                if (cur.b > cur.a) segs.push_back(cur);
                attr = q.runs[ri].attr;
                f = d.char_fmt(q, attr);
                cur = {i, i, x, x, attr, f};
            }
            bool special = c == '\t' || c == 1 || c == 2 || c == OBJ_CHAR;
            if (special && cur.b > cur.a) { segs.push_back(cur); cur = {i, i, x, x, attr, f}; }
            float a = (c == OBJ_CHAR ? lay::obj_w(q, i) : lay::advance(pf, c, f, x)) + (c == ' ' ? ln.extra : 0);
            x += a;
            cur.b = i + 1;
            cur.x1 = x;
            if (special || cur.b - cur.a >= 200) { segs.push_back(cur); cur = {i + 1, i + 1, x, x, attr, f}; }
        }
        if (cur.b > cur.a) segs.push_back(cur);
    }
    int ytop = (int)floorf(y), hpx = std::max(1, (int)ceilf(yb) - ytop);
    // under the text: highlighting, the selection, find results
    for (auto &s : segs)
        if (s.f.hilite >= 0) o.rect((int)floorf(ox + s.x0 * z), ytop, (int)ceilf((s.x1 - s.x0) * z) + 1, hpx, (uint32_t)s.f.hilite);
    if (ex.finds)
        for (auto &m : *ex.finds) {
            if (m.p != p || m.b <= ln.start || m.a >= ln.end) continue;
            float xa = lay::x_of(d, q, ln, std::max(m.a, ln.start)), xb = lay::x_of(d, q, ln, std::min(m.b, ln.end));
            o.rect((int)floorf(ox + xa * z), ytop, std::max(1, (int)ceilf((xb - xa) * z)), hpx, C_FIND);
        }
    if (has_sel && p >= sel_a_p && p <= sel_b_p) {
        int a = p == sel_a_p ? sel_a_o : 0, b = p == sel_b_p ? sel_b_o : (int)q.t.size();
        int la = std::max(a, ln.start), lb = std::min(b, ln.end);
        bool to_end = (p < sel_b_p) && li == (int)q.L.size() - 1;   // the paragraph end is selected too
        if (lb > la || to_end || (la == lb && b > ln.end && a <= ln.start)) {
            float xa = lay::x_of(d, q, ln, la), xb = lay::x_of(d, q, ln, lb);
            if (to_end || b > ln.end) xb = std::max(xb, (float)ln.x + ln.width) + 120;
            o.rect((int)floorf(ox + xa * z), ytop, std::max(2, (int)ceilf((xb - xa) * z)), hpx, C_SEL);
        }
    }
    // the list's number or bullet, on the first line
    if (li == 0 && pf.list) {
        CharFmt lf = d.char_fmt(q, q.attr_at(0));
        lf.under = 0; lf.strike = false; lf.pos = 0;
        std::string lab = lay::list_label(pf, q.num);
        float lx = pf.ind_l + lay::LIST_STEP * pf.level;
        o.text(ox + lx * z, (int)lroundf(y + ln.asc * z), face_of(lf.fam, lf.bold, lf.italic), lay::font_px_size(lf) * z, lf.color, 0, 0, lab.data(), (int)lab.size());
    }
    // the text
    int base = (int)lroundf(y + ln.asc * z);
    for (auto &s : segs) {
        uint8_t c0 = q.t[s.a];
        if (c0 == '\t') continue;
        if (c0 == OBJ_CHAR) {
            if (const Obj *ob = q.obj_at(s.a))
                o.image((int)lroundf(ox + s.x0 * z), base + ob->depth - ob->h, ob->w, ob->h, ob->img, s.f.color);
            continue;
        }
        std::string txt;
        if (c0 == 1 || c0 == 2) {
            char b[12];
            snprintf(b, sizeof b, "%d", c0 == 1 ? ln.pg + 1 : d.F.pages);
            txt = b;
            o.rect((int)floorf(ox + s.x0 * z), ytop, (int)ceilf((s.x1 - s.x0) * z), hpx, C_FIELD);
        } else {
            txt = q.t.substr(s.a, s.b - s.a);
            if (s.f.caps) for (auto &ch : txt) ch = (char)cp_upper((uint8_t)ch);
        }
        uint8_t fl = (s.f.under == 1 ? TF_UNDER : 0) | (s.f.under == 2 ? TF_DUNDER : 0) | (s.f.strike ? TF_STRIKE : 0);
        o.text(ox + s.x0 * z, base - (int)lroundf(lay::raise_of(s.f) * z), face_of(s.f.fam, s.f.bold, s.f.italic),
               lay::font_px_size(s.f) * z, s.f.color, fl, ln.extra * z, txt.data(), (int)txt.size());
    }
    // spelling
    if (ex.misspelled) {
        const std::string &t = q.t;
        for (int i = ln.start; i < ln.end;) {
            if (!is_word_char(t[i]) || t[i] == '\'') { i++; continue; }
            int e = i;
            while (e < ln.end && is_word_char(t[e])) e++;
            int we = e;
            while (we > i && (t[we - 1] == '\'' || t[we - 1] == (char)0x92)) we--;
            bool typing = ex.skip_word.p == p && ex.skip_word.o >= i && ex.skip_word.o <= e;
            if (!typing && we > i && ex.misspelled(t.data() + i, we - i)) {
                float xa = lay::x_of(d, q, ln, i), xb = lay::x_of(d, q, ln, we);
                o.wave((int)floorf(ox + xa * z), base + std::max(1, (int)(2 * z / Z100 * 0.6f)), std::max(3, (int)ceilf((xb - xa) * z)), C_SPELL);
            }
            i = e;
        }
    }
    // formatting marks
    if (v.marks) {
        CharFmt mf = d.char_fmt(q, q.attr_at(ln.start));
        float ms = lay::font_px_size(mf) * z;
        int mface = face_of(FAM_SANS, false, false);
        for (int i = ln.start; i < ln.end; i++) {
            uint8_t c = q.t[i];
            if (c != ' ' && c != '\t' && c != '\n') continue;
            float xa = lay::x_of(d, q, ln, i), xb = lay::x_of(d, q, ln, i + 1);
            const char *m = c == ' ' ? "\xB7" : c == '\t' ? "\xBB" : "\xAC";
            float mx = c == ' ' ? (xa + xb) / 2 - 40 : xa + 20;
            o.text(ox + mx * z, base, mface, ms, C_MARK, 0, 0, m, 1);
        }
        if (li == (int)q.L.size() - 1) {
            float xe = lay::x_of(d, q, ln, ln.end);
            o.text(ox + xe * z + 1, base, mface, ms, C_MARK, 0, 0, "\xB6", 1);
        }
    }
}

static void draw_table_row(const Doc &d, View &v, Out &o, int p)
{
    const Para &q = d.P[p];
    const Table *t = d.table_of(q);
    int cols = t ? t->cols : 1;
    if (q.L.empty()) return;
    float y0 = flow_y(d, v, q.start_pg, q.start_y), y1 = y0 + q.row_h * v.z;
    if (y1 < v.top || y0 > WR_H) return;
    float bx = box_x(d, v, q) - lay::CELL_PAD * v.z;
    float xr = bx;
    for (int c = 0; c < cols && p + c < (int)d.P.size(); c++) {
        const Para &cell = d.P[p + c];
        float cx = box_x(d, v, cell) - lay::CELL_PAD * v.z;
        o.rect((int)lroundf(cx), (int)lroundf(y0), 1, (int)lroundf(y1 - y0) + 1, C_TABLE);
        xr = cx + (cell.box_w + 2 * lay::CELL_PAD) * v.z;
    }
    o.rect((int)lroundf(xr), (int)lroundf(y0), 1, (int)lroundf(y1 - y0) + 1, C_TABLE);
    int w = (int)lroundf(xr - bx) + 1;
    o.rect((int)lroundf(bx), (int)lroundf(y0), w, 1, C_TABLE);
    o.rect((int)lroundf(bx), (int)lroundf(y1), w, 1, C_TABLE);
}

static void draw_hf(const Doc &d, View &v, Out &o, int pg, float page_y, bool header)
{
    const std::string &src = header ? d.page.header_t : d.page.footer_t;
    if (src.empty()) return;
    Para q;
    q.style = header ? S_HEADER : S_FOOTER;
    CharFmt f = d.char_fmt(q, 0);
    std::string t;
    for (uint8_t c : src) {
        if (c == 1 || c == 2) { char b[12]; snprintf(b, sizeof b, "%d", c == 1 ? pg + 1 : d.F.pages); t += b; }
        else if (c >= 0x20) t += (char)c;
    }
    float w = 0;
    for (uint8_t c : t) w += lay::char_w(f, c);
    int tw = d.page.w - d.page.ml - d.page.mr;
    uint8_t al = header ? d.page.header_al : d.page.footer_al;
    float x = al == AL_CENTER ? (tw - w) / 2 : al == AL_RIGHT ? tw - w : 0;
    int asc, desc;
    lay::font_metrics(f, &asc, &desc);
    float yt = page_y + (header ? d.F.header_y : d.F.footer_y + 142) * v.z;
    o.text(page_left(d, v) + (d.page.ml + x) * v.z, (int)lroundf(yt + asc * v.z), face_of(f.fam, f.bold, f.italic), lay::font_px_size(f) * v.z, f.color, 0, 0, t.data(), (int)t.size());
}

static void draw_ruler(const Doc &d, View &v, Out &o)
{
    if (!v.ruler) return;
    o.rect(0, 0, WR_W, RULER_H, C_RULER);
    o.rect(0, RULER_H - 1, WR_W, 1, 0xC8C8C8);
    float x0, w;
    if (v.web) { x0 = PADX; w = d.F.wrap * v.z; }
    else { x0 = page_left(d, v) + d.page.ml * v.z; w = (d.page.w - d.page.ml - d.page.mr) * v.z; }
    // the margins grey, the text area white
    if (!v.web) o.rect((int)lroundf(page_left(d, v)), 2, (int)lroundf(d.page.w * v.z), RULER_H - 4, 0xE2E2E2);
    o.rect((int)lroundf(x0), 2, (int)lroundf(w), RULER_H - 4, 0xFFFFFF);
    // ticks: every half centimetre, numbers every centimetre (or two)
    float cm = 567 * v.z;
    int every = cm < 9 ? 2 : 1;
    for (int k = 1; k * cm * 0.5f < w + 1; k++) {
        float x = x0 + k * cm * 0.5f;
        if (k % 2) o.rect((int)lroundf(x), 5, 1, 2, C_RULERTX);
        else if ((k / 2) % every == 0) {
            char b[6];
            snprintf(b, sizeof b, "%d", k / 2);
            o.text(x - (k / 2 >= 10 ? 4 : 2), 9, face_of(FAM_SANS, false, false), 7.5f, C_RULERTX, 0, 0, b, (int)strlen(b));
        } else o.rect((int)lroundf(x), 4, 1, 4, C_RULERTX);
    }
    // the indents of the paragraph the cursor is in
    const Para &q = d.P[d.cur.p];
    ParaFmt pf = d.para_fmt(q);
    float bx = (v.web ? PADX : page_left(d, v) + d.page.ml * v.z) + q.left * v.z;
    float li = lay::list_indent(pf);
    float xl = bx + (pf.ind_l + li) * v.z, xf = bx + (pf.ind_l + li + (pf.list ? -lay::LIST_STEP : pf.ind_f)) * v.z;
    float xr = bx + (q.box_w - pf.ind_r) * v.z;
    o.rect((int)lroundf(xf) - 2, 0, 5, 2, 0x3A3A3A);
    o.rect((int)lroundf(xf) - 1, 2, 3, 1, 0x3A3A3A);
    o.rect((int)lroundf(xl) - 2, RULER_H - 3, 5, 2, 0x3A3A3A);
    o.rect((int)lroundf(xl) - 1, RULER_H - 4, 3, 1, 0x3A3A3A);
    o.rect((int)lroundf(xr) - 2, RULER_H - 3, 5, 2, 0x3A3A3A);
    o.rect((int)lroundf(xr) - 1, RULER_H - 4, 3, 1, 0x3A3A3A);
}

static float para_top(const Doc &d, const View &v, const Para &q) { return flow_y(d, v, q.start_pg, q.start_y); }

void view_build(Doc &d, View &v, std::vector<uint8_t> &out, const Extras &ex)
{
    view_layout(d, v);
    view_clamp(v);
    out.clear();
    Out o(out);
    v.vis.clear();
    float z = v.z;
    int n = (int)d.P.size();
    // the paper
    if (v.web) {
        o.rect(0, v.top, VIEW_W, WR_H - v.top, C_PAGE);
    } else {
        float pl = page_left(d, v), pw = d.page.w * z, ph = d.page.h * z;
        int first = std::max(0, (int)((v.sy - GAP) / (ph + GAP)));
        v.first_page = first;
        for (int k = first; k < d.F.pages; k++) {
            float py = v.top + view_page_px(d, v, k) - v.sy;
            if (py > WR_H) break;
            o.rect((int)lroundf(pl) + 2, (int)lroundf(py) + 2, (int)lroundf(pw), (int)lroundf(ph), C_SHADOW);
            o.rect((int)lroundf(pl), (int)lroundf(py), (int)lroundf(pw), (int)lroundf(ph), C_PAGE);
            if (v.bounds) {   // the corner marks of the text area, as Writer draws them
                float bl = pl + d.page.ml * z, br = pl + (d.page.w - d.page.mr) * z;
                float bt = py + d.F.body_top * z, bb = py + (d.F.body_top + d.F.body_h) * z;
                int L = std::max(3, (int)(8 * z / Z100 * 0.5f));
                o.rect((int)bl - L, (int)bt, L, 1, C_BOUNDS); o.rect((int)bl, (int)bt - L, 1, L, C_BOUNDS);
                o.rect((int)br + 1, (int)bt, L, 1, C_BOUNDS); o.rect((int)br, (int)bt - L, 1, L, C_BOUNDS);
                o.rect((int)bl - L, (int)bb, L, 1, C_BOUNDS); o.rect((int)bl, (int)bb + 1, 1, L, C_BOUNDS);
                o.rect((int)br + 1, (int)bb, L, 1, C_BOUNDS); o.rect((int)br, (int)bb + 1, 1, L, C_BOUNDS);
            }
            if (d.page.header) draw_hf(d, v, o, k, py, true);
            if (d.page.footer) draw_hf(d, v, o, k, py, false);
        }
    }
    // the first paragraph on screen
    int lo = 0, hi = n - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (para_top(d, v, d.P[mid]) <= v.top) lo = mid;
        else hi = mid - 1;
    }
    int first = lo;
    if (first > 0 && d.P[first].tbl) first = std::max(0, d.table_start(first));
    bool hs = d.has_sel();
    Pos sa = d.sel_a(), sb = d.sel_b();
    for (int p = first; p < n; p++) {
        const Para &q = d.P[p];
        if (para_top(d, v, q) > WR_H) break;
        if (v.web && q.pa.brk && (q.pa.mask & PA_BREAK) && p > 0) {
            int y = (int)lroundf(para_top(d, v, q) - lay::WEB_BREAK * z * 0.5f);
            o.dash(PADX, y, VIEW_W - 2 * PADX, 0x8A8A8A);
        }
        if (q.tbl) {
            int s = d.table_start(p);
            const Table *t = d.table_of(q);
            if (t && (p - s) % t->cols == 0) draw_table_row(d, v, o, p);
        }
        for (int li = 0; li < (int)q.L.size(); li++) {
            const Line &ln = q.L[li];
            float y = flow_y(d, v, ln.pg, ln.py);
            if (y > WR_H) break;
            if (y + ln.h * z < v.top) continue;
            draw_line(d, v, o, p, li, ex, sa.p, sa.o, sb.p, sb.o, hs);
            if (li + 1 == (int)q.L.size() && (q.style == S_TITLE || q.style == S_H1) && !q.tbl) {
                int ry = (int)lroundf(y + ln.h * z + 2);
                o.rect((int)lroundf(box_x(d, v, q)), ry, (int)lroundf(q.box_w * z), 1, 0xA2A9B1);
            }
        }
    }
    draw_ruler(d, v, o);
    // the scroll bar
    {
        int vh = WR_H - v.top;
        o.rect(VIEW_W, v.top, WR_W - VIEW_W, vh, 0xEDEDED);
        if (v.doc_h > vh) {
            int th = std::max(10, (int)(vh * vh / v.doc_h));
            int ty = v.top + (int)((vh - th) * (v.sy / std::max(1.0f, v.doc_h - vh)));
            o.rect(VIEW_W + 1, ty, WR_W - VIEW_W - 1, th, 0x9A9A9A);
        }
    }
    view_cursor(d, v);
}

float view_para_y(const Doc &d, const View &v, int p)
{
    const Para &q = d.P[std::max(0, std::min(p, (int)d.P.size() - 1))];
    View u = v;
    u.sy = 0;
    return flow_y(d, u, q.start_pg, q.start_y) - u.top;
}
