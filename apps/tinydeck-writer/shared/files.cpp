#include "files.h"
#include "files_int.h"
#include "layout.h"
#include "mz.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <algorithm>
#include <math.h>

namespace files {
void (*progress)(int pct) = nullptr;
}

// ---------------------------------------------------------------- the zip writer
static void le16(std::string &o, unsigned v) { o += (char)v; o += (char)(v >> 8); }
static void le32(std::string &o, uint32_t v) { le16(o, v & 0xFFFF); le16(o, v >> 16); }
static const unsigned ZTIME = 0x6000, ZDATE = 0x5B79;   // 2025-11-25 12:00
bool ZipW::open(const std::string &path)
{
    f = fopen(path.c_str(), "wb");
    ok = f != nullptr;
    return ok;
}
void ZipW::begin(const char *name)
{
    if (!ok) return;
    E e;
    e.name = name;
    e.off = (uint32_t)ftell(f);
    std::string h;
    le32(h, 0x04034b50); le16(h, 20); le16(h, 0); le16(h, 0); le16(h, ZTIME); le16(h, ZDATE);
    le32(h, 0); le32(h, 0); le32(h, 0); le16(h, (unsigned)e.name.size()); le16(h, 0);
    h += e.name;
    if (fwrite(h.data(), 1, h.size(), f) != h.size()) ok = false;
    ents.push_back(e);
    pend.clear();
}
void ZipW::flush()
{
    if (!ok || ents.empty() || pend.empty()) { pend.clear(); return; }
    E &e = ents.back();
    e.crc = (uint32_t)mz_crc32(e.crc, (const unsigned char *)pend.data(), pend.size());
    e.size += (uint32_t)pend.size();
    if (fwrite(pend.data(), 1, pend.size(), f) != pend.size()) ok = false;
    pend.clear();
}
void ZipW::end()
{
    flush();
    if (!ok) return;
    E &e = ents.back();
    long here = ftell(f);
    std::string h;
    le32(h, e.crc); le32(h, e.size); le32(h, e.size);
    fseek(f, e.off + 14, SEEK_SET);
    if (fwrite(h.data(), 1, 12, f) != 12) ok = false;
    fseek(f, here, SEEK_SET);
}
bool ZipW::close()
{
    if (!f) return false;
    if (ok) {
        uint32_t cd = (uint32_t)ftell(f);
        std::string c;
        for (auto &e : ents) {
            le32(c, 0x02014b50); le16(c, 20); le16(c, 20); le16(c, 0); le16(c, 0); le16(c, ZTIME); le16(c, ZDATE);
            le32(c, e.crc); le32(c, e.size); le32(c, e.size); le16(c, (unsigned)e.name.size()); le16(c, 0); le16(c, 0);
            le16(c, 0); le16(c, 0); le32(c, 0); le32(c, e.off);
            c += e.name;
        }
        uint32_t cs = (uint32_t)c.size();
        le32(c, 0x06054b50); le16(c, 0); le16(c, 0); le16(c, (unsigned)ents.size()); le16(c, (unsigned)ents.size());
        le32(c, cs); le32(c, cd); le16(c, 0);
        if (fwrite(c.data(), 1, c.size(), f) != c.size()) ok = false;
    }
    if (fclose(f) != 0) ok = false;
    f = nullptr;
    return ok;
}

// ---------------------------------------------------------------- reading a zip entry
struct ZipFeed { XmlReader *r; size_t total, done; };
static size_t zip_cb(void *op, mz_uint64 ofs, const void *buf, size_t n)
{
    (void)ofs;
    ZipFeed *z = (ZipFeed *)op;
    z->r->feed((const char *)buf, n);
    z->done += n;
    if (files::progress && z->total) files::progress((int)(z->done * 100 / z->total));
    return n;
}
bool zip_parse(const std::string &path, const char *entry, XmlSink *sink, std::string *err)
{
    mz_zip_archive z;
    memset(&z, 0, sizeof z);
    if (!mz_zip_reader_init_file(&z, path.c_str(), 0)) { if (err) *err = "not a zip file"; return false; }
    int i = mz_zip_reader_locate_file(&z, entry, nullptr, 0);
    if (i < 0) { mz_zip_reader_end(&z); if (err) *err = std::string("no ") + entry; return false; }
    mz_zip_archive_file_stat st;
    mz_zip_reader_file_stat(&z, (mz_uint)i, &st);
    XmlReader r(sink);
    ZipFeed zf = {&r, (size_t)st.m_uncomp_size, 0};
    bool ok = mz_zip_reader_extract_to_callback(&z, (mz_uint)i, zip_cb, &zf, 0);
    r.finish();
    mz_zip_reader_end(&z);
    if (!ok && err) *err = std::string("could not unpack ") + entry;
    return ok;
}
bool zip_has(const std::string &path, const char *entry)
{
    mz_zip_archive z;
    memset(&z, 0, sizeof z);
    if (!mz_zip_reader_init_file(&z, path.c_str(), 0)) return false;
    bool has = mz_zip_reader_locate_file(&z, entry, nullptr, 0) >= 0;
    mz_zip_reader_end(&z);
    return has;
}

// ---------------------------------------------------------------- units and names
int parse_len(const char *s)
{
    if (!s) return 0;
    char *e;
    double v = strtod(s, &e);
    while (*e == ' ') e++;
    if (!strncmp(e, "cm", 2)) return (int)lround(v * 567.0);
    if (!strncmp(e, "mm", 2)) return (int)lround(v * 56.7);
    if (!strncmp(e, "in", 2)) return (int)lround(v * 1440.0);
    if (!strncmp(e, "pt", 2)) return (int)lround(v * 20.0);
    if (!strncmp(e, "pc", 2)) return (int)lround(v * 240.0);
    if (!strncmp(e, "px", 2)) return (int)lround(v * 15.0);
    return (int)lround(v * 567.0);
}
std::string cm(int tw)
{
    char b[24];
    snprintf(b, sizeof b, "%.3fcm", tw / 567.0);
    return b;
}
std::string pt(int hp)
{
    char b[16];
    if (hp % 2) snprintf(b, sizeof b, "%d.5pt", hp / 2);
    else snprintf(b, sizeof b, "%dpt", hp / 2);
    return b;
}
int fam_of_name(const std::string &n0)
{
    std::string n;
    for (char c : n0) n += (char)tolower((unsigned char)c);
    static const char *MONO[] = {"mono", "courier", "consol", "code", "fixed", "typewriter", "menlo", "monaco", "inconsolata"};
    static const char *SANS[] = {"sans", "arial", "helvet", "calibri", "verdana", "tahoma", "segoe", "roboto", "carlito", "trebuchet",
                                 "aptos", "gill", "futura", "ubuntu", "cantarell", "lato", "montserrat", "frutiger", "century gothic", "franklin", "inter"};
    for (auto m : MONO) if (n.find(m) != std::string::npos) return FAM_MONO;
    for (auto m : SANS) if (n.find(m) != std::string::npos) return FAM_SANS;
    return FAM_SERIF;
}
uint32_t parse_color(const char *s)
{
    if (!s) return 0;
    if (*s == '#') s++;
    return (uint32_t)strtoul(s, nullptr, 16) & 0xFFFFFF;
}
std::string hex6(uint32_t c)
{
    char b[8];
    snprintf(b, sizeof b, "%06X", (unsigned)(c & 0xFFFFFF));
    return b;
}
void overlay(CharAttr &a, const CharAttr &b)
{
    uint16_t m = b.mask;
    if (m & CA_FAM) a.fam = b.fam;
    if (m & CA_SIZE) a.size = b.size;
    if (m & CA_BOLD) a.bold = b.bold;
    if (m & CA_ITALIC) a.italic = b.italic;
    if (m & CA_UNDER) a.under = b.under;
    if (m & CA_STRIKE) a.strike = b.strike;
    if (m & CA_POS) a.pos = b.pos;
    if (m & CA_COLOR) a.color = b.color;
    if (m & CA_HILITE) a.hilite = b.hilite;
    if (m & CA_CAPS) a.caps = b.caps;
    a.mask |= m;
}
void overlay(ParaAttr &a, const ParaAttr &b)
{
    uint16_t m = b.mask;
    if (m & PA_ALIGN) a.align = b.align;
    if (m & PA_INDL) a.ind_l = b.ind_l;
    if (m & PA_INDR) a.ind_r = b.ind_r;
    if (m & PA_INDF) a.ind_f = b.ind_f;
    if (m & PA_BEFORE) a.before = b.before;
    if (m & PA_AFTER) a.after = b.after;
    if (m & PA_LINE) a.line = b.line;
    if (m & PA_LIST) { a.list = b.list; a.level = b.level; }
    if (m & PA_BREAK) a.brk = b.brk;
    if (m & PA_KEEP) a.keep = b.keep;
    a.mask |= m;
}

// ---------------------------------------------------------------- the builder
void Builder::para_begin(int style, const ParaAttr &pa, uint16_t mark)
{
    if (in_cell) {
        if (tdepth > 1 || cell_has_p) { if (!cell.t.empty() || cell_has_p) text("\n", mark); return; }
        cell.style = (uint8_t)style;
        cell.pa = pa;
        cell.pa.mask &= ~(PA_LIST | PA_BREAK);
        if (cell.runs.empty()) cell.runs.push_back({0, mark});
        cell_has_p = true;
        return;
    }
    if (in_p) para_end();
    p = Para();
    p.style = (uint8_t)style;
    p.pa = pa;
    p.runs.push_back({0, mark});
    if (pending_break) { p.pa.mask |= PA_BREAK; p.pa.brk = true; pending_break = false; }
    in_p = true;
}
void Builder::text(const std::string &s, uint16_t attr)
{
    if (s.empty()) return;
    if (!in_cell && !in_p) para_begin(S_DEFAULT, ParaAttr(), attr);
    Para &q = target();
    q.t += s;
    for (size_t k = 0; k < s.size(); k += 60000) q.runs.push_back({(uint16_t)std::min<size_t>(60000, s.size() - k), attr});
}
void Builder::para_end()
{
    if (in_cell) return;
    if (!in_p) return;
    p.normalize();
    out.push_back(std::move(p));
    p = Para();
    in_p = false;
}
void Builder::page_break_next()
{
    if (in_cell) return;
    if (in_p) {   // the rest of this paragraph goes on the next page
        Para keep = p;
        para_end();
        p = Para();
        p.style = keep.style;
        p.pa = keep.pa;
        p.pa.mask |= PA_BREAK;
        p.pa.brk = true;
        p.runs.push_back({0, keep.runs.empty() ? (uint16_t)0 : keep.runs.back().attr});
        in_p = true;
    } else pending_break = true;
}
void Builder::table_begin()
{
    if (tdepth++ > 0) return;
    para_end();
    rows.clear();
    colw.clear();
}
void Builder::column(int w, int repeat)
{
    if (tdepth != 1) return;
    for (int i = 0; i < repeat && colw.size() < 20; i++) colw.push_back(w);
}
void Builder::row_begin() { if (tdepth == 1) rows.emplace_back(); }
void Builder::cell_begin()
{
    if (tdepth != 1) return;
    cell = Para();
    cell.style = S_TABLE;
    in_cell = true;
    cell_has_p = false;
}
void Builder::cell_end()
{
    if (tdepth != 1 || !in_cell) return;
    if (cell.runs.empty()) cell.runs.push_back({0, 0});
    cell.normalize();
    if (rows.empty()) rows.emplace_back();
    rows.back().push_back(cell);
    in_cell = false;
}
void Builder::row_end() {}
void Builder::table_end()
{
    if (--tdepth > 0) return;
    in_cell = false;
    size_t cols = colw.size();
    for (auto &r : rows) cols = std::max(cols, r.size());
    if (cols == 0 || rows.empty()) return;
    cols = std::min<size_t>(cols, 20);
    Table t;
    t.id = next_id++;
    t.cols = (uint8_t)cols;
    int def = 9638 / (int)cols;
    for (size_t c = 0; c < cols; c++) t.w.push_back(c < colw.size() && colw[c] > 100 ? colw[c] : def);
    for (auto &r : rows) {
        r.resize(cols);
        for (auto &c : r) {
            if (c.runs.empty()) { c.style = S_TABLE; c.runs.push_back({0, 0}); }
            c.tbl = t.id;
            out.push_back(c);
        }
    }
    tables.push_back(t);
    rows.clear();
}
void Builder::finish(Doc &d)
{
    if (in_p) para_end();
    if (out.empty() || out.back().tbl) { Para e; e.runs.push_back({0, 0}); out.push_back(e); }
    for (auto &q : out) q.normalize();
    d.P.swap(out);
    d.tables.swap(tables);
}

// ---------------------------------------------------------------- plain text
static bool txt_load(Doc &d, const std::string &path, std::string *err)
{
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) { if (err) *err = "cannot open it"; return false; }
    std::vector<Para> ps;
    std::string line;
    char buf[1024];
    bool utf8 = true;   // UTF-8 unless it does not decode
    auto add = [&](const std::string &raw) {
        Para q;
        std::string s = raw;
        if (!s.empty() && s.back() == '\r') s.pop_back();
        q.t = utf8 ? utf8_to_cp(s.data(), s.size()) : s;
        q.runs.push_back({(uint16_t)std::min<size_t>(q.t.size(), 65000), 0});
        if (q.t.size() > 65000) q.t.resize(65000);
        ps.push_back(std::move(q));
    };
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        for (size_t i = 0; i < n; i++) {
            if (buf[i] == '\n') { add(line); line.clear(); }
            else line += buf[i];
        }
    }
    fclose(f);
    if (!line.empty() || ps.empty()) add(line);
    d.P.swap(ps);
    d.tables.clear();
    return true;
}
static std::string cell_sep(const Doc &d, int p)
{
    int row, col;
    d.cell_of(p, &row, &col);
    const Table *t = d.table_of(d.P[p]);
    return col + 1 < (t ? t->cols : 1) ? "\t" : "\n";
}
static bool txt_save(const Doc &d, const std::string &path, std::string *err)
{
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) { if (err) *err = "cannot write it"; return false; }
    std::string o;
    bool ok = true;
    for (int p = 0; p < (int)d.P.size(); p++) {
        const Para &q = d.P[p];
        ParaFmt pf = d.para_fmt(q);
        if (pf.list) o += pf.list == LS_BULLET ? std::string(pf.level * 2, ' ') + "- " : std::string(pf.level * 2, ' ') + lay::list_label(pf, q.num) + " ";
        for (uint8_t c : q.t) {
            if (c == 1 || c == 2) continue;
            cp_to_utf8(c, o);
        }
        o += q.tbl ? cell_sep(d, p) : "\n";
        if (o.size() > 4096) { ok &= fwrite(o.data(), 1, o.size(), f) == o.size(); o.clear(); }
    }
    ok &= fwrite(o.data(), 1, o.size(), f) == o.size();
    ok &= fclose(f) == 0;
    if (!ok && err) *err = "the card is full or was taken out";
    return ok;
}

// ---------------------------------------------------------------- HTML
static bool html_save(const Doc &d, const std::string &path, std::string *err)
{
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) { if (err) *err = "cannot write it"; return false; }
    std::string o = "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>";
    xml_esc(o, d.meta.title.empty() ? std::string("Document") : d.meta.title);
    o += "</title><meta name=\"generator\" content=\"microDeck Writer\">\n<style>body{font-family:'Liberation Serif',serif;max-width:46em;margin:2em auto;padding:0 1em}"
         "h1,h2,h3,h4,.title,.subtitle{font-family:'Liberation Sans',sans-serif}table{border-collapse:collapse}td{border:1px solid #000;padding:.2em .4em;vertical-align:top}"
         "pre{font-family:'Liberation Mono',monospace}</style></head><body>\n";
    bool ok = true;
    int list_open = 0;   // 1 ul 2 ol
    auto flush = [&]() { if (o.size() > 4096) { ok &= fwrite(o.data(), 1, o.size(), f) == o.size(); o.clear(); } };
    for (int p = 0; p < (int)d.P.size(); p++) {
        const Para &q = d.P[p];
        ParaFmt pf = d.para_fmt(q);
        if (list_open && pf.list != list_open) { o += list_open == 1 ? "</ul>\n" : "</ol>\n"; list_open = 0; }
        if (q.tbl) {
            int s = d.table_start(p), row, col;
            d.cell_of(p, &row, &col);
            if (p == s) o += "<table>\n";
            if (col == 0) o += "<tr>";
            o += "<td>";
        } else if (pf.list && !list_open) { list_open = pf.list; o += pf.list == LS_BULLET ? "<ul>\n" : "<ol>\n"; }
        const char *tag = "p";
        switch (q.style) {
            case S_H1: tag = "h1"; break;
            case S_H2: tag = "h2"; break;
            case S_H3: tag = "h3"; break;
            case S_H4: tag = "h4"; break;
            case S_QUOTE: tag = "blockquote"; break;
            case S_PRE: tag = "pre"; break;
        }
        if (pf.list) tag = "li";
        std::string style;
        if (pf.align == AL_CENTER) style += "text-align:center;";
        else if (pf.align == AL_RIGHT) style += "text-align:right;";
        else if (pf.align == AL_JUSTIFY) style += "text-align:justify;";
        if (pf.brk) style += "page-break-before:always;";
        if (q.tbl) tag = nullptr;
        if (tag) {
            o += "<"; o += tag;
            if (q.style == S_TITLE) o += " class=\"title\" style=\"font-size:28pt;font-weight:bold;text-align:center\"";
            else if (q.style == S_SUBTITLE) o += " class=\"subtitle\" style=\"font-size:18pt;text-align:center\"";
            else if (!style.empty()) { o += " style=\""; o += style; o += "\""; }
            o += ">";
        }
        int pos = 0;
        for (auto &r : q.runs) {
            std::string seg = q.t.substr(pos, r.len);
            pos += r.len;
            const CharAttr &a = attrs::get(r.attr);
            std::string open, close;
            if ((a.mask & CA_BOLD) && a.bold) { open += "<b>"; close = "</b>" + close; }
            if ((a.mask & CA_ITALIC) && a.italic) { open += "<i>"; close = "</i>" + close; }
            if ((a.mask & CA_UNDER) && a.under) { open += "<u>"; close = "</u>" + close; }
            if ((a.mask & CA_STRIKE) && a.strike) { open += "<s>"; close = "</s>" + close; }
            if ((a.mask & CA_POS) && a.pos == POS_SUPER) { open += "<sup>"; close = "</sup>" + close; }
            if ((a.mask & CA_POS) && a.pos == POS_SUB) { open += "<sub>"; close = "</sub>" + close; }
            std::string css;
            if (a.mask & CA_COLOR) css += "color:#" + hex6(a.color) + ";";
            if (a.mask & CA_HILITE) css += "background:#" + hex6(a.hilite) + ";";
            if (a.mask & CA_SIZE) css += "font-size:" + pt(a.size) + ";";
            if (a.mask & CA_FAM) css += a.fam == FAM_MONO ? "font-family:monospace;" : a.fam == FAM_SANS ? "font-family:sans-serif;" : "font-family:serif;";
            if ((a.mask & CA_CAPS) && a.caps) css += "text-transform:uppercase;";
            if (!css.empty()) { open += "<span style=\"" + css + "\">"; close = "</span>" + close; }
            o += open;
            for (uint8_t c : seg) {
                if (c == '\n') o += "<br>";
                else if (c == '\t') o += "&emsp;";
                else if (c == 1 || c == 2) {}
                else { std::string one(1, (char)c); xml_esc(o, one); }
            }
            o += close;
        }
        if (tag) { o += "</"; o += tag; o += ">\n"; }
        if (q.tbl) {
            int s = d.table_start(p), row, col;
            d.cell_of(p, &row, &col);
            const Table *t = d.table_of(q);
            o += "</td>";
            if (col + 1 == (t ? t->cols : 1)) o += "</tr>\n";
            if (p + 1 >= (int)d.P.size() || d.P[p + 1].tbl != q.tbl) o += "</table>\n";
            (void)s;
        }
        flush();
    }
    if (list_open) o += list_open == 1 ? "</ul>\n" : "</ol>\n";
    o += "</body></html>\n";
    ok &= fwrite(o.data(), 1, o.size(), f) == o.size();
    ok &= fclose(f) == 0;
    if (!ok && err) *err = "the card is full or was taken out";
    return ok;
}

// ---------------------------------------------------------------- choosing
namespace files {
Fmt fmt_of(const std::string &p)
{
    size_t dot = p.rfind('.');
    if (dot == std::string::npos) return F_UNKNOWN;
    std::string e;
    for (size_t i = dot + 1; i < p.size(); i++) e += (char)tolower((unsigned char)p[i]);
    if (e == "odt" || e == "ott") return F_ODT;
    if (e == "docx" || e == "dotx") return F_DOCX;
    if (e == "txt" || e == "md" || e == "text" || e == "csv" || e == "log" || e == "ini" || e == "lua" || e == "py") return F_TXT;
    if (e == "html" || e == "htm") return F_HTML;
    if (e == "pdf") return F_PDF;
    return F_UNKNOWN;
}
const char *ext_of(Fmt f)
{
    switch (f) {
        case F_ODT: return ".odt";
        case F_DOCX: return ".docx";
        case F_TXT: return ".txt";
        case F_HTML: return ".html";
        case F_PDF: return ".pdf";
        default: return "";
    }
}
bool load(Doc &d, const std::string &path, std::string *err)
{
    Fmt f = fmt_of(path);
    Doc tmp;
    bool ok = false;
    tmp.P.clear();
    switch (f) {
        case F_ODT: ok = odt_load(tmp, path, err); break;
        case F_DOCX: ok = docx_load(tmp, path, err); break;
        case F_TXT: ok = txt_load(tmp, path, err); break;
        default: if (err) *err = "Writer cannot open this kind of file"; return false;
    }
    if (!ok) return false;
    if (tmp.P.empty()) { Para e; e.runs.push_back({0, 0}); tmp.P.push_back(e); }
    d.clear();
    d.P.swap(tmp.P);
    d.tables.swap(tmp.tables);
    d.page = tmp.page;
    d.meta = tmp.meta;
    d.cur = d.anchor = Pos();
    d.dirty = false;
    d.changed_from = 0;
    d.version++;
    return true;
}
bool save(Doc &d, const std::string &path, Fmt f, std::string *err)
{
    // to a new name first, so a failure leaves the old file as it was
    std::string tmp = path + ".tmp";
    bool ok = false;
    switch (f) {
        case F_ODT: ok = odt_save(d, tmp, err); break;
        case F_DOCX: ok = docx_save(d, tmp, err); break;
        case F_TXT: ok = txt_save(d, tmp, err); break;
        case F_HTML: ok = html_save(d, tmp, err); break;
        case F_PDF: ok = pdf_save(d, tmp, err); break;
        default: if (err) *err = "unknown format"; return false;
    }
    if (!ok) { remove(tmp.c_str()); return false; }
    remove(path.c_str());
    if (rename(tmp.c_str(), path.c_str()) != 0) { if (err) *err = "could not rename the saved file"; return false; }
    return true;
}
}  // namespace files
