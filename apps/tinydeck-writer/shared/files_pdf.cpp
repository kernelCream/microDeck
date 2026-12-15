// Export as PDF: the pages as print layout lays them out, in the PDF standard fonts (Times,
// Helvetica, Courier) whose widths are the Liberation fonts' widths, so nothing moves.
#include "files.h"
#include "files_int.h"
#include "layout.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <algorithm>

static const char *BASE[12] = {"Times-Roman", "Times-Bold", "Times-Italic", "Times-BoldItalic",
                               "Helvetica", "Helvetica-Bold", "Helvetica-Oblique", "Helvetica-BoldOblique",
                               "Courier", "Courier-Bold", "Courier-Oblique", "Courier-BoldOblique"};

struct PdfW {
    FILE *f;
    bool ok = true;
    std::vector<long> offs;    // by object number (index 0 unused)
    void raw(const std::string &s) { if (fwrite(s.data(), 1, s.size(), f) != s.size()) ok = false; }
    void obj(int n, const std::string &body)
    {
        if ((int)offs.size() <= n) offs.resize(n + 1, 0);
        offs[n] = ftell(f);
        raw(std::to_string(n) + " 0 obj\n" + body + "\nendobj\n");
    }
};
static std::string num(float v)
{
    char b[24];
    snprintf(b, sizeof b, "%.2f", v);
    // trim the zeros
    char *e = b + strlen(b) - 1;
    while (e > b && *e == '0') *e-- = 0;
    if (*e == '.') *e = 0;
    return b;
}
static std::string pdf_str(const std::string &s)
{
    std::string o = "(";
    for (char c : s) {
        if (c == '(' || c == ')' || c == '\\') o += '\\';
        o += c;
    }
    return o + ")";
}
static std::string rgb(uint32_t c) { return num(((c >> 16) & 255) / 255.0f) + " " + num(((c >> 8) & 255) / 255.0f) + " " + num((c & 255) / 255.0f); }

struct PageOut {
    const Doc &d;
    std::string &o;
    int pg;
    float H;   // the page height in points
    // twips from the page's top-left -> PDF points
    float X(float tw) const { return tw / 20.0f; }
    float Y(float tw) const { return H - tw / 20.0f; }
    void rect(float x, float y, float w, float h, uint32_t c)
    {
        o += rgb(c) + " rg " + num(X(x)) + " " + num(Y(y + h)) + " " + num(w / 20.0f) + " " + num(h / 20.0f) + " re f\n";
    }
    void hline(float x0, float x1, float y)
    {
        o += num(X(x0)) + " " + num(Y(y)) + " m " + num(X(x1)) + " " + num(Y(y)) + " l S\n";
    }
    void vline(float x, float y0, float y1)
    {
        o += num(X(x)) + " " + num(Y(y0)) + " m " + num(X(x)) + " " + num(Y(y1)) + " l S\n";
    }
    void text(float x, float base, const CharFmt &f, float tw_extra, const std::string &s)
    {
        if (s.empty()) return;
        int face = face_of(f.fam % 3, f.bold, f.italic);
        float size = lay::font_px_size(f) / 20.0f;
        o += "BT /F" + std::to_string(face) + " " + num(size) + " Tf " + rgb(f.color) + " rg ";
        if (tw_extra != 0) o += num(tw_extra / 20.0f) + " Tw ";
        o += num(X(x)) + " " + num(Y(base)) + " Td " + pdf_str(s) + " Tj";
        if (tw_extra != 0) o += " 0 Tw";
        o += " ET\n";
    }
};

static void line_out(const Doc &d, PageOut &po, const Para &q, int li)
{
    const Line &ln = q.L[li];
    ParaFmt pf = d.para_fmt(q);
    float ox = d.page.ml + q.left;
    float top = d.F.body_top + ln.py;
    float base = top + ln.asc;
    // walk the line: segments of one formatting
    struct Seg { int a, b; float x0, x1; CharFmt f; };
    std::vector<Seg> segs;
    int ri = 0, pos = 0;
    while (ri + 1 < (int)q.runs.size() && pos + q.runs[ri].len <= ln.start) pos += q.runs[ri++].len;
    int rend = pos + (q.runs.empty() ? 0 : q.runs[ri].len);
    uint16_t attr = q.runs.empty() ? 0 : q.runs[ri].attr;
    CharFmt f = d.char_fmt(q, attr);
    float x = (float)ln.x;
    Seg cur = {ln.start, ln.start, x, x, f};
    for (int i = ln.start; i < ln.end; i++) {
        uint8_t c = q.t[i];
        if (c == '\n') break;
        while (i >= rend && ri + 1 < (int)q.runs.size()) { ri++; rend += q.runs[ri].len; }
        if (!q.runs.empty() && q.runs[ri].attr != attr) {
            if (cur.b > cur.a) segs.push_back(cur);
            attr = q.runs[ri].attr;
            f = d.char_fmt(q, attr);
            cur = {i, i, x, x, f};
        }
        bool special = c == '\t' || c == 1 || c == 2;
        if (special && cur.b > cur.a) { segs.push_back(cur); cur = {i, i, x, x, f}; }
        x += lay::advance(pf, c, f, x) + (c == ' ' ? ln.extra : 0);
        cur.b = i + 1;
        cur.x1 = x;
        if (special) { segs.push_back(cur); cur = {i + 1, i + 1, x, x, f}; }
    }
    if (cur.b > cur.a) segs.push_back(cur);
    for (auto &s : segs)
        if (s.f.hilite >= 0) po.rect(ox + s.x0, top, s.x1 - s.x0, (float)ln.h, (uint32_t)s.f.hilite);
    if (li == 0 && pf.list) {
        CharFmt lf = d.char_fmt(q, q.attr_at(0));
        lf.pos = 0;
        po.text(ox + pf.ind_l + lay::LIST_STEP * pf.level, base, lf, 0, lay::list_label(pf, q.num));
    }
    for (auto &s : segs) {
        uint8_t c0 = q.t[s.a];
        if (c0 == '\t') continue;
        std::string t;
        if (c0 == 1 || c0 == 2) t = std::to_string(c0 == 1 ? po.pg + 1 : d.F.pages);
        else {
            t = q.t.substr(s.a, s.b - s.a);
            if (s.f.caps) for (auto &ch : t) ch = (char)cp_upper((uint8_t)ch);
        }
        float b = base - lay::raise_of(s.f);
        po.text(ox + s.x0, b, s.f, ln.extra, t);
        float size = (float)lay::font_px_size(s.f);
        float th = std::max(10.0f, size * 0.05f);
        if (s.f.under) {
            po.rect(ox + s.x0, b + size * 0.12f, s.x1 - s.x0, th, s.f.color);
            if (s.f.under == 2) po.rect(ox + s.x0, b + size * 0.12f + th * 2, s.x1 - s.x0, th, s.f.color);
        }
        if (s.f.strike) po.rect(ox + s.x0, b - size * 0.27f, s.x1 - s.x0, th, s.f.color);
    }
}

static void table_row_out(const Doc &d, PageOut &po, int p)
{
    const Para &q = d.P[p];
    const Table *t = d.table_of(q);
    int cols = t ? t->cols : 1;
    float y0 = d.F.body_top + q.start_y, y1 = y0 + q.row_h;
    float left = d.page.ml + q.left - lay::CELL_PAD, right = left;
    po.o += "0 0 0 RG 0.5 w\n";
    for (int c = 0; c < cols && p + c < (int)d.P.size(); c++) {
        const Para &cell = d.P[p + c];
        float cx = d.page.ml + cell.left - lay::CELL_PAD;
        po.vline(cx, y0, y1);
        right = cx + cell.box_w + 2 * lay::CELL_PAD;
    }
    po.vline(right, y0, y1);
    po.hline(left, right, y0);
    po.hline(left, right, y1);
}

static void hf_out(const Doc &d, PageOut &po, bool header)
{
    const std::string &src = header ? d.page.header_t : d.page.footer_t;
    if (src.empty()) return;
    Para q;
    q.style = header ? S_HEADER : S_FOOTER;
    CharFmt f = d.char_fmt(q, 0);
    std::string t;
    for (uint8_t c : src) {
        if (c == 1 || c == 2) t += std::to_string(c == 1 ? po.pg + 1 : d.F.pages);
        else if (c >= 0x20) t += (char)c;
    }
    float w = 0;
    for (uint8_t c : t) w += lay::char_w(f, c);
    int tw = d.page.w - d.page.ml - d.page.mr;
    uint8_t al = header ? d.page.header_al : d.page.footer_al;
    float x = al == AL_CENTER ? (tw - w) / 2 : al == AL_RIGHT ? tw - w : 0;
    int asc, desc;
    lay::font_metrics(f, &asc, &desc);
    float top = header ? (float)d.F.header_y : (float)d.F.footer_y + 142;
    po.text(d.page.ml + x, top + asc, f, 0, t);
}

bool pdf_save(Doc &d, const std::string &path, std::string *err)
{
    lay::run(d, false, 0);   // print layout, whatever the screen shows
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) { if (err) *err = "cannot write it"; return false; }
    PdfW w{f};
    w.raw("%PDF-1.4\n%\xE2\xE3\xCF\xD3\n");
    for (int i = 0; i < 12; i++)
        w.obj(3 + i, std::string("<< /Type /Font /Subtype /Type1 /BaseFont /") + BASE[i] + " /Encoding /WinAnsiEncoding >>");
    {
        std::string info = "<< /Producer (microDeck Writer) /Creator (microDeck Writer)";
        if (!d.meta.title.empty()) info += " /Title " + pdf_str(d.meta.title);
        if (!d.meta.author.empty()) info += " /Author " + pdf_str(d.meta.author);
        if (!d.meta.subject.empty()) info += " /Subject " + pdf_str(d.meta.subject);
        w.obj(15, info + " >>");
    }
    std::string fonts = "/Font <<";
    for (int i = 0; i < 12; i++) fonts += " /F" + std::to_string(i) + " " + std::to_string(3 + i) + " 0 R";
    fonts += " >>";
    int pages = d.F.pages;
    float H = d.page.h / 20.0f, W = d.page.w / 20.0f;
    int n = (int)d.P.size(), pi = 0;
    for (int k = 0; k < pages && w.ok; k++) {
        if (files::progress) files::progress(k * 100 / pages);
        std::string o;
        PageOut po{d, o, k, H};
        // the paragraphs with lines on this page
        while (pi < n && !d.P[pi].L.empty() && d.P[pi].L.back().pg < k) pi++;
        for (int p = pi; p < n; p++) {
            const Para &q = d.P[p];
            if (q.start_pg > k) break;
            if (q.tbl) {
                int s = d.table_start(p);
                const Table *t = d.table_of(q);
                if (t && (p - s) % t->cols == 0 && q.start_pg == k) table_row_out(d, po, p);
            }
            for (int li = 0; li < (int)q.L.size(); li++)
                if (q.L[li].pg == k) line_out(d, po, q, li);
        }
        if (d.page.header) hf_out(d, po, true);
        if (d.page.footer) hf_out(d, po, false);
        int cobj = 20 + 2 * k, pobj = 21 + 2 * k;
        w.obj(cobj, "<< /Length " + std::to_string(o.size()) + " >>\nstream\n" + o + "\nendstream");
        w.obj(pobj, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + num(W) + " " + num(H) + "] /Resources << " + fonts + " >> /Contents " + std::to_string(cobj) + " 0 R >>");
    }
    std::string kids = "[";
    for (int k = 0; k < pages; k++) kids += std::to_string(21 + 2 * k) + " 0 R ";
    kids += "]";
    w.obj(2, "<< /Type /Pages /Kids " + kids + " /Count " + std::to_string(pages) + " >>");
    w.obj(1, "<< /Type /Catalog /Pages 2 0 R >>");
    long xref = ftell(f);
    int nobj = (int)w.offs.size();
    std::string x = "xref\n0 " + std::to_string(nobj) + "\n0000000000 65535 f \n";
    for (int i = 1; i < nobj; i++) {
        char b[24];
        if (w.offs[i]) snprintf(b, sizeof b, "%010ld 00000 n \n", w.offs[i]);
        else snprintf(b, sizeof b, "0000000000 65535 f \n");
        x += b;
    }
    x += "trailer\n<< /Size " + std::to_string(nobj) + " /Root 1 0 R /Info 15 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    w.raw(x);
    bool ok = w.ok && fclose(f) == 0;
    if (!ok && err) *err = "the card is full or was taken out";
    return ok;
}
