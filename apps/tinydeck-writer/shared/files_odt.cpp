// OpenDocument Text: Writer's own format. Written with Writer's style names, so LibreOffice shows
// "Heading 1", "Body Text" and the rest as its own; read with whatever styles the file brings.
#include "files.h"
#include "files_int.h"
#include "layout.h"
#include <string.h>
#include <stdlib.h>
#include <algorithm>

static const char *NS =
    " xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\""
    " xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\""
    " xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\""
    " xmlns:table=\"urn:oasis:names:tc:opendocument:xmlns:table:1.0\""
    " xmlns:fo=\"urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0\""
    " xmlns:svg=\"urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0\""
    " xmlns:dc=\"http://purl.org/dc/elements/1.1/\""
    " xmlns:meta=\"urn:oasis:names:tc:opendocument:xmlns:meta:1.0\""
    " office:version=\"1.3\"";

static const char *FONT_DECLS =
    "<office:font-face-decls>"
    "<style:font-face style:name=\"Liberation Serif\" svg:font-family=\"&apos;Liberation Serif&apos;\" style:font-family-generic=\"roman\" style:font-pitch=\"variable\"/>"
    "<style:font-face style:name=\"Liberation Sans\" svg:font-family=\"&apos;Liberation Sans&apos;\" style:font-family-generic=\"swiss\" style:font-pitch=\"variable\"/>"
    "<style:font-face style:name=\"Liberation Mono\" svg:font-family=\"&apos;Liberation Mono&apos;\" style:font-family-generic=\"modern\" style:font-pitch=\"fixed\"/>"
    "</office:font-face-decls>";

// ---------------------------------------------------------------- writing
static std::string text_props(const CharAttr &a)
{
    std::string o;
    auto at = [&](const char *k, const std::string &v) { o += ' '; o += k; o += "=\""; o += v; o += '"'; };
    if (a.mask & CA_FAM) at("style:font-name", FAM_NAME[a.fam % 3]);
    if (a.mask & CA_SIZE) at("fo:font-size", pt(a.size));
    if (a.mask & CA_BOLD) at("fo:font-weight", a.bold ? "bold" : "normal");
    if (a.mask & CA_ITALIC) at("fo:font-style", a.italic ? "italic" : "normal");
    if (a.mask & CA_UNDER) {
        at("style:text-underline-style", a.under ? "solid" : "none");
        if (a.under) { at("style:text-underline-width", "auto"); at("style:text-underline-color", "font-color"); }
        if (a.under == 2) at("style:text-underline-type", "double");
    }
    if (a.mask & CA_STRIKE) {
        at("style:text-line-through-style", a.strike ? "solid" : "none");
        if (a.strike) at("style:text-line-through-type", "single");
    }
    if (a.mask & CA_POS) at("style:text-position", a.pos == POS_SUPER ? "super 58%" : a.pos == POS_SUB ? "sub 58%" : "0% 100%");
    if (a.mask & CA_COLOR) at("fo:color", "#" + hex6(a.color));
    if (a.mask & CA_HILITE) at("fo:background-color", "#" + hex6(a.hilite));
    if (a.mask & CA_CAPS) at("fo:text-transform", a.caps ? "uppercase" : "none");
    return o;
}
static std::string para_props(const ParaAttr &a)
{
    std::string o;
    auto at = [&](const char *k, const std::string &v) { o += ' '; o += k; o += "=\""; o += v; o += '"'; };
    static const char *AL[4] = {"start", "center", "end", "justify"};
    if (a.mask & PA_ALIGN) { at("fo:text-align", AL[a.align & 3]); at("style:justify-single-word", "false"); }
    if (a.mask & PA_INDL) at("fo:margin-left", cm(a.ind_l));
    if (a.mask & PA_INDR) at("fo:margin-right", cm(a.ind_r));
    if (a.mask & PA_INDF) at("fo:text-indent", cm(a.ind_f));
    if (a.mask & PA_BEFORE) at("fo:margin-top", cm(a.before));
    if (a.mask & PA_AFTER) at("fo:margin-bottom", cm(a.after));
    if (a.mask & PA_LINE) at("fo:line-height", std::to_string(a.line) + "%");
    if ((a.mask & PA_BREAK) && a.brk) at("fo:break-before", "page");
    if (a.mask & PA_KEEP) at("fo:keep-with-next", a.keep ? "always" : "auto");
    return o;
}
static std::string style_props(const Style &s)
{
    ParaAttr pa;
    pa.mask = PA_BEFORE | PA_AFTER | PA_LINE;
    pa.before = s.before; pa.after = s.after; pa.line = s.line;
    if (s.align != AL_LEFT) { pa.mask |= PA_ALIGN; pa.align = s.align; }
    if (s.ind_l) { pa.mask |= PA_INDL; pa.ind_l = s.ind_l; }
    if (s.ind_r) { pa.mask |= PA_INDR; pa.ind_r = s.ind_r; }
    if (s.keep) { pa.mask |= PA_KEEP; pa.keep = true; }
    CharAttr ca;
    ca.mask = CA_FAM | CA_SIZE;
    ca.fam = s.fam; ca.size = s.size;
    if (s.bold) { ca.mask |= CA_BOLD; ca.bold = true; }
    if (s.italic) { ca.mask |= CA_ITALIC; ca.italic = true; }
    return "<style:paragraph-properties" + para_props(pa) + "/><style:text-properties" + text_props(ca) + "/>";
}
static void put_text(ZipW &z, const std::string &t, int a, int b)
{
    // ODF folds spaces: runs of them, and one at the start, are written as <text:s/>
    std::string o;
    for (int i = a; i < b; i++) {
        uint8_t c = t[i];
        if (c == ' ') {
            int n = 1;
            while (i + n < b && t[i + n] == ' ') n++;
            bool lead = i == 0;
            if (lead) { o += n > 1 ? "<text:s text:c=\"" + std::to_string(n) + "\"/>" : "<text:s/>"; }
            else {
                o += ' ';
                if (n > 1) o += n > 2 ? "<text:s text:c=\"" + std::to_string(n - 1) + "\"/>" : "<text:s/>";
            }
            i += n - 1;
            continue;
        }
        if (c == '\t') o += "<text:tab/>";
        else if (c == '\n') o += "<text:line-break/>";
        else if (c == 1) o += "<text:page-number text:select-page=\"current\">1</text:page-number>";
        else if (c == 2) o += "<text:page-count>1</text:page-count>";
        else { std::string one(1, (char)c); xml_esc(o, one); }
    }
    z.put(o);
}
static void put_para_body(ZipW &z, const Para &q, const std::map<uint16_t, int> &tstyles)
{
    int pos = 0;
    for (auto &r : q.runs) {
        if (!r.len) continue;
        auto it = tstyles.find(r.attr);
        if (r.attr && it != tstyles.end()) z.put("<text:span text:style-name=\"T" + std::to_string(it->second) + "\">");
        put_text(z, q.t, pos, pos + r.len);
        if (r.attr && it != tstyles.end()) z.put("</text:span>");
        pos += r.len;
    }
}

bool odt_save(const Doc &d, const std::string &path, std::string *err)
{
    ZipW z;
    if (!z.open(path)) { if (err) *err = "cannot write it"; return false; }
    z.begin("mimetype");
    z.put("application/vnd.oasis.opendocument.text");
    z.end();
    z.begin("META-INF/manifest.xml");
    z.put("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<manifest:manifest xmlns:manifest=\"urn:oasis:names:tc:opendocument:xmlns:manifest:1.0\" manifest:version=\"1.3\">"
          "<manifest:file-entry manifest:full-path=\"/\" manifest:version=\"1.3\" manifest:media-type=\"application/vnd.oasis.opendocument.text\"/>"
          "<manifest:file-entry manifest:full-path=\"content.xml\" manifest:media-type=\"text/xml\"/>"
          "<manifest:file-entry manifest:full-path=\"styles.xml\" manifest:media-type=\"text/xml\"/>"
          "<manifest:file-entry manifest:full-path=\"meta.xml\" manifest:media-type=\"text/xml\"/>"
          "</manifest:manifest>");
    z.end();
    // meta
    {
        z.begin("meta.xml");
        std::string o = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<office:document-meta";
        o += NS;
        o += "><office:meta><meta:generator>microDeck Writer</meta:generator>";
        if (!d.meta.title.empty()) { o += "<dc:title>"; xml_esc(o, d.meta.title); o += "</dc:title>"; }
        if (!d.meta.subject.empty()) { o += "<dc:subject>"; xml_esc(o, d.meta.subject); o += "</dc:subject>"; }
        if (!d.meta.author.empty()) { o += "<meta:initial-creator>"; xml_esc(o, d.meta.author); o += "</meta:initial-creator><dc:creator>"; xml_esc(o, d.meta.author); o += "</dc:creator>"; }
        if (!d.meta.keywords.empty()) { o += "<meta:keyword>"; xml_esc(o, d.meta.keywords); o += "</meta:keyword>"; }
        int w, c, cn;
        d.count(Pos{0, 0}, Pos{(int)d.P.size() - 1, (int)d.P.back().t.size()}, &w, &c, &cn);
        o += "<meta:document-statistic meta:page-count=\"" + std::to_string(d.F.pages) + "\" meta:paragraph-count=\"" + std::to_string(d.P.size()) +
             "\" meta:word-count=\"" + std::to_string(w) + "\" meta:character-count=\"" + std::to_string(c) + "\" meta:non-whitespace-character-count=\"" + std::to_string(cn) + "\"/>";
        o += "</office:meta></office:document-meta>";
        z.put(o);
        z.end();
    }
    // styles: Writer's, the page, the header and footer
    {
        z.begin("styles.xml");
        std::string o = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<office:document-styles";
        o += NS;
        o += ">";
        o += FONT_DECLS;
        o += "<office:styles>"
             "<style:default-style style:family=\"paragraph\"><style:paragraph-properties style:writing-mode=\"page\" style:tab-stop-distance=\"1.251cm\"/>"
             "<style:text-properties style:font-name=\"Liberation Serif\" fo:font-size=\"12pt\" fo:language=\"en\" fo:country=\"US\" fo:hyphenate=\"false\"/></style:default-style>";
        for (int i = 0; i < S_COUNT; i++) {
            const Style &s = STYLES[i];
            o += "<style:style style:name=\"";
            o += s.odt;
            o += "\" style:display-name=\"";
            o += s.name;
            o += "\" style:family=\"paragraph\"";
            if (i != S_DEFAULT) o += " style:parent-style-name=\"Standard\"";
            o += " style:next-style-name=\"";
            o += STYLES[s.next].odt;
            o += "\"";
            if (s.outline) o += " style:default-outline-level=\"" + std::to_string(s.outline) + "\"";
            o += " style:class=\"text\">";
            o += style_props(s);
            o += "</style:style>";
        }
        o += "</office:styles><office:automatic-styles>";
        const Page &pg = d.page;
        o += "<style:page-layout style:name=\"pm1\"><style:page-layout-properties fo:page-width=\"" + cm(pg.w) + "\" fo:page-height=\"" + cm(pg.h) +
             "\" style:print-orientation=\"" + (pg.w > pg.h ? "landscape" : "portrait") + "\" fo:margin-top=\"" + cm(pg.mt) + "\" fo:margin-bottom=\"" + cm(pg.mb) +
             "\" fo:margin-left=\"" + cm(pg.ml) + "\" fo:margin-right=\"" + cm(pg.mr) + "\" style:writing-mode=\"lr-tb\"/>"
             "<style:header-style><style:header-footer-properties fo:min-height=\"0cm\" fo:margin-bottom=\"0.25cm\"/></style:header-style>"
             "<style:footer-style><style:header-footer-properties fo:min-height=\"0cm\" fo:margin-top=\"0.25cm\"/></style:footer-style></style:page-layout>";
        static const char *AL[4] = {"start", "center", "end", "justify"};
        o += std::string("<style:style style:name=\"MP1\" style:family=\"paragraph\" style:parent-style-name=\"Header\"><style:paragraph-properties fo:text-align=\"") + AL[pg.header_al & 3] + "\"/></style:style>";
        o += std::string("<style:style style:name=\"MP2\" style:family=\"paragraph\" style:parent-style-name=\"Footer\"><style:paragraph-properties fo:text-align=\"") + AL[pg.footer_al & 3] + "\"/></style:style>";
        o += "</office:automatic-styles><office:master-styles><style:master-page style:name=\"Standard\" style:page-layout-name=\"pm1\">";
        z.put(o);
        o.clear();
        auto hf = [&](const char *tag, const char *st, const std::string &t) {
            z.put(std::string("<style:") + tag + "><text:p text:style-name=\"" + st + "\">");
            put_text(z, t, 0, (int)t.size());
            z.put(std::string("</text:p></style:") + tag + ">");
        };
        if (pg.header) hf("header", "MP1", pg.header_t);
        if (pg.footer) hf("footer", "MP2", pg.footer_t);
        z.put("</style:master-page></office:master-styles></office:document-styles>");
        z.end();
    }
    // content: first the automatic styles every paragraph and span needs
    z.begin("content.xml");
    std::map<std::string, int> pkeys;
    std::vector<int> pstyle(d.P.size(), 0);
    std::map<uint16_t, int> tstyles;
    std::string autos;
    for (size_t i = 0; i < d.P.size(); i++) {
        const Para &q = d.P[i];
        ParaAttr pa = q.pa;
        pa.mask &= ~PA_LIST;
        std::string pp = para_props(pa);
        std::string tp;
        if (q.t.empty() && !q.runs.empty() && q.runs[0].attr) tp = text_props(attrs::get(q.runs[0].attr));
        if (pp.empty() && tp.empty()) continue;
        std::string key = std::string(STYLES[q.style].odt) + "|" + pp + "|" + tp;
        auto it = pkeys.find(key);
        if (it == pkeys.end()) {
            int n = (int)pkeys.size() + 1;
            pkeys[key] = n;
            autos += "<style:style style:name=\"P" + std::to_string(n) + "\" style:family=\"paragraph\" style:parent-style-name=\"" + STYLES[q.style].odt + "\">";
            if (!pp.empty()) autos += "<style:paragraph-properties" + pp + "/>";
            if (!tp.empty()) autos += "<style:text-properties" + tp + "/>";
            autos += "</style:style>";
            pstyle[i] = n;
        } else pstyle[i] = it->second;
        for (auto &r : q.runs) (void)r;
    }
    for (auto &q : d.P)
        for (auto &r : q.runs)
            if (r.attr && r.len && !tstyles.count(r.attr)) {
                int n = (int)tstyles.size() + 1;
                tstyles[r.attr] = n;
                autos += "<style:style style:name=\"T" + std::to_string(n) + "\" style:family=\"text\"><style:text-properties" + text_props(attrs::get(r.attr)) + "/></style:style>";
            }
    // the lists: bullets L1, numbers L2, nine levels each
    autos += "<text:list-style style:name=\"L1\">";
    for (int lv = 1; lv <= 9; lv++) {
        static const char *B[3] = {"\xE2\x80\xA2", "\xE2\x80\x93", "\xC2\xB7"};
        autos += "<text:list-level-style-bullet text:level=\"" + std::to_string(lv) + "\" text:bullet-char=\"" + B[(lv - 1) % 3] +
                 "\"><style:list-level-properties text:list-level-position-and-space-mode=\"label-alignment\"><style:list-level-label-alignment text:label-followed-by=\"listtab\" text:list-tab-stop-position=\"" +
                 cm(lay::LIST_STEP * lv) + "\" fo:text-indent=\"" + cm(-lay::LIST_STEP) + "\" fo:margin-left=\"" + cm(lay::LIST_STEP * lv) + "\"/></style:list-level-properties></text:list-level-style-bullet>";
    }
    autos += "</text:list-style><text:list-style style:name=\"L2\">";
    for (int lv = 1; lv <= 9; lv++) {
        static const char *F[3] = {"1", "a", "i"};
        autos += "<text:list-level-style-number text:level=\"" + std::to_string(lv) + "\" style:num-suffix=\".\" style:num-format=\"" + F[(lv - 1) % 3] +
                 "\"><style:list-level-properties text:list-level-position-and-space-mode=\"label-alignment\"><style:list-level-label-alignment text:label-followed-by=\"listtab\" text:list-tab-stop-position=\"" +
                 cm(lay::LIST_STEP * lv) + "\" fo:text-indent=\"" + cm(-lay::LIST_STEP) + "\" fo:margin-left=\"" + cm(lay::LIST_STEP * lv) + "\"/></style:list-level-properties></text:list-level-style-number>";
    }
    autos += "</text:list-style>";
    // tables
    for (auto &t : d.tables) {
        int tw = 0;
        for (int w : t.w) tw += w;
        std::string tn = "Table" + std::to_string(t.id);
        autos += "<style:style style:name=\"" + tn + "\" style:family=\"table\"><style:table-properties style:width=\"" + cm(tw) + "\" table:align=\"left\"/></style:style>";
        for (int c = 0; c < t.cols; c++)
            autos += "<style:style style:name=\"" + tn + "." + (char)('A' + c % 26) + (c >= 26 ? std::to_string(c / 26) : "") + "\" style:family=\"table-column\"><style:table-column-properties style:column-width=\"" + cm(t.w[c]) + "\"/></style:style>";
    }
    autos += "<style:style style:name=\"Cell\" style:family=\"table-cell\"><style:table-cell-properties fo:padding=\"0.097cm\" fo:border=\"0.5pt solid #000000\"/></style:style>";
    {
        std::string o = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<office:document-content";
        o += NS;
        o += ">";
        o += FONT_DECLS;
        o += "<office:automatic-styles>";
        z.put(o);
        z.put(autos);
        autos.clear();
        autos.shrink_to_fit();
        z.put("</office:automatic-styles><office:body><office:text><text:sequence-decls/>");
    }
    // the body
    int depth = 0, kind = 0;   // the lists open
    auto close_lists = [&](int to) { while (depth > to) { z.put("</text:list-item></text:list>"); depth--; } };
    for (size_t i = 0; i < d.P.size(); i++) {
        const Para &q = d.P[i];
        ParaFmt pf = d.para_fmt(q);
        if (files::progress && (i & 63) == 0) files::progress((int)(i * 100 / d.P.size()));
        if (q.tbl) {
            close_lists(0);
            int s = d.table_start((int)i), row, col;
            d.cell_of((int)i, &row, &col);
            const Table *t = d.table_of(q);
            int cols = t ? t->cols : 1;
            std::string tn = "Table" + std::to_string(q.tbl);
            if ((int)i == s) {
                std::string o = "<table:table table:name=\"" + tn + "\" table:style-name=\"" + tn + "\">";
                for (int c = 0; c < cols; c++) o += "<table:table-column table:style-name=\"" + tn + "." + (char)('A' + c % 26) + (c >= 26 ? std::to_string(c / 26) : "") + "\"/>";
                z.put(o);
            }
            if (col == 0) z.put("<table:table-row>");
            z.put("<table:table-cell table:style-name=\"Cell\" office:value-type=\"string\">");
            // a cell's line breaks were its paragraphs
            std::string ps = pstyle[i] ? "P" + std::to_string(pstyle[i]) : STYLES[q.style].odt;
            z.put("<text:p text:style-name=\"" + ps + "\">");
            put_para_body(z, q, tstyles);
            z.put("</text:p></table:table-cell>");
            if (col + 1 == cols) z.put("</table:table-row>");
            if (i + 1 >= d.P.size() || d.P[i + 1].tbl != q.tbl) z.put("</table:table>");
            continue;
        }
        if (pf.list) {
            int target = pf.level + 1;
            if (depth && kind != pf.list) close_lists(0);
            if (depth == 0) {
                z.put(std::string("<text:list text:style-name=\"") + (pf.list == LS_BULLET ? "L1" : "L2") + "\"><text:list-item>");
                depth = 1;
                kind = pf.list;
            } else if (depth >= target) {
                close_lists(target);
                z.put("</text:list-item><text:list-item>");
            }
            while (depth < target) { z.put("<text:list><text:list-item>"); depth++; }
        } else close_lists(0);
        std::string ps = pstyle[i] ? "P" + std::to_string(pstyle[i]) : STYLES[q.style].odt;
        int outline = STYLES[q.style].outline;
        if (outline && !pf.list) z.put("<text:h text:style-name=\"" + ps + "\" text:outline-level=\"" + std::to_string(outline) + "\">");
        else z.put("<text:p text:style-name=\"" + ps + "\">");
        put_para_body(z, q, tstyles);
        z.put(outline && !pf.list ? "</text:h>" : "</text:p>");
    }
    close_lists(0);
    z.put("</office:text></office:body></office:document-content>");
    z.end();
    bool ok = z.close();
    if (!ok && err) *err = "the card is full or was taken out";
    return ok;
}

// ---------------------------------------------------------------- reading
namespace {
struct SProps {
    std::string parent, display, family, list_style, page_layout;
    CharAttr ca;
    ParaAttr pa;
    int col_w = 0;
    int outline = 0;
};
struct OdtSink : XmlSink {
    Doc &d;
    Builder b;
    std::map<std::string, SProps> st;
    std::map<std::string, std::vector<uint8_t>> lists;   // list style -> kind per level
    std::map<std::string, Page> layouts;
    std::string master_layout;                           // the page layout of the "Standard" master page
    // where we are
    std::string cur_style, cur_list, cur_layout, cur_master;
    int masters_seen = 0;
    int in_level = 0;                                    // in a list style: the level being read
    bool in_styles = false;                              // reading styles.xml
    int skip = 0;                                        // inside something not wanted
    int field = 0;                                       // inside a field: its text is not taken
    std::vector<CharAttr> spans;
    std::vector<std::string> list_stack;
    int list_header = 0;
    CharAttr para_ca;
    bool last_space = true;
    // header / footer
    int hf = 0;                                          // 1 header, 2 footer
    std::string hf_text;
    uint8_t hf_al = AL_CENTER;
    bool hf_seen_p = false;

    explicit OdtSink(Doc &dd) : d(dd) {}

    void props(const std::string &name, const std::vector<XmlAttr> &a, SProps &s)
    {
        const char *v;
        if (name == "style:text-properties") {
            CharAttr &c = s.ca;
            if ((v = xml_attr(a, "style:font-name")) || (v = xml_attr(a, "fo:font-family"))) { c.mask |= CA_FAM; c.fam = (uint8_t)fam_of_name(v); }
            if ((v = xml_attr(a, "fo:font-size"))) {
                if (strchr(v, '%')) { c.mask |= CA_SIZE; c.size = (uint16_t)(24 * atof(v) / 100); }
                else { int tw = parse_len(v); if (tw > 0) { c.mask |= CA_SIZE; c.size = (uint16_t)std::max(2, (tw + 5) / 10); } }
            }
            if ((v = xml_attr(a, "fo:font-weight"))) { c.mask |= CA_BOLD; c.bold = !strcmp(v, "bold") || atoi(v) >= 600; }
            if ((v = xml_attr(a, "fo:font-style"))) { c.mask |= CA_ITALIC; c.italic = !strcmp(v, "italic") || !strcmp(v, "oblique"); }
            if ((v = xml_attr(a, "style:text-underline-style"))) {
                c.mask |= CA_UNDER;
                c.under = strcmp(v, "none") ? 1 : 0;
                const char *ty = xml_attr(a, "style:text-underline-type");
                if (c.under && ty && !strcmp(ty, "double")) c.under = 2;
            }
            if ((v = xml_attr(a, "style:text-line-through-style"))) { c.mask |= CA_STRIKE; c.strike = strcmp(v, "none") != 0; }
            if ((v = xml_attr(a, "style:text-position"))) {
                c.mask |= CA_POS;
                if (!strncmp(v, "super", 5)) c.pos = POS_SUPER;
                else if (!strncmp(v, "sub", 3)) c.pos = POS_SUB;
                else { int p = atoi(v); c.pos = p > 0 ? POS_SUPER : p < 0 ? POS_SUB : POS_NORMAL; }
            }
            if ((v = xml_attr(a, "fo:color"))) { c.mask |= CA_COLOR; c.color = parse_color(v); }
            if ((v = xml_attr(a, "fo:background-color"))) {
                if (strcmp(v, "transparent")) { c.mask |= CA_HILITE; c.hilite = parse_color(v); }
            }
            if ((v = xml_attr(a, "fo:text-transform"))) { c.mask |= CA_CAPS; c.caps = !strcmp(v, "uppercase"); }
        } else if (name == "style:paragraph-properties") {
            ParaAttr &p = s.pa;
            if ((v = xml_attr(a, "fo:text-align"))) {
                p.mask |= PA_ALIGN;
                p.align = !strcmp(v, "center") ? AL_CENTER : (!strcmp(v, "end") || !strcmp(v, "right")) ? AL_RIGHT : !strcmp(v, "justify") ? AL_JUSTIFY : AL_LEFT;
            }
            if ((v = xml_attr(a, "fo:margin-left"))) { p.mask |= PA_INDL; p.ind_l = (int16_t)parse_len(v); }
            if ((v = xml_attr(a, "fo:margin-right"))) { p.mask |= PA_INDR; p.ind_r = (int16_t)parse_len(v); }
            if ((v = xml_attr(a, "fo:text-indent"))) { p.mask |= PA_INDF; p.ind_f = (int16_t)parse_len(v); }
            if ((v = xml_attr(a, "fo:margin-top"))) { p.mask |= PA_BEFORE; p.before = (int16_t)parse_len(v); }
            if ((v = xml_attr(a, "fo:margin-bottom"))) { p.mask |= PA_AFTER; p.after = (int16_t)parse_len(v); }
            if ((v = xml_attr(a, "fo:line-height"))) {
                if (strchr(v, '%')) { p.mask |= PA_LINE; p.line = (uint16_t)std::max(50, atoi(v)); }
            }
            if ((v = xml_attr(a, "fo:break-before")) && !strcmp(v, "page")) { p.mask |= PA_BREAK; p.brk = true; }
            if ((v = xml_attr(a, "fo:keep-with-next"))) { p.mask |= PA_KEEP; p.keep = !strcmp(v, "always"); }
        } else if (name == "style:table-column-properties") {
            if ((v = xml_attr(a, "style:column-width"))) s.col_w = parse_len(v);
        }
    }
    // a paragraph style: Writer's style it comes from, and what it changes on the way
    int resolve(const std::string &name, ParaAttr *pa, CharAttr *ca, std::string *list_style, int *outline)
    {
        std::vector<const SProps *> chain;
        std::string n = name;
        int builtin = -1;
        for (int k = 0; k < 12 && !n.empty(); k++) {
            auto it = st.find(n);
            int b = style_by_name(n.c_str());
            if (b < 0 && it != st.end() && !it->second.display.empty()) b = style_by_name(it->second.display.c_str());
            if (b >= 0) { builtin = b; break; }
            if (it == st.end()) break;
            chain.push_back(&it->second);
            if (outline && it->second.outline && !*outline) *outline = it->second.outline;
            n = it->second.parent;
        }
        for (int k = (int)chain.size() - 1; k >= 0; k--) {
            overlay(*pa, chain[k]->pa);
            overlay(*ca, chain[k]->ca);
            if (list_style && !chain[k]->list_style.empty()) *list_style = chain[k]->list_style;
        }
        return builtin < 0 ? S_DEFAULT : builtin;
    }
    CharAttr run_attr() const
    {
        CharAttr c = para_ca;
        for (auto &s : spans) overlay(c, s);
        return c;
    }
    void add(const std::string &s)
    {
        if (hf) { hf_text += s; return; }
        b.text(s, attrs::intern(run_attr()));
    }

    void start(const std::string &n, const std::vector<XmlAttr> &a) override
    {
        if (skip) { skip++; return; }
        const char *v;
        // ---- styles
        if (n == "style:style") {
            cur_style = (v = xml_attr(a, "style:name")) ? v : "";
            SProps &s = st[cur_style];
            if ((v = xml_attr(a, "style:parent-style-name"))) s.parent = v;
            if ((v = xml_attr(a, "style:display-name"))) s.display = v;
            if ((v = xml_attr(a, "style:family"))) s.family = v;
            if ((v = xml_attr(a, "style:list-style-name"))) s.list_style = v;
            if ((v = xml_attr(a, "style:default-outline-level"))) s.outline = atoi(v);
            return;
        }
        if (n == "style:text-properties" || n == "style:paragraph-properties" || n == "style:table-column-properties") {
            if (!cur_style.empty()) props(n, a, st[cur_style]);
            return;
        }
        if (n == "text:list-style") { cur_list = (v = xml_attr(a, "style:name")) ? v : ""; return; }
        if (n == "text:list-level-style-bullet" || n == "text:list-level-style-number" || n == "text:list-level-style-image") {
            int lv = (v = xml_attr(a, "text:level")) ? atoi(v) : 1;
            auto &k = lists[cur_list];
            if ((int)k.size() < lv) k.resize(lv, LS_BULLET);
            bool num = n == "text:list-level-style-number" && (v = xml_attr(a, "style:num-format")) && *v;
            k[lv - 1] = num ? LS_NUMBER : LS_BULLET;
            return;
        }
        if (n == "style:page-layout") { cur_layout = (v = xml_attr(a, "style:name")) ? v : ""; layouts[cur_layout] = Page(); return; }
        if (n == "style:page-layout-properties") {
            Page &p = layouts[cur_layout];
            if ((v = xml_attr(a, "fo:page-width"))) p.w = parse_len(v);
            if ((v = xml_attr(a, "fo:page-height"))) p.h = parse_len(v);
            if ((v = xml_attr(a, "fo:margin-left"))) p.ml = parse_len(v);
            if ((v = xml_attr(a, "fo:margin-right"))) p.mr = parse_len(v);
            if ((v = xml_attr(a, "fo:margin-top"))) p.mt = parse_len(v);
            if ((v = xml_attr(a, "fo:margin-bottom"))) p.mb = parse_len(v);
            return;
        }
        if (n == "style:master-page") {
            cur_master = (v = xml_attr(a, "style:name")) ? v : "";
            masters_seen++;
            if (master_layout.empty() || cur_master == "Standard") master_layout = (v = xml_attr(a, "style:page-layout-name")) ? v : "";
            return;
        }
        if ((n == "style:header" || n == "style:footer") && in_styles) {
            if (cur_master != "Standard" && masters_seen > 1) { skip = 1; return; }
            hf = n == "style:header" ? 1 : 2;
            hf_text.clear();
            hf_seen_p = false;
            hf_al = AL_CENTER;
            return;
        }
        if (n == "style:header-left" || n == "style:footer-left" || n == "style:header-first" || n == "style:footer-first") { skip = 1; return; }
        // ---- what is not taken
        if (n == "office:annotation" || n == "text:note" || n == "draw:frame" || n == "draw:custom-shape" || n == "text:tracked-changes" ||
            n == "office:forms" || n == "text:sequence-decls" || n == "text:variable-decls" || n == "text:user-field-decls" || n == "draw:a" ||
            n == "text:index-title-template" || n == "text:table-of-content-source" || n == "office:event-listeners" || n == "draw:g") { skip = 1; return; }
        // ---- the body
        if (n == "text:p" || n == "text:h") {
            if (hf) {
                if (hf_seen_p) hf_text += ' ';
                hf_seen_p = true;
                ParaAttr pa; CharAttr ca;
                resolve((v = xml_attr(a, "text:style-name")) ? v : "", &pa, &ca, nullptr, nullptr);
                if (pa.mask & PA_ALIGN) hf_al = pa.align;
                return;
            }
            ParaAttr pa;
            CharAttr ca;
            std::string ls;
            int outline = 0;
            std::string sn = (v = xml_attr(a, "text:style-name")) ? v : "";
            int s = resolve(sn, &pa, &ca, &ls, &outline);
            if (n == "text:h" && s == S_DEFAULT) {
                int lv = (v = xml_attr(a, "text:outline-level")) ? atoi(v) : (outline ? outline : 1);
                s = lv <= 1 ? S_H1 : lv == 2 ? S_H2 : lv == 3 ? S_H3 : S_H4;
            }
            if (!list_stack.empty() && !list_header) {
                int lv = (int)list_stack.size() - 1;
                std::string lsn = list_stack.back();
                auto it = lists.find(lsn);
                uint8_t kind = LS_BULLET;
                if (it != lists.end() && lv < (int)it->second.size()) kind = it->second[lv];
                pa.mask |= PA_LIST;
                pa.list = kind;
                pa.level = (uint8_t)std::min(lv, 8);
                pa.mask &= ~(PA_INDL | PA_INDF);   // the list places it
            } else if (!ls.empty() && list_stack.empty()) {
                auto it = lists.find(ls);
                if (it != lists.end() && !it->second.empty()) { pa.mask |= PA_LIST; pa.list = it->second[0]; pa.level = 0; pa.mask &= ~(PA_INDL | PA_INDF); }
            }
            para_ca = ca;
            spans.clear();
            b.para_begin(s, pa, attrs::intern(ca));
            last_space = true;
            return;
        }
        if (n == "text:span") {
            CharAttr c;
            if ((v = xml_attr(a, "text:style-name"))) {
                std::vector<const SProps *> chain;
                std::string sn = v;
                for (int k = 0; k < 8 && !sn.empty(); k++) {
                    auto it = st.find(sn);
                    if (it == st.end()) break;
                    chain.push_back(&it->second);
                    sn = it->second.parent;
                }
                for (int k = (int)chain.size() - 1; k >= 0; k--) overlay(c, chain[k]->ca);
            }
            spans.push_back(c);
            return;
        }
        if (n == "text:s") { int c = (v = xml_attr(a, "text:c")) ? atoi(v) : 1; add(std::string(std::max(1, std::min(c, 1000)), ' ')); last_space = false; return; }
        if (n == "text:tab") { add("\t"); last_space = false; return; }
        if (n == "text:line-break") { add("\n"); last_space = true; return; }
        if (n == "text:page-number") { add("\x01"); field++; last_space = false; return; }
        if (n == "text:page-count") { add("\x02"); field++; last_space = false; return; }
        if (n == "text:soft-page-break") return;
        if (n == "text:list") {
            std::string ls = (v = xml_attr(a, "text:style-name")) ? v : (list_stack.empty() ? "" : list_stack.back());
            list_stack.push_back(ls);
            return;
        }
        if (n == "text:list-header") { list_header++; return; }
        if (n == "table:table") { b.table_begin(); return; }
        if (n == "table:table-column") {
            int rep = (v = xml_attr(a, "table:number-columns-repeated")) ? atoi(v) : 1;
            int w = 0;
            if ((v = xml_attr(a, "table:style-name"))) { auto it = st.find(v); if (it != st.end()) w = it->second.col_w; }
            b.column(w, std::max(1, std::min(rep, 20)));
            return;
        }
        if (n == "table:table-row") { b.row_begin(); return; }
        if (n == "table:table-cell" || n == "table:covered-table-cell") { b.cell_begin(); return; }
    }
    void end(const std::string &n) override
    {
        if (skip) { skip--; return; }
        if (n == "style:style") { cur_style.clear(); return; }
        if (n == "style:header" || n == "style:footer") {
            if (hf == 1) { d.page.header = true; d.page.header_t = hf_text; d.page.header_al = hf_al; }
            if (hf == 2) { d.page.footer = true; d.page.footer_t = hf_text; d.page.footer_al = hf_al; }
            hf = 0;
            return;
        }
        if (hf) {
            if (n == "text:page-number" || n == "text:page-count") field--;
            return;
        }
        if (n == "text:p" || n == "text:h") { b.para_end(); return; }
        if (n == "text:span") { if (!spans.empty()) spans.pop_back(); return; }
        if (n == "text:page-number" || n == "text:page-count") { field--; return; }
        if (n == "text:list") { if (!list_stack.empty()) list_stack.pop_back(); return; }
        if (n == "text:list-header") { list_header--; return; }
        if (n == "table:table") { b.table_end(); return; }
        if (n == "table:table-cell" || n == "table:covered-table-cell") { b.cell_end(); return; }
        if (n == "table:table-row") { b.row_end(); return; }
    }
    void text(const std::string &u) override
    {
        if (skip || field) return;
        if (!hf && !b.in_para()) return;
        // the XML's own spacing folds into single spaces
        std::string cp = utf8_to_cp(u.data(), u.size());
        std::string o;
        for (char c : cp) {
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
            if (c == ' ') { if (last_space) continue; last_space = true; }
            else last_space = false;
            o += c;
        }
        if (!o.empty()) add(o);
    }
};
}  // namespace

bool odt_load(Doc &d, const std::string &path, std::string *err)
{
    OdtSink s(d);
    s.in_styles = true;
    if (zip_has(path, "styles.xml")) zip_parse(path, "styles.xml", &s, nullptr);
    s.in_styles = false;
    s.hf = 0;
    s.skip = 0;
    if (!zip_parse(path, "content.xml", &s, err)) return false;
    auto it = s.layouts.find(s.master_layout);
    if (it != s.layouts.end()) {
        Page p = it->second;
        p.header = d.page.header; p.header_t = d.page.header_t; p.header_al = d.page.header_al;
        p.footer = d.page.footer; p.footer_t = d.page.footer_t; p.footer_al = d.page.footer_al;
        if (p.w > 2000 && p.h > 2000) d.page = p;
    }
    s.b.finish(d);
    // meta: the title
    struct MetaSink : XmlSink {
        Meta &m; std::string *cur = nullptr;
        explicit MetaSink(Meta &mm) : m(mm) {}
        void start(const std::string &n, const std::vector<XmlAttr> &) override
        {
            cur = n == "dc:title" ? &m.title : n == "dc:subject" ? &m.subject : (n == "dc:creator" || n == "meta:initial-creator") ? &m.author : n == "meta:keyword" ? &m.keywords : nullptr;
            if (cur) cur->clear();
        }
        void end(const std::string &) override { cur = nullptr; }
        void text(const std::string &u) override { if (cur) *cur += utf8_to_cp(u.data(), u.size()); }
    } ms(d.meta);
    if (zip_has(path, "meta.xml")) zip_parse(path, "meta.xml", &ms, nullptr);
    return true;
}
