// Word (.docx, Office Open XML): paragraphs, runs, styles, lists, tables, the page, header and footer.
#include "files.h"
#include "files_int.h"
#include "layout.h"
#include <string.h>
#include <stdlib.h>
#include <algorithm>

// ---------------------------------------------------------------- writing
static std::string rpr(const CharAttr &a)
{
    std::string o;
    if (a.mask & CA_FAM) { const char *f = FAM_NAME[a.fam % 3]; o += std::string("<w:rFonts w:ascii=\"") + f + "\" w:hAnsi=\"" + f + "\" w:cs=\"" + f + "\"/>"; }
    if (a.mask & CA_BOLD) o += a.bold ? "<w:b/><w:bCs/>" : "<w:b w:val=\"0\"/>";
    if (a.mask & CA_ITALIC) o += a.italic ? "<w:i/><w:iCs/>" : "<w:i w:val=\"0\"/>";
    if (a.mask & CA_CAPS) o += a.caps ? "<w:caps/>" : "<w:caps w:val=\"0\"/>";
    if (a.mask & CA_STRIKE) o += a.strike ? "<w:strike/>" : "<w:strike w:val=\"0\"/>";
    if (a.mask & CA_COLOR) o += "<w:color w:val=\"" + hex6(a.color) + "\"/>";
    if (a.mask & CA_SIZE) o += "<w:sz w:val=\"" + std::to_string(a.size) + "\"/><w:szCs w:val=\"" + std::to_string(a.size) + "\"/>";
    if (a.mask & CA_HILITE) o += "<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"" + hex6(a.hilite) + "\"/>";
    if (a.mask & CA_UNDER) o += a.under == 2 ? "<w:u w:val=\"double\"/>" : a.under ? "<w:u w:val=\"single\"/>" : "<w:u w:val=\"none\"/>";
    if (a.mask & CA_POS) o += a.pos == POS_SUPER ? "<w:vertAlign w:val=\"superscript\"/>" : a.pos == POS_SUB ? "<w:vertAlign w:val=\"subscript\"/>" : "<w:vertAlign w:val=\"baseline\"/>";
    return o;
}
static std::string ppr_body(const ParaAttr &a, bool numbering, int num_id)
{
    std::string o;
    if ((a.mask & PA_KEEP)) o += a.keep ? "<w:keepNext/>" : "<w:keepNext w:val=\"0\"/>";
    if ((a.mask & PA_BREAK) && a.brk) o += "<w:pageBreakBefore/>";
    if (numbering && (a.mask & PA_LIST) && a.list) o += "<w:numPr><w:ilvl w:val=\"" + std::to_string(a.level) + "\"/><w:numId w:val=\"" + std::to_string(num_id) + "\"/></w:numPr>";
    if (a.mask & (PA_BEFORE | PA_AFTER | PA_LINE)) {
        o += "<w:spacing";
        if (a.mask & PA_BEFORE) o += " w:before=\"" + std::to_string(a.before) + "\"";
        if (a.mask & PA_AFTER) o += " w:after=\"" + std::to_string(a.after) + "\"";
        if (a.mask & PA_LINE) o += " w:line=\"" + std::to_string(a.line * 240 / 100) + "\" w:lineRule=\"auto\"";
        o += "/>";
    }
    if (a.mask & (PA_INDL | PA_INDR | PA_INDF)) {
        o += "<w:ind";
        if (a.mask & PA_INDL) o += " w:left=\"" + std::to_string(a.ind_l) + "\"";
        if (a.mask & PA_INDR) o += " w:right=\"" + std::to_string(a.ind_r) + "\"";
        if (a.mask & PA_INDF) o += a.ind_f >= 0 ? " w:firstLine=\"" + std::to_string(a.ind_f) + "\"" : " w:hanging=\"" + std::to_string(-a.ind_f) + "\"";
        o += "/>";
    }
    if (a.mask & PA_ALIGN) { static const char *J[4] = {"left", "center", "right", "both"}; o += std::string("<w:jc w:val=\"") + J[a.align & 3] + "\"/>"; }
    return o;
}
static void put_runs(ZipW &z, const Para &q)
{
    int pos = 0;
    std::string o;
    for (auto &r : q.runs) {
        if (!r.len) continue;
        std::string rp = r.attr ? rpr(attrs::get(r.attr)) : "";
        std::string open = "<w:r>" + (rp.empty() ? "" : "<w:rPr>" + rp + "</w:rPr>");
        std::string t;
        auto flush_t = [&]() { if (!t.empty()) { o += open + "<w:t xml:space=\"preserve\">" + t + "</w:t></w:r>"; t.clear(); } };
        for (int i = pos; i < pos + r.len; i++) {
            uint8_t c = q.t[i];
            if (c == '\t') { flush_t(); o += open + "<w:tab/></w:r>"; }
            else if (c == '\n') { flush_t(); o += open + "<w:br/></w:r>"; }
            else if (c == 1 || c == 2) {
                flush_t();
                o += std::string("<w:fldSimple w:instr=\"") + (c == 1 ? " PAGE " : " NUMPAGES ") + "\">" + open + "<w:t>1</w:t></w:r></w:fldSimple>";
            } else { std::string one(1, (char)c); xml_esc(t, one); }
        }
        flush_t();
        pos += r.len;
        if (o.size() > 2048) { z.put(o); o.clear(); }
    }
    z.put(o);
}
static void put_para(ZipW &z, const Doc &d, const Para &q, int num_id)
{
    std::string o = "<w:p><w:pPr><w:pStyle w:val=\"";
    o += STYLES[q.style].docx;
    o += "\"/>";
    o += ppr_body(q.pa, true, num_id);
    if (q.t.empty() && !q.runs.empty() && q.runs[0].attr) o += "<w:rPr>" + rpr(attrs::get(q.runs[0].attr)) + "</w:rPr>";
    o += "</w:pPr>";
    z.put(o);
    put_runs(z, q);
    z.put("</w:p>");
    (void)d;
}
static std::string hf_part(const char *root, const std::string &t, uint8_t al, const char *style)
{
    static const char *J[4] = {"left", "center", "right", "both"};
    std::string o = std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<w:") + root +
                    " xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><w:p><w:pPr><w:pStyle w:val=\"" +
                    style + "\"/><w:jc w:val=\"" + J[al & 3] + "\"/></w:pPr>";
    std::string run;
    for (uint8_t c : t) {
        if (c == 1 || c == 2) {
            if (!run.empty()) { o += "<w:r><w:t xml:space=\"preserve\">" + run + "</w:t></w:r>"; run.clear(); }
            o += std::string("<w:fldSimple w:instr=\"") + (c == 1 ? " PAGE " : " NUMPAGES ") + "\"><w:r><w:t>1</w:t></w:r></w:fldSimple>";
        } else { std::string one(1, (char)c); xml_esc(run, one); }
    }
    if (!run.empty()) o += "<w:r><w:t xml:space=\"preserve\">" + run + "</w:t></w:r>";
    o += std::string("</w:p></w:") + root + ">";
    return o;
}

bool docx_save(const Doc &d, const std::string &path, std::string *err)
{
    ZipW z;
    if (!z.open(path)) { if (err) *err = "cannot write it"; return false; }
    // every numbered list starts again at 1: a numbering instance each; bullets share one
    std::vector<int> num_of(d.P.size(), 0);
    int nums = 1;   // 1: the bullets
    {
        bool in = false;
        int kind = 0;
        for (size_t i = 0; i < d.P.size(); i++) {
            ParaFmt pf = d.para_fmt(d.P[i]);
            if (pf.list == LS_NUMBER) { if (!in || kind != LS_NUMBER) nums++; num_of[i] = nums; }
            else if (pf.list == LS_BULLET) num_of[i] = 1;
            in = pf.list != 0;
            kind = pf.list;
        }
    }
    const Page &pg = d.page;
    z.begin("[Content_Types].xml");
    z.put("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
          "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>"
          "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/>"
          "<Override PartName=\"/word/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml\"/>"
          "<Override PartName=\"/word/numbering.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.numbering+xml\"/>"
          "<Override PartName=\"/word/header1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.header+xml\"/>"
          "<Override PartName=\"/word/footer1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.footer+xml\"/>"
          "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>"
          "</Types>");
    z.end();
    z.begin("_rels/.rels");
    z.put("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
          "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/>"
          "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
          "</Relationships>");
    z.end();
    {
        z.begin("docProps/core.xml");
        std::string o = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\">";
        if (!d.meta.title.empty()) { o += "<dc:title>"; xml_esc(o, d.meta.title); o += "</dc:title>"; }
        if (!d.meta.subject.empty()) { o += "<dc:subject>"; xml_esc(o, d.meta.subject); o += "</dc:subject>"; }
        if (!d.meta.author.empty()) { o += "<dc:creator>"; xml_esc(o, d.meta.author); o += "</dc:creator>"; }
        if (!d.meta.keywords.empty()) { o += "<cp:keywords>"; xml_esc(o, d.meta.keywords); o += "</cp:keywords>"; }
        o += "</cp:coreProperties>";
        z.put(o);
        z.end();
    }
    z.begin("word/_rels/document.xml.rels");
    z.put("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
          "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
          "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/numbering\" Target=\"numbering.xml\"/>"
          "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/header\" Target=\"header1.xml\"/>"
          "<Relationship Id=\"rId4\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/footer\" Target=\"footer1.xml\"/>"
          "</Relationships>");
    z.end();
    // styles
    {
        z.begin("word/styles.xml");
        std::string o = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
                        "<w:docDefaults><w:rPrDefault><w:rPr><w:rFonts w:ascii=\"Liberation Serif\" w:hAnsi=\"Liberation Serif\" w:cs=\"Liberation Serif\" w:eastAsia=\"Liberation Serif\"/>"
                        "<w:sz w:val=\"24\"/><w:szCs w:val=\"24\"/><w:lang w:val=\"en-US\"/></w:rPr></w:rPrDefault><w:pPrDefault><w:pPr><w:spacing w:after=\"0\" w:line=\"240\" w:lineRule=\"auto\"/></w:pPr></w:pPrDefault></w:docDefaults>";
        for (int i = 0; i < S_COUNT; i++) {
            const Style &s = STYLES[i];
            o += std::string("<w:style w:type=\"paragraph\"") + (i == S_DEFAULT ? " w:default=\"1\"" : "") + " w:styleId=\"" + s.docx + "\"><w:name w:val=\"" +
                 (i == S_DEFAULT ? "Normal" : (s.outline ? std::string("heading ") + std::to_string(s.outline) : std::string(s.name))) + "\"/>";
            if (i != S_DEFAULT) o += "<w:basedOn w:val=\"Normal\"/>";
            o += std::string("<w:next w:val=\"") + STYLES[s.next].docx + "\"/><w:qFormat/><w:pPr>";
            ParaAttr pa;
            pa.mask = PA_BEFORE | PA_AFTER | PA_LINE;
            pa.before = s.before; pa.after = s.after; pa.line = s.line;
            if (s.align) { pa.mask |= PA_ALIGN; pa.align = s.align; }
            if (s.ind_l || s.ind_r) { pa.mask |= PA_INDL | PA_INDR; pa.ind_l = s.ind_l; pa.ind_r = s.ind_r; }
            if (s.keep) { pa.mask |= PA_KEEP; pa.keep = true; }
            o += ppr_body(pa, false, 0);
            if (s.outline) o += "<w:outlineLvl w:val=\"" + std::to_string(s.outline - 1) + "\"/>";
            o += "</w:pPr><w:rPr>";
            CharAttr ca;
            ca.mask = CA_FAM | CA_SIZE;
            ca.fam = s.fam; ca.size = s.size;
            if (s.bold) { ca.mask |= CA_BOLD; ca.bold = true; }
            if (s.italic) { ca.mask |= CA_ITALIC; ca.italic = true; }
            o += rpr(ca);
            o += "</w:rPr></w:style>";
        }
        o += "<w:style w:type=\"table\" w:default=\"1\" w:styleId=\"TableNormal\"><w:name w:val=\"Normal Table\"/><w:tblPr><w:tblInd w:w=\"0\" w:type=\"dxa\"/>"
             "<w:tblCellMar><w:top w:w=\"57\" w:type=\"dxa\"/><w:left w:w=\"57\" w:type=\"dxa\"/><w:bottom w:w=\"57\" w:type=\"dxa\"/><w:right w:w=\"57\" w:type=\"dxa\"/></w:tblCellMar></w:tblPr></w:style>";
        o += "</w:styles>";
        z.put(o);
        z.end();
    }
    // numbering: 0 bullets, 1 numbers
    {
        z.begin("word/numbering.xml");
        std::string o = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<w:numbering xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">";
        for (int a = 0; a < 2; a++) {
            o += "<w:abstractNum w:abstractNumId=\"" + std::to_string(a) + "\"><w:multiLevelType w:val=\"hybridMultilevel\"/>";
            for (int lv = 0; lv < 9; lv++) {
                static const char *BUL[3] = {"\xE2\x80\xA2", "\xE2\x80\x93", "\xC2\xB7"};
                static const char *FMT[3] = {"decimal", "lowerLetter", "lowerRoman"};
                o += "<w:lvl w:ilvl=\"" + std::to_string(lv) + "\"><w:start w:val=\"1\"/><w:numFmt w:val=\"" + (a ? FMT[lv % 3] : "bullet") +
                     "\"/><w:lvlText w:val=\"" + (a ? "%" + std::to_string(lv + 1) + "." : std::string(BUL[lv % 3])) + "\"/><w:lvlJc w:val=\"left\"/><w:pPr><w:ind w:left=\"" +
                     std::to_string(lay::LIST_STEP * (lv + 1)) + "\" w:hanging=\"" + std::to_string(lay::LIST_STEP) + "\"/></w:pPr></w:lvl>";
            }
            o += "</w:abstractNum>";
        }
        o += "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"0\"/></w:num>";
        for (int n = 2; n <= nums; n++)
            o += "<w:num w:numId=\"" + std::to_string(n) + "\"><w:abstractNumId w:val=\"1\"/><w:lvlOverride w:ilvl=\"0\"><w:startOverride w:val=\"1\"/></w:lvlOverride></w:num>";
        o += "</w:numbering>";
        z.put(o);
        z.end();
    }
    z.begin("word/header1.xml");
    z.put(hf_part("hdr", pg.header ? pg.header_t : std::string(), pg.header_al, "Header"));
    z.end();
    z.begin("word/footer1.xml");
    z.put(hf_part("ftr", pg.footer ? pg.footer_t : std::string(), pg.footer_al, "Footer"));
    z.end();
    // the document
    z.begin("word/document.xml");
    z.put("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" "
          "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><w:body>");
    for (size_t i = 0; i < d.P.size(); i++) {
        const Para &q = d.P[i];
        if (files::progress && (i & 63) == 0) files::progress((int)(i * 100 / d.P.size()));
        if (q.tbl) {
            int s = d.table_start((int)i), row, col;
            d.cell_of((int)i, &row, &col);
            const Table *t = d.table_of(q);
            int cols = t ? t->cols : 1;
            if ((int)i == s) {
                std::string o = "<w:tbl><w:tblPr><w:tblW w:w=\"0\" w:type=\"auto\"/><w:tblBorders>";
                for (const char *b : {"top", "left", "bottom", "right", "insideH", "insideV"}) o += std::string("<w:") + b + " w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"000000\"/>";
                o += "</w:tblBorders><w:tblLayout w:type=\"fixed\"/></w:tblPr><w:tblGrid>";
                for (int c = 0; c < cols; c++) o += "<w:gridCol w:w=\"" + std::to_string(t ? t->w[c] : 2000) + "\"/>";
                o += "</w:tblGrid>";
                z.put(o);
            }
            if (col == 0) z.put("<w:tr>");
            z.put("<w:tc><w:tcPr><w:tcW w:w=\"" + std::to_string(t ? t->w[col] : 2000) + "\" w:type=\"dxa\"/></w:tcPr>");
            put_para(z, d, q, 0);
            z.put("</w:tc>");
            if (col + 1 == cols) z.put("</w:tr>");
            if (i + 1 >= d.P.size() || d.P[i + 1].tbl != q.tbl) z.put("</w:tbl>");
            continue;
        }
        put_para(z, d, q, num_of[i]);
    }
    std::string o = "<w:sectPr>";
    if (pg.header) o += "<w:headerReference w:type=\"default\" r:id=\"rId3\"/>";
    if (pg.footer) o += "<w:footerReference w:type=\"default\" r:id=\"rId4\"/>";
    o += "<w:pgSz w:w=\"" + std::to_string(pg.w) + "\" w:h=\"" + std::to_string(pg.h) + "\"" + (pg.w > pg.h ? " w:orient=\"landscape\"" : "") + "/>";
    o += "<w:pgMar w:top=\"" + std::to_string(pg.mt) + "\" w:right=\"" + std::to_string(pg.mr) + "\" w:bottom=\"" + std::to_string(pg.mb) + "\" w:left=\"" + std::to_string(pg.ml) +
         "\" w:header=\"" + std::to_string(pg.mt / 2) + "\" w:footer=\"" + std::to_string(pg.mb / 2) + "\" w:gutter=\"0\"/></w:sectPr></w:body></w:document>";
    z.put(o);
    z.end();
    bool ok = z.close();
    if (!ok && err) *err = "the card is full or was taken out";
    return ok;
}

// ---------------------------------------------------------------- reading
namespace {
static bool on(const std::vector<XmlAttr> &a)
{
    const char *v = xml_attr(a, "w:val");
    return !v || !(strcmp(v, "0") == 0 || strcmp(v, "false") == 0 || strcmp(v, "off") == 0 || strcmp(v, "none") == 0);
}
static uint32_t highlight_rgb(const char *v)
{
    static const struct { const char *n; uint32_t c; } H[] = {
        {"yellow", 0xFFFF00}, {"green", 0x00FF00}, {"cyan", 0x00FFFF}, {"magenta", 0xFF00FF}, {"blue", 0x0000FF}, {"red", 0xFF0000},
        {"darkBlue", 0x000080}, {"darkCyan", 0x008080}, {"darkGreen", 0x008000}, {"darkMagenta", 0x800080}, {"darkRed", 0x800000},
        {"darkYellow", 0x808000}, {"darkGray", 0x808080}, {"lightGray", 0xC0C0C0}, {"black", 0x000000}, {"white", 0xFFFFFF},
    };
    for (auto &h : H) if (!strcmp(v, h.n)) return h.c;
    return 0xFFFF00;
}
struct DStyle { std::string based, name, type; ParaAttr pa; CharAttr ca; int num_id = -1, ilvl = 0; };

// the properties inside w:pPr / w:rPr, wherever they are (styles, paragraphs, runs)
struct PropReader {
    void para(const std::string &n, const std::vector<XmlAttr> &a, ParaAttr &p, int *num_id, int *ilvl)
    {
        const char *v;
        if (n == "w:jc") {
            v = xml_attr(a, "w:val");
            if (!v) return;
            p.mask |= PA_ALIGN;
            p.align = !strcmp(v, "center") ? AL_CENTER : (!strcmp(v, "right") || !strcmp(v, "end")) ? AL_RIGHT : (!strcmp(v, "both") || !strcmp(v, "distribute")) ? AL_JUSTIFY : AL_LEFT;
        } else if (n == "w:ind") {
            if ((v = xml_attr(a, "w:left")) || (v = xml_attr(a, "w:start"))) { p.mask |= PA_INDL; p.ind_l = (int16_t)atoi(v); }
            if ((v = xml_attr(a, "w:right")) || (v = xml_attr(a, "w:end"))) { p.mask |= PA_INDR; p.ind_r = (int16_t)atoi(v); }
            if ((v = xml_attr(a, "w:firstLine"))) { p.mask |= PA_INDF; p.ind_f = (int16_t)atoi(v); }
            if ((v = xml_attr(a, "w:hanging"))) { p.mask |= PA_INDF; p.ind_f = (int16_t)-atoi(v); }
        } else if (n == "w:spacing") {
            if ((v = xml_attr(a, "w:before"))) { p.mask |= PA_BEFORE; p.before = (int16_t)atoi(v); }
            if ((v = xml_attr(a, "w:after"))) { p.mask |= PA_AFTER; p.after = (int16_t)atoi(v); }
            const char *rule = xml_attr(a, "w:lineRule");
            if ((v = xml_attr(a, "w:line")) && (!rule || !strcmp(rule, "auto"))) { p.mask |= PA_LINE; p.line = (uint16_t)std::max(50, atoi(v) * 100 / 240); }
        } else if (n == "w:pageBreakBefore") { p.mask |= PA_BREAK; p.brk = on(a); }
        else if (n == "w:keepNext") { p.mask |= PA_KEEP; p.keep = on(a); }
        else if (n == "w:ilvl") { if ((v = xml_attr(a, "w:val")) && ilvl) *ilvl = atoi(v); }
        else if (n == "w:numId") { if ((v = xml_attr(a, "w:val")) && num_id) *num_id = atoi(v); }
    }
    void run(const std::string &n, const std::vector<XmlAttr> &a, CharAttr &c)
    {
        const char *v;
        if (n == "w:b") { c.mask |= CA_BOLD; c.bold = on(a); }
        else if (n == "w:i") { c.mask |= CA_ITALIC; c.italic = on(a); }
        else if (n == "w:caps") { c.mask |= CA_CAPS; c.caps = on(a); }
        else if (n == "w:strike" || n == "w:dstrike") { c.mask |= CA_STRIKE; c.strike = on(a); }
        else if (n == "w:u") { c.mask |= CA_UNDER; v = xml_attr(a, "w:val"); c.under = !v ? 1 : !strcmp(v, "none") ? 0 : !strcmp(v, "double") ? 2 : 1; }
        else if (n == "w:sz") { if ((v = xml_attr(a, "w:val"))) { c.mask |= CA_SIZE; c.size = (uint16_t)std::max(2, atoi(v)); } }
        else if (n == "w:color") { if ((v = xml_attr(a, "w:val")) && strcmp(v, "auto")) { c.mask |= CA_COLOR; c.color = parse_color(v); } }
        else if (n == "w:highlight") { if ((v = xml_attr(a, "w:val")) && strcmp(v, "none")) { c.mask |= CA_HILITE; c.hilite = highlight_rgb(v); } }
        else if (n == "w:shd") { if ((v = xml_attr(a, "w:fill")) && strcmp(v, "auto") && strcmp(v, "FFFFFF")) { c.mask |= CA_HILITE; c.hilite = parse_color(v); } }
        else if (n == "w:vertAlign") {
            if ((v = xml_attr(a, "w:val"))) { c.mask |= CA_POS; c.pos = !strcmp(v, "superscript") ? POS_SUPER : !strcmp(v, "subscript") ? POS_SUB : POS_NORMAL; }
        } else if (n == "w:rFonts") {
            if ((v = xml_attr(a, "w:ascii")) || (v = xml_attr(a, "w:hAnsi"))) { c.mask |= CA_FAM; c.fam = (uint8_t)fam_of_name(v); }
            else if ((v = xml_attr(a, "w:asciiTheme"))) { c.mask |= CA_FAM; c.fam = strstr(v, "major") ? FAM_SANS : FAM_SANS; }
        }
    }
};

struct StylesSink : XmlSink, PropReader {
    std::map<std::string, DStyle> st;
    std::string def_para;               // the default paragraph style's id
    DStyle defaults;                    // w:docDefaults
    DStyle *cur = nullptr;
    int in_ppr = 0, in_rpr = 0;
    bool in_defaults = false;
    void start(const std::string &n, const std::vector<XmlAttr> &a) override
    {
        const char *v;
        if (n == "w:docDefaults") { in_defaults = true; cur = &defaults; return; }
        if (n == "w:style") {
            std::string id = (v = xml_attr(a, "w:styleId")) ? v : "";
            cur = &st[id];
            cur->type = (v = xml_attr(a, "w:type")) ? v : "";
            if ((v = xml_attr(a, "w:default")) && (!strcmp(v, "1") || !strcmp(v, "true")) && cur->type == "paragraph") def_para = id;
            return;
        }
        if (!cur) return;
        if (n == "w:name") { if ((v = xml_attr(a, "w:val"))) cur->name = v; return; }
        if (n == "w:basedOn") { if ((v = xml_attr(a, "w:val"))) cur->based = v; return; }
        if (n == "w:pPr") { in_ppr++; return; }
        if (n == "w:rPr") { in_rpr++; return; }
        if (in_rpr) run(n, a, cur->ca);
        else if (in_ppr) para(n, a, cur->pa, &cur->num_id, &cur->ilvl);
    }
    bool native = false;
    void end(const std::string &n) override
    {
        if (n == "w:docDefaults") native = (defaults.ca.mask & CA_FAM) && defaults.ca.fam == FAM_SERIF && (defaults.ca.mask & CA_SIZE) && defaults.ca.size == 24;
        if (n == "w:style" || n == "w:docDefaults") { cur = nullptr; in_defaults = false; }
        else if (n == "w:pPr") in_ppr--;
        else if (n == "w:rPr") in_rpr--;
    }
    void text(const std::string &) override {}
};

struct NumSink : XmlSink {
    std::map<int, std::vector<uint8_t>> abs;   // abstractNumId -> kind per level
    std::map<int, int> num;                    // numId -> abstractNumId
    int cur_abs = -1, cur_lvl = -1, cur_num = -1;
    void start(const std::string &n, const std::vector<XmlAttr> &a) override
    {
        const char *v;
        if (n == "w:abstractNum") cur_abs = (v = xml_attr(a, "w:abstractNumId")) ? atoi(v) : -1;
        else if (n == "w:lvl") cur_lvl = (v = xml_attr(a, "w:ilvl")) ? atoi(v) : 0;
        else if (n == "w:numFmt" && cur_abs >= 0 && cur_lvl >= 0 && cur_lvl < 9) {
            auto &k = abs[cur_abs];
            if ((int)k.size() <= cur_lvl) k.resize(cur_lvl + 1, LS_BULLET);
            v = xml_attr(a, "w:val");
            k[cur_lvl] = (v && !strcmp(v, "bullet")) ? LS_BULLET : (v && !strcmp(v, "none")) ? LS_NONE : LS_NUMBER;
        } else if (n == "w:num") cur_num = (v = xml_attr(a, "w:numId")) ? atoi(v) : -1;
        else if (n == "w:abstractNumId" && cur_num >= 0) { if ((v = xml_attr(a, "w:val"))) num[cur_num] = atoi(v); }
    }
    void end(const std::string &n) override
    {
        if (n == "w:abstractNum") cur_abs = -1;
        else if (n == "w:lvl") cur_lvl = -1;
        else if (n == "w:num") cur_num = -1;
    }
    void text(const std::string &) override {}
    uint8_t kind(int num_id, int lvl) const
    {
        auto it = num.find(num_id);
        if (it == num.end()) return LS_BULLET;
        auto a = abs.find(it->second);
        if (a == abs.end() || lvl >= (int)a->second.size()) return LS_NUMBER;
        return a->second[lvl];
    }
};

struct RelsSink : XmlSink {
    std::map<std::string, std::string> target;
    void start(const std::string &n, const std::vector<XmlAttr> &a) override
    {
        if (n != "Relationship") return;
        const char *id = xml_attr(a, "Id"), *t = xml_attr(a, "Target");
        if (id && t) target[id] = t;
    }
    void end(const std::string &) override {}
    void text(const std::string &) override {}
};

struct DocSink : XmlSink, PropReader {
    Doc &d;
    const StylesSink &S;
    const NumSink &N;
    Builder b;
    std::string hdr_id, ftr_id;
    // a paragraph
    bool in_p = false, p_started = false;
    int depth_ppr = 0, depth_rpr = 0, in_r = 0;
    std::string p_style;
    ParaAttr p_pa;
    int p_num = -1, p_lvl = 0;
    CharAttr p_mark, r_ca;
    std::string r_style;
    bool in_t = false, in_instr = false;
    int skip = 0;
    int fld = 0;           // complex field: 1 instruction, 2 its result
    std::string instr;
    bool fld_known = false;
    bool sect_seen = false;
    // header/footer mode: only the text
    bool hf_mode = false;
    std::string hf_text;
    uint8_t hf_al = AL_LEFT;

    DocSink(Doc &dd, const StylesSink &s, const NumSink &n) : d(dd), S(s), N(n) {}

    // a style and what it is based on: Writer's style, and everything the file's chain sets
    int resolve(const std::string &id, ParaAttr *pa, CharAttr *ca, int *num, int *lvl, bool para_style)
    {
        std::vector<const DStyle *> chain;
        std::string n = id;
        for (int k = 0; k < 12 && !n.empty(); k++) {
            auto it = S.st.find(n);
            if (it == S.st.end()) break;
            chain.push_back(&it->second);
            n = it->second.based;
        }
        int builtin = -1, cut = (int)chain.size();
        for (int k = 0; k < (int)chain.size(); k++) {
            int b2 = style_by_name(chain[k]->name.c_str());
            if (b2 >= 0) { builtin = b2; if (S.native) cut = k; break; }
        }
        if (builtin < 0) builtin = style_by_name(id.c_str());
        // a file in Writer's own defaults (one of ours): Writer's styles mean the same, nothing to copy
        if (para_style && !S.native) { if (pa) overlay(*pa, S.defaults.pa); if (ca) overlay(*ca, S.defaults.ca); }
        for (int k = cut - 1; k >= 0; k--) {
            if (pa) overlay(*pa, chain[k]->pa);
            if (ca) overlay(*ca, chain[k]->ca);
            if (num && chain[k]->num_id >= 0) { *num = chain[k]->num_id; if (lvl) *lvl = chain[k]->ilvl; }
        }
        return builtin < 0 ? S_DEFAULT : builtin;
    }
    void begin_para_now()
    {
        if (p_started) return;
        p_started = true;
        if (hf_mode) return;
        ParaAttr pa;
        CharAttr ca;
        int num = -1, lvl = 0;
        int s = resolve(p_style.empty() ? S.def_para : p_style, &pa, &ca, &num, &lvl, true);
        overlay(pa, p_pa);
        if (p_num >= 0) { num = p_num; lvl = p_lvl; }
        pa.mask &= ~PA_LIST;
        if (num > 0) {
            uint8_t k = N.kind(num, lvl);
            if (k) {
                pa.mask |= PA_LIST;
                pa.list = k;
                pa.level = (uint8_t)std::min(lvl, 8);
                pa.mask &= ~(PA_INDL | PA_INDF);
            }
        }
        p_mark = ca;
        // the paragraph's style sets the look of its text: it becomes the base of every run
        b.para_begin(s, pa, attrs::intern(ca));
    }
    void add(const std::string &cp)
    {
        if (hf_mode) { hf_text += cp; return; }
        begin_para_now();
        CharAttr c = p_mark;
        if (!r_style.empty()) resolve(r_style, nullptr, &c, nullptr, nullptr, false);
        overlay(c, r_ca);
        b.text(cp, attrs::intern(c));
    }

    void start(const std::string &n, const std::vector<XmlAttr> &a) override
    {
        if (skip) { skip++; return; }
        const char *v;
        if (n == "w:drawing" || n == "w:pict" || n == "mc:AlternateContent" || n == "w:object" || n == "w:delText" || n == "w:del" ||
            n == "w:footnoteReference" || n == "w:endnoteReference" || n == "w:commentReference" || n == "w:txbxContent" || n == "w:moveFrom") { skip = 1; return; }
        if (n == "w:p") {
            in_p = true; p_started = false;
            p_style.clear(); p_pa = ParaAttr(); p_num = -1; p_lvl = 0;
            return;
        }
        if (n == "w:pPr") { depth_ppr++; return; }
        if (n == "w:rPr") { depth_rpr++; return; }
        if (depth_ppr && !depth_rpr) {
            if (n == "w:pStyle") { if ((v = xml_attr(a, "w:val"))) p_style = v; return; }
            if (n == "w:sectPr") return;
            if (hf_mode && n == "w:jc") { ParaAttr pa; para(n, a, pa, nullptr, nullptr); hf_al = pa.align; return; }
            para(n, a, p_pa, &p_num, &p_lvl);
            return;
        }
        if (depth_ppr && depth_rpr) return;   // the paragraph mark's own formatting: not used
        if (n == "w:r") { in_r++; r_ca = CharAttr(); r_style.clear(); return; }
        if (depth_rpr) {
            if (n == "w:rStyle") { if ((v = xml_attr(a, "w:val"))) r_style = v; return; }
            run(n, a, r_ca);
            return;
        }
        if (n == "w:t") { in_t = true; return; }
        if (n == "w:instrText") { in_instr = true; return; }
        if (n == "w:tab" && in_r) { if (fld != 1) add("\t"); return; }
        if ((n == "w:br" || n == "w:cr") && in_r) {
            v = xml_attr(a, "w:type");
            if (v && !strcmp(v, "page")) { if (!hf_mode) { begin_para_now(); b.page_break_next(); } }
            else if (fld != 1) add("\n");
            return;
        }
        if (n == "w:noBreakHyphen") { add("-"); return; }
        if (n == "w:sym") { add("?"); return; }
        if (n == "w:fldChar") {
            v = xml_attr(a, "w:fldCharType");
            if (!v) return;
            if (!strcmp(v, "begin")) { fld = 1; instr.clear(); fld_known = false; }
            else if (!strcmp(v, "separate")) {
                if (instr.find("NUMPAGES") != std::string::npos) { add("\x02"); fld_known = true; }
                else if (instr.find("PAGE") != std::string::npos) { add("\x01"); fld_known = true; }
                fld = 2;
            } else if (!strcmp(v, "end")) { fld = 0; fld_known = false; }
            return;
        }
        if (n == "w:fldSimple") {
            v = xml_attr(a, "w:instr");
            std::string in = v ? v : "";
            if (in.find("NUMPAGES") != std::string::npos) { add("\x02"); skip = 1; }
            else if (in.find("PAGE") != std::string::npos) { add("\x01"); skip = 1; }
            return;
        }
        if (hf_mode) return;
        if (n == "w:tbl") { if (in_p && p_started) b.para_end(); b.table_begin(); return; }
        if (n == "w:gridCol") { b.column((v = xml_attr(a, "w:w")) ? atoi(v) : 0); return; }
        if (n == "w:tr") { b.row_begin(); return; }
        if (n == "w:tc") { b.cell_begin(); return; }
        if (n == "w:gridSpan") { /* the extra columns of a merged cell: empty ones keep the grid */ span = (v = xml_attr(a, "w:val")) ? atoi(v) : 1; return; }
        if (n == "w:headerReference" || n == "w:footerReference") {
            v = xml_attr(a, "w:type");
            const char *id = xml_attr(a, "r:id");
            if (id && (!v || !strcmp(v, "default"))) (n == "w:headerReference" ? hdr_id : ftr_id) = id;
            return;
        }
        if (n == "w:pgSz") {
            if ((v = xml_attr(a, "w:w"))) d.page.w = atoi(v);
            if ((v = xml_attr(a, "w:h"))) d.page.h = atoi(v);
            return;
        }
        if (n == "w:pgMar") {
            if ((v = xml_attr(a, "w:top"))) d.page.mt = abs(atoi(v));
            if ((v = xml_attr(a, "w:bottom"))) d.page.mb = abs(atoi(v));
            if ((v = xml_attr(a, "w:left"))) d.page.ml = atoi(v);
            if ((v = xml_attr(a, "w:right"))) d.page.mr = atoi(v);
            return;
        }
    }
    int span = 1;
    void end(const std::string &n) override
    {
        if (skip) { skip--; return; }
        if (n == "w:p") {
            if (hf_mode) { if (!hf_text.empty() && hf_text.back() != ' ') hf_text += ' '; in_p = false; return; }
            begin_para_now();
            b.para_end();
            in_p = false;
            return;
        }
        if (n == "w:pPr") { depth_ppr--; return; }
        if (n == "w:rPr") { depth_rpr--; return; }
        if (n == "w:r") { in_r--; return; }
        if (n == "w:t") { in_t = false; return; }
        if (n == "w:instrText") { in_instr = false; return; }
        if (hf_mode) return;
        if (n == "w:tc") {
            b.cell_end();
            for (int k = 1; k < span && k < 20; k++) { b.cell_begin(); b.cell_end(); }
            span = 1;
            return;
        }
        if (n == "w:tr") { b.row_end(); return; }
        if (n == "w:tbl") { b.table_end(); return; }
    }
    void text(const std::string &u) override
    {
        if (skip) return;
        if (in_instr && fld == 1) { instr += u; return; }
        if (!in_t) return;
        if (fld == 1 || (fld == 2 && fld_known)) return;
        add(utf8_to_cp(u.data(), u.size()));
    }
};
}  // namespace

static std::string part_path(const std::string &target)
{
    if (target.empty()) return "";
    if (target[0] == '/') return target.substr(1);
    return "word/" + target;
}
bool docx_load(Doc &d, const std::string &path, std::string *err)
{
    StylesSink ss;
    NumSink ns;
    if (zip_has(path, "word/styles.xml")) zip_parse(path, "word/styles.xml", &ss, nullptr);
    if (zip_has(path, "word/numbering.xml")) zip_parse(path, "word/numbering.xml", &ns, nullptr);
    if (ss.def_para.empty()) ss.def_para = "Normal";
    DocSink ds(d, ss, ns);
    if (!zip_parse(path, "word/document.xml", &ds, err)) return false;
    ds.b.finish(d);
    // header and footer: their text
    RelsSink rs;
    if ((!ds.hdr_id.empty() || !ds.ftr_id.empty()) && zip_has(path, "word/_rels/document.xml.rels")) {
        zip_parse(path, "word/_rels/document.xml.rels", &rs, nullptr);
        for (int k = 0; k < 2; k++) {
            const std::string &id = k ? ds.ftr_id : ds.hdr_id;
            if (id.empty() || !rs.target.count(id)) continue;
            Doc tmp;
            DocSink hs(tmp, ss, ns);
            hs.hf_mode = true;
            if (!zip_parse(path, part_path(rs.target[id]).c_str(), &hs, nullptr)) continue;
            std::string t = hs.hf_text;
            while (!t.empty() && t.back() == ' ') t.pop_back();
            if (t.empty()) continue;
            if (k) { d.page.footer = true; d.page.footer_t = t; d.page.footer_al = hs.hf_al; }
            else { d.page.header = true; d.page.header_t = t; d.page.header_al = hs.hf_al; }
        }
    }
    struct CoreSink : XmlSink {
        Meta &m; std::string *cur = nullptr;
        explicit CoreSink(Meta &mm) : m(mm) {}
        void start(const std::string &n, const std::vector<XmlAttr> &) override
        {
            cur = n == "dc:title" ? &m.title : n == "dc:subject" ? &m.subject : n == "dc:creator" ? &m.author : n == "cp:keywords" ? &m.keywords : nullptr;
            if (cur) cur->clear();
        }
        void end(const std::string &) override { cur = nullptr; }
        void text(const std::string &u) override { if (cur) *cur += utf8_to_cp(u.data(), u.size()); }
    } cs(d.meta);
    if (zip_has(path, "docProps/core.xml")) zip_parse(path, "docProps/core.xml", &cs, nullptr);
    if (d.page.w < 2000 || d.page.h < 2000) d.page = Page();
    return true;
}
