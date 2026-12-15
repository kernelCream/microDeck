// TinyDeck Writer: the document, its keys, the files, autocorrect, the CYD's page and touches.
#include "app_int.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <algorithm>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>

using namespace kbd;
App A;

// ---------------------------------------------------------------- small things
void notify(const std::string &m, int level, uint32_t ms)
{
    A.msg = m;
    A.msg_level = level;
    A.msg_until = plat::ms() + ms;
    A.ui_dirty = true;
}
void mark_view() { A.view_dirty = true; A.follow = true; A.ui_dirty = true; }
void doc_changed()
{
    A.edit_at = plat::ms();
    mark_view();
    if (A.focus == F_DECK && A.deck == D_FIND) update_marks();
}
std::string doc_dir() { return std::string(plat::root()) + "/Documents"; }
static std::string writer_dir() { return doc_dir() + "/.writer"; }
static void mkdirs(const std::string &p)
{
    for (size_t i = 1; i <= p.size(); i++)
        if (i == p.size() || p[i] == '/') mkdir(p.substr(0, i).c_str(), 0775);
}
static bool exists(const std::string &p) { struct stat st; return stat(p.c_str(), &st) == 0; }
static std::string base_name(const std::string &p) { size_t s = p.rfind('/'); return s == std::string::npos ? p : p.substr(s + 1); }
static std::string dir_name(const std::string &p) { size_t s = p.rfind('/'); return s == std::string::npos ? "" : p.substr(0, s); }
static std::string strip_ext(const std::string &n) { size_t d = n.rfind('.'); return d == std::string::npos || d == 0 ? n : n.substr(0, d); }
std::string fmt_len(int tw)
{
    char b[24];
    if (A.inches) snprintf(b, sizeof b, "%.2f\"", tw / 1440.0);
    else snprintf(b, sizeof b, "%.2f cm", tw / 567.0);
    return b;
}
static void title_from(const std::string &p)
{
    A.name = base_name(p);
    A.fmt = files::fmt_of(p);
    if (A.fmt == files::F_UNKNOWN || A.fmt == files::F_HTML || A.fmt == files::F_PDF) A.fmt = files::F_ODT;
}

// ---------------------------------------------------------------- settings
void save_settings()
{
    if (!plat::card()) return;
    mkdirs(writer_dir());
    FILE *f = fopen((writer_dir() + "/settings.txt").c_str(), "w");
    if (!f) return;
    fprintf(f, "autocorrect=%d\nautospell=%d\nreopen=%d\nautosave=%d\nbright=%d\ninches=%d\nweb=%d\nwebzoom=%d\nmarks=%d\nruler=%d\nbounds=%d\n",
            A.autocorrect, A.autospell, A.reopen, A.autosave, A.bright, A.inches, A.web_default, A.web_zoom, A.view.marks, A.view.ruler, A.view.bounds);
    for (auto &r : A.recent) fprintf(f, "recent=%s\n", r.c_str());
    fclose(f);
    f = fopen((writer_dir() + "/user.dic").c_str(), "w");
    if (f) { for (auto &w : spell::user_words()) fprintf(f, "%s\n", w.c_str()); fclose(f); }
}
static void load_settings()
{
    FILE *f = fopen((writer_dir() + "/settings.txt").c_str(), "r");
    if (f) {
        char line[300];
        A.recent.clear();
        while (fgets(line, sizeof line, f)) {
            char *e = strchr(line, '=');
            if (!e) continue;
            *e++ = 0;
            e[strcspn(e, "\r\n")] = 0;
            int v = atoi(e);
            if (!strcmp(line, "autocorrect")) A.autocorrect = v;
            else if (!strcmp(line, "autospell")) A.autospell = v;
            else if (!strcmp(line, "reopen")) A.reopen = v;
            else if (!strcmp(line, "autosave")) A.autosave = v;
            else if (!strcmp(line, "bright")) A.bright = std::max(10, std::min(100, v));
            else if (!strcmp(line, "inches")) A.inches = v;
            else if (!strcmp(line, "web")) A.web_default = v;
            else if (!strcmp(line, "webzoom")) A.web_zoom = std::max(40, std::min(300, v));
            else if (!strcmp(line, "marks")) A.view.marks = v;
            else if (!strcmp(line, "ruler")) A.view.ruler = v;
            else if (!strcmp(line, "bounds")) A.view.bounds = v;
            else if (!strcmp(line, "recent") && *e && A.recent.size() < 10) A.recent.push_back(e);
        }
        fclose(f);
    }
    f = fopen((writer_dir() + "/user.dic").c_str(), "r");
    if (f) {
        char w[64];
        while (fgets(w, sizeof w, f)) { w[strcspn(w, "\r\n")] = 0; if (*w) spell::add_word(w); }
        fclose(f);
    }
}
void add_recent(const std::string &p0)
{
    std::string p = p0;   // it may be one of the list's own
    A.recent.erase(std::remove(A.recent.begin(), A.recent.end(), p), A.recent.end());
    A.recent.insert(A.recent.begin(), p);
    if (A.recent.size() > 10) A.recent.resize(10);
    save_settings();
}

// ---------------------------------------------------------------- the CYD
static void send_list()
{
    A.seq++;
    uint8_t b[4] = {(uint8_t)A.seq, (uint8_t)(A.seq >> 8), 0, 0};
    uint16_t bg = rgb565(A.view.web ? C_PAGE : C_APPBG);
    b[2] = (uint8_t)bg;
    b[3] = (uint8_t)(bg >> 8);
    plat::send(W_BEGIN, b, 4);
    for (size_t o = 0; o < A.list.size(); o += 1024) plat::send(W_ITEMS, A.list.data() + o, (int)std::min<size_t>(1024, A.list.size() - o));
    uint32_t n = (uint32_t)A.list.size();
    uint8_t e[6] = {(uint8_t)A.seq, (uint8_t)(A.seq >> 8), (uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24)};
    plat::send(W_END, e, 6);
    A.sent = A.list;
}
static bool spell_cb(const char *w, int n) { return !spell::ok(w, n); }
static bool s_typing_word = false;
static void sync_cyd()
{
    if (!A.view_dirty) return;
    Doc &d = A.doc;
    if (A.follow) view_follow(d, A.view);
    Extras ex;
    if (A.deck == D_FIND && !A.find.empty()) ex.finds = &A.marks;
    if (A.autospell && spell::ready()) ex.misspelled = spell_cb;
    if (s_typing_word) ex.skip_word = d.cur;
    view_build(d, A.view, A.list, ex);
    if (A.list != A.sent) send_list();
    A.view_dirty = false;
    A.follow = false;
    // the cursor (the CYD blinks it)
    bool on = A.focus == F_DOC || A.focus == F_DECK;
    int w = A.view.zoom >= 150 ? 2 : 1;
    if (A.view.cur_x != A.cur_sent.x || A.view.cur_y != A.cur_sent.y || A.view.cur_h != A.cur_sent.h || on != A.cur_sent.on) {
        int16_t x = (int16_t)A.view.cur_x, y = (int16_t)A.view.cur_y, h = (int16_t)A.view.cur_h;
        if (y < A.view.top) { h -= A.view.top - y; y = (int16_t)A.view.top; }
        uint16_t c = rgb565(C_CURSOR);
        uint8_t m[10] = {(uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8), (uint8_t)std::max<int>(0, h), (uint8_t)(std::max<int>(0, h) >> 8), (uint8_t)w, (uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(on && h > 0)};
        plat::send(W_CURSOR, m, 10);
        A.cur_sent = {A.view.cur_x, A.view.cur_y, A.view.cur_h, on};
    }
}
namespace app {
void cyd_hello()
{
    A.sent.clear();
    A.cur_sent = {-1, -1, -1, false};
    uint8_t b = (uint8_t)(A.bright * 255 / 100);
    plat::send(W_BRIGHT, &b, 1);
    A.view_dirty = true;
}
void cyd_need() { A.sent.clear(); A.cur_sent = {-1, -1, -1, false}; A.view_dirty = true; }
}

// ---------------------------------------------------------------- moving
static void go(Pos p, bool sel)
{
    Doc &d = A.doc;
    d.cur = p;
    if (!sel) d.anchor = p;
    d.typing_set = false;
    d.end_typing();
    s_typing_word = false;
    mark_view();
}
static Pos left_of(Pos p)
{
    const Doc &d = A.doc;
    if (p.o > 0) return Pos{p.p, p.o - 1};
    if (p.p > 0) return Pos{p.p - 1, (int)d.P[p.p - 1].t.size()};
    return p;
}
static Pos right_of(Pos p)
{
    const Doc &d = A.doc;
    if (p.o < (int)d.P[p.p].t.size()) return Pos{p.p, p.o + 1};
    if (p.p + 1 < (int)d.P.size()) return Pos{p.p + 1, 0};
    return p;
}
static Pos word_left(Pos p)
{
    const std::string &t = A.doc.P[p.p].t;
    if (p.o == 0) return left_of(p);
    int o = p.o;
    while (o > 0 && !is_word_char(t[o - 1])) o--;
    while (o > 0 && is_word_char(t[o - 1])) o--;
    return Pos{p.p, o};
}
static Pos word_right(Pos p)
{
    const std::string &t = A.doc.P[p.p].t;
    if (p.o >= (int)t.size()) return right_of(p);
    int o = p.o;
    while (o < (int)t.size() && is_word_char(t[o])) o++;
    while (o < (int)t.size() && !is_word_char(t[o])) o++;
    return Pos{p.p, o};
}
static void line_home_end(bool end, bool sel)
{
    Doc &d = A.doc;
    view_layout(d, A.view);
    const Para &q = d.P[d.cur.p];
    if (q.L.empty()) return;
    const Line &ln = q.L[lay::line_of(q, d.cur.o)];
    int o = ln.start;
    if (end) {
        o = ln.end;
        if (o > ln.start && (q.t[o - 1] == '\n' || (o < (int)q.t.size() && q.t[o - 1] == ' '))) o--;
    }
    go(Pos{d.cur.p, o}, sel);
    A.want_x = -1;
}
static void line_move(int dir, bool sel)
{
    Doc &d = A.doc;
    view_layout(d, A.view);
    if (A.want_x < 0) A.want_x = view_x_of(d, A.view, d.cur);
    Pos np;
    if (view_line_move(d, A.view, d.cur, dir, A.want_x, &np)) {
        float keep = A.want_x;
        go(np, sel);
        A.want_x = keep;
    } else {
        go(dir < 0 ? Pos{0, 0} : Pos{(int)d.P.size() - 1, (int)d.P.back().t.size()}, sel);
    }
}
static void page_move(int dir, bool sel)
{
    Doc &d = A.doc;
    view_follow(d, A.view);
    int step = WR_H - A.view.top - 24;
    A.view.sy += dir * step;
    view_clamp(A.view);
    int y = std::max(A.view.top + 4, std::min(WR_H - 4, A.view.cur_y + dir * step));
    View tmp = A.view;
    std::vector<uint8_t> scratch;
    Extras ex;
    view_build(d, tmp, scratch, ex);   // the lines on screen after the scroll
    Pos p;
    if (view_hit(d, tmp, A.view.cur_x, y, &p)) go(p, sel);
    A.view = tmp;
}

// ---------------------------------------------------------------- autocorrect, as Writer's "While Typing"
static bool sentence_start(const std::string &t, int i)
{
    for (int k = i - 1; k >= 0; k--) {
        uint8_t c = t[k];
        if (c == ' ' || c == '\t' || c == '"' || c == 0x93 || c == '(' || c == 0x91) continue;
        return c == '.' || c == '!' || c == '?' || c == '\n';
    }
    return true;
}
static void replace_back(int from, int len, const std::string &with)
{
    Doc &d = A.doc;
    Pos a{d.cur.p, from}, b{d.cur.p, from + len};
    uint16_t attr = d.P[d.cur.p].attr_at(from);
    Pos keep = d.cur;
    d.end_typing();
    d.erase(a, b);
    d.insert_text(a, with, attr);
    keep.o += (int)with.size() - len;
    d.cur = d.anchor = keep;
}
// a word just ended at the cursor (a space or punctuation follows)
static void autocorrect_word()
{
    Doc &d = A.doc;
    const std::string &t = d.P[d.cur.p].t;
    int e = d.cur.o, s = e;
    while (s > 0 && (is_word_char(t[s - 1]) || t[s - 1] == '-' || t[s - 1] == '/' || t[s - 1] == '(' || t[s - 1] == ')')) s--;
    if (s == e) return;
    std::string w = t.substr(s, e - s);
    // replacements
    static const struct { const char *from, *to; } REP[] = {
        {"(c)", "\xA9"}, {"(C)", "\xA9"}, {"(r)", "\xAE"}, {"(R)", "\xAE"}, {"(tm)", "\x99"}, {"(TM)", "\x99"},
        {"1/2", "\xBD"}, {"1/4", "\xBC"}, {"3/4", "\xBE"}, {"teh", "the"}, {"adn", "and"}, {"taht", "that"}, {"recieve", "receive"},
        {"seperate", "separate"}, {"definately", "definitely"}, {"occured", "occurred"}, {"untill", "until"}, {"wich", "which"},
    };
    for (auto &r : REP)
        if (w == r.from) { replace_back(s, e - s, r.to); return; }
    // dashes: word--word -> em dash
    size_t dd = w.find("--");
    if (dd != std::string::npos && dd > 0 && dd + 2 < w.size()) { replace_back(s + (int)dd, 2, "\x97"); return; }
    // strip the brackets for the rest
    while (s < e && !is_word_char(t[s])) s++;
    if (s >= e) return;
    w = t.substr(s, e - s);
    // "i" -> "I"
    if (w == "i") { replace_back(s, 1, "I"); return; }
    // TWo INitial CApitals
    if (w.size() >= 3 && isupper((uint8_t)w[0]) && isupper((uint8_t)w[1]) && islower((uint8_t)w[2])) {
        bool rest = true;
        for (size_t k = 2; k < w.size(); k++) if (!islower((uint8_t)w[k])) rest = false;
        if (rest) { std::string c(1, (char)cp_lower((uint8_t)w[1])); replace_back(s + 1, 1, c); return; }
    }
    // the first letter of a sentence
    uint8_t c0 = t[s];
    if (cp_upper(c0) != c0 && sentence_start(t, s) && !d.P[d.cur.p].tbl && isalpha(c0)) {
        bool all_lower = true;
        for (char ch : w) if (cp_upper((uint8_t)ch) == (uint8_t)ch && isalpha((uint8_t)ch)) all_lower = false;
        if (all_lower && w.find('.') == std::string::npos) replace_back(s, 1, std::string(1, (char)cp_upper(c0)));
    }
}
static void type_char(char ch)
{
    Doc &d = A.doc;
    uint8_t c = (uint8_t)ch;
    if (A.autocorrect && !d.has_sel()) {
        const std::string &t = d.P[d.cur.p].t;
        int o = d.cur.o;
        uint8_t prev = o > 0 ? (uint8_t)t[o - 1] : ' ';
        // a word ends
        if ((c == ' ' || c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?' || c == ')') && o > 0 && (is_word_char(prev) || prev == ')' || prev == '-')) {
            autocorrect_word();
            o = d.cur.o;
        }
        const std::string &t2 = d.P[d.cur.p].t;
        // " - " -> " – "
        if (c == ' ' && o >= 2 && t2[o - 1] == '-' && t2[o - 2] == ' ' && o >= 3 && t2[o - 3] != ' ') { replace_back(o - 1, 1, "\x96"); }
        // quotes
        if (c == '"' || c == '\'') {
            bool open = o == 0 || prev == ' ' || prev == '(' || prev == '[' || prev == '\t' || prev == '\n' || prev == 0x93 || prev == 0x91 || prev == 0x96 || prev == 0x97;
            c = c == '"' ? (open ? 0x93 : 0x94) : (open ? 0x91 : 0x92);
        }
        // ... -> …
        if (c == '.' && o >= 2 && t2[o - 1] == '.' && t2[o - 2] == '.') {
            replace_back(o - 2, 2, "\x85");
            mark_view();
            doc_changed();
            return;
        }
    }
    d.type(std::string(1, (char)c));
    s_typing_word = is_word_char(c);
    A.want_x = -1;
    doc_changed();
}

// ---------------------------------------------------------------- commands
static Pos doc_end() { return Pos{(int)A.doc.P.size() - 1, (int)A.doc.P.back().t.size()}; }
void cmd_undo() { if (A.doc.can_undo()) { A.doc.undo(); doc_changed(); } else notify("Nothing to undo"); }
void cmd_redo() { if (A.doc.can_redo()) { A.doc.redo(); doc_changed(); } else notify("Nothing to redo"); }
void cmd_copy()
{
    if (!A.doc.has_sel()) { notify("Select some text first"); return; }
    A.clip = A.doc.copy(A.doc.sel_a(), A.doc.sel_b());
    int w, c, cn;
    A.doc.count(A.doc.sel_a(), A.doc.sel_b(), &w, &c, &cn);
    notify("Copied " + std::to_string(c) + " characters", 0, 1200);
}
void cmd_cut()
{
    if (!A.doc.has_sel()) { notify("Select some text first"); return; }
    A.clip = A.doc.copy(A.doc.sel_a(), A.doc.sel_b());
    A.doc.erase_sel();
    doc_changed();
}
void cmd_paste()
{
    if (A.clip.paras.empty()) { notify("The clipboard is empty"); return; }
    A.doc.paste(A.clip, false);
    doc_changed();
}
void cmd_paste_plain()
{
    if (A.clip.paras.empty()) { notify("The clipboard is empty"); return; }
    A.doc.paste(A.clip, true);
    doc_changed();
}
void cmd_select_all() { A.doc.anchor = Pos{0, 0}; A.doc.cur = doc_end(); A.view_dirty = true; A.ui_dirty = true; }
static CharFmt cur_fmt() { return A.doc.char_at(A.doc.has_sel() ? A.doc.sel_a() : A.doc.cur); }
static CharFmt sel_fmt()
{
    // with a selection: what its first character has
    Doc &d = A.doc;
    if (!d.has_sel()) return d.char_at(d.cur);
    Pos a = d.sel_a();
    const Para &q = d.P[a.p];
    return d.char_fmt(q, q.attr_at(a.o));
}
static void set_char(const std::function<void(CharAttr &)> &f) { A.doc.set_char_sel(f); doc_changed(); }
void cmd_bold() { bool v = !sel_fmt().bold; set_char([v](CharAttr &c) { c.mask |= CA_BOLD; c.bold = v; }); }
void cmd_italic() { bool v = !sel_fmt().italic; set_char([v](CharAttr &c) { c.mask |= CA_ITALIC; c.italic = v; }); }
void cmd_underline() { int v = sel_fmt().under ? 0 : 1; set_char([v](CharAttr &c) { c.mask |= CA_UNDER; c.under = (uint8_t)v; }); }
void cmd_double_underline() { int v = sel_fmt().under == 2 ? 0 : 2; set_char([v](CharAttr &c) { c.mask |= CA_UNDER; c.under = (uint8_t)v; }); }
void cmd_strike() { bool v = !sel_fmt().strike; set_char([v](CharAttr &c) { c.mask |= CA_STRIKE; c.strike = v; }); }
void cmd_super() { int v = sel_fmt().pos == POS_SUPER ? POS_NORMAL : POS_SUPER; set_char([v](CharAttr &c) { c.mask |= CA_POS; c.pos = (uint8_t)v; }); }
void cmd_sub() { int v = sel_fmt().pos == POS_SUB ? POS_NORMAL : POS_SUB; set_char([v](CharAttr &c) { c.mask |= CA_POS; c.pos = (uint8_t)v; }); }
void cmd_caps_toggle() { int v = sel_fmt().caps ? 0 : 1; set_char([v](CharAttr &c) { c.mask |= CA_CAPS; c.caps = (uint8_t)v; }); }
static const int SIZES[] = {12, 14, 16, 18, 20, 21, 22, 24, 26, 28, 32, 36, 40, 44, 48, 52, 56, 64, 72, 80, 88, 96, 112, 128, 144, 192};
void cmd_grow()
{
    int s = sel_fmt().size;
    for (int v : SIZES) if (v > s) { set_char([v](CharAttr &c) { c.mask |= CA_SIZE; c.size = (uint16_t)v; }); return; }
}
void cmd_shrink()
{
    int s = sel_fmt().size;
    for (int i = (int)(sizeof SIZES / sizeof SIZES[0]) - 1; i >= 0; i--)
        if (SIZES[i] < s) { int v = SIZES[i]; set_char([v](CharAttr &c) { c.mask |= CA_SIZE; c.size = (uint16_t)v; }); return; }
}
void cmd_font(int fam) { set_char([fam](CharAttr &c) { c.mask |= CA_FAM; c.fam = (uint8_t)fam; }); }
void cmd_size(int hp) { hp = std::max(2, std::min(400, hp)); set_char([hp](CharAttr &c) { c.mask |= CA_SIZE; c.size = (uint16_t)hp; }); }
void cmd_color(uint32_t col, bool hilite, bool none)
{
    if (hilite) set_char([=](CharAttr &c) { if (none) c.mask &= ~CA_HILITE; else { c.mask |= CA_HILITE; c.hilite = col; } });
    else set_char([=](CharAttr &c) { if (none) c.mask &= ~CA_COLOR; else { c.mask |= CA_COLOR; c.color = col; } });
}
void cmd_align(int a) { A.doc.set_para([a](ParaAttr &p) { p.mask |= PA_ALIGN; p.align = (uint8_t)a; }); doc_changed(); }
void cmd_list(int kind)
{
    Doc &d = A.doc;
    ParaFmt pf = d.para_fmt(d.P[d.cur.p]);
    int k = pf.list == kind ? LS_NONE : kind;
    d.set_para([k](ParaAttr &p) { p.mask |= PA_LIST; p.list = (uint8_t)k; if (!k) p.level = 0; });
    doc_changed();
}
void cmd_indent(int dir)
{
    Doc &d = A.doc;
    ParaFmt pf = d.para_fmt(d.P[d.cur.p]);
    if (pf.list) d.set_para([dir](ParaAttr &p) { p.level = (uint8_t)std::max(0, std::min(8, p.level + dir)); });
    else {
        int base = pf.ind_l;
        d.set_para([dir, base](ParaAttr &p) { p.mask |= PA_INDL; p.ind_l = (int16_t)std::max(0, ((base + 1) / 709 + dir) * 709); });
    }
    doc_changed();
}
void cmd_style(int s) { A.doc.set_style(s); doc_changed(); notify(STYLES[s].name, 0, 1000); }
void cmd_line_spacing(int pct) { A.doc.set_para([pct](ParaAttr &p) { p.mask |= PA_LINE; p.line = (uint16_t)pct; }); doc_changed(); }
void cmd_para_spacing(int dir)
{
    Doc &d = A.doc;
    ParaFmt pf = d.para_fmt(d.P[d.cur.p]);
    int b = std::max(0, pf.before + dir * 57), a = std::max(0, pf.after + dir * 57);
    d.set_para([a, b](ParaAttr &p) { p.mask |= PA_BEFORE | PA_AFTER; p.before = (int16_t)b; p.after = (int16_t)a; });
    doc_changed();
}
void cmd_clear_direct() { A.doc.clear_direct(); doc_changed(); notify("Direct formatting cleared", 0, 1200); }
void cmd_page_break() { A.doc.page_break(); doc_changed(); }
void cmd_case(int how) { A.doc.change_case(how); doc_changed(); }
void cmd_marks() { A.view.marks = !A.view.marks; mark_view(); save_settings(); }
void cmd_ruler() { A.view.ruler = !A.view.ruler; mark_view(); save_settings(); }
void cmd_bounds() { A.view.bounds = !A.view.bounds; mark_view(); save_settings(); }
void cmd_view_web(bool web)
{
    if (A.view.web == web) return;
    if (A.view.web) A.web_zoom = A.view.zoom;
    A.view.web = web;
    A.view.sx = 0;
    if (web) { A.view.fit = 0; A.view.zoom = A.web_zoom; }
    else A.view.fit = 1;
    A.web_default = web;
    mark_view();
    save_settings();
    notify(web ? "Web view: the text wraps at the screen" : "Normal view: the pages as they print", 0, 1500);
}
void cmd_zoom(int z, int fit)
{
    A.view.fit = (uint8_t)(A.view.web ? 0 : fit);
    if (!fit) A.view.zoom = std::max(20, std::min(400, z));
    if (A.view.web) { A.web_zoom = A.view.zoom; save_settings(); }
    mark_view();
}
void cmd_zoom_step(int dir)
{
    static const int Z[] = {25, 33, 40, 50, 60, 67, 75, 85, 100, 115, 125, 150, 175, 200, 250, 300, 400};
    int z = A.view.zoom;
    if (dir > 0) { for (int v : Z) if (v > z) { cmd_zoom(v, 0); break; } }
    else for (int i = (int)(sizeof Z / sizeof Z[0]) - 1; i >= 0; i--) if (Z[i] < z) { cmd_zoom(Z[i], 0); break; }
    notify("Zoom " + std::to_string(A.view.zoom) + "%", 0, 800);
}
void cmd_table_insert(int rows, int cols)
{
    if (A.doc.P[A.doc.cur.p].tbl) { notify("Not inside a table", 1); return; }
    A.doc.insert_table(rows, cols);
    doc_changed();
}
void cmd_insert_text(const std::string &s) { A.doc.type(s); A.doc.end_typing(); doc_changed(); }
void cmd_field(int which) { A.doc.type(std::string(1, (char)which)); A.doc.end_typing(); doc_changed(); }
void cmd_goto_page(int page)
{
    Doc &d = A.doc;
    view_layout(d, A.view);
    for (int p = 0; p < (int)d.P.size(); p++)
        for (auto &l : d.P[p].L)
            if (l.pg >= page - 1) { go(Pos{p, l.start}, false); return; }
}

// ---- find & replace
static bool match(const std::string &t, int i, const std::string &f)
{
    if (i + f.size() > t.size()) return false;
    for (size_t k = 0; k < f.size(); k++) {
        uint8_t a = t[i + k], b = f[k];
        if (!A.mcase) { a = cp_lower(a); b = cp_lower(b); }
        if (a != b) return false;
    }
    if (A.words) {
        if (i > 0 && is_word_char(t[i - 1])) return false;
        if (i + f.size() < t.size() && is_word_char(t[i + f.size()])) return false;
    }
    return true;
}
void update_marks()
{
    A.marks.clear();
    const std::string &f = A.find;
    if (f.empty()) { A.view_dirty = true; return; }
    for (int p = 0; p < (int)A.doc.P.size() && A.marks.size() < 2000; p++) {
        const std::string &t = A.doc.P[p].t;
        for (int i = 0; i + (int)f.size() <= (int)t.size(); i++)
            if (match(t, i, f)) { A.marks.push_back({p, i, i + (int)f.size()}); i += (int)f.size() - 1; }
    }
    A.view_dirty = true;
    A.ui_dirty = true;
}
void cmd_find_next(bool fwd)
{
    if (A.find.empty()) { notify("Type what to find"); return; }
    update_marks();
    if (A.marks.empty()) { notify("Search key not found", 1); return; }
    Doc &d = A.doc;
    Pos from = fwd ? d.sel_b() : d.sel_a();
    const Mark *hit = nullptr;
    if (fwd) {
        for (auto &m : A.marks) if (Pos{m.p, m.a} >= from && !(d.has_sel() && Pos{m.p, m.a} == d.sel_a())) { if (Pos{m.p, m.a} < from) continue; hit = &m; break; }
        if (!hit) { hit = &A.marks.front(); notify("Reached the end of the document, continued from the beginning", 0, 1800); }
    } else {
        for (int k = (int)A.marks.size() - 1; k >= 0; k--) if (Pos{A.marks[k].p, A.marks[k].b} <= from && !(Pos{A.marks[k].p, A.marks[k].a} == d.sel_a())) { hit = &A.marks[k]; break; }
        if (!hit) { hit = &A.marks.back(); notify("Reached the beginning of the document, continued from the end", 0, 1800); }
    }
    d.anchor = Pos{hit->p, hit->a};
    d.cur = Pos{hit->p, hit->b};
    d.end_typing();
    mark_view();
}
void cmd_replace_one()
{
    Doc &d = A.doc;
    if (d.has_sel() && d.sel_a().p == d.sel_b().p && match(d.P[d.sel_a().p].t, d.sel_a().o, A.find) && d.sel_b().o - d.sel_a().o == (int)A.find.size()) {
        d.type(A.repl);
        d.end_typing();
        doc_changed();
    }
    cmd_find_next(true);
}
void cmd_replace_all()
{
    if (A.find.empty()) return;
    int n = A.doc.replace_all(A.find, A.repl, A.mcase, A.words);
    doc_changed();
    update_marks();
    notify(n ? "Replaced " + std::to_string(n) + (n == 1 ? " time" : " times") : std::string("Search key not found"), n ? 0 : 1);
}

// ---- spelling
void cmd_spelling()
{
    Doc &d = A.doc;
    if (!spell::ready()) { notify("No dictionary", 1); return; }
    Pos from = d.sel_b();
    for (int pass = 0; pass < 2; pass++) {
        for (int p = pass ? 0 : from.p; p < (int)d.P.size(); p++) {
            const std::string &t = d.P[p].t;
            int i = (pass == 0 && p == from.p) ? from.o : 0;
            while (i > 0 && i < (int)t.size() && is_word_char(t[i - 1])) i++;
            while (i < (int)t.size()) {
                if (!is_word_char(t[i]) || t[i] == '\'') { i++; continue; }
                int e = i;
                while (e < (int)t.size() && is_word_char(t[e])) e++;
                int we = e;
                while (we > i && (t[we - 1] == '\'' || t[we - 1] == (char)0x92)) we--;
                if (we > i && !spell::ok(t.data() + i, we - i)) {
                    d.anchor = Pos{p, i};
                    d.cur = Pos{p, we};
                    mark_view();
                    dlg_spelling_at(d.anchor, d.cur, t.substr(i, we - i));
                    return;
                }
                i = e;
            }
        }
        if (from.p == 0 && from.o == 0) break;
    }
    notify("The spelling check is complete", 0);
}

// ---------------------------------------------------------------- files
static void set_doc_view()
{
    A.view.web = A.web_default;
    A.view.fit = A.view.web ? 0 : 1;
    A.view.zoom = A.view.web ? A.web_zoom : A.view.zoom;
    A.view.sy = A.view.sx = 0;
    A.marks.clear();
    A.keep_fmt_asked = false;
    A.last_version = A.doc.version;
    mark_view();
}
static void progress_cb(int pct)
{
    static int last = -1;
    if (pct / 10 == last / 10) return;
    last = pct;
    // a bar on the status line while it works
    gfx::rect(0, STATUS_Y, gfx::W, STATUS_H, C(col::STATUS));
    gfx::rect(2, STATUS_Y + 3, (gfx::W - 4) * std::min(100, pct) / 100, STATUS_H - 6, C(col::ACCENT));
    gfx::push();
}
void cmd_new()
{
    want_save_then([]() {
        A.doc.clear();
        A.path.clear();
        A.untitled_n++;
        A.name = "Untitled " + std::to_string(A.untitled_n);
        A.fmt = files::F_ODT;
        set_doc_view();
        A.ui_dirty = true;
    });
}
void cmd_open_path(const std::string &path0)
{
    const std::string path = path0;   // it may be one of the recent list's, which changes
    std::string err;
    notify("Opening " + base_name(path) + "...", 0, 60000);
    gfx::push();
    ui_draw();
    gfx::push();
    files::progress = progress_cb;
    bool ok = files::load(A.doc, path, &err);
    files::progress = nullptr;
    if (!ok) { notify("Could not open " + base_name(path) + ": " + err, 2, 4000); return; }
    A.path = path;
    title_from(path);
    set_doc_view();
    add_recent(path);
    view_layout(A.doc, A.view);
    notify("Opened " + A.name + " (" + std::to_string(A.doc.F.pages) + (A.doc.F.pages == 1 ? " page)" : " pages)"), 0, 2000);
}
static bool is_doc(const std::string &n)
{
    files::Fmt f = files::fmt_of(n);
    return f == files::F_ODT || f == files::F_DOCX || f == files::F_TXT;
}
static void browse(const std::string &dir, bool pick_folder, std::function<void(const std::string &)> done);
void cmd_open()
{
    if (!plat::card()) { notify("No SD card", 2); return; }
    want_save_then([]() { browse(doc_dir(), false, [](const std::string &p) { cmd_open_path(p); }); });
}
static void browse(const std::string &dir, bool pick_folder, std::function<void(const std::string &)> done)
{
    Dialog g;
    g.list = true;
    g.title = pick_folder ? "Choose a Folder" : "Open";
    std::string shown = dir.size() > strlen(plat::root()) ? dir.substr(strlen(plat::root())) : "/";
    g.hint = shown;
    std::vector<std::pair<std::string, bool>> ents;
    DIR *dp = opendir(dir.c_str());
    if (dp) {
        struct dirent *e;
        while ((e = readdir(dp)) && ents.size() < 300) {
            std::string n = e->d_name;
            if (n.empty() || n[0] == '.') continue;
            std::string full = dir + "/" + n;
            struct stat st;
            bool isdir = stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
            if (!isdir && (pick_folder || !is_doc(n))) continue;
            ents.push_back({n, isdir});
        }
        closedir(dp);
    }
    std::sort(ents.begin(), ents.end(), [](const std::pair<std::string, bool> &a, const std::pair<std::string, bool> &b) {
        if (a.second != b.second) return a.second;
        return strcasecmp(a.first.c_str(), b.first.c_str()) < 0;
    });
    struct Ent { std::string path; int kind; };   // 0 file, 1 folder, 2 "use this folder"
    std::vector<Ent> paths;
    if (dir != plat::root()) { g.items.push_back({"..", "up", 1, 0}); paths.push_back({dir_name(dir), 1}); }
    if (pick_folder) { g.items.push_back({"Use this folder", shown, 3, 0, true}); paths.push_back({dir, 2}); }
    for (auto &e : ents) {
        ListItem it;
        it.label = e.first;
        it.icon = e.second ? 1 : 2;
        if (!e.second) {
            struct stat st;
            if (stat((dir + "/" + e.first).c_str(), &st) == 0) {
                char b[24];
                if (st.st_size < 1024) snprintf(b, sizeof b, "%d B", (int)st.st_size);
                else snprintf(b, sizeof b, "%d KB", (int)((st.st_size + 1023) / 1024));
                it.detail = b;
            }
        } else it.detail = "folder";
        g.items.push_back(it);
        paths.push_back({dir + "/" + e.first, e.second ? 1 : 0});
    }
    if (g.items.empty()) g.items.push_back({"(no documents here)", "", 0, -1});
    g.chosen = [paths, pick_folder, done](int i) {
        if (i < 0 || i >= (int)paths.size()) return;
        Ent e = paths[i];
        dlg_pop();
        if (e.kind == 2) done(e.path);
        else if (e.kind == 1) browse(e.path, pick_folder, done);
        else done(e.path);
    };
    g.keys = [dir, pick_folder, done](const kbd::Event &e) {
        if (e.key == K_BS && dir != plat::root()) { dlg_pop(); browse(dir_name(dir), pick_folder, done); return true; }
        return false;
    };
    dlg_push(g);
}
static void write_to(const std::string &path, files::Fmt f, std::function<void()> then)
{
    std::string err;
    mkdirs(dir_name(path));
    notify("Saving " + base_name(path) + "...", 0, 60000);
    ui_draw();
    gfx::push();
    files::progress = progress_cb;
    bool ok = files::save(A.doc, path, f, &err);
    files::progress = nullptr;
    A.view_dirty = true;   // PDF lays out the pages: the screen's layout again
    if (!ok) { notify("Could not save: " + err, 2, 4000); return; }
    if (f == files::F_PDF || f == files::F_HTML) { notify("Exported " + base_name(path), 0, 2500); if (then) then(); return; }
    A.path = path;
    title_from(path);
    A.doc.dirty = false;
    A.saved_at = plat::ms();
    add_recent(path);
    remove((writer_dir() + "/recovery.odt").c_str());
    notify("Saved " + A.name, 0, 1500);
    if (then) then();
}
static void save_as_then(std::function<void()> then)
{
    if (!plat::card()) { notify("No SD card", 2); return; }
    struct S { std::string name; int type; std::string dir; };
    auto st = std::make_shared<S>();
    st->name = strip_ext(A.name);
    st->type = A.fmt == files::F_DOCX ? 1 : A.fmt == files::F_TXT ? 2 : 0;
    st->dir = A.path.empty() ? doc_dir() : dir_name(A.path);
    Dialog g;
    g.title = "Save As";
    Field f;
    f.type = Field::TEXT; f.label = "File name"; f.str = &st->name; g.f.push_back(f);
    f = Field(); f.type = Field::CHOICE; f.label = "File type"; f.val = &st->type;
    f.choices = {"ODF Text Document (.odt)", "Word 2007-365 (.docx)", "Text (.txt)"}; g.f.push_back(f);
    f = Field(); f.type = Field::BUTTON; f.label = "Folder: " + (st->dir.size() > strlen(plat::root()) ? st->dir.substr(strlen(plat::root())) : std::string("/"));
    f.press = [st]() {
        browse(st->dir, true, [st](const std::string &d) {
            st->dir = d;
            Dialog *t = dlg_top();
            if (t) t->f[2].label = "Folder: " + (d.size() > strlen(plat::root()) ? d.substr(strlen(plat::root())) : std::string("/"));
        });
    };
    g.f.push_back(f);
    f = Field(); f.type = Field::SEP; g.f.push_back(f);
    f = Field(); f.type = Field::BUTTON; f.label = "Save";
    f.press = [st, then]() {
        std::string n = st->name;
        while (!n.empty() && n.back() == ' ') n.pop_back();
        if (n.empty()) { notify("Type a file name", 1); return; }
        for (char &c : n) if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '_';
        files::Fmt fm = st->type == 1 ? files::F_DOCX : st->type == 2 ? files::F_TXT : files::F_ODT;
        std::string p = st->dir + "/" + n;
        if (files::fmt_of(p) != fm) p += files::ext_of(fm);
        dlg_pop();
        auto doit = [p, fm, then]() { write_to(p, fm, then); };
        if (exists(p) && p != A.path)
            dlg_ask("Save As", "\"" + base_name(p) + "\" already exists. Replace it?", {"Replace", "Cancel"}, [doit](int b) { if (b == 0) doit(); });
        else doit();
    };
    g.f.push_back(f);
    f = Field(); f.type = Field::BUTTON; f.label = "Cancel"; f.press = []() { dlg_pop(); }; g.f.push_back(f);
    g.sel = 0;
    dlg_push(g);
}
void cmd_save_as() { save_as_then(nullptr); }
static bool save_then(std::function<void()> then)
{
    if (A.path.empty()) { save_as_then(then); return false; }
    if ((A.fmt == files::F_DOCX || A.fmt == files::F_TXT) && !A.keep_fmt_asked) {
        std::string what = A.fmt == files::F_DOCX ? "Word 2007-365" : "Text";
        dlg_ask("Keep Current Format", "This document may contain formatting that cannot be saved in the " + what + " format. Use it anyway?",
                {"Use " + what + "!", "Use ODF Format!", "Cancel"}, [then](int b) {
                    if (b == 0) { A.keep_fmt_asked = true; write_to(A.path, A.fmt, then); }
                    else if (b == 1) save_as_then(then);
                });
        return false;
    }
    write_to(A.path, A.fmt, then);
    return true;
}
bool cmd_save() { return save_then(nullptr); }
static void export_as(files::Fmt f)
{
    if (!plat::card()) { notify("No SD card", 2); return; }
    auto name = std::make_shared<std::string>(strip_ext(A.name) + files::ext_of(f));
    Dialog g;
    g.title = f == files::F_PDF ? "Export as PDF" : "Export as HTML";
    Field x;
    x.type = Field::TEXT; x.label = "File name"; x.str = name.get(); g.f.push_back(x);
    x = Field(); x.type = Field::LABEL;
    x.label = f == files::F_PDF ? "Pages as they print (" + std::to_string(A.doc.F.pages) + ")" : "A web page with the text and its formatting";
    g.f.push_back(x);
    x = Field(); x.type = Field::SEP; g.f.push_back(x);
    x = Field(); x.type = Field::BUTTON; x.label = "Export";
    x.press = [name, f]() {
        std::string n = *name;
        if (n.empty()) return;
        std::string p = (A.path.empty() ? doc_dir() : dir_name(A.path)) + "/" + n;
        if (files::fmt_of(p) != f) p += files::ext_of(f);
        dlg_pop();
        write_to(p, f, nullptr);
    };
    g.f.push_back(x);
    x = Field(); x.type = Field::BUTTON; x.label = "Cancel"; x.press = []() { dlg_pop(); }; g.f.push_back(x);
    dlg_push(g);
    (void)name;
}
void cmd_export_pdf() { export_as(files::F_PDF); }
void cmd_export_html() { export_as(files::F_HTML); }
bool want_save_then(std::function<void()> then)
{
    if (!A.doc.dirty) { then(); return true; }
    dlg_ask("Save Document?", "Save changes to \"" + A.name + "\" before closing?", {"Save", "Don't Save", "Cancel"}, [then](int b) {
        if (b == 0) save_then(then);
        else if (b == 1) { remove((writer_dir() + "/recovery.odt").c_str()); A.doc.dirty = false; then(); }
    });
    return false;
}
void cmd_close() { cmd_new(); }
void cmd_exit()
{
    want_save_then([]() {
        remove((writer_dir() + "/recovery.odt").c_str());
        save_settings();
        plat::go_home();
    });
}

// ---- recovery: a copy of unsaved work every few minutes, offered back at the next start
static void save_recovery()
{
    if (!plat::card() || !A.doc.dirty) return;
    mkdirs(writer_dir());
    std::string err;
    if (odt_save(A.doc, writer_dir() + "/recovery.tmp", &err)) {
        remove((writer_dir() + "/recovery.odt").c_str());
        rename((writer_dir() + "/recovery.tmp").c_str(), (writer_dir() + "/recovery.odt").c_str());
        FILE *f = fopen((writer_dir() + "/recovery.txt").c_str(), "w");
        if (f) { fprintf(f, "%s\n%s\n%d\n", A.path.c_str(), A.name.c_str(), (int)A.fmt); fclose(f); }
    }
    A.recovery_at = plat::ms();
}
namespace app {
void before_home() { save_recovery(); save_settings(); }
}
static bool offer_recovery()
{
    std::string rp = writer_dir() + "/recovery.odt";
    if (!exists(rp)) return false;
    std::string path, name = "Untitled";
    int fm = 0;
    FILE *f = fopen((writer_dir() + "/recovery.txt").c_str(), "r");
    if (f) {
        char b[300];
        if (fgets(b, sizeof b, f)) { b[strcspn(b, "\r\n")] = 0; path = b; }
        if (fgets(b, sizeof b, f)) { b[strcspn(b, "\r\n")] = 0; name = b; }
        if (fgets(b, sizeof b, f)) fm = atoi(b);
        fclose(f);
    }
    dlg_ask("Document Recovery", "\"" + name + "\" was not saved when Writer last closed. Recover it?", {"Recover", "Discard"}, [rp, path, name, fm](int b) {
        if (b == 0) {
            std::string err;
            if (files::load(A.doc, rp, &err)) {
                A.path = path;
                A.name = name;
                A.fmt = (files::Fmt)fm;
                A.doc.dirty = true;
                set_doc_view();
                notify("Recovered: save it to keep it", 1, 3000);
            } else notify("Could not recover it: " + err, 2);
        }
        remove(rp.c_str());
    });
    return true;
}

// ---------------------------------------------------------------- the document's keys
static bool doc_key(const kbd::Event &e)
{
    Doc &d = A.doc;
    bool sh = e.shift;
    // ---- the arrows and the rest of moving (Fn + ; . , / - = [ ])
    if (e.fn && !e.alt) {
        switch (e.key) {
            case K_SEMI: if (e.ctrl) { Pos p = d.cur; if (p.o > 0) p.o = 0; else if (p.p > 0) p = Pos{p.p - 1, 0}; go(p, sh); } else line_move(-1, sh); return true;
            case K_DOT: if (e.ctrl) { Pos p = d.cur; if (p.p + 1 < (int)d.P.size()) p = Pos{p.p + 1, 0}; else p.o = (int)d.P[p.p].t.size(); go(p, sh); } else line_move(1, sh); return true;
            case K_COMMA:
                if (!sh && d.has_sel()) { go(d.sel_a(), false); return true; }
                go(e.ctrl ? word_left(d.cur) : left_of(d.cur), sh); A.want_x = -1; return true;
            case K_SLASH:
                if (!sh && d.has_sel()) { go(d.sel_b(), false); return true; }
                go(e.ctrl ? word_right(d.cur) : right_of(d.cur), sh); A.want_x = -1; return true;
            case K_MINUS: if (e.ctrl) go(Pos{0, 0}, sh); else line_home_end(false, sh); return true;
            case K_EQUAL: if (e.ctrl) go(doc_end(), sh); else line_home_end(true, sh); return true;
            case K_LBRACKET: page_move(-1, sh); return true;
            case K_RBRACKET: page_move(1, sh); return true;
            case K_BS:
                if (e.ctrl) { Pos w = word_right(d.cur); d.erase(d.cur, w); }
                else d.del();
                s_typing_word = false;
                doc_changed();
                return true;
            case K_GRAVE: type_char('`'); return true;
        }
        return false;
    }
    // ---- Ctrl: Writer's shortcuts
    if (e.ctrl && !e.alt) {
        switch (e.key) {
            case K_N: cmd_new(); return true;
            case K_O: cmd_open(); return true;
            case K_S: if (sh) cmd_save_as(); else cmd_save(); return true;
            case K_P: if (sh) cmd_super(); else cmd_export_pdf(); return true;
            case K_W: cmd_close(); return true;
            case K_Q: cmd_exit(); return true;
            case K_Z: if (sh) cmd_redo(); else cmd_undo(); return true;
            case K_Y: cmd_redo(); return true;
            case K_X: cmd_cut(); return true;
            case K_C: cmd_copy(); return true;
            case K_V: if (sh) cmd_paste_plain(); else cmd_paste(); return true;
            case K_A: cmd_select_all(); return true;
            case K_F: deck_show(D_FIND, true); A.find_field = 0; return true;
            case K_H: deck_show(D_FIND, true); A.find_field = 1; return true;
            case K_G: dlg_goto(); return true;
            case K_B: if (sh) cmd_sub(); else cmd_bold(); return true;
            case K_I: cmd_italic(); return true;
            case K_U: cmd_underline(); return true;
            case K_D: cmd_double_underline(); return true;
            case K_E: cmd_align(AL_CENTER); return true;
            case K_L: cmd_align(AL_LEFT); return true;
            case K_R: cmd_align(AL_RIGHT); return true;
            case K_J: cmd_align(AL_JUSTIFY); return true;
            case K_M: cmd_clear_direct(); return true;
            case K_0: cmd_style(S_BODY); return true;
            case K_1: cmd_style(S_H1); return true;
            case K_2: cmd_style(S_H2); return true;
            case K_3: cmd_style(S_H3); return true;
            case K_4: cmd_style(S_H4); return true;
            case K_5: cmd_style(S_DEFAULT); return true;
            case K_RBRACKET: cmd_grow(); return true;
            case K_LBRACKET: cmd_shrink(); return true;
            case K_EQUAL: cmd_zoom_step(1); return true;
            case K_MINUS: cmd_zoom_step(-1); return true;
            case K_ENTER: cmd_page_break(); return true;
            case K_BS: { Pos w = word_left(d.cur); d.erase(w, d.cur); s_typing_word = false; doc_changed(); return true; }
            case K_SPACE: d.type("\xA0"); doc_changed(); return true;   // a non-breaking space
        }
        return true;   // nothing else types with Ctrl
    }
    // ---- Alt: the three-key ones, and Writer's F keys
    if (e.alt) {
        switch (e.key) {
            case K_S: cmd_save_as(); return true;
            case K_V: cmd_paste_plain(); return true;
            case K_P: cmd_super(); return true;
            case K_B: cmd_sub(); return true;
            case K_M: cmd_marks(); return true;
            case K_7: case K_K: cmd_spelling(); return true;
            case K_8: cmd_list(LS_BULLET); return true;
            case K_9: cmd_list(LS_NUMBER); return true;
            case K_T: dlg_table(); return true;
            case K_C: dlg_special(); return true;
            case K_W: dlg_word_count(); return true;
            case K_Y: dlg_style_pick(); return true;
            case K_F: dlg_font_pick(); return true;
            case K_Z: dlg_size_pick(); return true;
            case K_H: cmd_color(0xFFFF00, true, sel_fmt().hilite >= 0); return true;
            case K_R: dlg_color_pick(false); return true;
            case K_L: cmd_view_web(!A.view.web); return true;
            case K_X: cmd_strike(); return true;
            case K_U: cmd_case(1); return true;
            case K_1: deck_show(D_PROPS, true); return true;
            case K_2: deck_show(D_STYLES, true); return true;
            case K_3: deck_show(D_NAV, true); return true;
            case K_4: deck_show(D_PAGE, true); return true;
            case K_5: deck_show(D_FIND, true); return true;
            case K_ENTER: {   // spelling suggestions for the word here
                const std::string &t = d.P[d.cur.p].t;
                int s = d.cur.o, en = d.cur.o;
                while (s > 0 && is_word_char(t[s - 1])) s--;
                while (en < (int)t.size() && is_word_char(t[en])) en++;
                if (en > s && !spell::ok(t.data() + s, en - s)) dlg_spelling_at(Pos{d.cur.p, s}, Pos{d.cur.p, en}, t.substr(s, en - s));
                else notify("Not a misspelled word");
                return true;
            }
            case K_EQUAL: cmd_zoom_step(1); return true;
            case K_MINUS: cmd_zoom_step(-1); return true;
        }
        return true;
    }
    // ---- editing
    if (e.key == K_GRAVE) {   // Esc
        if (d.has_sel()) { go(d.cur, false); return true; }
        return true;
    }
    if (e.key == K_ENTER) {
        if (sh) d.line_break();
        else {
            if (A.autocorrect && d.cur.o > 0 && is_word_char(d.P[d.cur.p].t[d.cur.o - 1])) autocorrect_word();
            d.enter();
        }
        s_typing_word = false;
        A.want_x = -1;
        doc_changed();
        return true;
    }
    if (e.key == K_BS) { d.backspace(); s_typing_word = false; A.want_x = -1; doc_changed(); return true; }
    if (e.key == K_TAB) {
        const Para &q = d.P[d.cur.p];
        if (q.tbl) {   // the next / previous cell (a new row after the last)
            int s = d.table_start(d.cur.p), n = 0;
            while (s + n < (int)d.P.size() && d.P[s + n].tbl == q.tbl) n++;
            int np = d.cur.p + (sh ? -1 : 1);
            if (np >= s + n && !sh) { d.table_insert_row(true); doc_changed(); return true; }
            if (np < s) return true;
            d.cur = Pos{np, 0};
            d.anchor = Pos{np, (int)d.P[np].t.size()};
            std::swap(d.cur, d.anchor);
            mark_view();
            return true;
        }
        ParaFmt pf = d.para_fmt(q);
        if (pf.list && d.cur.o == 0) { cmd_indent(sh ? -1 : 1); return true; }
        if (!sh) { d.type("\t"); doc_changed(); }
        return true;
    }
    if (e.ch) { type_char(e.ch); return true; }
    return false;
}

// ---------------------------------------------------------------- touches on the page
namespace app {
void touch(int state, int x, int y)
{
    Doc &d = A.doc;
    uint32_t now = plat::ms();
    if (!A.dlg.empty()) return;
    if (A.focus == F_MENU) { A.menu = -1; A.focus = F_DOC; A.ui_dirty = true; }
    if (state == 1 && A.t_state == 0) {   // down
        A.t_state = 1;
        A.t_x0 = A.t_lx = x;
        A.t_y0 = A.t_ly = y;
        A.t_down_at = now;
        A.t_moved = false;
        A.t_select = false;
        A.t_sy0 = A.view.sy;
        A.t_sx0 = A.view.sx;
        // a tap on the scroll bar: jump there
        if (x >= VIEW_W - 2 && y > A.view.top) {
            float f = (float)(y - A.view.top) / (WR_H - A.view.top);
            A.view.sy = f * std::max(0.0f, A.view.doc_h - (WR_H - A.view.top));
            view_clamp(A.view);
            A.view_dirty = true;
            A.t_state = 3;
        }
        return;
    }
    if (state == 2 && A.t_state) {
        if (A.t_state == 3) {
            float f = (float)(y - A.view.top) / (WR_H - A.view.top);
            A.view.sy = f * std::max(0.0f, A.view.doc_h - (WR_H - A.view.top));
            view_clamp(A.view);
            A.view_dirty = true;
            return;
        }
        int dx = x - A.t_x0, dy = y - A.t_y0;
        if (!A.t_moved && !A.t_select && (abs(dx) > 6 || abs(dy) > 6)) {
            A.t_moved = true;
            // held still first: selecting; moved at once: scrolling
            if (now - A.t_down_at > 450) {
                A.t_select = true;
                Pos p;
                if (view_hit(d, A.view, A.t_x0, A.t_y0, &p)) { d.anchor = d.cur = p; }
            }
        }
        if (!A.t_moved && !A.t_select && now - A.t_down_at > 450) {
            // a long press: start selecting from here
            A.t_select = true;
            Pos p;
            if (view_hit(d, A.view, x, y, &p)) { d.anchor = d.cur = p; d.end_typing(); A.view_dirty = true; A.ui_dirty = true; }
        }
        if (A.t_select) {
            Pos p;
            int yy = y;
            if (y < A.view.top + 10) { A.view.sy -= 6; view_clamp(A.view); }
            if (y > WR_H - 10) { A.view.sy += 6; view_clamp(A.view); }
            if (view_hit(d, A.view, x, yy, &p) && p != d.cur) { d.cur = p; A.view_dirty = true; A.ui_dirty = true; }
        } else if (A.t_moved) {
            A.view.sy = A.t_sy0 - dy;
            if (!A.view.web) A.view.sx = A.t_sx0 - dx;
            view_clamp(A.view);
            A.view_dirty = true;
        }
        A.t_lx = x; A.t_ly = y;
        return;
    }
    if (state == 0 && A.t_state) {   // up
        int st = A.t_state;
        A.t_state = 0;
        if (st == 3 || A.t_moved || A.t_select) { A.ui_dirty = true; return; }
        // a tap: the cursor there; twice: the word; three times: the paragraph
        A.focus = F_DOC;
        A.t_taps = (now - A.t_last_tap < 400 && abs(x - A.t_lx) < 12) ? A.t_taps + 1 : 1;
        A.t_last_tap = now;
        Pos p;
        if (!view_hit(d, A.view, A.t_x0, A.t_y0, &p)) return;
        const std::string &t = d.P[p.p].t;
        if (A.t_taps == 2) {
            int s = p.o, en = p.o;
            while (s > 0 && is_word_char(t[s - 1])) s--;
            while (en < (int)t.size() && is_word_char(t[en])) en++;
            d.anchor = Pos{p.p, s};
            d.cur = Pos{p.p, en};
        } else if (A.t_taps >= 3) {
            d.anchor = Pos{p.p, 0};
            d.cur = Pos{p.p, (int)t.size()};
        } else {
            d.cur = d.anchor = p;
        }
        d.typing_set = false;
        d.end_typing();
        s_typing_word = false;
        A.want_x = -1;
        A.view_dirty = true;
        A.ui_dirty = true;
    }
}

// ---------------------------------------------------------------- start, keys, time
void init()
{
    mkdirs(writer_dir());
    load_settings();
    A.view.web = A.web_default;
    A.view.zoom = A.view.web ? A.web_zoom : 100;
    A.view.fit = A.view.web ? 0 : 1;
    A.doc.clear();
    if (!plat::card()) notify("No SD card: documents cannot be saved", 2, 5000);
    else if (!offer_recovery() && A.reopen && !A.recent.empty() && exists(A.recent[0])) cmd_open_path(A.recent[0]);
    if (A.msg.empty()) notify("microDeck Writer: Opt opens the menus", 0, 3000);
    A.last_version = A.doc.version;
    mark_view();
}
void key(const kbd::Event &e)
{
    A.ui_dirty = true;
    if (e.key == K_G0) return;
    if (ui_key(e)) { A.view_dirty = true; return; }
    if (e.key == K_OPT) { open_menu(0); return; }
    if (A.focus == F_DOC) doc_key(e);
}
void tick()
{
    uint32_t now = plat::ms();
    if (A.msg_until && (int32_t)(now - A.msg_until) > 0) { A.msg.clear(); A.msg_until = 0; A.ui_dirty = true; }
    if (A.doc.version != A.last_version) { A.last_version = A.doc.version; A.ui_dirty = true; }
    sync_cyd();
    static uint32_t ping_at;
    if (now - ping_at > 500) { ping_at = now; plat::send(W_PING, nullptr, 0); }
    // recovery copies of unsaved work
    if (A.autosave && A.doc.dirty && now - A.recovery_at > (uint32_t)A.autosave * 60000u && now - A.edit_at > 1500) save_recovery();
}
bool screen_dirty() { return A.ui_dirty; }
void draw() { ui_draw(); A.ui_dirty = false; }
}  // namespace app
