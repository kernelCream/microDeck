#include "doc.h"
#include <string.h>
#include <algorithm>

// ---------------------------------------------------------------- styles
// Writer's default template: the sizes, spacing and fonts it gives a new document.
const Style STYLES[S_COUNT] = {
    //  name                      odt                    docx            fam  size  b      i      colour    align       before after line  indl indr keep   outl next
    {"Default Paragraph Style", "Standard",           "Normal",        0,  24, false, false, 0x000000, AL_LEFT,     0,    0,  100,    0,   0, false, 0, S_DEFAULT},
    {"Body Text",               "Text_20_body",       "BodyText",      0,  24, false, false, 0x000000, AL_LEFT,     0,  140,  115,    0,   0, false, 0, S_BODY},
    {"Title",                   "Title",              "Title",         1,  56, true,  false, 0x000000, AL_CENTER, 240,  120,  100,    0,   0, true,  0, S_SUBTITLE},
    {"Subtitle",                "Subtitle",           "Subtitle",      1,  36, false, false, 0x000000, AL_CENTER,  60,  120,  100,    0,   0, true,  0, S_BODY},
    {"Heading 1",               "Heading_20_1",       "Heading1",      1,  36, true,  false, 0x000000, AL_LEFT,   240,  120,  100,    0,   0, true,  1, S_BODY},
    {"Heading 2",               "Heading_20_2",       "Heading2",      1,  32, true,  false, 0x000000, AL_LEFT,   200,  120,  100,    0,   0, true,  2, S_BODY},
    {"Heading 3",               "Heading_20_3",       "Heading3",      1,  28, true,  false, 0x000000, AL_LEFT,   140,  120,  100,    0,   0, true,  3, S_BODY},
    {"Heading 4",               "Heading_20_4",       "Heading4",      1,  26, true,  true,  0x000000, AL_LEFT,   120,  120,  100,    0,   0, true,  4, S_BODY},
    {"Quotations",              "Quotations",         "Quote",         0,  24, false, false, 0x000000, AL_LEFT,     0,  283,  100,  567, 567, false, 0, S_QUOTE},
    {"Preformatted Text",       "Preformatted_20_Text", "HTMLPreformatted", 2, 20, false, false, 0x000000, AL_LEFT, 0, 0, 100,    0,   0, false, 0, S_PRE},
    {"Caption",                 "Caption",            "Caption",       0,  24, false, true,  0x000000, AL_LEFT,   120,  120,  100,    0,   0, false, 0, S_BODY},
    {"Header",                  "Header",             "Header",        0,  24, false, false, 0x000000, AL_LEFT,     0,    0,  100,    0,   0, false, 0, S_HEADER},
    {"Footer",                  "Footer",             "Footer",        0,  24, false, false, 0x000000, AL_LEFT,     0,    0,  100,    0,   0, false, 0, S_FOOTER},
    {"Table Contents",          "Table_20_Contents",  "TableContents", 0,  24, false, false, 0x000000, AL_LEFT,     0,    0,  100,    0,   0, false, 0, S_TABLE},
};

static bool eq_nocase(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
    return !*a && !*b;
}
int style_by_name(const char *s)
{
    for (int i = 0; i < S_COUNT; i++)
        if (eq_nocase(s, STYLES[i].name) || eq_nocase(s, STYLES[i].odt) || eq_nocase(s, STYLES[i].docx)) return i;
    // other names for the same thing
    static const struct { const char *n; int s; } ALIAS[] = {
        {"Text body", S_BODY}, {"Text_20_Body", S_BODY}, {"Body_20_Text", S_BODY}, {"Body Text", S_BODY}, {"Default", S_DEFAULT},
        {"Normal", S_DEFAULT}, {"Default_20_Paragraph_20_Style", S_DEFAULT}, {"Quote", S_QUOTE}, {"Quotations", S_QUOTE},
        {"Heading 1", S_H1}, {"heading 1", S_H1}, {"heading 2", S_H2}, {"heading 3", S_H3}, {"heading 4", S_H4},
        {"Heading_20_5", S_H4}, {"Heading_20_6", S_H4}, {"Heading5", S_H4}, {"Heading6", S_H4},
        {"Table_20_Heading", S_TABLE}, {"Table Heading", S_TABLE}, {"Preformatted Text", S_PRE}, {"PlainText", S_PRE},
        {"Source_20_Text", S_PRE}, {"Contents_20_1", S_DEFAULT}, {"BodyText", S_BODY}, {"List_20_Paragraph", S_BODY},
        {"ListParagraph", S_DEFAULT},
    };
    for (auto &a : ALIAS) if (eq_nocase(s, a.n)) return a.s;
    return -1;
}

// ---------------------------------------------------------------- attributes
bool CharAttr::operator==(const CharAttr &o) const
{
    if (mask != o.mask) return false;
    if ((mask & CA_FAM) && fam != o.fam) return false;
    if ((mask & CA_SIZE) && size != o.size) return false;
    if ((mask & CA_BOLD) && bold != o.bold) return false;
    if ((mask & CA_ITALIC) && italic != o.italic) return false;
    if ((mask & CA_UNDER) && under != o.under) return false;
    if ((mask & CA_STRIKE) && strike != o.strike) return false;
    if ((mask & CA_POS) && pos != o.pos) return false;
    if ((mask & CA_COLOR) && color != o.color) return false;
    if ((mask & CA_HILITE) && hilite != o.hilite) return false;
    if ((mask & CA_CAPS) && caps != o.caps) return false;
    return true;
}
bool ParaAttr::operator==(const ParaAttr &o) const
{
    if (mask != o.mask) return false;
    if ((mask & PA_ALIGN) && align != o.align) return false;
    if ((mask & PA_INDL) && ind_l != o.ind_l) return false;
    if ((mask & PA_INDR) && ind_r != o.ind_r) return false;
    if ((mask & PA_INDF) && ind_f != o.ind_f) return false;
    if ((mask & PA_BEFORE) && before != o.before) return false;
    if ((mask & PA_AFTER) && after != o.after) return false;
    if ((mask & PA_LINE) && line != o.line) return false;
    if ((mask & PA_LIST) && (list != o.list || level != o.level)) return false;
    if ((mask & PA_BREAK) && brk != o.brk) return false;
    if ((mask & PA_KEEP) && keep != o.keep) return false;
    return true;
}

namespace attrs {
static std::vector<CharAttr> &table()
{
    static std::vector<CharAttr> t(1);
    return t;
}
uint16_t intern(const CharAttr &a)
{
    auto &t = table();
    if (!a.mask) return 0;
    for (size_t i = 1; i < t.size(); i++) if (t[i] == a) return (uint16_t)i;
    if (t.size() >= 65000) return 0;
    CharAttr c = a;   // only what the mask says counts: keep the rest at the defaults
    if (!(c.mask & CA_FAM)) c.fam = 0;
    if (!(c.mask & CA_SIZE)) c.size = 24;
    if (!(c.mask & CA_BOLD)) c.bold = false;
    if (!(c.mask & CA_ITALIC)) c.italic = false;
    if (!(c.mask & CA_UNDER)) c.under = 0;
    if (!(c.mask & CA_STRIKE)) c.strike = false;
    if (!(c.mask & CA_POS)) c.pos = 0;
    if (!(c.mask & CA_COLOR)) c.color = 0;
    if (!(c.mask & CA_HILITE)) c.hilite = 0;
    if (!(c.mask & CA_CAPS)) c.caps = 0;
    t.push_back(c);
    return (uint16_t)(t.size() - 1);
}
const CharAttr &get(uint16_t id) { auto &t = table(); return id < t.size() ? t[id] : t[0]; }
}

// ---------------------------------------------------------------- characters
bool is_word_char(uint8_t c) { return isalnum(c) || c >= 0xC0 || c == 0x8A || c == 0x8C || c == 0x8E || c == 0x9A || c == 0x9C || c == 0x9E || c == 0x9F || c == '\'' || c == 0x92 || c == '_'; }
uint8_t cp_lower(uint8_t c)
{
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    if (c == 0x8A || c == 0x8C || c == 0x8E) return c + 16;
    if (c == 0x9F) return 0xFF;
    return c;
}
uint8_t cp_upper(uint8_t c)
{
    if (c >= 'a' && c <= 'z') return c - 32;
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 32;
    if (c == 0x9A || c == 0x9C || c == 0x9E) return c - 16;
    if (c == 0xFF) return 0x9F;
    return c;
}

// ---------------------------------------------------------------- the paragraph
uint16_t Para::attr_at(int off) const
{
    int pos = 0;
    for (auto &r : runs) {
        if (off < pos + r.len) return r.attr;
        pos += r.len;
    }
    return runs.empty() ? 0 : runs.back().attr;
}
uint16_t Para::attr_before(int off) const { return off > 0 ? attr_at(off - 1) : attr_at(0); }
void Para::normalize()
{
    std::vector<Run> o;
    o.reserve(runs.size());
    for (auto &r : runs) {
        if (!r.len) continue;
        if (!o.empty() && o.back().attr == r.attr && o.back().len + r.len < 65000) o.back().len += r.len;
        else o.push_back(r);
    }
    if (o.empty() && !runs.empty()) o.push_back({0, runs[0].attr});   // an empty paragraph keeps its formatting
    // the runs must cover the text exactly
    int sum = 0;
    for (auto &r : o) sum += r.len;
    if (sum != (int)t.size()) {
        if (o.empty()) o.push_back({0, 0});
        o.back().len = (uint16_t)std::max(0, (int)o.back().len + (int)t.size() - sum);
    }
    runs.swap(o);
}
// a run boundary at off: the index of the run that starts there (runs.size() at the end)
static int split_at(Para &q, int off)
{
    int pos = 0;
    for (int i = 0; i < (int)q.runs.size(); i++) {
        Run &r = q.runs[i];
        if (off == pos) return i;
        if (off < pos + r.len) {
            Run b = {(uint16_t)(pos + r.len - off), r.attr};
            r.len = (uint16_t)(off - pos);
            q.runs.insert(q.runs.begin() + i + 1, b);
            return i + 1;
        }
        pos += r.len;
    }
    return (int)q.runs.size();
}

// ---------------------------------------------------------------- the document
Doc::Doc() { clear(); }
void Doc::clear()
{
    P.assign(1, Para());
    P[0].runs.push_back({0, 0});
    tables.clear();
    page = Page();
    meta = Meta();
    cur = anchor = Pos();
    typing = 0;
    typing_set = false;
    dirty = false;
    version++;
    changed_from = 0;
    U.clear(); R.clear();
    undo_bytes = 0;
    group_open = false;
}
void Doc::touch(int p)
{
    if (p >= 0 && p < (int)P.size()) P[p].drop_layout();
    if (p < changed_from) changed_from = p;
    version++;
    dirty = true;
}

CharFmt Doc::char_fmt(const Para &q, uint16_t attr) const
{
    const Style &s = STYLES[q.style < S_COUNT ? q.style : 0];
    CharFmt f = {s.fam, POS_NORMAL, 0, 0, s.bold, s.italic, false, s.size, s.color, -1};
    const CharAttr &a = attrs::get(attr);
    if (a.mask & CA_FAM) f.fam = a.fam;
    if (a.mask & CA_SIZE) f.size = a.size;
    if (a.mask & CA_BOLD) f.bold = a.bold;
    if (a.mask & CA_ITALIC) f.italic = a.italic;
    if (a.mask & CA_UNDER) f.under = a.under;
    if (a.mask & CA_STRIKE) f.strike = a.strike;
    if (a.mask & CA_POS) f.pos = a.pos;
    if (a.mask & CA_COLOR) f.color = a.color;
    if (a.mask & CA_HILITE) f.hilite = (int32_t)a.hilite;
    if (a.mask & CA_CAPS) f.caps = a.caps;
    return f;
}
ParaFmt Doc::para_fmt(const Para &q) const
{
    const Style &s = STYLES[q.style < S_COUNT ? q.style : 0];
    ParaFmt f = {s.align, LS_NONE, 0, false, s.keep, s.ind_l, s.ind_r, 0, s.before, s.after, s.line};
    const ParaAttr &a = q.pa;
    if (a.mask & PA_ALIGN) f.align = a.align;
    if (a.mask & PA_INDL) f.ind_l = a.ind_l;
    if (a.mask & PA_INDR) f.ind_r = a.ind_r;
    if (a.mask & PA_INDF) f.ind_f = a.ind_f;
    if (a.mask & PA_BEFORE) f.before = a.before;
    if (a.mask & PA_AFTER) f.after = a.after;
    if (a.mask & PA_LINE) f.line = a.line;
    if (a.mask & PA_LIST) { f.list = a.list; f.level = a.level; }
    if (a.mask & PA_BREAK) f.brk = a.brk;
    if (a.mask & PA_KEEP) f.keep = a.keep;
    return f;
}
CharFmt Doc::char_at(Pos p) const
{
    const Para &q = P[std::min(p.p, (int)P.size() - 1)];
    uint16_t a = (p == cur && typing_set) ? typing : q.attr_before(p.o);
    return char_fmt(q, a);
}
const Table *Doc::table_of(const Para &q) const
{
    if (!q.tbl) return nullptr;
    for (auto &t : tables) if (t.id == q.tbl) return &t;
    return nullptr;
}
int Doc::table_start(int p) const
{
    if (!in_table(p)) return -1;
    uint16_t id = P[p].tbl;
    while (p > 0 && P[p - 1].tbl == id) p--;
    return p;
}
void Doc::cell_of(int p, int *row, int *col) const
{
    int s = table_start(p);
    const Table *t = s >= 0 ? table_of(P[p]) : nullptr;
    int c = t ? t->cols : 1;
    *row = s >= 0 ? (p - s) / c : 0;
    *col = s >= 0 ? (p - s) % c : 0;
}
int Doc::fix_pos(Pos &p) const
{
    if (p.p < 0) p.p = 0;
    if (p.p >= (int)P.size()) p.p = (int)P.size() - 1;
    if (p.o < 0) p.o = 0;
    if (p.o > (int)P[p.p].t.size()) p.o = (int)P[p.p].t.size();
    return p.p;
}

// ---------------------------------------------------------------- undo
static size_t para_bytes(const Para &q) { return sizeof(Para) + q.t.size() + q.runs.size() * sizeof(Run); }
void Doc::begin(int first, int n, bool typing_step)
{
    if (typing_step && group_open && group_p == first && !U.empty()) { pending_first = -2; return; }   // into the last step
    Step s;
    s.first = first;
    s.n_after = (int)P.size();   // the size before, for now
    s.before.reserve(n);
    s.bytes = sizeof(Step);
    for (int i = first; i < first + n && i < (int)P.size(); i++) {
        s.before.push_back(P[i]);
        s.before.back().drop_layout();
        s.bytes += para_bytes(P[i]);
    }
    s.tables = tables;
    s.page = page;
    s.cur = cur;
    s.anchor = anchor;
    pending_first = first;
    pending_n = n;
    U.push_back(std::move(s));
    group_open = typing_step;
    group_p = first;
}
void Doc::commit()
{
    R.clear();
    if (pending_first == -2) { pending_first = -1; return; }
    if (U.empty()) return;
    Step &s = U.back();
    s.n_after = (int)s.before.size() + (int)P.size() - s.n_after;
    undo_bytes += s.bytes;
    // a budget: the oldest steps go first
    const size_t LIMIT = 60 * 1024;
    while (undo_bytes > LIMIT && U.size() > 1) { undo_bytes -= U.front().bytes; U.erase(U.begin()); }
    if (undo_bytes > LIMIT) { U.clear(); undo_bytes = 0; group_open = false; }
    if (U.size() > 120) { undo_bytes -= U.front().bytes; U.erase(U.begin()); }
    pending_first = -1;
}
void Doc::apply(Step &s, std::vector<Step> &other)
{
    Step r;
    r.first = s.first;
    r.n_after = (int)s.before.size();
    r.bytes = sizeof(Step);
    for (int i = s.first; i < s.first + s.n_after && i < (int)P.size(); i++) {
        r.before.push_back(P[i]);
        r.before.back().drop_layout();
        r.bytes += para_bytes(P[i]);
    }
    r.tables = tables;
    r.page = page;
    r.cur = cur;
    r.anchor = anchor;
    P.erase(P.begin() + s.first, P.begin() + std::min((int)P.size(), s.first + s.n_after));
    P.insert(P.begin() + s.first, s.before.begin(), s.before.end());
    if (P.empty()) { P.push_back(Para()); P[0].runs.push_back({0, 0}); }
    tables = s.tables;
    page = s.page;
    cur = s.cur;
    anchor = s.anchor;
    fix_pos(cur);
    fix_pos(anchor);
    for (auto &q : P) q.drop_layout();   // the page may have changed too: lay out everything again
    changed_from = 0;
    version++;
    dirty = true;
    other.push_back(std::move(r));
    group_open = false;
}
void Doc::undo()
{
    if (U.empty()) return;
    Step s = std::move(U.back());
    U.pop_back();
    undo_bytes -= std::min(undo_bytes, s.bytes);
    apply(s, R);
}
void Doc::redo()
{
    if (R.empty()) return;
    Step s = std::move(R.back());
    R.pop_back();
    std::vector<Step> tmp;
    apply(s, tmp);
    undo_bytes += tmp.back().bytes;
    U.push_back(std::move(tmp.back()));
}

// ---------------------------------------------------------------- editing
void Doc::insert_runs(Para &q, int off, int n, uint16_t attr)
{
    if (q.runs.empty()) q.runs.push_back({0, attr});
    // into an empty run of the same formatting, or a new one
    int i = split_at(q, off);
    q.runs.insert(q.runs.begin() + i, Run{(uint16_t)n, attr});
    q.normalize();
}
void Doc::erase_in(Para &q, int a, int b)
{
    if (b <= a) return;
    int i = split_at(q, a), j = split_at(q, b);
    uint16_t keep = q.attr_at(a);
    q.runs.erase(q.runs.begin() + i, q.runs.begin() + j);
    q.t.erase(a, b - a);
    if (q.runs.empty()) q.runs.push_back({0, keep});
    q.normalize();
}
void Doc::insert_text(Pos at, const std::string &s, uint16_t attr)
{
    fix_pos(at);
    Para &q = P[at.p];
    q.t.insert(at.o, s);
    insert_runs(q, at.o, (int)s.size(), attr);
    touch(at.p);
}
void Doc::type(const std::string &s)
{
    if (s.empty()) return;
    if (has_sel()) erase_sel();
    fix_pos(cur);
    const Para &q = P[cur.p];
    // undo by words: a new step when a word starts after a space
    bool new_word = cur.o > 0 && (q.t[cur.o - 1] == ' ') && s[0] != ' ';
    if (new_word) group_open = false;
    begin(cur.p, 1, true);
    uint16_t a = typing_set ? typing : q.attr_before(cur.o);
    insert_text(cur, s, a);
    cur.o += (int)s.size();
    anchor = cur;
    commit();
}
void Doc::erase(Pos a, Pos b)
{
    fix_pos(a);
    fix_pos(b);
    if (b < a) std::swap(a, b);
    if (a == b) return;
    group_open = false;
    if (a.p == b.p) {
        begin(a.p, 1);
        erase_in(P[a.p], a.o, b.o);
        touch(a.p);
        commit();
        cur = anchor = a;
        return;
    }
    begin(a.p, b.p - a.p + 1);
    bool tables_in = false;
    for (int i = a.p; i <= b.p; i++) if (P[i].tbl) tables_in = true;
    if (!tables_in) {
        Para &first = P[a.p];
        Para &last = P[b.p];
        erase_in(first, a.o, (int)first.t.size());
        erase_in(last, 0, b.o);
        // the rest of the last paragraph joins the first
        int off = (int)first.t.size();
        first.t += last.t;
        if (off == 0 && last.t.size()) first.runs = last.runs;
        else for (auto &r : last.runs) first.runs.push_back(r);
        first.normalize();
        P.erase(P.begin() + a.p + 1, P.begin() + b.p + 1);
    } else {
        // across a table: cells are emptied, the paragraphs between them go, nothing joins
        std::vector<Para> keep;
        for (int i = a.p; i <= b.p; i++) {
            Para q = P[i];
            int s = i == a.p ? a.o : 0, e = i == b.p ? b.o : (int)q.t.size();
            erase_in(q, s, e);
            bool whole = s == 0 && e == (int)P[i].t.size();
            if (!q.tbl && whole && i != a.p && i != b.p) continue;
            keep.push_back(q);
        }
        P.erase(P.begin() + a.p, P.begin() + b.p + 1);
        P.insert(P.begin() + a.p, keep.begin(), keep.end());
    }
    touch(a.p);
    commit();
    cur = anchor = a;
    fix_pos(cur);
    anchor = cur;
}
void Doc::erase_sel() { if (has_sel()) erase(sel_a(), sel_b()); }

void Doc::enter()
{
    if (has_sel()) erase_sel();
    fix_pos(cur);
    if (in_table(cur.p)) { line_break(); return; }
    group_open = false;
    Para &q = P[cur.p];
    ParaFmt pf = para_fmt(q);
    // Enter in an empty list item ends the list
    if (pf.list && q.t.empty()) {
        begin(cur.p, 1);
        q.pa.mask |= PA_LIST;
        q.pa.list = LS_NONE;
        q.pa.level = 0;
        touch(cur.p);
        commit();
        return;
    }
    begin(cur.p, 1);
    Para n;
    n.style = q.style;
    n.pa = q.pa;
    n.pa.mask &= ~PA_BREAK;
    n.pa.brk = false;
    if (cur.o >= (int)q.t.size()) n.style = STYLES[q.style].next;
    if (n.style != q.style) n.pa.mask &= ~(PA_BEFORE | PA_AFTER);   // a heading's spacing does not follow
    n.t = q.t.substr(cur.o);
    n.runs.clear();
    uint16_t at_end = typing_set ? typing : q.attr_before(cur.o);
    // the runs after the cursor move to the new paragraph
    {
        int i = split_at(q, cur.o);
        n.runs.assign(q.runs.begin() + i, q.runs.end());
        q.runs.erase(q.runs.begin() + i, q.runs.end());
        q.t.resize(cur.o);
        if (q.runs.empty()) q.runs.push_back({0, at_end});
        if (n.runs.empty()) n.runs.push_back({0, at_end});
        q.normalize();
        n.normalize();
    }
    P.insert(P.begin() + cur.p + 1, n);
    touch(cur.p);
    commit();
    cur.p++;
    cur.o = 0;
    anchor = cur;
    typing_set = false;
}
void Doc::line_break()
{
    if (has_sel()) erase_sel();
    group_open = false;
    begin(cur.p, 1);
    insert_text(cur, "\n", typing_set ? typing : P[cur.p].attr_before(cur.o));
    commit();
    cur.o++;
    anchor = cur;
}
void Doc::page_break()
{
    if (in_table(cur.p)) return;
    if (has_sel()) erase_sel();
    if (cur.o > 0) enter();
    begin(cur.p, 1);
    P[cur.p].pa.mask |= PA_BREAK;
    P[cur.p].pa.brk = true;
    touch(cur.p);
    commit();
}
void Doc::backspace()
{
    if (has_sel()) { erase_sel(); return; }
    fix_pos(cur);
    Para &q = P[cur.p];
    if (cur.o > 0) {
        begin(cur.p, 1);
        erase_in(q, cur.o - 1, cur.o);
        touch(cur.p);
        commit();
        cur.o--;
        anchor = cur;
        return;
    }
    ParaFmt pf = para_fmt(q);
    if (pf.list) {   // first the number goes
        begin(cur.p, 1);
        q.pa.mask |= PA_LIST;
        q.pa.list = LS_NONE;
        q.pa.level = 0;
        touch(cur.p);
        commit();
        return;
    }
    if (q.pa.brk) {
        begin(cur.p, 1);
        q.pa.brk = false;
        q.pa.mask &= ~PA_BREAK;
        touch(cur.p);
        commit();
        return;
    }
    if (cur.p == 0 || in_table(cur.p) || in_table(cur.p - 1)) return;
    int prev_len = (int)P[cur.p - 1].t.size();
    if (prev_len == 0) {   // an empty paragraph before: it goes, this one keeps its style
        begin(cur.p - 1, 2);
        P.erase(P.begin() + cur.p - 1);
        cur.p--;
        touch(cur.p);
        commit();
        anchor = cur;
        return;
    }
    Pos a = {cur.p - 1, prev_len};
    erase(a, cur);
}
void Doc::del()
{
    if (has_sel()) { erase_sel(); return; }
    fix_pos(cur);
    Para &q = P[cur.p];
    if (cur.o < (int)q.t.size()) { erase(cur, Pos{cur.p, cur.o + 1}); return; }
    if (cur.p + 1 >= (int)P.size() || in_table(cur.p) || in_table(cur.p + 1)) return;
    erase(cur, Pos{cur.p + 1, 0});
}

void Doc::set_char(Pos a, Pos b, const std::function<void(CharAttr &)> &f)
{
    fix_pos(a);
    fix_pos(b);
    if (b < a) std::swap(a, b);
    group_open = false;
    begin(a.p, b.p - a.p + 1);
    for (int p = a.p; p <= b.p; p++) {
        Para &q = P[p];
        int s = p == a.p ? a.o : 0, e = p == b.p ? b.o : (int)q.t.size();
        if (q.t.empty()) {   // an empty paragraph: what will be typed there
            if (q.runs.empty()) q.runs.push_back({0, 0});
            CharAttr c = attrs::get(q.runs[0].attr);
            f(c);
            q.runs[0].attr = attrs::intern(c);
            continue;
        }
        if (e <= s) continue;
        int i = split_at(q, s), j = split_at(q, e);
        for (int k = i; k < j; k++) {
            CharAttr c = attrs::get(q.runs[k].attr);
            f(c);
            q.runs[k].attr = attrs::intern(c);
        }
        q.normalize();
        touch(p);
    }
    touch(a.p);
    commit();
}
void Doc::set_char_sel(const std::function<void(CharAttr &)> &f)
{
    if (has_sel()) { set_char(sel_a(), sel_b(), f); return; }
    fix_pos(cur);
    const Para &q = P[cur.p];
    int o = cur.o;
    // inside a word: the whole word, as Writer does
    if (o > 0 && o < (int)q.t.size() && is_word_char(q.t[o - 1]) && is_word_char(q.t[o])) {
        int s = o, e = o;
        while (s > 0 && is_word_char(q.t[s - 1])) s--;
        while (e < (int)q.t.size() && is_word_char(q.t[e])) e++;
        set_char(Pos{cur.p, s}, Pos{cur.p, e}, f);
        return;
    }
    if (q.t.empty()) { set_char(cur, cur, f); typing = q.runs.empty() ? 0 : P[cur.p].runs[0].attr; typing_set = true; return; }
    CharAttr c = attrs::get(typing_set ? typing : q.attr_before(o));
    f(c);
    typing = attrs::intern(c);
    typing_set = true;
}
void Doc::clear_direct()
{
    if (!has_sel()) {
        typing = 0;
        typing_set = true;
        begin(cur.p, 1);
        P[cur.p].pa.mask &= PA_LIST | PA_BREAK;
        touch(cur.p);
        commit();
        return;
    }
    Pos a = sel_a(), b = sel_b();
    set_char(a, b, [](CharAttr &c) { c = CharAttr(); });
    for (int p = a.p; p <= b.p; p++) { P[p].pa.mask &= PA_LIST | PA_BREAK; touch(p); }
}
void Doc::set_para(const std::function<void(ParaAttr &)> &f)
{
    int a = sel_a().p, b = sel_b().p;
    group_open = false;
    begin(a, b - a + 1);
    for (int p = a; p <= b; p++) { f(P[p].pa); P[p].drop_layout(); touch(p); }
    commit();
}
void Doc::set_style(int s)
{
    if (s < 0 || s >= S_COUNT) return;
    int a = sel_a().p, b = sel_b().p;
    group_open = false;
    begin(a, b - a + 1);
    for (int p = a; p <= b; p++) {
        P[p].style = (uint8_t)s;
        P[p].pa.mask &= ~(PA_BEFORE | PA_AFTER | PA_LINE | PA_ALIGN);   // the new style's spacing and alignment
        touch(p);
    }
    commit();
}
void Doc::change_case(int how)
{
    Pos a = sel_a(), b = sel_b();
    if (a == b) {   // the word at the cursor
        const Para &q = P[cur.p];
        int s = cur.o, e = cur.o;
        while (s > 0 && is_word_char(q.t[s - 1])) s--;
        while (e < (int)q.t.size() && is_word_char(q.t[e])) e++;
        a = {cur.p, s};
        b = {cur.p, e};
        if (a == b) return;
    }
    group_open = false;
    begin(a.p, b.p - a.p + 1);
    for (int p = a.p; p <= b.p; p++) {
        Para &q = P[p];
        int s = p == a.p ? a.o : 0, e = p == b.p ? b.o : (int)q.t.size();
        bool start = true;   // of a word / of a sentence
        if (how == 2) { start = true; for (int i = s - 1; i >= 0; i--) { uint8_t c = q.t[i]; if (c == '.' || c == '!' || c == '?') break; if (is_word_char(c)) { start = false; break; } } }
        for (int i = s; i < e; i++) {
            uint8_t c = q.t[i];
            if (how == 0) c = cp_lower(c);
            else if (how == 1) c = cp_upper(c);
            else if (how == 2) {
                if (is_word_char(c)) { c = start ? cp_upper(c) : cp_lower(c); start = false; }
                else if (c == '.' || c == '!' || c == '?') start = true;
            } else {
                bool first = i == 0 || !is_word_char(q.t[i - 1]);
                c = first ? cp_upper(c) : cp_lower(c);
            }
            q.t[i] = (char)c;
        }
        touch(p);
    }
    commit();
}

// ---------------------------------------------------------------- tables
static Para cell_para()
{
    Para c;
    c.style = S_TABLE;
    c.runs.push_back({0, 0});
    return c;
}
static int text_width(const Page &pg) { return pg.w - pg.ml - pg.mr; }
void Doc::insert_table(int rows, int cols)
{
    if (rows < 1 || cols < 1 || in_table(cur.p)) return;
    if (has_sel()) erase_sel();
    group_open = false;
    uint16_t id = 1;
    for (auto &t : tables) if (t.id >= id) id = t.id + 1;
    Para &q = P[cur.p];
    int at;
    if (q.t.empty() || cur.o == 0) at = cur.p;                    // before this paragraph
    else if (cur.o >= (int)q.t.size()) at = cur.p + 1;            // after it
    else { enter(); at = cur.p; }                                  // split it
    begin(at, 0);
    Table t;
    t.id = id;
    t.cols = (uint8_t)std::min(cols, 20);
    int tw = text_width(page);
    t.w.assign(t.cols, tw / t.cols);
    tables.push_back(t);
    std::vector<Para> cells(rows * t.cols, cell_para());
    for (auto &c : cells) c.tbl = id;
    P.insert(P.begin() + at, cells.begin(), cells.end());
    // a paragraph after the table to write on
    if (at + (int)cells.size() >= (int)P.size()) { Para e; e.runs.push_back({0, 0}); P.push_back(e); }
    touch(at);
    commit();
    cur = anchor = Pos{at, 0};
}
void Doc::table_insert_row(bool below)
{
    if (!in_table(cur.p)) return;
    int s = table_start(cur.p), row, col;
    cell_of(cur.p, &row, &col);
    const Table *t = table_of(P[cur.p]);
    int c = t->cols, at = s + (row + (below ? 1 : 0)) * c;
    group_open = false;
    begin(at, 0);
    std::vector<Para> cells(c, cell_para());
    for (auto &x : cells) x.tbl = P[cur.p].tbl;
    P.insert(P.begin() + at, cells.begin(), cells.end());
    touch(s);
    commit();
    cur = anchor = Pos{at + col, 0};
}
void Doc::table_insert_col(bool after)
{
    if (!in_table(cur.p)) return;
    int s = table_start(cur.p), row, col;
    cell_of(cur.p, &row, &col);
    Table *t = nullptr;
    for (auto &x : tables) if (x.id == P[cur.p].tbl) t = &x;
    if (!t || t->cols >= 20) return;
    int c = t->cols, n = 0;
    while (s + n < (int)P.size() && P[s + n].tbl == t->id) n++;
    int rows = n / c, nc = col + (after ? 1 : 0);
    group_open = false;
    begin(s, n);
    std::vector<Para> out;
    for (int r = 0; r < rows; r++)
        for (int k = 0; k <= c; k++) {
            if (k == nc) { Para x = cell_para(); x.tbl = t->id; out.push_back(x); }
            if (k < c) out.push_back(P[s + r * c + k]);
        }
    P.erase(P.begin() + s, P.begin() + s + n);
    P.insert(P.begin() + s, out.begin(), out.end());
    int total = 0;
    for (int w : t->w) total += w;
    t->cols++;
    t->w.assign(t->cols, total / t->cols);
    touch(s);
    commit();
    cur = anchor = Pos{s + row * (c + 1) + nc, 0};
}
void Doc::table_delete_row()
{
    if (!in_table(cur.p)) return;
    int s = table_start(cur.p), row, col;
    cell_of(cur.p, &row, &col);
    const Table *t = table_of(P[cur.p]);
    int c = t->cols, n = 0;
    while (s + n < (int)P.size() && P[s + n].tbl == t->id) n++;
    if (n <= c) { table_delete(); return; }
    group_open = false;
    begin(s + row * c, c);
    P.erase(P.begin() + s + row * c, P.begin() + s + row * c + c);
    touch(s);
    commit();
    int rows = n / c - 1;
    cur = anchor = Pos{s + std::min(row, rows - 1) * c + col, 0};
}
void Doc::table_delete_col()
{
    if (!in_table(cur.p)) return;
    int s = table_start(cur.p), row, col;
    cell_of(cur.p, &row, &col);
    Table *t = nullptr;
    for (auto &x : tables) if (x.id == P[cur.p].tbl) t = &x;
    int c = t->cols, n = 0;
    while (s + n < (int)P.size() && P[s + n].tbl == t->id) n++;
    if (c <= 1) { table_delete(); return; }
    group_open = false;
    begin(s, n);
    for (int r = n / c - 1; r >= 0; r--) P.erase(P.begin() + s + r * c + col);
    int total = 0;
    for (int w : t->w) total += w;
    t->w.erase(t->w.begin() + col);
    t->cols--;
    int nw = 0;
    for (int w : t->w) nw += w;
    for (auto &w : t->w) w = nw ? w * total / nw : total / t->cols;
    touch(s);
    commit();
    cur = anchor = Pos{s + row * (c - 1) + std::min(col, c - 2), 0};
}
void Doc::table_delete()
{
    if (!in_table(cur.p)) return;
    int s = table_start(cur.p), n = 0;
    uint16_t id = P[cur.p].tbl;
    while (s + n < (int)P.size() && P[s + n].tbl == id) n++;
    group_open = false;
    begin(s, n);
    P.erase(P.begin() + s, P.begin() + s + n);
    if (P.empty() || s >= (int)P.size()) { Para e; e.runs.push_back({0, 0}); P.insert(P.begin() + s, e); }
    tables.erase(std::remove_if(tables.begin(), tables.end(), [&](const Table &t) { return t.id == id; }), tables.end());
    touch(s);
    commit();
    cur = anchor = Pos{std::min(s, (int)P.size() - 1), 0};
}
void Doc::set_page(const Page &pg)
{
    group_open = false;
    begin(0, 0);
    // the tables keep their share of the text width
    int ow = text_width(page), nw = text_width(pg);
    page = pg;
    if (ow > 0 && ow != nw)
        for (auto &t : tables) for (auto &w : t.w) w = w * nw / ow;
    for (auto &q : P) q.drop_layout();
    touch(0);
    commit();
}

// ---------------------------------------------------------------- find and replace
static bool match_at(const std::string &t, int i, const std::string &f, bool mcase, bool words)
{
    if (i + f.size() > t.size()) return false;
    for (size_t k = 0; k < f.size(); k++) {
        uint8_t a = t[i + k], b = f[k];
        if (!mcase) { a = cp_lower(a); b = cp_lower(b); }
        if (a != b) return false;
    }
    if (words) {
        if (i > 0 && is_word_char(t[i - 1])) return false;
        if (i + f.size() < t.size() && is_word_char(t[i + f.size()])) return false;
    }
    return true;
}
int Doc::replace_all(const std::string &f, const std::string &w, bool mcase, bool words)
{
    if (f.empty()) return 0;
    int first = -1, last = -1;
    for (int p = 0; p < (int)P.size(); p++)
        for (int i = 0; i + (int)f.size() <= (int)P[p].t.size(); i++)
            if (match_at(P[p].t, i, f, mcase, words)) { if (first < 0) first = p; last = p; break; }
    if (first < 0) return 0;
    group_open = false;
    begin(first, last - first + 1);
    int n = 0;
    for (int p = first; p <= last; p++) {
        Para &q = P[p];
        for (int i = 0; i + (int)f.size() <= (int)q.t.size();) {
            if (!match_at(q.t, i, f, mcase, words)) { i++; continue; }
            uint16_t a = q.attr_at(i);
            erase_in(q, i, i + (int)f.size());
            q.t.insert(i, w);
            insert_runs(q, i, (int)w.size(), a);
            i += (int)w.size();
            n++;
        }
        touch(p);
    }
    commit();
    fix_pos(cur);
    anchor = cur;
    return n;
}

// ---------------------------------------------------------------- the clipboard
Clip Doc::copy(Pos a, Pos b) const
{
    Clip c;
    if (b < a) std::swap(a, b);
    for (int p = a.p; p <= b.p && p < (int)P.size(); p++) {
        Para q = P[p];
        q.drop_layout();
        int s = p == a.p ? a.o : 0, e = p == b.p ? b.o : (int)q.t.size();
        Para x = q;
        // cut the runs to [s, e)
        x.t = q.t.substr(s, e - s);
        x.runs.clear();
        int pos = 0;
        for (auto &r : q.runs) {
            int rs = std::max(pos, s), re = std::min(pos + (int)r.len, e);
            if (re > rs) x.runs.push_back({(uint16_t)(re - rs), r.attr});
            pos += r.len;
        }
        if (x.runs.empty()) x.runs.push_back({0, q.attr_at(s)});
        x.tbl = 0;
        c.paras.push_back(x);
    }
    c.whole_last = false;
    return c;
}
std::string Doc::text(Pos a, Pos b) const
{
    if (b < a) std::swap(a, b);
    std::string o;
    for (int p = a.p; p <= b.p && p < (int)P.size(); p++) {
        int s = p == a.p ? a.o : 0, e = p == b.p ? b.o : (int)P[p].t.size();
        o += P[p].t.substr(s, e - s);
        if (p != b.p) o += '\n';
    }
    return o;
}
void Doc::paste(const Clip &c, bool plain)
{
    if (c.paras.empty()) return;
    if (has_sel()) erase_sel();
    fix_pos(cur);
    group_open = false;
    uint16_t here = typing_set ? typing : P[cur.p].attr_before(cur.o);
    // one paragraph, or into a table cell: the text goes in where the cursor is
    if (c.paras.size() == 1 || in_table(cur.p)) {
        begin(cur.p, 1);
        Para &q = P[cur.p];
        int at = cur.o;
        for (size_t k = 0; k < c.paras.size(); k++) {
            const Para &x = c.paras[k];
            std::string t = x.t;
            if (k + 1 < c.paras.size()) t += '\n';
            q.t.insert(at, t);
            if (plain) insert_runs(q, at, (int)t.size(), here);
            else {
                int o = at;
                for (auto &r : x.runs) { if (r.len) insert_runs(q, o, r.len, r.attr); o += r.len; }
                if (k + 1 < c.paras.size()) insert_runs(q, o, 1, here);
            }
            at += (int)t.size();
        }
        touch(cur.p);
        commit();
        cur.o = at;
        anchor = cur;
        return;
    }
    begin(cur.p, 1);
    Para &q = P[cur.p];
    Para tail;
    tail.style = q.style;
    tail.pa = q.pa;
    {
        int i = split_at(q, cur.o);
        tail.t = q.t.substr(cur.o);
        tail.runs.assign(q.runs.begin() + i, q.runs.end());
        q.runs.erase(q.runs.begin() + i, q.runs.end());
        q.t.resize(cur.o);
    }
    std::vector<Para> ins;
    for (size_t k = 0; k < c.paras.size(); k++) {
        Para x = c.paras[k];
        if (plain) { x.runs.assign(1, Run{(uint16_t)x.t.size(), here}); x.style = q.style; x.pa = q.pa; }
        if (k == 0) {
            int o = (int)q.t.size();
            q.t += x.t;
            for (auto &r : x.runs) q.runs.push_back(r);
            (void)o;
            q.normalize();
            continue;
        }
        if (k + 1 == c.paras.size()) {   // the last one takes the rest of the paragraph
            Para l = x;
            l.t += tail.t;
            for (auto &r : tail.runs) l.runs.push_back(r);
            l.normalize();
            ins.push_back(l);
            cur = Pos{cur.p + (int)k, (int)x.t.size()};
            continue;
        }
        x.normalize();
        ins.push_back(x);
    }
    P.insert(P.begin() + cur.p + 1, ins.begin(), ins.end());
    touch(cur.p);
    commit();
    anchor = cur;
}

// ---------------------------------------------------------------- counting
void Doc::count(Pos a, Pos b, int *words, int *chars, int *chars_ns) const
{
    if (b < a) std::swap(a, b);
    int w = 0, c = 0, cn = 0;
    for (int p = a.p; p <= b.p && p < (int)P.size(); p++) {
        const std::string &t = P[p].t;
        int s = p == a.p ? a.o : 0, e = p == b.p ? b.o : (int)t.size();
        bool in = false;
        for (int i = s; i < e; i++) {
            uint8_t ch = t[i];
            if (ch < 3) continue;
            c++;
            bool sp = ch == ' ' || ch == '\t' || ch == '\n' || ch == 0xA0;
            if (!sp) cn++;
            if (!sp && !in) w++;
            in = !sp;
        }
    }
    *words = w;
    *chars = c;
    *chars_ns = cn;
}
