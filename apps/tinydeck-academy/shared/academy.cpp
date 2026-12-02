// TinyDeck Academy: the screens on the Cardputer (home, subjects, a course's chapters, your courses,
// search, settings), the lesson turned into a page for the CYD with its figures and formulas, page
// turns, links, touches, and what you have read (kept on the card).
#include "academy.h"
#include "adata.h"
#include "doc.h"
#include "layout.h"
#include "view.h"
#include "gfx.h"
#include "wr.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <algorithm>
#include <string>
#include <vector>
#include <map>
#include <functional>
#include <ctype.h>
#include <new>

using namespace kbd;
using namespace gfx;

// ---------------------------------------------------------------- the look: grey until chosen, one accent
namespace col {
const uint32_t BG = 0xFFFFFF, TEXT = 0x24292E, DIM = 0x586069, FAINT = 0x8A9199, BORDER = 0xD1D5DA, LINE = 0xEEF0F2,
               ACCENT = 0x1F6FEB, SEL = 0xEDF4FF, BAR = 0xF6F8FA, DONE = 0x2DA44E, LINK = 0x1F6FEB, STAR = 0xD4A72C;
}
static inline uint16_t C(uint32_t c) { return gfx::rgb(c); }
static const uint32_t LINK_RGB = 0x1F6FEB, CODE_BG = 0xF3F4F6, CHECK_RGB = 0x2DA44E;

// ---------------------------------------------------------------- the page on the CYD
enum LinkKind { LK_PAGE, LK_BOOK, LK_SUBJECT, LK_CONTINUE };
struct Link { int p, a, b, target; uint8_t kind; };
struct WPage {
    Doc doc;
    View view;
    std::vector<Link> links;
    int focus = -1;          // the chosen link
    int page = -1;           // the lesson it shows (-1: not a lesson)
    int part = 0;            // which part of it
    std::vector<std::pair<uint32_t, int>> heads;   // the sections in this part: where in the lesson, which paragraph
};
static WPage PG;

enum Screen { SC_HOME, SC_SEARCH, SC_SUBJECT, SC_COURSE, SC_READ, SC_MINE, SC_SETTINGS, SC_ABOUT };
struct Back { Screen sc; int subject = 0, book = -1, page = -1, part = 0, sel = 0, top = 0; float sy = 0; std::string query; };

// what you have read: per course, the chapters done and where you were
struct Prog {
    int chapter = 0, part = 0;
    float sy = 0;
    uint32_t seen = 0;                 // when (a counter: the most recent is the highest)
    std::vector<uint8_t> done;         // a bit per chapter
    bool is_done(int c) const { return c >= 0 && c / 8 < (int)done.size() && (done[c / 8] >> (c % 8) & 1); }
    void set_done(int c) { if (c < 0) return; if (c / 8 >= (int)done.size()) done.resize(c / 8 + 1); done[c / 8] |= 1 << (c % 8); }
    int count() const { int n = 0; for (uint8_t b : done) for (int k = 0; k < 8; k++) n += b >> k & 1; return n; }
};

static struct {
    Screen sc = SC_HOME;
    std::vector<Back> back;
    // search
    std::string query;
    std::vector<ad::Hit> hits;
    std::string hits_for;
    uint32_t typed_at = 0;
    int sel = 0, top = 0;
    // browsing
    ad::Subject subj;
    std::vector<int> featured;         // the best books (built once)
    // the course
    ad::Book book;
    // yours
    std::map<int, Prog> prog;
    uint32_t seen_ctr = 0;
    int last_book = -1;
    // settings
    int zoom = 90, bright = 80;
    // the preview the selection wants
    int want_preview = -2;
    uint32_t sel_at = 0;
    bool ui_dirty = true, view_dirty = true;
    std::vector<uint8_t> list_bytes, sent;
    uint16_t seq = 0;
    bool cursor_sent = false;
    std::string msg;
    uint32_t msg_until = 0;
    bool have_data = false;
    std::string dir;
    // touch
    int t_state = 0, t_x0 = 0, t_y0 = 0;
    bool t_moved = false;
    float t_sy0 = 0;
    // pictures the CYD wants
    std::vector<uint32_t> pic_queue;
} ST;
static void notify(const std::string &m, uint32_t ms = 2500) { ST.msg = m; ST.msg_until = plat::ms() + ms; ST.ui_dirty = true; }
static std::string thousands(int n)
{
    std::string s = std::to_string(n), g;
    for (size_t i = 0; i < s.size(); i++) { g += s[i]; if ((s.size() - i - 1) % 3 == 0 && i + 1 < s.size()) g += ','; }
    return g;
}

// ---------------------------------------------------------------- building a page
static uint16_t attr_of(bool bold, bool italic, bool link, bool mono = false, int pos = 0, uint32_t hilite = 0, int size = 0)
{
    CharAttr a;
    if (bold) { a.mask |= CA_BOLD; a.bold = true; }
    if (italic) { a.mask |= CA_ITALIC; a.italic = true; }
    if (link) { a.mask |= CA_COLOR; a.color = LINK_RGB; }
    if (mono) { a.mask |= CA_FAM; a.fam = FAM_MONO; }
    if (pos) { a.mask |= CA_POS; a.pos = (uint8_t)pos; }
    if (hilite) { a.mask |= CA_HILITE; a.hilite = hilite; }
    if (size) { a.mask |= CA_SIZE; a.size = (uint16_t)size; }
    return attrs::intern(a);
}
static void put(Para &q, const std::string &s, uint16_t attr)
{
    if (s.empty()) return;
    q.t += s;
    if (!q.runs.empty() && q.runs.back().attr == attr && q.runs.back().len + s.size() < 60000) q.runs.back().len += (uint16_t)s.size();
    else q.runs.push_back({(uint16_t)s.size(), attr});
}
// a picture into the paragraph (its size from the pack)
static void put_pic(Para &q, uint32_t id, uint16_t attr)
{
    ad::Pic pi;
    if (!ad::pic((int)id, pi) || pi.w <= 0 || pi.h <= 0) return;
    Obj o;
    o.off = (int)q.t.size();
    o.img = id;
    o.w = (uint16_t)pi.w;
    o.h = (uint16_t)pi.h;
    o.depth = (int16_t)pi.depth;
    o.mask = pi.kind == IMG_MASK;
    q.objs.push_back(o);
    put(q, std::string(1, (char)OBJ_CHAR), attr);
}
// one line of the lesson, with its formatting, links and pictures
static void inline_text(WPage &pg, Para &q, int p, const char *s, size_t n, bool bold0 = false, bool mono0 = false)
{
    bool bold = bold0, italic = false, mono = mono0;
    int pos = 0;
    int link_from = -1, target = -1;
    std::string run;
    auto at = [&]() { return attr_of(bold, italic, link_from >= 0, mono, pos, mono && !mono0 ? CODE_BG : 0); };
    auto flush = [&]() { put(q, run, at()); run.clear(); };
    for (size_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)s[i];
        switch (c) {
            case 0x02: flush(); bold = !bold; continue;
            case 0x03: flush(); italic = !italic; continue;
            case 0x0E: flush(); mono = !mono; continue;
            case 0x0B: flush(); pos = pos == POS_SUPER ? 0 : POS_SUPER; continue;
            case 0x0C: flush(); pos = pos == POS_SUB ? 0 : POS_SUB; continue;
            case 0x1F: run += '\n'; continue;
            case 0x04:
                if (i + 4 < n) {
                    flush();
                    target = (int)ad::dec_id((const uint8_t *)s + i + 1);
                    link_from = (int)q.t.size();
                    i += 4;
                }
                continue;
            case 0x05:
                flush();
                if (link_from >= 0 && (int)q.t.size() > link_from) pg.links.push_back({p, link_from, (int)q.t.size(), target, LK_PAGE});
                link_from = -1;
                continue;
            case 0x06:
                if (i + 4 < n) {
                    flush();
                    put_pic(q, ad::dec_id((const uint8_t *)s + i + 1), at());
                    i += 4;
                }
                continue;
        }
        if (c < 0x20 && c != '\t') continue;
        run += (char)c;
    }
    if (link_from >= 0) { flush(); if ((int)q.t.size() > link_from) pg.links.push_back({p, link_from, (int)q.t.size(), target, LK_PAGE}); }
    flush();
}
static Para para(int style)
{
    Para q;
    q.style = (uint8_t)style;
    return q;
}
static void push_para(WPage &pg, Para &q)
{
    if (q.runs.empty()) q.runs.push_back({0, 0});
    q.normalize();
    pg.doc.P.push_back(q);
}
static void start_page(WPage &pg)
{
    pg.doc.clear();
    pg.doc.P.clear();
    pg.links.clear();
    pg.heads.clear();
    pg.part = 0;
    pg.focus = -1;
    pg.page = -1;
}
static void end_page(WPage &pg)
{
    if (pg.doc.P.empty()) { Para q = para(S_BODY); push_para(pg, q); }
    pg.doc.cur = pg.doc.anchor = Pos{0, 0};
    for (auto &q : pg.doc.P) q.drop_layout();
    pg.doc.changed_from = 0;
    pg.doc.version++;
    pg.view.sy = 0;
    ST.view_dirty = true;
}
// the widest picture in each column (pixels)
static std::vector<int> pic_widths(const std::vector<std::pair<bool, std::string>> &rows, size_t cols)
{
    std::vector<int> w(cols, 0);
    for (auto &r : rows) {
        size_t c = 0;
        for (size_t i = 0; i < r.second.size(); i++) {
            uint8_t ch = (uint8_t)r.second[i];
            if (ch == '\t') { if (++c >= cols) break; continue; }
            if (ch == 6 && i + 4 < r.second.size()) {
                ad::Pic pi;
                if (ad::pic((int)ad::dec_id((const uint8_t *)r.second.data() + i + 1), pi)) w[c] = std::max(w[c], pi.w);
                i += 4;
            }
        }
    }
    return w;
}
static void inline_text(WPage &pg, Para &q, int p, const char *s, size_t n, bool bold0, bool mono0);
static void add_table(WPage &pg, const std::vector<std::pair<bool, std::string>> &rows)
{
    size_t cols = 0;
    for (auto &r : rows) cols = std::max(cols, (size_t)std::count(r.second.begin(), r.second.end(), '\t') + 1);
    cols = std::min<size_t>(cols, 8);
    if (!cols || rows.empty()) return;
    // pictures too wide to stand side by side: each row's cells one under the other, as a phone would
    std::vector<int> pw = pic_widths(rows, cols);
    int need = 0;
    for (size_t c = 0; c < cols; c++) need += std::max(pw[c], 300 / (int)cols / 2) + 10;
    if (cols > 1 && *std::max_element(pw.begin(), pw.end()) > 0 && need > 296) {
        for (auto &r : rows) {
            size_t s = 0;
            for (size_t c = 0; c < cols && s != std::string::npos; c++) {
                size_t e = r.second.find('\t', s);
                std::string cell = r.second.substr(s, e == std::string::npos ? std::string::npos : e - s);
                s = e == std::string::npos ? std::string::npos : e + 1;
                if (cell.empty()) continue;
                Para q = para(c == 0 ? S_BODY : S_CAPTION);
                if (c == 0) { q.pa.mask |= PA_AFTER; q.pa.after = 20; }
                int p = (int)pg.doc.P.size();
                inline_text(pg, q, p, cell.data(), cell.size(), r.first, false);
                push_para(pg, q);
            }
        }
        return;
    }
    Table t;
    t.id = (uint16_t)(pg.doc.tables.size() + 1);
    t.cols = (uint8_t)cols;
    for (size_t c = 0; c < cols; c++) t.w.push_back(1000);
    pg.doc.tables.push_back(t);
    for (auto &r : rows) {
        size_t s = 0;
        for (size_t c = 0; c < cols; c++) {
            size_t e = s == std::string::npos ? std::string::npos : r.second.find('\t', s);
            std::string cell = s == std::string::npos ? "" : r.second.substr(s, e == std::string::npos ? std::string::npos : e - s);
            s = e == std::string::npos ? std::string::npos : e + 1;
            Para q = para(S_TABLE);
            q.tbl = t.id;
            int p = (int)pg.doc.P.size();
            inline_text(pg, q, p, cell.data(), cell.size(), r.first);
            push_para(pg, q);
        }
    }
}
static void gap(WPage &pg, int size = 10)
{
    Para g = para(S_DEFAULT);
    g.runs.push_back({0, attr_of(false, false, false, false, 0, 0, size)});
    push_para(pg, g);
}

// ---- a long lesson is read in parts of about 8 KB: only the part on screen is laid out
struct PageIdx {
    int id = -1;
    uint32_t len = 0;
    std::vector<uint32_t> starts;        // each part's first byte
    struct T { uint32_t off; int level; std::string text; int part; };
    std::vector<T> toc;                  // the lesson's sections
    std::string title;
};
static PageIdx AX;
static std::string plain_line(const char *l, size_t n)
{
    std::string o;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)l[i];
        if (c == 4 || c == 6) { i += 4; continue; }
        if (c < 0x20) continue;
        o += (char)c;
    }
    return o;
}
static void index_page(int id)
{
    AX = PageIdx();
    AX.id = id;
    AX.len = ad::page_len(id);
    AX.starts.push_back(0);
    uint32_t pos = 0, line_start = 0, part_start = 0;
    int line_no = 0, units = 0, line_tabs = 0, pics = 0;
    std::string line;
    auto line_done = [&]() {
        if (line_no == 0) AX.title = line;
        else if (!line.empty()) {
            bool head = (uint8_t)line[0] == 0x10;
            uint32_t sz = line_start - part_start;
            // a part ends at a section if it is big enough, anywhere if it is too big: paragraphs, table
            // cells and pictures all cost memory once laid out
            if (((sz >= 3500 || units >= 70) && head) || sz >= 6000 || units >= 110) {
                AX.starts.push_back(line_start);
                part_start = line_start;
                units = 0;
            }
            units += 1 + line_tabs + pics / 4;
            if (head && line.size() > 2) AX.toc.push_back({line_start, line[1] - '0', plain_line(line.data() + 2, line.size() - 2), (int)AX.starts.size() - 1});
        }
        line_no++;
        line.clear();
        line_tabs = pics = 0;
    };
    ad::page_stream(id, [&](const char *p, size_t n) {
        for (size_t i = 0; i < n; i++, pos++) {
            if (p[i] == '\n') { line_done(); line_start = pos + 1; }
            else {
                if (p[i] == '\t') line_tabs++;
                if (p[i] == 6) pics++;
                if (line.size() < 200) line += p[i];
            }
        }
        return true;
    });
    line_done();
    if (AX.len == 0) AX.len = pos;
}
static int chapter_count() { return (int)ST.book.chapters.size(); }
// the lines of a lesson -> the page
static void build_text(WPage &pg, const std::string &raw, uint32_t base, int part, int parts)
{
    size_t want = 8;
    for (char ch : raw) if (ch == '\n' || ch == '\t') want++;
    pg.doc.P.reserve(want);
    std::vector<std::pair<bool, std::string>> rows;
    bool in_table = false;
    auto end_table = [&]() { if (in_table) { add_table(pg, rows); gap(pg); } rows.clear(); in_table = false; };
    char b[160];
    // where it is: the course, the lesson
    {
        Para q = para(S_SUBTITLE);
        int ci = ad::page_chapter(AX.id);
        if (ci >= 0 && ST.book.id == ad::page_book(AX.id) && chapter_count()) {
            if (part > 0) snprintf(b, sizeof b, "%s \x95 lesson %d of %d \x95 part %d of %d", ST.book.title.c_str(), ci + 1, chapter_count(), part + 1, parts);
            else snprintf(b, sizeof b, "%s \x95 lesson %d of %d", ST.book.title.c_str(), ci + 1, chapter_count());
        } else snprintf(b, sizeof b, "%s", ad::book_title(ad::page_book(AX.id)).c_str());
        put(q, b, 0);
        q.pa.mask |= PA_AFTER;
        q.pa.after = 40;
        push_para(pg, q);
    }
    size_t pos = 0;
    int line_no = part == 0 ? 0 : 1;
    while (pos < raw.size()) {
        size_t e = raw.find('\n', pos);
        if (e == std::string::npos) e = raw.size();
        const char *l = raw.data() + pos;
        size_t n = e - pos;
        uint32_t off = base + (uint32_t)pos;
        pos = e + 1;
        uint8_t c = n ? (uint8_t)l[0] : 0;
        if (line_no == 0) {   // the title
            line_no++;
            Para q = para(S_TITLE);
            put(q, std::string(l, n), 0);
            push_para(pg, q);
            continue;
        }
        if (!n) continue;
        if (c == 0x17) { end_table(); in_table = true; continue; }
        if (c == 0x14 || c == 0x16) { if (!in_table) { end_table(); in_table = true; } rows.push_back({c == 0x16, std::string(l + 1, n - 1)}); continue; }
        end_table();
        if (c == 0x10) {
            int level = n > 1 ? l[1] - '0' : 2;
            int st = level <= 2 ? S_H1 : level == 3 ? S_H2 : level == 4 ? S_H3 : S_H4;
            Para q = para(st);
            int p = (int)pg.doc.P.size();
            inline_text(pg, q, p, l + 2, n - 2);
            pg.heads.push_back({off, p});
            push_para(pg, q);
            continue;
        }
        if (c == 0x11 || c == 0x12) {
            Para q = para(S_BODY);
            q.pa.mask |= PA_LIST | PA_AFTER;
            q.pa.list = c == 0x11 ? LS_BULLET : LS_NUMBER;
            q.pa.level = (uint8_t)std::max(0, std::min(4, (n > 1 ? l[1] - '1' : 0)));
            q.pa.after = 50;
            int p = (int)pg.doc.P.size();
            inline_text(pg, q, p, l + 2, n - 2);
            push_para(pg, q);
            continue;
        }
        if (c == 0x18) {
            Para q = para(S_QUOTE);
            int p = (int)pg.doc.P.size();
            inline_text(pg, q, p, l + 1, n - 1);
            push_para(pg, q);
            continue;
        }
        if (c == 0x1C) {   // code: a grey block, line by line
            Para q = para(S_PRE);
            std::string t(l + 1, n - 1);
            if (t.empty()) t = " ";
            put(q, t, attr_of(false, false, false, false, 0, CODE_BG));
            bool last = pos >= raw.size() || (uint8_t)raw[pos] != 0x1C;
            if (last) { q.pa.mask |= PA_AFTER; q.pa.after = 140; }
            push_para(pg, q);
            continue;
        }
        if (c == 0x1A && n >= 5) {   // a figure and its caption
            Para q = para(S_BODY);
            q.pa.mask |= PA_ALIGN | PA_AFTER;
            q.pa.align = AL_CENTER;
            q.pa.after = 0;
            put_pic(q, ad::dec_id((const uint8_t *)l + 1), 0);
            push_para(pg, q);
            Para cap = para(S_CAPTION);
            int p = (int)pg.doc.P.size();
            if (n > 5) inline_text(pg, cap, p, l + 5, n - 5);
            push_para(pg, cap);
            continue;
        }
        if (c == 0x1B && n >= 5) {   // a formula on its own line
            Para q = para(S_BODY);
            q.pa.mask |= PA_ALIGN;
            q.pa.align = AL_CENTER;
            put_pic(q, ad::dec_id((const uint8_t *)l + 1), 0);
            push_para(pg, q);
            continue;
        }
        Para q = para(S_BODY);
        int p = (int)pg.doc.P.size();
        inline_text(pg, q, p, l, n);
        push_para(pg, q);
    }
    end_table();
    Para f = para(S_FOOTER);
    if (part + 1 < parts) { snprintf(b, sizeof b, "Turn the page for part %d of %d", part + 2, parts); put(f, b, attr_of(true, false, false)); }
    else {
        int ci = ad::page_chapter(AX.id);
        if (ci >= 0 && ci + 1 < chapter_count()) {
            put(f, "Next lesson: ", attr_of(true, false, false));
            int p = (int)pg.doc.P.size();
            int a = (int)f.t.size();
            put(f, ST.book.chapters[ci + 1].title, attr_of(false, false, true));
            pg.links.push_back({p, a, (int)f.t.size(), ST.book.chapters[ci + 1].page, LK_PAGE});
            push_para(pg, f);
            f = para(S_FOOTER);
        } else if (ci >= 0) {
            put(f, "The end of the course. Well done!", attr_of(true, false, false));
            push_para(pg, f);
            f = para(S_FOOTER);
        }
        put(f, "From Wikibooks, by its contributors, under CC BY-SA 4.0.", 0);
    }
    push_para(pg, f);
}
static void message_page(WPage &pg, const char *title, const char *body)
{
    start_page(pg);
    Para q = para(S_TITLE);
    put(q, title, 0);
    push_para(pg, q);
    Para d = para(S_BODY);
    put(d, body, 0);
    push_para(pg, d);
    end_page(pg);
}
// part k of the lesson AX describes
static void build_part(WPage &pg, int k)
{
    start_page(pg);
    pg.page = AX.id;
    k = std::max(0, std::min(k, (int)AX.starts.size() - 1));
    pg.part = k;
    uint32_t from = AX.starts[k], to = k + 1 < (int)AX.starts.size() ? AX.starts[k + 1] : AX.len;
    try {
        std::string raw;
        if (!ad::page_range(AX.id, from, to, raw) || raw.empty()) message_page(pg, "Not found", "This lesson is missing from the card.");
        else { build_text(pg, raw, from, k, (int)AX.starts.size()); end_page(pg); }
    } catch (const std::bad_alloc &) {
        message_page(pg, "Too big to show", "This part of the lesson needs more memory than the Cardputer has free. Turn the page for the next part.");
    }
    pg.page = AX.id;
    pg.part = k;
    printf("[academy] page %d part %d/%d: %u bytes, %d paragraphs, %u KB free\n", AX.id, k + 1, (int)AX.starts.size(), (unsigned)(to - from),
           (int)pg.doc.P.size(), (unsigned)(plat::free_ram() / 1024));
}

// ---- pages made here: home, a subject, a course
static void link_para(WPage &pg, const std::string &text, int target, uint8_t kind, const std::string &after = "", bool bold = false)
{
    Para q = para(S_BODY);
    q.pa.mask |= PA_LIST | PA_AFTER;
    q.pa.list = LS_BULLET;
    q.pa.after = 30;
    int p = (int)pg.doc.P.size();
    put(q, text, attr_of(bold, false, true));
    pg.links.push_back({p, 0, (int)q.t.size(), target, kind});
    if (!after.empty()) put(q, after, attr_of(false, false, false, false, 0, 0, 19));
    push_para(pg, q);
}
static const char *status_word(int st) { return st >= 0 && st <= 5 ? ad::STATUS_NAME[st] : "Not rated"; }
static std::string meter(int st)   // the book's completeness as five marks
{
    if (st < 0 || st > 5) return "";
    int n = std::min(5, st + 1);
    std::string s;
    for (int i = 0; i < 5; i++) s += i < n ? "\x95" : "\xB7";
    return s;
}
static Prog *prog_of(int book) { auto it = ST.prog.find(book); return it == ST.prog.end() ? nullptr : &it->second; }
static void build_home_page(WPage &pg)
{
    start_page(pg);
    Para t = para(S_TITLE);
    put(t, "Academy", 0);
    push_para(pg, t);
    Para d = para(S_SUBTITLE);
    if (!ST.have_data) {
        put(d, "No courses on the SD card", 0);
        push_para(pg, d);
        Para q = para(S_BODY);
        put(q, "Copy the folder academy (made by tools/mkacademy.py on the PC) to the top of the card, then start Academy again.", 0);
        push_para(pg, q);
        end_page(pg);
        return;
    }
    put(d, thousands(ad::n_books()) + " free courses from Wikibooks \x95 all on this card, no internet needed", 0);
    push_para(pg, d);
    if (ST.last_book >= 0 && prog_of(ST.last_book)) {
        Para h = para(S_H1);
        put(h, "Continue learning", 0);
        push_para(pg, h);
        ad::Book b;
        if (ad::book(ST.last_book, b, true)) {
            Prog &pr = ST.prog[ST.last_book];
            Para q = para(S_BODY);
            int p = (int)pg.doc.P.size();
            put(q, b.title, attr_of(true, false, true));
            pg.links.push_back({p, 0, (int)q.t.size(), ST.last_book, LK_CONTINUE});
            push_para(pg, q);
            Para r = para(S_SUBTITLE);
            char buf[160];
            int ch = std::min(pr.chapter, (int)b.chapters.size() - 1);
            snprintf(buf, sizeof buf, "Lesson %d of %d: %s \x95 %d%% done", ch + 1, (int)b.chapters.size(), ch >= 0 ? b.chapters[ch].title.c_str() : "",
                     b.chapters.empty() ? 0 : pr.count() * 100 / (int)b.chapters.size());
            put(r, buf, 0);
            push_para(pg, r);
        }
    }
    Para h = para(S_H1);
    put(h, "Subjects", 0);
    push_para(pg, h);
    ad::Subject top;
    if (ad::subject(0, top)) {
        for (int k : top.children) {
            ad::Subject s;
            if (!ad::subject(k, s)) continue;
            link_para(pg, s.name, k, LK_SUBJECT, "  " + std::to_string(s.total) + " courses");
        }
    }
    Para tip = para(S_FOOTER);
    put(tip, "Type on the keyboard to search every course and lesson.", 0);
    push_para(pg, tip);
    end_page(pg);
}
static void build_subject_page(WPage &pg, const ad::Subject &s)
{
    start_page(pg);
    Para t = para(S_TITLE);
    put(t, s.id == 0 ? "All subjects" : s.name, 0);
    push_para(pg, t);
    Para d = para(S_SUBTITLE);
    put(d, std::to_string(s.total) + " courses" + (s.children.empty() ? "" : " in " + std::to_string(s.children.size()) + " subjects"), 0);
    push_para(pg, d);
    if (!s.children.empty()) {
        Para h = para(S_H2);
        put(h, "Subjects", 0);
        push_para(pg, h);
        for (size_t i = 0; i < s.children.size() && i < 40; i++) link_para(pg, ad::subject_name(s.children[i]), s.children[i], LK_SUBJECT);
    }
    if (!s.books.empty()) {
        Para h = para(S_H2);
        put(h, "Courses", 0);
        push_para(pg, h);
        for (size_t i = 0; i < s.books.size() && i < 40; i++) {
            int st = ad::book_status(s.books[i]);
            link_para(pg, ad::book_title(s.books[i]), s.books[i], LK_BOOK, "  " + std::string(status_word(st == ad::ST_UNKNOWN ? -1 : st)));
        }
    }
    end_page(pg);
}
static void build_course_page(WPage &pg, const ad::Book &b)
{
    start_page(pg);
    Para t = para(S_TITLE);
    put(t, b.title, 0);
    push_para(pg, t);
    Para d = para(S_SUBTITLE);
    std::string sub = std::string(status_word(b.status == ad::ST_UNKNOWN ? -1 : b.status)) + " \x95 " + std::to_string(b.chapters.size()) + " lessons";
    if (!b.subjects.empty()) sub += " \x95 " + ad::subject_name(b.subjects[0]);
    if (b.junior) sub += " \x95 for young readers";
    put(d, sub, 0);
    push_para(pg, d);
    if (Prog *pr = prog_of(b.id)) {
        Para q = para(S_BODY);
        char buf[96];
        snprintf(buf, sizeof buf, "You have read %d of %d lessons.", pr->count(), (int)b.chapters.size());
        put(q, buf, attr_of(true, false, false));
        push_para(pg, q);
    }
    if (!b.desc.empty()) {
        Para q = para(S_BODY);
        put(q, b.desc, 0);
        push_para(pg, q);
    }
    Para h = para(S_H2);
    put(h, "Lessons", 0);
    push_para(pg, h);
    Prog *pr = prog_of(b.id);
    for (size_t i = 0; i < b.chapters.size() && i < 120; i++) {
        Para q = para(S_BODY);
        q.pa.mask |= PA_LIST | PA_AFTER;
        q.pa.list = LS_NUMBER;
        q.pa.level = (uint8_t)std::min(3, b.chapters[i].level);
        q.pa.after = 20;
        int p = (int)pg.doc.P.size();
        put(q, b.chapters[i].title, attr_of(false, false, true));
        pg.links.push_back({p, 0, (int)q.t.size(), b.chapters[i].page, LK_PAGE});
        if (pr && pr->is_done((int)i)) {
            CharAttr a; a.mask = CA_COLOR | CA_BOLD; a.color = CHECK_RGB; a.bold = true;
            put(q, "  \x97 read", attrs::intern(a));
        }
        push_para(pg, q);
    }
    if (b.chapters.size() > 120) {
        Para q = para(S_FOOTER);
        put(q, "... and " + std::to_string(b.chapters.size() - 120) + " more on the Cardputer's list.", 0);
        push_para(pg, q);
    }
    end_page(pg);
}

// ---------------------------------------------------------------- the CYD
static void send_list()
{
    ST.seq++;
    uint16_t bg = rgb565(C_PAGE);
    uint8_t b[4] = {(uint8_t)ST.seq, (uint8_t)(ST.seq >> 8), (uint8_t)bg, (uint8_t)(bg >> 8)};
    plat::send(W_BEGIN, b, 4);
    for (size_t o = 0; o < ST.list_bytes.size(); o += 1024) plat::send(W_ITEMS, ST.list_bytes.data() + o, (int)std::min<size_t>(1024, ST.list_bytes.size() - o));
    uint32_t n = (uint32_t)ST.list_bytes.size();
    uint8_t e[6] = {(uint8_t)ST.seq, (uint8_t)(ST.seq >> 8), (uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24)};
    plat::send(W_END, e, 6);
    ST.sent = ST.list_bytes;
}
static void sync_cyd()
{
    if (!ST.view_dirty) return;
    View &v = PG.view;
    v.web = true;
    v.ruler = false;
    v.bounds = false;
    v.marks = false;
    v.fit = 0;
    v.zoom = ST.zoom;
    view_layout(PG.doc, v);
    view_clamp(v);
    std::vector<Mark> m;
    Extras ex;
    if (PG.focus >= 0 && PG.focus < (int)PG.links.size()) {
        const Link &l = PG.links[PG.focus];
        m.push_back({l.p, l.a, l.b});
        ex.finds = &m;
    }
    try {
        view_build(PG.doc, v, ST.list_bytes, ex);
    } catch (const std::bad_alloc &) {
        message_page(PG, "Too big to show", "Not enough memory for this page.");
        ST.view_dirty = false;
        return;
    }
    if (ST.list_bytes != ST.sent) send_list();
    if (!ST.cursor_sent) {
        uint8_t c[10] = {0};
        plat::send(W_CURSOR, c, 10);
        ST.cursor_sent = true;
    }
    ST.view_dirty = false;
}
// the pictures the CYD asked for, a piece at a time
static void send_pictures()
{
    int budget = 24 * 1024;   // about 0.15 s of the link each turn: the keys stay quick
    while (!ST.pic_queue.empty() && budget > 0) {
        uint32_t id = ST.pic_queue.front();
        ST.pic_queue.erase(ST.pic_queue.begin());
        static uint8_t buf[12 + 1024];
        bool ok = ad::pic_read((int)id, [&](uint32_t off, const uint8_t *p, size_t n, uint32_t total) {
            memcpy(buf, &id, 4);
            memcpy(buf + 4, &total, 4);
            memcpy(buf + 8, &off, 4);
            memcpy(buf + 12, p, n);
            plat::send(W_IMG_DATA, buf, (int)(12 + n));
            budget -= (int)n;
            return true;
        });
        if (!ok) {
            uint8_t none[12] = {0};
            memcpy(none, &id, 4);
            plat::send(W_IMG_DATA, none, 12);
        }
    }
}

namespace academy {
void cyd_hello()
{
    ST.sent.clear();
    ST.cursor_sent = false;
    uint8_t b = (uint8_t)(ST.bright * 255 / 100);
    plat::send(W_BRIGHT, &b, 1);
    ST.view_dirty = true;
}
void cyd_need() { ST.sent.clear(); ST.view_dirty = true; }
void cyd_pictures(const uint32_t *ids, int n)
{
    for (int i = 0; i < n; i++)
        if (std::find(ST.pic_queue.begin(), ST.pic_queue.end(), ids[i]) == ST.pic_queue.end() && ST.pic_queue.size() < 32) ST.pic_queue.push_back(ids[i]);
}
}

// ---------------------------------------------------------------- what you have read, on the card
static std::string state_path() { return std::string(plat::root()) + "/academy_progress.txt"; }
static void save_state()
{
    FILE *f = fopen(state_path().c_str(), "w");
    if (!f) return;
    fprintf(f, "zoom=%d\nbright=%d\nlast=%d\n", ST.zoom, ST.bright, ST.last_book);
    for (auto &kv : ST.prog) {
        const Prog &p = kv.second;
        fprintf(f, "b=%d %d %d %d %u ", kv.first, p.chapter, p.part, (int)p.sy, (unsigned)p.seen);
        for (uint8_t x : p.done) fprintf(f, "%02x", x);
        fputc('\n', f);
    }
    fclose(f);
}
static void load_state()
{
    FILE *f = fopen(state_path().c_str(), "r");
    if (!f) return;
    char l[1200];
    while (fgets(l, sizeof l, f)) {
        if (!strncmp(l, "zoom=", 5)) ST.zoom = std::max(60, std::min(200, atoi(l + 5)));
        else if (!strncmp(l, "bright=", 7)) ST.bright = std::max(10, std::min(100, atoi(l + 7)));
        else if (!strncmp(l, "last=", 5)) ST.last_book = atoi(l + 5);
        else if (!strncmp(l, "b=", 2)) {
            int id, ch, part, sy;
            unsigned seen;
            int used = 0;
            if (sscanf(l + 2, "%d %d %d %d %u %n", &id, &ch, &part, &sy, &seen, &used) < 5) continue;
            Prog p;
            p.chapter = ch; p.part = part; p.sy = (float)sy; p.seen = seen;
            for (const char *h = l + 2 + used; isxdigit((unsigned char)h[0]) && isxdigit((unsigned char)h[1]); h += 2) {
                char x[3] = {h[0], h[1], 0};
                p.done.push_back((uint8_t)strtol(x, nullptr, 16));
            }
            ST.prog[id] = p;
            ST.seen_ctr = std::max<uint32_t>(ST.seen_ctr, seen);
        }
    }
    fclose(f);
    if (ST.last_book >= ad::n_books()) ST.last_book = -1;
}

// ---------------------------------------------------------------- moving between screens
static Back here()
{
    Back b;
    b.sc = ST.sc;
    b.subject = ST.subj.id;
    b.book = ST.book.id;
    b.page = PG.page;
    b.part = PG.part;
    b.sy = PG.view.sy;
    b.sel = ST.sel;
    b.top = ST.top;
    b.query = ST.query;
    return b;
}
static void push_back_here() { ST.back.push_back(here()); if (ST.back.size() > 40) ST.back.erase(ST.back.begin()); }
static void open_page(int id, bool push = true, int part = 0, float sy = 0);
static void open_course(int book, bool push = true, int sel = -1);
static void open_subject(int id, bool push = true);
static void go_screen(Screen sc, bool push = true)
{
    if (push) push_back_here();
    ST.sc = sc;
    ST.sel = ST.top = 0;
    ST.ui_dirty = true;
    ST.want_preview = -2;
}
static void show_home()
{
    ST.sc = SC_HOME;
    ST.query.clear();
    ST.sel = ST.top = 0;
    ST.back.clear();
    build_home_page(PG);
    ST.ui_dirty = true;
}
static void go_back()
{
    if (ST.back.empty()) { if (ST.sc != SC_HOME) show_home(); return; }
    Back b = ST.back.back();
    ST.back.pop_back();
    ST.query = b.query;
    switch (b.sc) {
        case SC_READ: open_page(b.page, false, b.part, b.sy); break;
        case SC_COURSE: open_course(b.book, false, b.sel); ST.top = b.top; break;
        case SC_SUBJECT: open_subject(b.subject, false); ST.sel = b.sel; ST.top = b.top; ST.want_preview = -1; ST.sel_at = 0; break;
        case SC_SEARCH: ST.sc = SC_SEARCH; ST.hits_for.clear(); ST.typed_at = 0; ST.sel = b.sel; ST.top = b.top; break;
        case SC_HOME: show_home(); break;
        default: ST.sc = b.sc; ST.sel = b.sel; ST.top = b.top; ST.want_preview = -1; break;
    }
    ST.ui_dirty = true;
}
// a course's chapters into ST.book (when it isn't there already)
static bool load_book(int id)
{
    if (ST.book.id == id) return true;
    try {
        return ad::book(id, ST.book, true);
    } catch (const std::bad_alloc &) {
        ST.book = ad::Book();
        return false;
    }
}
static void remember_place()
{
    if (ST.sc != SC_READ || PG.page < 0) return;
    int bk = ad::page_book(PG.page);
    if (bk < 0) return;
    Prog &p = ST.prog[bk];
    int ci = ad::page_chapter(PG.page);
    if (ci >= 0) p.chapter = ci;
    p.part = PG.part;
    p.sy = PG.view.sy;
}
static void open_page(int id, bool push, int part, float sy)
{
    if (id < 0 || id >= ad::n_pages()) return;
    remember_place();
    if (push && !(ST.sc == SC_READ && PG.page == id)) push_back_here();
    ST.sc = SC_READ;
    int bk = ad::page_book(id);
    if (bk >= 0) load_book(bk);
    if (!(PG.page == id && AX.id == id)) { index_page(id); build_part(PG, part); }
    else if (PG.part != part) build_part(PG, part);
    view_layout(PG.doc, PG.view);
    PG.view.sy = sy;
    view_clamp(PG.view);
    if (bk >= 0) {
        Prog &p = ST.prog[bk];
        int ci = ad::page_chapter(id);
        if (ci >= 0) p.chapter = ci;
        p.part = PG.part;
        p.seen = ++ST.seen_ctr;
        ST.last_book = bk;
    }
    save_state();
    ST.view_dirty = true;
    ST.ui_dirty = true;
}
static void open_course(int book, bool push, int sel)
{
    if (book < 0 || book >= ad::n_books()) return;
    remember_place();
    if (push) push_back_here();
    if (!load_book(book)) { notify("Can't read this course"); return; }
    ST.sc = SC_COURSE;
    Prog *pr = prog_of(book);
    ST.sel = sel >= 0 ? sel : (pr ? std::min(pr->chapter, chapter_count() - 1) : 0);
    ST.top = std::max(0, ST.sel - 3);
    build_course_page(PG, ST.book);
    ST.ui_dirty = true;
}
static void open_subject(int id, bool push)
{
    if (push) push_back_here();
    ST.sc = SC_SUBJECT;
    ad::subject(id, ST.subj);
    ST.sel = ST.top = 0;
    ST.want_preview = -1;
    ST.sel_at = plat::ms();
    build_subject_page(PG, ST.subj);
    ST.ui_dirty = true;
}
// where you left a course
static void continue_course(int book)
{
    Prog *pr = prog_of(book);
    if (!load_book(book) || ST.book.chapters.empty()) { open_course(book); return; }
    int ch = pr ? std::max(0, std::min(pr->chapter, chapter_count() - 1)) : 0;
    open_page(ST.book.chapters[ch].page, true, pr ? pr->part : 0, pr ? pr->sy : 0);
}
// the lesson after (or before) this one; the one left counts as read when you go on
static bool chapter_step(int dir)
{
    int ci = ad::page_chapter(PG.page), bk = ad::page_book(PG.page);
    if (ci < 0 || bk < 0 || !load_book(bk)) return false;
    int k = ci + dir;
    if (k < 0 || k >= chapter_count()) { if (dir > 0) { ST.prog[bk].set_done(ci); save_state(); notify("That was the last lesson. Well done!"); } return false; }
    if (dir > 0) ST.prog[bk].set_done(ci);
    open_page(ST.book.chapters[k].page, false, 0, dir > 0 ? 0 : 1e9f);
    if (dir < 0) { // to the end of the lesson before
        if (AX.starts.size() > 1) build_part(PG, (int)AX.starts.size() - 1);
        view_layout(PG.doc, PG.view);
        PG.view.sy = 1e9f;
        view_clamp(PG.view);
    }
    char b[80];
    snprintf(b, sizeof b, "Lesson %d of %d", k + 1, chapter_count());
    notify(b, 1200);
    return true;
}
// the books worth starting with: featured and complete ones (read once, when first wanted)
static const std::vector<int> &featured()
{
    if (ST.featured.empty() && ST.have_data) {
        std::vector<std::pair<int, int>> v;
        for (int i = 0; i < ad::n_books(); i++) {
            int st = ad::book_status(i);
            if (st == 5 || st == 4) v.push_back({-st, i});
        }
        std::stable_sort(v.begin(), v.end());
        for (auto &x : v) ST.featured.push_back(x.second);
    }
    return ST.featured;
}
static std::vector<int> mine()
{
    std::vector<std::pair<uint32_t, int>> v;
    for (auto &kv : ST.prog) v.push_back({kv.second.seen, kv.first});
    std::sort(v.rbegin(), v.rend());
    std::vector<int> out;
    for (auto &x : v) out.push_back(x.second);
    return out;
}

// ---------------------------------------------------------------- the Cardputer's screens
static void header_bar(const char *title, const char *right, int font = gfx::B)
{
    rect(0, 0, W, 17, C(col::BG));
    text(5, 12, title, C(col::TEXT), font, W - 10 - (right ? text_w(right, gfx::T) + 6 : 0));
    if (right) text_right(W - 4, 12, right, C(col::FAINT), gfx::T);
    hline(0, 17, W, C(col::BORDER));
}
static void status(const char *hint)
{
    rect(0, 123, W, 12, C(col::BAR));
    hline(0, 123, W, C(col::LINE));
    if (!ST.msg.empty()) { rect(0, 124, 3, 11, C(col::ACCENT)); text(6, 132, ST.msg.c_str(), C(col::TEXT), gfx::T, W - 10); return; }
    text(4, 132, hint, C(col::FAINT), gfx::T, W - 8);
}
static void icon_search(int x, int y, uint16_t c)
{
    for (int a = 0; a < 16; a++) {
        float t = a * 6.2832f / 16;
        pset(x + 4 + (int)lroundf(cosf(t) * 3.5f), y + 4 + (int)lroundf(sinf(t) * 3.5f), c);
    }
    line(x + 7, y + 7, x + 10, y + 10, c);
    line(x + 8, y + 7, x + 10, y + 9, c);
}
static void icon_folder(int x, int y, uint16_t c) { rect(x, y + 2, 10, 6, c); rect(x, y + 1, 4, 2, c); }
static void icon_book(int x, int y, uint16_t c) { frame(x, y, 9, 10, c); vline(x + 2, y, 10, c); hline(x + 4, y + 3, 3, c); }
static void icon_play(int x, int y, uint16_t c) { tri(x + 2, y, x + 2, y + 9, x + 9, y + 4, c); }
static void icon_check(int x, int y, uint16_t c) { line(x, y + 4, x + 3, y + 7, c); line(x + 3, y + 7, x + 8, y + 1, c); line(x, y + 5, x + 3, y + 8, c); line(x + 3, y + 8, x + 8, y + 2, c); }
static void icon_gear(int x, int y, uint16_t c) { for (int k = 0; k < 3; k++) { hline(x, y + 2 + k * 3, 10, c); rect(x + 2 + k * 3, y + 1 + k * 3, 2, 3, c); } }
// the book's completeness: five little bars, grey; filled ones darker
static void draw_meter(int xr, int y, int st, bool sel)
{
    if (st < 0 || st > 5) return;
    int n = std::min(5, st + 1);
    for (int i = 0; i < 5; i++) rect(xr - 24 + i * 5, y, 3, 6, C(i < n ? (sel ? col::ACCENT : col::DIM) : col::BORDER));
}
static void search_box(int y, bool focus)
{
    frame(4, y, W - 8, 15, C(focus ? col::BORDER : col::LINE));
    icon_search(8, y + 2, C(col::FAINT));
    if (ST.query.empty()) text(22, y + 11, "Search courses and lessons", C(col::FAINT), gfx::S);
    else {
        const char *s = ST.query.c_str();
        while (text_w(s, gfx::S) > W - 34) s++;
        int x = text(22, y + 11, s, C(col::TEXT), gfx::S);
        if (focus && (plat::ms() / 500) % 2 == 0) vline(x + 1, y + 3, 9, C(col::TEXT));
    }
}
static void list_rows(int y0, int y1, int row_h, int n, const std::function<void(int i, int y, bool sel)> &row)
{
    int vis = (y1 - y0) / row_h;
    if (ST.sel >= n) ST.sel = std::max(0, n - 1);
    if (ST.sel < ST.top) ST.top = ST.sel;
    if (ST.sel >= ST.top + vis) ST.top = ST.sel - vis + 1;
    clip(0, y0, W, y1 - y0);
    for (int i = ST.top; i < n && i < ST.top + vis + 1; i++) {
        int y = y0 + (i - ST.top) * row_h;
        bool sel = i == ST.sel;
        if (sel) rect(0, y, W, row_h, C(col::SEL));
        row(i, y, sel);
    }
    clip(0, 0, W, H);
    if (n > vis) {
        int th = std::max(6, (y1 - y0) * vis / n), ty = y0 + (y1 - y0 - th) * ST.top / std::max(1, n - vis);
        rect(W - 2, ty, 2, th, C(col::BORDER));
    }
}

// home: what to do
enum HomeItem { H_CONTINUE, H_SUBJECTS, H_MINE, H_FEATURED, H_SETTINGS, H_ABOUT };
static std::vector<int> home_items()
{
    std::vector<int> v;
    if (ST.last_book >= 0 && prog_of(ST.last_book)) v.push_back(H_CONTINUE);
    v.push_back(H_SUBJECTS);
    v.push_back(H_MINE);
    v.push_back(H_FEATURED);
    v.push_back(H_SETTINGS);
    v.push_back(H_ABOUT);
    return v;
}
static void draw_home()
{
    rect(0, 0, W, 18, C(col::BG));
    text(6, 13, "Academy", C(col::TEXT), gfx::R);
    text(7, 13, "Academy", C(col::TEXT), gfx::R);
    std::string n = ST.have_data ? thousands(ad::n_books()) + " courses" : std::string("no courses on the card");
    text_right(W - 4, 12, n.c_str(), C(col::FAINT), gfx::T);
    search_box(19, true);
    std::vector<int> items = home_items();
    list_rows(37, 123, 14, (int)items.size(), [&items](int i, int y, bool sel) {
        uint16_t ic = C(sel ? col::ACCENT : col::FAINT);
        std::string label, right;
        switch (items[i]) {
            case H_CONTINUE: {
                icon_play(7, y + 2, ic);
                label = "Continue: " + ad::book_title(ST.last_book);
                Prog *p = prog_of(ST.last_book);
                if (p) right = "lesson " + std::to_string(p->chapter + 1);
                break;
            }
            case H_SUBJECTS: icon_folder(7, y + 3, ic); label = "Subjects"; break;
            case H_MINE: icon_book(7, y + 2, ic); label = "My courses"; if (!ST.prog.empty()) right = std::to_string(ST.prog.size()); break;
            case H_FEATURED: text(7, y + 11, SYM_STAR, sel ? C(col::STAR) : ic, gfx::S); label = "Best courses"; break;
            case H_SETTINGS: icon_gear(7, y + 2, ic); label = "Settings"; break;
            case H_ABOUT: text(10, y + 11, "i", ic, gfx::B); label = "About"; break;
        }
        int rw = right.empty() ? 0 : text_w(right.c_str(), gfx::T) + 8;
        text(22, y + 11, label.c_str(), C(sel ? col::ACCENT : col::TEXT), items[i] == H_CONTINUE ? gfx::B : gfx::S, W - 28 - rw);
        if (rw) text_right(W - 6, y + 10, right.c_str(), C(col::FAINT), gfx::T);
    });
    status("Type to search \x95 Enter opens \x95 ; . choose");
}
static void draw_search()
{
    rect(0, 0, W, 18, C(col::BG));
    search_box(2, true);
    hline(0, 18, W, C(col::LINE));
    if (ST.hits.empty()) {
        text(8, 40, ST.hits_for == ad::search_key(ST.query) && !ST.typed_at ? "Nothing found" : "Searching...", C(col::FAINT), gfx::S);
    } else {
        list_rows(19, 123, 21, (int)ST.hits.size(), [](int i, int y, bool sel) {
            const ad::Hit &h = ST.hits[i];
            if (h.is_book) icon_book(6, y + 3, C(sel ? col::ACCENT : col::FAINT));
            int x = h.is_book ? 20 : 6;
            text(x, y + 10, h.title.c_str(), C(sel ? col::ACCENT : col::TEXT), h.is_book ? gfx::B : gfx::S, W - x - 8);
            std::string d = h.is_book ? std::string("Course \x95 ") + status_word(ad::book_status(h.id) == ad::ST_UNKNOWN ? -1 : ad::book_status(h.id)) : "Lesson in " + h.book;
            text(x, y + 19, d.c_str(), C(col::FAINT), gfx::T, W - x - 8);
            hline(6, y + 20, W - 12, C(col::LINE));
        });
    }
    char b[48];
    snprintf(b, sizeof b, "%d found \x95 Enter opens \x95 Esc back", (int)ST.hits.size());
    status(b);
}
static int subject_count() { return (int)ST.subj.children.size() + (int)ST.subj.books.size(); }
static void draw_subject()
{
    std::string t = ST.subj.id == 0 ? std::string("Subjects") : ST.subj.name;
    char r[24];
    snprintf(r, sizeof r, "%d courses", ST.subj.total);
    header_bar(t.c_str(), r);
    int nc = (int)ST.subj.children.size();
    list_rows(19, 123, 13, subject_count(), [nc](int i, int y, bool sel) {
        if (i < nc) {
            int id = ST.subj.children[i];
            icon_folder(6, y + 2, C(sel ? col::ACCENT : col::FAINT));
            text(20, y + 10, ad::subject_name(id).c_str(), C(sel ? col::ACCENT : col::TEXT), gfx::B, W - 60);
            ad::Subject s;
            if (ad::subject(id, s)) text_right(W - 6, y + 9, std::to_string(s.total).c_str(), C(col::FAINT), gfx::T);
        } else {
            int id = ST.subj.books[i - nc];
            int st = ad::book_status(id);
            Prog *p = prog_of(id);
            uint16_t ic = C(sel ? col::ACCENT : (p ? col::DONE : col::FAINT));
            icon_book(6, y + 2, ic);
            text(20, y + 10, ad::book_title(id).c_str(), C(sel ? col::ACCENT : col::TEXT), gfx::S, W - 56);
            draw_meter(W - 6, y + 4, st == ad::ST_UNKNOWN ? -1 : st, sel);
            if (i == nc && i > 0) hline(4, y, W - 8, C(col::BORDER));
        }
    });
    status("Enter opens \x95 Esc back \x95 Opt home \x95 type to search");
}
static void draw_course()
{
    header_bar(ST.book.title.c_str(), nullptr);
    Prog *pr = prog_of(ST.book.id);
    // how far: a thin bar under the title
    int n = chapter_count();
    if (n) {
        int done = pr ? pr->count() : 0;
        rect(0, 18, W, 2, C(col::LINE));
        rect(0, 18, W * done / n, 2, C(col::DONE));
    }
    list_rows(21, 123, 12, n, [pr](int i, int y, bool sel) {
        const ad::Chapter &c = ST.book.chapters[i];
        int x = 18 + std::min(3, c.level) * 8;
        bool here = pr && pr->chapter == i;
        if (pr && pr->is_done(i)) icon_check(5, y + 2, C(col::DONE));
        else if (here) icon_play(5, y + 1, C(col::ACCENT));
        else { char b[8]; snprintf(b, sizeof b, "%d", i + 1); text_right(15, y + 9, b, C(col::FAINT), gfx::T); }
        text(x, y + 9, c.title.c_str(), C(sel ? col::ACCENT : col::TEXT), c.level == 0 ? gfx::S : gfx::T, W - x - 6);
    });
    char b[64];
    snprintf(b, sizeof b, "%d lessons \x95 Enter reads \x95 Esc back", n);
    status(b);
}
static float max_sy() { return std::max(0.0f, PG.view.doc_h - (WR_H - PG.view.top)); }
static int para_of(uint32_t off)
{
    for (auto &h : PG.heads) if (h.first == off) return h.second;
    return -1;
}
static int current_section()
{
    int cur = -1;
    float top = PG.view.sy + 50;
    for (int i = 0; i < (int)AX.toc.size(); i++) {
        const PageIdx::T &t = AX.toc[i];
        if (t.part < PG.part) cur = i;
        else if (t.part == PG.part) {
            int p = para_of(t.off);
            if (p >= 0 && view_para_y(PG.doc, PG.view, p) <= top) cur = i;
        }
    }
    return cur;
}
// pages of the lesson part on screen: which one, of how many
static void page_numbers(int *cur, int *total)
{
    float vh = WR_H - PG.view.top - 8;
    *total = std::max(1, (int)ceilf(PG.view.doc_h / vh));
    *cur = std::min(*total, 1 + (int)lroundf(PG.view.sy / vh));
    if (PG.view.sy >= max_sy() - 0.5f) *cur = *total;
}
static bool sections_focus;
static int sections_sel;
static void draw_read()
{
    int bk = ad::page_book(PG.page);
    std::string bt = bk >= 0 ? ST.book.title : std::string();
    rect(0, 0, W, 30, C(col::BG));
    text(5, 10, bt.c_str(), C(col::FAINT), gfx::T, W - 60);
    int ci = ad::page_chapter(PG.page);
    char b[96];
    if (ci >= 0 && chapter_count()) {
        snprintf(b, sizeof b, "%d / %d", ci + 1, chapter_count());
        text_right(W - 4, 10, b, C(col::FAINT), gfx::T);
    }
    text(5, 24, AX.title.c_str(), C(col::TEXT), gfx::B, W - 10);
    // how far through the lesson
    int pc, pt;
    page_numbers(&pc, &pt);
    int parts = (int)AX.starts.size();
    float frac = parts ? (PG.part + (pt > 1 ? (pc - 1) / (float)(pt - 1) : 1.0f)) / parts : 0;
    rect(0, 28, W, 2, C(col::LINE));
    rect(0, 28, (int)(W * std::min(1.0f, frac)), 2, C(col::ACCENT));
    // the lesson's sections
    int cur = current_section();
    int n = (int)AX.toc.size() + 1;
    int keep = ST.sel;
    ST.sel = sections_focus ? sections_sel : cur + 1;
    list_rows(32, 123, 12, n, [cur](int i, int y, bool sel) {
        const char *nm = i == 0 ? "(Top)" : AX.toc[i - 1].text.c_str();
        int lv = i == 0 ? 2 : AX.toc[i - 1].level;
        bool here = i == cur + 1;
        int x = 8 + std::max(0, lv - 2) * 8;
        if (here && !sections_focus) rect(2, y + 2, 2, 8, C(col::ACCENT));
        text(x, y + 9, nm, C(here || sel ? col::ACCENT : col::DIM), lv <= 2 ? gfx::S : gfx::T, W - x - 6);
    });
    if (!sections_focus) ST.sel = keep;
    if (sections_focus) status("; . choose \x95 Enter jumps \x95 Tab back to reading");
    else {
        snprintf(b, sizeof b, "Page %d/%d%s \x95 Space next \x95 Tab sections \x95 Esc", pc, pt, parts > 1 ? "+" : "");
        status(b);
    }
}
static void draw_mine()
{
    header_bar("My courses", nullptr);
    std::vector<int> l = mine();
    if (l.empty()) text(8, 40, "No courses started yet", C(col::FAINT), gfx::S);
    list_rows(19, 123, 21, (int)l.size(), [&l](int i, int y, bool sel) {
        int id = l[i];
        Prog &p = ST.prog[id];
        text(6, y + 10, ad::book_title(id).c_str(), C(sel ? col::ACCENT : col::TEXT), gfx::B, W - 44);
        int n = std::max(1, ad::book_lessons(id));
        char r[32];
        snprintf(r, sizeof r, "%d%%", p.count() * 100 / n);
        text_right(W - 6, y + 10, r, C(p.count() >= n ? col::DONE : col::FAINT), gfx::T);
        snprintf(r, sizeof r, "lesson %d of %d", p.chapter + 1, n);
        text(6, y + 19, r, C(col::FAINT), gfx::T, W - 14);
        hline(6, y + 20, W - 12, C(col::LINE));
    });
    status("Enter continues \x95 Fn+Bksp forgets it \x95 Esc back");
}
static void draw_featured()
{
    const std::vector<int> &l = featured();
    char r[24];
    snprintf(r, sizeof r, "%d", (int)l.size());
    header_bar("Best courses", r);
    list_rows(19, 123, 13, (int)l.size(), [&l](int i, int y, bool sel) {
        int id = l[i];
        icon_book(6, y + 2, C(sel ? col::ACCENT : col::FAINT));
        text(20, y + 10, ad::book_title(id).c_str(), C(sel ? col::ACCENT : col::TEXT), gfx::S, W - 56);
        int st = ad::book_status(id);
        draw_meter(W - 6, y + 4, st == ad::ST_UNKNOWN ? -1 : st, sel);
    });
    status("Featured and complete courses \x95 Enter opens \x95 Esc");
}
static bool s_featured_screen;
static void draw_settings()
{
    header_bar("Settings", nullptr);
    const char *L[3] = {"Text size", "Top screen brightness", "Forget all progress"};
    list_rows(19, 123, 16, 3, [&L](int i, int y, bool sel) {
        text(8, y + 11, L[i], C(sel ? col::ACCENT : col::TEXT), gfx::S);
        char b[16];
        if (i == 0) snprintf(b, sizeof b, "%d%%", ST.zoom);
        else if (i == 1) snprintf(b, sizeof b, "%d%%", ST.bright);
        else b[0] = 0;
        if (*b) {
            text_right(W - 18, y + 11, b, C(sel ? col::ACCENT : col::DIM), gfx::B);
            if (sel) { text(W - 70, y + 11, SYM_LEFT, C(col::ACCENT), gfx::S); text_right(W - 6, y + 11, SYM_RIGHT, C(col::ACCENT), gfx::S); }
        }
    });
    status(", / change \x95 Enter on Forget \x95 Esc back");
}
static void draw_about()
{
    header_bar("About", nullptr);
    const ad::Info &in = ad::info();
    char b[96];
    int y = 32;
    text(8, y, "Academy: free courses, offline", C(col::TEXT), gfx::B); y += 14;
    snprintf(b, sizeof b, "%s courses, %s lessons, %d subjects", thousands(in.books).c_str(), thousands(in.pages).c_str(), in.subjects);
    text(8, y, b, C(col::TEXT), gfx::S); y += 13;
    snprintf(b, sizeof b, "Made %s from Wikibooks", in.built.c_str());
    text(8, y, b, C(col::DIM), gfx::S); y += 15;
    text(8, y, "Text: Wikibooks contributors, CC BY-SA 4.0.", C(col::DIM), gfx::T); y += 11;
    text(8, y, "Figures: Wikimedia Commons, free licences.", C(col::DIM), gfx::T); y += 13;
    snprintf(b, sizeof b, "Free memory: %u KB", (unsigned)(plat::free_ram() / 1024));
    text(8, y, b, C(col::FAINT), gfx::T);
    status("Esc back");
}

// ---------------------------------------------------------------- keys
static bool up(const Event &e) { return e.key == K_SEMI; }
static bool down(const Event &e) { return e.key == K_DOT; }
static bool left(const Event &e) { return e.key == K_COMMA; }
static bool right(const Event &e) { return e.key == K_SLASH; }
static bool esc(const Event &e) { return e.key == K_GRAVE || (e.key == K_BS && !e.fn && ST.sc != SC_SEARCH && ST.sc != SC_HOME); }
static void move_sel(int n, int d) { if (n <= 0) return; ST.sel = std::max(0, std::min(n - 1, ST.sel + d)); ST.sel_at = plat::ms(); ST.ui_dirty = true; }
static void start_search(char ch)
{
    if (ST.sc != SC_SEARCH) {
        remember_place();
        if (ST.sc != SC_HOME) push_back_here();
        ST.sc = SC_SEARCH;
        ST.query.clear();
        ST.hits.clear();
        ST.hits_for.clear();
        ST.sel = ST.top = 0;
    }
    if (ch) ST.query += ch;
    ST.typed_at = plat::ms();
    ST.ui_dirty = true;
}
static void run_search()
{
    ST.typed_at = 0;
    std::string k = ad::search_key(ST.query);
    if (k != ST.hits_for) {
        try {
            ST.hits = ad::search(ST.query, 40);
        } catch (const std::bad_alloc &) {
            ST.hits.clear();
            notify("Not enough memory to search");
        }
        ST.hits_for = k;
        ST.sel = ST.top = 0;
        ST.sel_at = plat::ms();
        ST.want_preview = -1;
    }
    ST.ui_dirty = true;
}
static void scroll_by(float dy)
{
    PG.view.sy += dy;
    view_clamp(PG.view);
    ST.view_dirty = true;
    ST.ui_dirty = true;
}
// a page turn: the next screenful, starting at the first line that didn't fit whole (as a book does)
static void page_turn(int dir)
{
    view_layout(PG.doc, PG.view);
    const View &v = PG.view;
    float vh = WR_H - v.top;
    float target = dir > 0 ? v.sy + vh : v.sy - vh;
    float best = target;
    if (dir > 0) {
        // the first line whose bottom is below the screen: it starts the next page
        float bottom = v.sy + vh;
        float found = 1e9f;
        for (auto &q : PG.doc.P)
            for (auto &ln : q.L) {
                float top = 6 + ln.py * v.z, bot = top + ln.h * v.z;
                if (bot > bottom + 0.5f && top > v.sy + 1 && top < found) found = top;
            }
        best = found < 1e8f ? found - 4 : target;
    } else {
        // back a screen, then down to a line's top
        float found = -1;
        for (auto &q : PG.doc.P)
            for (auto &ln : q.L) {
                float top = 6 + ln.py * v.z;
                if (top >= target - 0.5f && (found < 0 || top < found)) found = top;
            }
        best = found >= 0 ? found - 4 : target;
    }
    bool at_end = v.sy >= max_sy() - 0.5f, at_top = v.sy <= 0.5f;
    if (dir > 0 && at_end) {
        if (PG.part + 1 < (int)AX.starts.size()) { build_part(PG, PG.part + 1); view_layout(PG.doc, PG.view); PG.view.sy = 0; ST.view_dirty = ST.ui_dirty = true; return; }
        chapter_step(1);
        return;
    }
    if (dir < 0 && at_top) {
        if (PG.part > 0) { build_part(PG, PG.part - 1); view_layout(PG.doc, PG.view); PG.view.sy = 1e9f; view_clamp(PG.view); ST.view_dirty = ST.ui_dirty = true; return; }
        chapter_step(-1);
        return;
    }
    PG.view.sy = best;
    view_clamp(PG.view);
    ST.view_dirty = true;
    ST.ui_dirty = true;
}
static void jump_section(int i)
{
    if (i < 0) { if (PG.part != 0) build_part(PG, 0); PG.view.sy = 0; ST.view_dirty = true; return; }
    const PageIdx::T &t = AX.toc[i];
    if (t.part != PG.part) build_part(PG, t.part);
    view_layout(PG.doc, PG.view);
    int p = para_of(t.off);
    PG.view.sy = p >= 0 ? view_para_y(PG.doc, PG.view, p) - 4 : 0;
    view_clamp(PG.view);
    ST.view_dirty = true;
}
// the links on screen, in order; d = +1 / -1 from the chosen one
static void link_step(int d)
{
    view_layout(PG.doc, PG.view);
    float top = PG.view.sy, bot = PG.view.sy + (WR_H - PG.view.top);
    auto y_of = [](const Link &l) {
        const Para &q = PG.doc.P[l.p];
        if (q.L.empty()) return view_para_y(PG.doc, PG.view, l.p);
        int li = lay::line_of(q, l.a);
        return view_para_y(PG.doc, PG.view, l.p) + (q.L[li].py - q.start_y) * PG.view.z;
    };
    int n = (int)PG.links.size();
    if (!n) { notify("No links on this page"); return; }
    int f = PG.focus;
    bool vis = f >= 0 && f < n && y_of(PG.links[f]) >= top && y_of(PG.links[f]) < bot - 10;
    if (!vis) {
        f = -1;
        for (int i = d > 0 ? 0 : n - 1; i >= 0 && i < n; i += d) {
            float y = y_of(PG.links[i]);
            if (y >= top && y < bot - 10) { f = i; break; }
        }
        if (f < 0) f = d > 0 ? 0 : n - 1;
    } else f = std::max(0, std::min(n - 1, f + d));
    PG.focus = f;
    float y = y_of(PG.links[f]);
    if (y < top + 4) PG.view.sy = std::max(0.0f, y - 30);
    else if (y > bot - 24) PG.view.sy = y - (bot - top) + 40;
    view_clamp(PG.view);
    ST.view_dirty = true;
}
static void follow(const Link &l)
{
    switch (l.kind) {
        case LK_PAGE: open_page(l.target); break;
        case LK_BOOK: open_course(l.target); break;
        case LK_SUBJECT: open_subject(l.target); break;
        case LK_CONTINUE: continue_course(l.target); break;
    }
}
static void open_selected()
{
    switch (ST.sc) {
        case SC_HOME: {
            std::vector<int> items = home_items();
            if (ST.sel >= (int)items.size()) return;
            switch (items[ST.sel]) {
                case H_CONTINUE: continue_course(ST.last_book); break;
                case H_SUBJECTS: open_subject(0); break;
                case H_MINE: go_screen(SC_MINE); ST.want_preview = -1; break;
                case H_FEATURED: go_screen(SC_MINE); s_featured_screen = true; ST.want_preview = -1; break;
                case H_SETTINGS: go_screen(SC_SETTINGS); break;
                case H_ABOUT: go_screen(SC_ABOUT); break;
            }
            break;
        }
        case SC_SEARCH:
            if (!ST.hits.empty()) {
                const ad::Hit &h = ST.hits[std::min(ST.sel, (int)ST.hits.size() - 1)];
                if (h.is_book) open_course(h.id); else open_page(h.id);
            }
            break;
        case SC_SUBJECT: {
            int nc = (int)ST.subj.children.size();
            if (ST.sel < nc) open_subject(ST.subj.children[ST.sel]);
            else if (ST.sel - nc < (int)ST.subj.books.size()) open_course(ST.subj.books[ST.sel - nc]);
            break;
        }
        case SC_COURSE:
            if (ST.sel < chapter_count()) open_page(ST.book.chapters[ST.sel].page);
            break;
        case SC_MINE:
            if (s_featured_screen) { const std::vector<int> &l = featured(); if (ST.sel < (int)l.size()) open_course(l[ST.sel]); }
            else { std::vector<int> l = mine(); if (ST.sel < (int)l.size()) continue_course(l[ST.sel]); }
            break;
        default: break;
    }
}
namespace academy {
void key(const Event &e)
{
    ST.ui_dirty = true;
    if (e.key == K_G0) return;
    if (e.key == K_OPT) { remember_place(); save_state(); s_featured_screen = false; show_home(); return; }
    if (e.ctrl && (e.key == K_EQUAL || e.key == K_MINUS)) {
        ST.zoom = std::max(60, std::min(200, ST.zoom + (e.key == K_EQUAL ? 10 : -10)));
        save_state();
        ST.view_dirty = true;
        notify("Text size " + std::to_string(ST.zoom) + "%", 900);
        return;
    }
    switch (ST.sc) {
        case SC_HOME: {
            int n = (int)home_items().size();
            if (up(e)) { move_sel(n, -1); return; }
            if (down(e)) { move_sel(n, 1); return; }
            if (e.key == K_ENTER) { open_selected(); return; }
            if (e.ch && e.ch != '`' && !e.ctrl && !e.alt && isalnum((unsigned char)e.ch)) { start_search(e.ch); return; }
            return;
        }
        case SC_SEARCH:
            if (e.key == K_GRAVE) { go_back(); return; }
            if (up(e) || (e.fn && e.key == K_SEMI)) { move_sel((int)ST.hits.size(), -1); return; }
            if (down(e) || (e.fn && e.key == K_DOT)) { move_sel((int)ST.hits.size(), 1); return; }
            if (e.key == K_ENTER) { if (ST.typed_at) run_search(); open_selected(); return; }
            if (e.key == K_BS) { if (!ST.query.empty()) { ST.query.pop_back(); ST.typed_at = plat::ms(); } if (ST.query.empty()) go_back(); return; }
            if (e.ch && !e.ctrl && !e.alt && e.ch != ';' && e.ch != '.' && e.ch != ',' && e.ch != '/') { start_search(e.ch); return; }
            return;
        case SC_SUBJECT:
            if (esc(e)) { go_back(); return; }
            if (up(e)) { move_sel(subject_count(), -1); return; }
            if (down(e)) { move_sel(subject_count(), 1); return; }
            if (e.key == K_LBRACKET) { move_sel(subject_count(), -7); return; }
            if (e.key == K_RBRACKET) { move_sel(subject_count(), 7); return; }
            if (e.key == K_ENTER || right(e)) { open_selected(); return; }
            if (left(e)) { go_back(); return; }
            if (e.ch && isalnum((unsigned char)e.ch) && !e.ctrl && !e.alt) { start_search(e.ch); return; }
            return;
        case SC_COURSE:
            if (esc(e) || left(e)) { go_back(); return; }
            if (up(e)) { move_sel(chapter_count(), -1); return; }
            if (down(e)) { move_sel(chapter_count(), 1); return; }
            if (e.key == K_LBRACKET) { move_sel(chapter_count(), -8); return; }
            if (e.key == K_RBRACKET) { move_sel(chapter_count(), 8); return; }
            if (e.key == K_ENTER || right(e)) { open_selected(); return; }
            if (e.ch && isalnum((unsigned char)e.ch) && !e.ctrl && !e.alt) { start_search(e.ch); return; }
            return;
        case SC_READ: {
            float line = 14 * ST.zoom / 100.0f * 1.4f;
            if (e.key == K_TAB) { sections_focus = !sections_focus; sections_sel = std::max(0, current_section() + 1); return; }
            if (sections_focus) {
                if (esc(e)) { sections_focus = false; return; }
                if (up(e)) { sections_sel = std::max(0, sections_sel - 1); return; }
                if (down(e)) { sections_sel = std::min((int)AX.toc.size(), sections_sel + 1); return; }
                if (e.key == K_ENTER) { jump_section(sections_sel - 1); sections_focus = false; return; }
                return;
            }
            if (esc(e)) {
                remember_place();
                save_state();
                int bk = ad::page_book(PG.page);
                if (!ST.back.empty() && ST.back.back().sc == SC_COURSE) go_back();
                else if (bk >= 0) open_course(bk, false);
                else go_back();
                return;
            }
            if (e.key == K_SPACE || e.key == K_RBRACKET || (e.fn && e.key == K_DOT)) { page_turn(1); return; }
            if (e.key == K_LBRACKET || (e.fn && e.key == K_SEMI)) { page_turn(-1); return; }
            if (up(e)) { if (PG.view.sy <= 0.5f) page_turn(-1); else scroll_by(-line * 2); return; }
            if (down(e)) { if (PG.view.sy >= max_sy() - 0.5f) page_turn(1); else scroll_by(line * 2); return; }
            if (e.key == K_N) { chapter_step(1); return; }
            if (e.key == K_P) { chapter_step(-1); return; }
            if (left(e)) { link_step(-1); return; }
            if (right(e)) { link_step(1); return; }
            if (e.key == K_ENTER) { if (PG.focus >= 0 && PG.focus < (int)PG.links.size()) { Link l = PG.links[PG.focus]; follow(l); } else link_step(1); return; }
            if (e.ch && isalpha((unsigned char)e.ch) && !e.ctrl && !e.alt && e.key != K_N && e.key != K_P) { start_search(e.ch); return; }
            return;
        }
        case SC_MINE: {
            int n = s_featured_screen ? (int)featured().size() : (int)ST.prog.size();
            if (esc(e)) { s_featured_screen = false; go_back(); return; }
            if (up(e)) { move_sel(n, -1); return; }
            if (down(e)) { move_sel(n, 1); return; }
            if (e.key == K_ENTER) { open_selected(); return; }
            if (e.ch && isalnum((unsigned char)e.ch) && !e.ctrl && !e.alt && !e.fn) { s_featured_screen = false; start_search(e.ch); return; }
            if (!s_featured_screen && e.fn && e.key == K_BS) {
                std::vector<int> l = mine();
                if (ST.sel < (int)l.size()) {
                    ST.prog.erase(l[ST.sel]);
                    if (ST.last_book == l[ST.sel]) ST.last_book = -1;
                    save_state();
                    notify("Forgotten");
                }
                return;
            }
            return;
        }
        case SC_SETTINGS: {
            if (esc(e)) { go_back(); return; }
            if (up(e)) { move_sel(3, -1); return; }
            if (down(e)) { move_sel(3, 1); return; }
            int d = left(e) ? -1 : right(e) ? 1 : 0;
            if (d && ST.sel == 0) { ST.zoom = std::max(60, std::min(200, ST.zoom + d * 10)); ST.view_dirty = true; save_state(); }
            if (d && ST.sel == 1) { ST.bright = std::max(10, std::min(100, ST.bright + d * 10)); uint8_t b = (uint8_t)(ST.bright * 255 / 100); plat::send(W_BRIGHT, &b, 1); plat::brightness(ST.bright); save_state(); }
            if (e.key == K_ENTER && ST.sel == 2) { ST.prog.clear(); ST.last_book = -1; save_state(); notify("All progress forgotten"); }
            return;
        }
        case SC_ABOUT:
            if (esc(e) || e.key == K_ENTER) go_back();
            return;
    }
}

// ---------------------------------------------------------------- touches on the page
void touch(int state, int x, int y)
{
    if (state == 1 && !ST.t_state) {
        ST.t_state = 1; ST.t_x0 = x; ST.t_y0 = y; ST.t_moved = false; ST.t_sy0 = PG.view.sy;
        return;
    }
    if (state == 2 && ST.t_state) {
        if (abs(y - ST.t_y0) > 6 || abs(x - ST.t_x0) > 6) ST.t_moved = true;
        if (ST.t_moved) {
            PG.view.sy = ST.t_sy0 - (y - ST.t_y0);
            view_clamp(PG.view);
            ST.view_dirty = true;
            ST.ui_dirty = true;
        }
        return;
    }
    if (state == 0 && ST.t_state) {
        ST.t_state = 0;
        if (ST.t_moved) return;
        Pos p;
        if (view_hit(PG.doc, PG.view, ST.t_x0, ST.t_y0, &p)) {
            for (size_t i = 0; i < PG.links.size(); i++) {
                const Link &l = PG.links[i];
                if (l.p == p.p && p.o >= l.a && p.o <= l.b) {
                    PG.focus = (int)i;
                    ST.view_dirty = true;
                    sync_cyd();
                    Link k = l;
                    follow(k);
                    return;
                }
            }
        }
        // reading: a tap on the right side turns the page, on the left side turns back
        if (ST.sc == SC_READ) {
            if (ST.t_x0 > WR_W * 2 / 3) page_turn(1);
            else if (ST.t_x0 < WR_W / 3) page_turn(-1);
        }
    }
}

// ---------------------------------------------------------------- start and time
void init()
{
    ST.dir = std::string(plat::root()) + "/academy";
    ST.have_data = ad::open(ST.dir);
    if (ST.have_data) load_state();
    plat::brightness(ST.bright);
    show_home();
    if (!ST.have_data) notify("No courses found in /academy on the card", 6000);
}
void tick()
{
    uint32_t now = plat::ms();
    if (ST.msg_until && (int32_t)(now - ST.msg_until) > 0) { ST.msg.clear(); ST.msg_until = 0; ST.ui_dirty = true; }
    if (ST.sc == SC_SEARCH && ST.typed_at && now - ST.typed_at > 180) run_search();
    // the CYD shows what is chosen, once the choice rests
    if ((ST.sc == SC_SEARCH || ST.sc == SC_SUBJECT || ST.sc == SC_MINE) && now - ST.sel_at > 220) {
        int want = -1;
        uint8_t kind = LK_BOOK;
        if (ST.sc == SC_SEARCH && ST.sel < (int)ST.hits.size()) {
            const ad::Hit &h = ST.hits[ST.sel];
            want = h.is_book ? h.id : ad::page_book(h.id);
        } else if (ST.sc == SC_SUBJECT) {
            int nc = (int)ST.subj.children.size();
            if (ST.sel < nc) { want = ST.subj.children[ST.sel]; kind = LK_SUBJECT; }
            else if (ST.sel - nc < (int)ST.subj.books.size()) want = ST.subj.books[ST.sel - nc];
        } else if (ST.sc == SC_MINE) {
            if (s_featured_screen) { const std::vector<int> &l = featured(); if (ST.sel < (int)l.size()) want = l[ST.sel]; }
            else { std::vector<int> l = mine(); if (ST.sel < (int)l.size()) want = l[ST.sel]; }
        }
        int key = kind == LK_SUBJECT ? -1000 - want : want;
        if (want >= 0 && key != ST.want_preview) {
            ST.want_preview = key;
            if (kind == LK_SUBJECT) { ad::Subject s; if (ad::subject(want, s)) build_subject_page(PG, s); }
            else { ad::Book b; if (ad::book(want, b, true)) build_course_page(PG, b); }
        }
    }
    sync_cyd();
    send_pictures();
    static uint32_t ping_at, blink_at;
    if (now - ping_at > 500) { ping_at = now; plat::send(W_PING, nullptr, 0); }
    if ((ST.sc == SC_HOME || ST.sc == SC_SEARCH) && now - blink_at > 500) { blink_at = now; ST.ui_dirty = true; }
}
void before_home() { remember_place(); save_state(); }
bool screen_dirty() { return ST.ui_dirty; }
void draw()
{
    clear(C(col::BG));
    switch (ST.sc) {
        case SC_HOME: draw_home(); break;
        case SC_SEARCH: draw_search(); break;
        case SC_SUBJECT: draw_subject(); break;
        case SC_COURSE: draw_course(); break;
        case SC_READ: draw_read(); break;
        case SC_MINE: if (s_featured_screen) draw_featured(); else draw_mine(); break;
        case SC_SETTINGS: draw_settings(); break;
        case SC_ABOUT: draw_about(); break;
    }
    ST.ui_dirty = false;
}
}  // namespace academy
