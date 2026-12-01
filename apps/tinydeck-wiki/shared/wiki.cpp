// TinyDeck Wiki: the screens on the Cardputer (home, search, topics, the article's contents, history,
// saved, settings), the article turned into a page for the CYD, links, touches and the way back.
#include "wiki.h"
#include "wdata.h"
#include "doc.h"
#include "layout.h"
#include "view.h"
#include "gfx.h"
#include "wr.h"
#include "ask.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <algorithm>
#include <string>
#include <vector>
#include <functional>
#include <ctype.h>
#include <new>

using namespace kbd;
using namespace gfx;

// ---------------------------------------------------------------- the look (Wikipedia's colours)
namespace col {
const uint32_t BG = 0xFFFFFF, TEXT = 0x202122, DIM = 0x54595D, FAINT = 0x72777D, BORDER = 0xA2A9B1, LINE = 0xEAECF0, LINK = 0x3366CC,
               SEL = 0xEAF3FF, SEL_EDGE = 0x3366CC, BAR = 0xF8F9FA, ACCENT = 0x3366CC, WARN = 0xB32424, SAVED = 0xEDAB00;
}
static inline uint16_t C(uint32_t c) { return gfx::rgb(c); }
static const uint32_t LINK_RGB = 0x3366CC;

// ---------------------------------------------------------------- the page on the CYD
struct Link { int p, a, b, target; bool cat; };
struct Toc { int p, level; std::string text; };
struct WPage {
    Doc doc;
    View view;
    std::vector<Link> links;
    std::vector<Toc> toc;
    int focus = -1;          // the chosen link
    int article = -1;        // what it shows (-1: not an article)
    bool full = false;       // the whole article (not a preview)
    int part = 0;            // which part of it
    std::vector<std::pair<uint32_t, int>> heads;   // the sections in this part: where in the article, which paragraph
};
static WPage PG;

enum Screen { SC_HOME, SC_SEARCH, SC_BROWSE, SC_ARTICLE, SC_LIST, SC_SETTINGS, SC_ABOUT, SC_ASK };
struct Back {
    Screen sc;
    int article = -1;
    float sy = 0;
    int cat = 0, sel = 0, top = 0;
    std::string query;
    int list = 0;
    int part = 0;
};
static struct {
    Screen sc = SC_HOME;
    std::vector<Back> back;
    // search
    std::string query;
    std::vector<wd::Hit> hits;
    std::string hits_for;
    uint32_t typed_at = 0;
    int sel = 0, top = 0;
    // browsing
    wd::Cat cat;
    std::vector<std::pair<int, std::string>> arts;   // the category's articles read so far
    // the article
    bool toc_focus = false;
    int toc_sel = 0;
    // history and saved
    std::vector<int> history, saved;
    int list = 0;                                     // 0 history, 1 saved
    // settings
    int zoom = 90, bright = 80;
    // the preview the selection wants, and when
    int want_preview = -2, preview_cat = -1;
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
} ST;

struct AskItem { std::string q; ask::Answer a; bool done = false; };
static struct {
    std::string q;                     // being typed
    std::vector<AskItem> log;          // the conversation, oldest first
    std::vector<std::string> past;     // questions asked before, newest first (recalled with Fn+; Fn+.)
    int recall = -1;
    bool pending = false, busy = false;
    std::string step;
    int steps = 0;
    bool list = false;                 // the sources list has the keys
    int sel = 0;
    int sugg_sel = -1;                 // a suggestion chosen (no answers yet)
    ask::Context ctx;
    bool ready = false;
    bool scroll_last = false;          // the CYD shows the newest question at the top
    int last_q_para = -1;
    std::vector<int> sugg;             // which suggestions this time
} AK;
static const char *const ASK_TRY[] = {
    "How tall is Mount Everest?", "Who painted the Mona Lisa?", "When did World War 2 end?", "What do pandas eat?",
    "What is the capital of Australia?", "How many moons does Mars have?", "Why is the sky blue?", "Who invented the telephone?",
    "How long do elephants live?", "What is a black hole?", "Who wrote Romeo and Juliet?", "How many legs does a spider have?",
    "What is the largest planet?", "Where was Barack Obama born?", "What is the currency of Japan?", "When did the Titanic sink?",
    "Who founded Apple?", "How deep is the Mariana Trench?", "What is photosynthesis?", "30 c in f",
};
static const int N_TRY = (int)(sizeof ASK_TRY / sizeof ASK_TRY[0]);
static bool ask_scroll_last() { bool r = AK.scroll_last && ST.sc == SC_ASK && AK.last_q_para >= 0; AK.scroll_last = false; return r; }
static int ask_last_para() { return AK.last_q_para; }
static std::vector<std::string> &ask_past() { return AK.past; }
static void notify(const std::string &m, uint32_t ms = 2500) { ST.msg = m; ST.msg_until = plat::ms() + ms; ST.ui_dirty = true; }

// ---------------------------------------------------------------- an article -> a page
static uint16_t attr_of(bool bold, bool italic, bool link, int extra_size = 0)
{
    CharAttr a;
    if (bold) { a.mask |= CA_BOLD; a.bold = true; }
    if (italic) { a.mask |= CA_ITALIC; a.italic = true; }
    if (link) { a.mask |= CA_COLOR; a.color = LINK_RGB; }
    if (extra_size) { a.mask |= CA_SIZE; a.size = (uint16_t)extra_size; }
    return attrs::intern(a);
}
static void put(Para &q, const std::string &s, uint16_t attr)
{
    if (s.empty()) return;
    q.t += s;
    if (!q.runs.empty() && q.runs.back().attr == attr && q.runs.back().len + s.size() < 60000) q.runs.back().len += (uint16_t)s.size();
    else q.runs.push_back({(uint16_t)s.size(), attr});
}
// one line of the article's text, with its bold, italic and links
static void inline_text(WPage &pg, Para &q, int p, const char *s, size_t n, bool bold0 = false)
{
    bool bold = bold0, italic = false;
    int link_from = -1, target = -1;
    std::string run;
    auto flush = [&]() { put(q, run, attr_of(bold, italic, link_from >= 0)); run.clear(); };
    for (size_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)s[i];
        if (c == 2) { flush(); bold = !bold; continue; }
        if (c == 3) { flush(); italic = !italic; continue; }
        if (c == 4 && i + 4 < n) {
            flush();
            target = (int)wd::dec_id((const uint8_t *)s + i + 1);
            link_from = (int)q.t.size();
            i += 4;
            continue;
        }
        if (c == 5) {
            flush();
            if (link_from >= 0 && (int)q.t.size() > link_from) pg.links.push_back({p, link_from, (int)q.t.size(), target, false});
            link_from = -1;
            continue;
        }
        if (c < 0x20 && c != '\t') continue;
        run += (char)c;
    }
    if (link_from >= 0) { flush(); if ((int)q.t.size() > link_from) pg.links.push_back({p, link_from, (int)q.t.size(), target, false}); link_from = -1; }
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
    pg.toc.clear();
    pg.heads.clear();
    pg.part = 0;
    pg.focus = -1;
    pg.article = -1;
    pg.full = false;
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
// a table from rows of cells (tab-separated); widths: share alike, or as given
static void add_table(WPage &pg, const std::vector<std::pair<bool, std::string>> &rows, const std::vector<int> &widths, bool key_bold)
{
    size_t cols = widths.size();
    for (auto &r : rows) cols = std::max(cols, (size_t)std::count(r.second.begin(), r.second.end(), '\t') + 1);
    cols = std::min<size_t>(cols, 8);
    if (!cols || rows.empty()) return;
    Table t;
    t.id = (uint16_t)(pg.doc.tables.size() + 1);
    t.cols = (uint8_t)cols;
    for (size_t c = 0; c < cols; c++) t.w.push_back(c < widths.size() ? widths[c] : 1000);
    pg.doc.tables.push_back(t);
    for (auto &r : rows) {
        size_t s = 0;
        for (size_t c = 0; c < cols; c++) {
            size_t e = r.second.find('\t', s);
            std::string cell = s == std::string::npos ? "" : r.second.substr(s, e == std::string::npos ? std::string::npos : e - s);
            s = e == std::string::npos ? std::string::npos : e + 1;
            Para q = para(S_TABLE);
            q.tbl = t.id;
            int p = (int)pg.doc.P.size();
            inline_text(pg, q, p, cell.data(), cell.size(), r.first || (key_bold && c == 0));
            push_para(pg, q);
        }
    }
}
// ---- a long article is read in parts of about 8 KB: only the part on screen is laid out
struct ArtIdx {
    int id = -1;
    uint32_t len = 0;
    std::vector<uint32_t> starts;        // each part's first byte
    struct T { uint32_t off; int level; std::string text; int part; };
    std::vector<T> toc;                  // the whole article's sections
};
static ArtIdx AX;
static std::string plain_line(const char *l, size_t n)
{
    std::string o;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)l[i];
        if (c == 4) { i += 4; continue; }
        if (c < 0x20) continue;
        o += (char)c;
    }
    return o;
}
// once per article: where the parts start, and the sections
static void index_article(int id)
{
    AX = ArtIdx();
    AX.id = id;
    AX.len = wd::article_len(id);
    AX.starts.push_back(0);
    uint32_t pos = 0, line_start = 0, part_start = 0;
    int line_no = 0, units = 0, line_tabs = 0;   // units: paragraphs and table cells in the part so far
    std::string line;
    auto line_done = [&]() {
        if (line_no >= 2 && !line.empty()) {
            bool head = (uint8_t)line[0] == 0x10;
            uint32_t sz = line_start - part_start;
            // a part ends at a section if it is big enough, anywhere if it is too big: every paragraph
            // and every table cell costs memory once laid out, so the cells count as much as the bytes
            if (((sz >= 3500 || units >= 70) && head) || sz >= 6000 || units >= 110) {
                AX.starts.push_back(line_start);
                part_start = line_start;
                units = 0;
            }
            units += 1 + line_tabs;
            if (head && line.size() > 2) AX.toc.push_back({line_start, line[1] - '0', plain_line(line.data() + 2, line.size() - 2), (int)AX.starts.size() - 1});
        }
        line_no++;
        line.clear();
        line_tabs = 0;
    };
    wd::article_stream(id, [&](const char *p, size_t n) {
        for (size_t i = 0; i < n; i++, pos++) {
            if (p[i] == '\n') { line_done(); line_start = pos + 1; }
            else {
                if (p[i] == '\t') line_tabs++;
                if (line.size() < 200) line += p[i];
            }
        }
        return true;
    });
    line_done();
    if (AX.len == 0) AX.len = pos;
}
// lines of an article -> the page. first: it holds the title; lead_only: the preview
static void build_text(WPage &pg, const std::string &raw, uint32_t base, int part, int parts, bool lead_only)
{
    // room for every paragraph at once: growing the list would need twice the memory for a moment
    size_t want = 8;
    for (char ch : raw) if (ch == '\n' || ch == '\t') want++;
    pg.doc.P.reserve(want);
    std::vector<std::pair<bool, std::string>> rows;
    int table_kind = 0;   // 1 infobox, 2 table
    std::string infobox_name;
    auto gap = [&]() {
        Para g = para(S_DEFAULT);
        CharAttr a; a.mask = CA_SIZE; a.size = 10;
        g.runs.push_back({0, attrs::intern(a)});
        push_para(pg, g);
    };
    auto end_table = [&]() {
        if (table_kind == 1) {
            if (!infobox_name.empty()) { Para c = para(S_CAPTION); put(c, infobox_name, 0); push_para(pg, c); }
            add_table(pg, rows, {2, 3}, true);
            gap();
        } else if (table_kind == 2) {
            add_table(pg, rows, {}, false);
            gap();
        }
        rows.clear();
        infobox_name.clear();
        table_kind = 0;
    };
    std::string title = wd::title(pg.article);
    char b[96];
    if (part > 0) {
        Para q = para(S_FOOTER);
        snprintf(b, sizeof b, "%s \x95 part %d of %d", title.c_str(), part + 1, parts);
        put(q, b, attr_of(false, true, false));
        push_para(pg, q);
    }
    size_t pos = 0;
    int line_no = part == 0 ? 0 : 2;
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
        if (line_no == 1) {   // the short description
            line_no++;
            Para q = para(S_SUBTITLE);
            put(q, n ? std::string(l, n) : std::string("From Wikipedia, the free encyclopedia"), 0);
            push_para(pg, q);
            continue;
        }
        if (!n) continue;
        // tables and the infobox gather rows
        if (c == 0x15) { end_table(); table_kind = 1; infobox_name.assign(l + 1, n - 1); continue; }
        if (c == 0x13) { if (table_kind != 1) { end_table(); table_kind = 1; } rows.push_back({false, std::string(l + 1, n - 1)}); continue; }
        if (c == 0x17) { end_table(); table_kind = 2; continue; }
        if (c == 0x14 || c == 0x16) { if (table_kind != 2) { end_table(); table_kind = 2; } rows.push_back({c == 0x16, std::string(l + 1, n - 1)}); continue; }
        if (table_kind) end_table();
        if (c == 0x10) {
            if (lead_only) break;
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
            q.pa.after = 40;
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
        if (c == 0x19) {
            if (lead_only) continue;
            Para q = para(S_FOOTER);
            int p = (int)pg.doc.P.size();
            put(q, "Categories: ", attr_of(true, false, false));
            for (size_t k = 1; k + 4 <= n; k += 4) {
                int cid = (int)wd::dec_id((const uint8_t *)l + k);
                std::string nm = wd::cat_name(cid);
                if (nm.empty()) continue;
                if (k > 1) put(q, " \x95 ", 0);
                int a = (int)q.t.size();
                put(q, nm, attr_of(false, false, true));
                pg.links.push_back({p, a, (int)q.t.size(), cid, true});
            }
            push_para(pg, q);
            continue;
        }
        Para q = para(S_BODY);
        int p = (int)pg.doc.P.size();
        inline_text(pg, q, p, l, n);
        push_para(pg, q);
    }
    if (table_kind) end_table();
    Para f = para(S_FOOTER);
    if (lead_only) put(f, "Enter opens the whole article.", 0);
    else if (part + 1 < parts) { snprintf(b, sizeof b, "Scroll on for part %d of %d " SYM_DN, part + 2, parts); put(f, b, attr_of(true, false, false)); }
    else put(f, "Text from Wikipedia (" + wd::info().name + "), under CC BY-SA 4.0.", 0);
    push_para(pg, f);
}
static void not_found(WPage &pg)
{
    Para q = para(S_TITLE);
    put(q, "Not found", 0);
    push_para(pg, q);
}
// the preview: the start, to the first section
static void out_of_memory(WPage &pg)
{
    start_page(pg);
    Para q = para(S_TITLE);
    put(q, "Too big to show", 0);
    push_para(pg, q);
    Para d = para(S_BODY);
    put(d, "This part of the article needs more memory than the Cardputer has free. Scroll on for the next part.", 0);
    push_para(pg, d);
    end_page(pg);
}
static void build_preview(WPage &pg, int id)
{
    try {
    start_page(pg);
    pg.article = id;
    std::string raw;
    wd::article_stream(id, [&](const char *p, size_t n) { raw.append(p, std::min<size_t>(n, 6000 - raw.size())); return raw.size() < 6000; });
    if (raw.size() >= 6000) { size_t cut = raw.rfind('\n'); if (cut != std::string::npos) raw.resize(cut); }
    if (raw.empty()) not_found(pg);
    else build_text(pg, raw, 0, 0, 1, true);
    end_page(pg);
    } catch (const std::bad_alloc &) { out_of_memory(pg); pg.article = id; }
}
// part k of the article AX describes
static void build_part(WPage &pg, int k)
{
    start_page(pg);
    pg.article = AX.id;
    pg.full = true;
    k = std::max(0, std::min(k, (int)AX.starts.size() - 1));
    pg.part = k;
    uint32_t from = AX.starts[k], to = k + 1 < (int)AX.starts.size() ? AX.starts[k + 1] : AX.len;
    try {
        std::string raw;
        if (!wd::article_range(AX.id, from, to, raw) || raw.empty()) not_found(pg);
        else build_text(pg, raw, from, k, (int)AX.starts.size(), false);
        end_page(pg);
    } catch (const std::bad_alloc &) {
        out_of_memory(pg);
        pg.article = AX.id;
        pg.full = true;
        pg.part = k;
    }
    printf("[wiki] article %d part %d/%d: %u bytes, %d paragraphs, %u KB free\n", AX.id, k + 1, (int)AX.starts.size(), (unsigned)(to - from),
           (int)pg.doc.P.size(), (unsigned)(plat::free_ram() / 1024));
}
static void build_category_page(WPage &pg, const wd::Cat &c, const std::vector<std::pair<int, std::string>> &arts)
{
    start_page(pg);
    Para t = para(S_TITLE);
    put(t, c.id == 0 ? "All topics" : "Category: " + c.name, 0);
    push_para(pg, t);
    Para d = para(S_SUBTITLE);
    char b[96];
    snprintf(b, sizeof b, "%d subcategories, %d articles", (int)c.subs.size(), c.n_art);
    put(d, c.id == 0 ? std::string("Topics of ") + wd::info().name : std::string(b), 0);
    push_para(pg, d);
    if (!c.subs.empty()) {
        Para h = para(S_H2);
        put(h, "Subcategories", 0);
        push_para(pg, h);
        for (size_t i = 0; i < c.subs.size() && i < 60; i++) {
            Para q = para(S_BODY);
            q.pa.mask |= PA_LIST | PA_AFTER;
            q.pa.list = LS_BULLET;
            q.pa.after = 20;
            int p = (int)pg.doc.P.size();
            put(q, c.subs[i].name, attr_of(false, false, true));
            pg.links.push_back({p, 0, (int)q.t.size(), c.subs[i].id, true});
            if (c.subs[i].n_art) { snprintf(b, sizeof b, " (%d)", c.subs[i].n_art); put(q, b, 0); }
            push_para(pg, q);
        }
    }
    if (!arts.empty()) {
        Para h = para(S_H2);
        snprintf(b, sizeof b, "Pages in this category (%d)", c.n_art);
        put(h, b, 0);
        push_para(pg, h);
        for (size_t i = 0; i < arts.size() && i < 60; i++) {
            Para q = para(S_BODY);
            q.pa.mask |= PA_LIST | PA_AFTER;
            q.pa.list = LS_BULLET;
            q.pa.after = 20;
            int p = (int)pg.doc.P.size();
            put(q, arts[i].second, attr_of(false, false, true));
            pg.links.push_back({p, 0, (int)q.t.size(), arts[i].first, false});
            push_para(pg, q);
        }
    }
    end_page(pg);
}
static int s_today = -1;
static void build_home_page(WPage &pg)
{
    start_page(pg);
    Para t = para(S_TITLE);
    put(t, "Welcome to Wikipedia", 0);
    push_para(pg, t);
    Para d = para(S_SUBTITLE);
    char b[128];
    if (!ST.have_data) {
        put(d, "No encyclopedia on the SD card", 0);
        push_para(pg, d);
        Para q = para(S_BODY);
        put(q, "Copy the folder wiki/simple to the card (from tinydeck-wiki on the PC), then start Wiki again.", 0);
        push_para(pg, q);
        end_page(pg);
        return;
    }
    snprintf(b, sizeof b, "the free encyclopedia \x95 %s articles in %s", "", wd::info().name.c_str());
    {
        // 286133 -> 286,133
        std::string n = std::to_string(wd::count()), g;
        for (size_t i = 0; i < n.size(); i++) { g += n[i]; if ((n.size() - i - 1) % 3 == 0 && i + 1 < n.size()) g += ','; }
        put(d, "the free encyclopedia \x95 " + g + " articles", 0);
    }
    push_para(pg, d);
    Para q = para(S_BODY);
    put(q, "Everything here is on the SD card: search with the keyboard, or browse the topics below. Tap any ", 0);
    put(q, "blue link", attr_of(false, false, true));
    put(q, " to follow it.", 0);
    push_para(pg, q);
    // an article of the day: a long one, different each start
    if (s_today < 0) {
        for (int k = 0; k < 40; k++) {
            int id = (int)(plat::random32() % (uint32_t)wd::count());
            std::string ds = wd::desc(id);
            if (ds.size() > 40) { s_today = id; break; }
            s_today = id;
        }
    }
    Para h = para(S_H1);
    put(h, "Today's article", 0);
    push_para(pg, h);
    {
        Para a = para(S_BODY);
        int p = (int)pg.doc.P.size();
        std::string tt = wd::title(s_today);
        put(a, tt, attr_of(true, false, true));
        pg.links.push_back({p, 0, (int)a.t.size(), s_today, false});
        std::string ds = wd::desc(s_today);
        if (!ds.empty()) put(a, ": " + ds, 0);
        push_para(pg, a);
    }
    wd::Cat top;
    if (wd::cat(0, top)) {
        Para h2 = para(S_H1);
        put(h2, "Topics", 0);
        push_para(pg, h2);
        Para a = para(S_BODY);
        int p = (int)pg.doc.P.size();
        for (size_t i = 0; i < top.subs.size(); i++) {
            if (i) put(a, "  \x95  ", 0);
            int s0 = (int)a.t.size();
            put(a, top.subs[i].name, attr_of(false, false, true));
            pg.links.push_back({p, s0, (int)a.t.size(), top.subs[i].id, true});
        }
        push_para(pg, a);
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
static bool ask_scroll_last();
static int ask_last_para();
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
    if (ask_scroll_last()) { v.sy = view_para_y(PG.doc, v, ask_last_para()) - 6; view_clamp(v); }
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
        out_of_memory(PG);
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
namespace wiki {
void cyd_hello()
{
    ST.sent.clear();
    ST.cursor_sent = false;
    uint8_t b = (uint8_t)(ST.bright * 255 / 100);
    plat::send(W_BRIGHT, &b, 1);
    ST.view_dirty = true;
}
void cyd_need() { ST.sent.clear(); ST.view_dirty = true; }
}

// ---------------------------------------------------------------- state on the card
static std::vector<std::string> &ask_past();
static std::string state_path() { return std::string(plat::root()) + "/wiki/state.txt"; }
static void save_state()
{
    FILE *f = fopen(state_path().c_str(), "w");
    if (!f) return;
    fprintf(f, "zoom=%d\nbright=%d\n", ST.zoom, ST.bright);
    for (int id : ST.saved) fprintf(f, "s=%d\n", id);
    for (size_t i = 0; i < ST.history.size() && i < 60; i++) fprintf(f, "h=%d\n", ST.history[i]);
    for (auto &q : ask_past()) fprintf(f, "q=%s\n", q.c_str());
    fclose(f);
}
static void load_state()
{
    FILE *f = fopen(state_path().c_str(), "r");
    if (!f) return;
    char l[200];
    while (fgets(l, sizeof l, f)) {
        int v = atoi(l + 2);
        if (!strncmp(l, "q=", 2)) { l[strcspn(l, "\r\n")] = 0; ask_past().push_back(l + 2); continue; }
        if (!strncmp(l, "s=", 2)) ST.saved.push_back(v);
        else if (!strncmp(l, "h=", 2)) ST.history.push_back(v);
        else if (!strncmp(l, "zoom=", 5)) ST.zoom = std::max(50, std::min(200, atoi(l + 5)));
        else if (!strncmp(l, "bright=", 7)) ST.bright = std::max(10, std::min(100, atoi(l + 7)));
    }
    fclose(f);
}
static bool is_saved(int id) { return std::find(ST.saved.begin(), ST.saved.end(), id) != ST.saved.end(); }

// ---------------------------------------------------------------- moving between screens
static Back here()
{
    Back b;
    b.sc = ST.sc;
    b.article = PG.article;
    b.sy = PG.view.sy;
    b.cat = ST.cat.id;
    b.sel = ST.sel;
    b.top = ST.top;
    b.query = ST.query;
    b.list = ST.list;
    b.part = PG.part;
    return b;
}
static void load_cat(int id);
static void open_article(int id, bool push = true, float sy = 0, int part = 0);
static void show_ask(bool push = true);
static void go_screen(Screen sc, bool push = true)
{
    if (push) { ST.back.push_back(here()); if (ST.back.size() > 40) ST.back.erase(ST.back.begin()); }
    ST.sc = sc;
    ST.sel = ST.top = 0;
    ST.toc_focus = false;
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
#ifdef ASK_APP
    if (ST.back.empty()) { if (ST.sc != SC_ASK) show_ask(false); return; }
#else
    if (ST.back.empty()) { if (ST.sc != SC_HOME) show_home(); return; }
#endif
    Back b = ST.back.back();
    ST.back.pop_back();
    ST.sc = b.sc;
    ST.query = b.query;
    ST.list = b.list;
    ST.toc_focus = false;
    switch (b.sc) {
        case SC_ARTICLE: open_article(b.article, false, b.sy, b.part); break;
        case SC_BROWSE: load_cat(b.cat); ST.sel = b.sel; ST.top = b.top; ST.want_preview = -1; ST.sel_at = 0; break;
        case SC_SEARCH: ST.hits_for.clear(); ST.typed_at = 0; ST.sel = b.sel; ST.top = b.top; break;
        case SC_HOME: show_home(); break;
        case SC_ASK: show_ask(false); break;
        default: ST.sel = b.sel; ST.top = b.top; ST.want_preview = -1; break;
    }
    ST.ui_dirty = true;
}
static void open_article(int id, bool push, float sy, int part)
{
    if (id < 0 || id >= wd::count()) return;
    if (push && !(ST.sc == SC_ARTICLE && PG.article == id && PG.full)) { ST.back.push_back(here()); if (ST.back.size() > 40) ST.back.erase(ST.back.begin()); }
    ST.sc = SC_ARTICLE;
    ST.toc_focus = false;
    ST.toc_sel = 0;
    if (!(PG.article == id && PG.full && AX.id == id)) { index_article(id); build_part(PG, part); }
    else if (PG.part != part) build_part(PG, part);
    view_layout(PG.doc, PG.view);
    PG.view.sy = sy;
    view_clamp(PG.view);
    ST.history.erase(std::remove(ST.history.begin(), ST.history.end(), id), ST.history.end());
    ST.history.insert(ST.history.begin(), id);
    if (ST.history.size() > 60) ST.history.resize(60);
    save_state();
    ST.view_dirty = true;
    ST.ui_dirty = true;
}
static void load_cat(int id)
{
    wd::cat(id, ST.cat);
    ST.arts.clear();
    wd::cat_articles(ST.cat, 0, std::min(ST.cat.n_art, 60), ST.arts);
}
static void open_cat(int id, bool push = true)
{
    if (push) { ST.back.push_back(here()); if (ST.back.size() > 40) ST.back.erase(ST.back.begin()); }
    ST.sc = SC_BROWSE;
    load_cat(id);
    ST.sel = ST.top = 0;
    ST.want_preview = -1;
    ST.sel_at = plat::ms();
    build_category_page(PG, ST.cat, ST.arts);
    ST.ui_dirty = true;
}
static void random_article()
{
    if (!ST.have_data) return;
    open_article((int)(plat::random32() % (uint32_t)wd::count()));
}

// ---------------------------------------------------------------- what the lists show
static int browse_count() { return (int)ST.cat.subs.size() + ST.cat.n_art; }
static bool browse_item(int i, int *id, bool *is_cat, std::string *name, std::string *detail)
{
    int ns = (int)ST.cat.subs.size();
    if (i < ns) {
        const wd::Sub &s = ST.cat.subs[i];
        *id = s.id; *is_cat = true; *name = s.name;
        char b[32];
        if (s.n_sub && s.n_art) snprintf(b, sizeof b, "%d \x95 %d", s.n_sub, s.n_art);
        else snprintf(b, sizeof b, "%d", s.n_art ? s.n_art : s.n_sub);
        *detail = b;
        return true;
    }
    int k = i - ns;
    if (k >= ST.cat.n_art) return false;
    // read on when the list gets there
    if (k >= (int)ST.arts.size()) {
        std::vector<std::pair<int, std::string>> more;
        wd::cat_articles(ST.cat, (int)ST.arts.size(), std::max(40, k - (int)ST.arts.size() + 20), more);
        ST.arts.insert(ST.arts.end(), more.begin(), more.end());
        if (k >= (int)ST.arts.size()) return false;
    }
    *id = ST.arts[k].first; *is_cat = false; *name = ST.arts[k].second; detail->clear();
    return true;
}
static const std::vector<int> &cur_list() { return ST.list ? ST.saved : ST.history; }

// ---------------------------------------------------------------- drawing this screen
static void icon_search(int x, int y, uint16_t c)
{
    for (int a = 0; a < 16; a++) {
        float t = a * 6.2832f / 16;
        pset(x + 4 + (int)lroundf(cosf(t) * 3.5f), y + 4 + (int)lroundf(sinf(t) * 3.5f), c);
    }
    line(x + 7, y + 7, x + 10, y + 10, c);
    line(x + 8, y + 7, x + 10, y + 9, c);
}
static void icon_folder(int x, int y, uint16_t c) { rect(x, y + 2, 9, 6, c); rect(x, y + 1, 4, 2, c); }
static void icon_page(int x, int y, uint16_t c) { frame(x + 1, y, 7, 9, c); hline(x + 3, y + 3, 3, c); hline(x + 3, y + 5, 3, c); }
static void icon_star(int x, int y, uint16_t c) { text(x, y + 9, SYM_STAR, c, gfx::S); }
static void header_bar(const char *title, const char *right, int font = gfx::R)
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
static void search_box(int y, bool focus)
{
    round_rect(4, y, W - 8, 15, C(col::BG), C(focus ? col::ACCENT : col::BORDER));
    if (focus) round_rect(5, y + 1, W - 10, 13, C(col::BG), C(col::ACCENT));
    icon_search(8, y + 2, C(col::DIM));
    if (ST.query.empty()) text(22, y + 11, "Search Wikipedia", C(col::FAINT), gfx::S);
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
        if (sel) { rect(0, y, W, row_h, C(col::SEL)); rect(0, y, 2, row_h, C(col::SEL_EDGE)); }
        row(i, y, sel);
    }
    clip(0, 0, W, H);
    if (n > vis) {   // a thin scroll bar
        int th = std::max(6, (y1 - y0) * vis / n), ty = y0 + (y1 - y0 - th) * ST.top / std::max(1, n - vis);
        rect(W - 2, ty, 2, th, C(col::BORDER));
    }
}
static const char *const HOME_ITEMS[] = {"Ask a question", "Browse topics", "Random article", "History", "Saved articles", "Settings", "About"};
static const int N_HOME = 7;
static void draw_home()
{
    rect(0, 0, W, 18, C(col::BG));
    // the wordmark
    // the wordmark, a little heavier than the serif font alone
    text(6, 13, "Wikipedia", C(col::TEXT), gfx::R);
    text(7, 13, "Wikipedia", C(col::TEXT), gfx::R);
    std::string n = ST.have_data ? wd::info().name : std::string("no data on the card");
    text_right(W - 4, 12, n.c_str(), C(col::FAINT), gfx::T);
    search_box(19, true);
    list_rows(37, 123, 12, N_HOME, [](int i, int y, bool sel) {
        uint16_t ic = C(sel ? col::ACCENT : col::DIM);
        switch (i) {
            case 0: round_rect(6, y + 1, 11, 8, ic, ic); tri(8, y + 8, 11, y + 8, 8, y + 11, ic); break;
            case 1: icon_folder(8, y + 2, ic); break;
            case 2: text(8, y + 10, "?", ic, gfx::B); break;
            case 3: frame(7, y + 1, 9, 9, ic); vline(11, y + 3, 3, ic); hline(11, y + 6, 3, ic); break;
            case 4: icon_star(7, y, sel ? C(col::SAVED) : ic); break;
            case 5: for (int k = 0; k < 3; k++) { hline(7, y + 3 + k * 3, 9, ic); rect(9 + k * 2, y + 2 + k * 3, 2, 3, ic); } break;
            case 6: text(10, y + 10, "i", ic, gfx::B); break;
        }
        text(22, y + 10, HOME_ITEMS[i], C(i == 0 ? col::LINK : col::TEXT), i == 0 ? gfx::B : gfx::S);
        if (i == 0 && !AK.ready) text_right(W - 6, y + 9, "no index", C(col::FAINT), gfx::T);
        if (i == 3 && !ST.history.empty()) text_right(W - 6, y + 9, std::to_string(ST.history.size()).c_str(), C(col::FAINT), gfx::T);
        if (i == 4 && !ST.saved.empty()) text_right(W - 6, y + 9, std::to_string(ST.saved.size()).c_str(), C(col::FAINT), gfx::T);
    });
    status("Type to search \x95 Enter opens \x95 ; . choose");
}
static void draw_search()
{
    rect(0, 0, W, 18, C(col::BG));
    search_box(2, true);
    hline(0, 18, W, C(col::LINE));
    if (ST.hits.empty()) {
        text(8, 40, ST.hits_for == wd::search_key(ST.query) ? "No articles found" : "Searching...", C(col::FAINT), gfx::S);
    } else {
        list_rows(19, 123, 21, (int)ST.hits.size(), [](int i, int y, bool sel) {
            const wd::Hit &h = ST.hits[i];
            text(6, y + 10, h.title.c_str(), C(sel ? col::LINK : col::TEXT), gfx::B, W - 14);
            std::string d = h.via.empty() ? wd::desc(h.id) : "(" + h.via + ")  " + wd::desc(h.id);
            text(6, y + 19, d.c_str(), C(col::DIM), gfx::T, W - 14);
            hline(6, y + 20, W - 12, C(col::LINE));
        });
    }
    char b[48];
    snprintf(b, sizeof b, "%d found \x95 Enter opens \x95 Esc back", (int)ST.hits.size());
    status(b);
}
static void draw_browse()
{
    std::string t = ST.cat.id == 0 ? std::string("All topics") : ST.cat.name;
    char r[40];
    snprintf(r, sizeof r, "%d \x95 %d", (int)ST.cat.subs.size(), ST.cat.n_art);
    header_bar(t.c_str(), ST.cat.id == 0 ? nullptr : r, gfx::B);
    int n = browse_count();
    list_rows(19, 123, 13, n, [](int i, int y, bool sel) {
        int id;
        bool is_cat;
        std::string name, detail;
        if (!browse_item(i, &id, &is_cat, &name, &detail)) return;
        uint16_t ic = C(sel ? col::ACCENT : col::FAINT);
        if (is_cat) icon_folder(6, y + 2, C(sel ? col::ACCENT : 0xC8A24A));
        else icon_page(5, y + 2, ic);
        int dw = detail.empty() ? 0 : text_w(detail.c_str(), gfx::T) + 8;
        text(19, y + 10, name.c_str(), C(sel ? col::LINK : col::TEXT), is_cat ? gfx::B : gfx::S, W - 26 - dw);
        if (dw) text_right(W - 6, y + 9, detail.c_str(), C(col::FAINT), gfx::T);
        if (i == (int)ST.cat.subs.size() && i > 0) hline(4, y, W - 8, C(col::BORDER));
    });
    status("Enter opens \x95 Esc back \x95 Opt home \x95 type to search");
}
static int para_of(uint32_t off)
{
    for (auto &h : PG.heads) if (h.first == off) return h.second;
    return -1;
}
static int current_section()
{
    int cur = -1;
    float top = PG.view.sy + 50;   // a section counts once its heading is near the top
    for (int i = 0; i < (int)AX.toc.size(); i++) {
        const ArtIdx::T &t = AX.toc[i];
        if (t.part < PG.part) cur = i;
        else if (t.part == PG.part) {
            int p = para_of(t.off);
            if (p >= 0 && view_para_y(PG.doc, PG.view, p) <= top) cur = i;
        }
    }
    return cur;
}
// to a section (anywhere in the article), or the top (-1)
static void jump_section(int i)
{
    if (i < 0) { if (PG.part != 0) build_part(PG, 0); PG.view.sy = 0; ST.view_dirty = true; return; }
    const ArtIdx::T &t = AX.toc[i];
    if (t.part != PG.part) build_part(PG, t.part);
    view_layout(PG.doc, PG.view);
    int p = para_of(t.off);
    PG.view.sy = p >= 0 ? view_para_y(PG.doc, PG.view, p) - 4 : 0;
    view_clamp(PG.view);
    ST.view_dirty = true;
}
// scrolling on past the end of a part: the next one (or back to the previous one's end)
static bool part_step(int dir)
{
    int parts = (int)AX.starts.size();
    if (!PG.full || AX.id != PG.article) return false;
    int k = PG.part + dir;
    if (k < 0 || k >= parts) return false;
    build_part(PG, k);
    view_layout(PG.doc, PG.view);
    PG.view.sy = dir > 0 ? 0 : 1e9f;
    view_clamp(PG.view);
    ST.view_dirty = true;
    ST.ui_dirty = true;
    return true;
}
static float max_sy() { return std::max(0.0f, PG.view.doc_h - (WR_H - PG.view.top)); }
static void draw_article()
{
    std::string t = PG.article >= 0 ? wd::title(PG.article) : std::string();
    header_bar(t.c_str(), nullptr, gfx::R);
    if (is_saved(PG.article)) { rect(W - 16, 2, 14, 14, C(col::BG)); icon_star(W - 14, 3, C(col::SAVED)); }
    // the contents: where the page is
    int cur = current_section();
    text(6, 28, "Contents", C(col::DIM), gfx::B);
    // how far through the whole article
    float frac = std::min(1.0f, PG.view.sy / std::max(1.0f, max_sy()));
    float done = 0;
    if (AX.id == PG.article && AX.len) {
        uint32_t a = AX.starts[std::min(PG.part, (int)AX.starts.size() - 1)];
        uint32_t e2 = PG.part + 1 < (int)AX.starts.size() ? AX.starts[PG.part + 1] : AX.len;
        done = (a + frac * (e2 - a)) / AX.len;
    }
    char b[24];
    if (AX.starts.size() > 1) snprintf(b, sizeof b, "%d%% \x95 part %d/%d", (int)lroundf(done * 100), PG.part + 1, (int)AX.starts.size());
    else snprintf(b, sizeof b, "%d%%", (int)lroundf(done * 100));
    text_right(W - 6, 28, b, C(col::FAINT), gfx::T);
    int n = (int)AX.toc.size() + 1;   // "(Top)" first
    int keep = ST.sel, keep_top = ST.top;
    ST.sel = ST.toc_focus ? ST.toc_sel : cur + 1;
    ST.top = keep_top;
    list_rows(31, 123, 12, n, [cur](int i, int y, bool sel) {
        const char *nm = i == 0 ? "(Top)" : AX.toc[i - 1].text.c_str();
        int lv = i == 0 ? 2 : AX.toc[i - 1].level;
        bool here = i == cur + 1;
        int x = 8 + std::max(0, lv - 2) * 8;
        if (here && !ST.toc_focus) rect(2, y + 2, 2, 8, C(col::ACCENT));
        text(x, y + 9, nm, C(here || sel ? col::LINK : col::TEXT), lv <= 2 ? gfx::S : gfx::T, W - x - 6);
    });
    if (!ST.toc_focus) ST.sel = keep;
    status(ST.toc_focus ? "; . choose \x95 Enter jumps \x95 Tab back to reading" : "; . scroll \x95 , / links \x95 Enter follows \x95 Tab contents \x95 Esc back");
}
static void draw_list()
{
    header_bar(ST.list ? "Saved articles" : "History", nullptr, gfx::B);
    const std::vector<int> &l = cur_list();
    if (l.empty()) text(8, 40, ST.list ? "Nothing saved yet: Alt+S in an article saves it" : "No articles read yet", C(col::FAINT), gfx::S);
    list_rows(19, 123, 21, (int)l.size(), [&l](int i, int y, bool sel) {
        text(6, y + 10, wd::title(l[i]).c_str(), C(sel ? col::LINK : col::TEXT), gfx::B, W - 14);
        text(6, y + 19, wd::desc(l[i]).c_str(), C(col::DIM), gfx::T, W - 14);
        hline(6, y + 20, W - 12, C(col::LINE));
    });
    status(ST.list ? "Enter opens \x95 Fn+Bksp removes \x95 Esc back" : "Enter opens \x95 Fn+Bksp clears all \x95 Esc back");
}
static void draw_settings()
{
    header_bar("Settings", nullptr, gfx::B);
    const char *L[3] = {"Text size on the CYD", "CYD brightness", "Clear the history"};
    list_rows(19, 123, 16, 3, [&L](int i, int y, bool sel) {
        text(8, y + 11, L[i], C(col::TEXT), gfx::S);
        char b[16];
        if (i == 0) snprintf(b, sizeof b, "%d%%", ST.zoom);
        else if (i == 1) snprintf(b, sizeof b, "%d%%", ST.bright);
        else b[0] = 0;
        if (*b) {
            text_right(W - 18, y + 11, b, C(col::LINK), gfx::B);
            if (sel) { text(W - 70, y + 11, SYM_LEFT, C(col::ACCENT), gfx::S); text_right(W - 6, y + 11, SYM_RIGHT, C(col::ACCENT), gfx::S); }
        }
    });
    status(", / change \x95 Enter on Clear \x95 Esc back");
}
static void draw_about()
{
    header_bar("About", nullptr, gfx::B);
    const wd::Info &in = wd::info();
    char b[96];
    int y = 34;
    text(8, y, in.name.c_str(), C(col::TEXT), gfx::B); y += 14;
    snprintf(b, sizeof b, "%d articles, %d categories", in.articles, in.categories);
    text(8, y, b, C(col::TEXT), gfx::S); y += 13;
    snprintf(b, sizeof b, "Made %s from the Wikipedia dump", in.built.c_str());
    text(8, y, b, C(col::DIM), gfx::S); y += 16;
    text(8, y, "Text: Wikipedia contributors,", C(col::DIM), gfx::T); y += 11;
    text(8, y, "CC BY-SA 4.0. Everything is on the SD card.", C(col::DIM), gfx::T); y += 13;
    snprintf(b, sizeof b, "Free memory: %u KB", (unsigned)(plat::free_ram() / 1024));
    text(8, y, b, C(col::FAINT), gfx::T);
    status("Esc back");
}

// ---------------------------------------------------------------- keys
static bool up(const Event &e) { return e.key == K_SEMI; }
static bool down(const Event &e) { return e.key == K_DOT; }
static bool left(const Event &e) { return e.key == K_COMMA; }
static bool right(const Event &e) { return e.key == K_SLASH; }
static bool esc(const Event &e) { return e.key == K_GRAVE || (e.key == K_BS && e.fn == false && ST.sc != SC_SEARCH && ST.sc != SC_HOME); }
static void move_sel(int n, int d) { if (n <= 0) return; ST.sel = std::max(0, std::min(n - 1, ST.sel + d)); ST.sel_at = plat::ms(); ST.ui_dirty = true; }
static void start_search(char ch)
{
    if (ST.sc != SC_SEARCH) {
        if (ST.sc != SC_HOME) { ST.back.push_back(here()); }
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
    std::string k = wd::search_key(ST.query);
    if (k != ST.hits_for) {
        try {
            ST.hits = wd::search(ST.query, 40);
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
        // the first (or last) one on screen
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
// ---------------------------------------------------------------- Ask: questions answered from the encyclopedia
// The question is typed here; the conversation is the page on the CYD (newest at the bottom), each
// answer with its headline, the sentence it comes from (the answer marked) and where it is from.
static const uint32_t ASK_Q_BG = 0xEAF3FF, ASK_MARK = 0xFFE58A, ASK_SANS_TEXT = 0x202122;
static uint16_t attr_ask(bool bold, bool italic, uint32_t color, int size, uint32_t hilite = 0, bool sans = true)
{
    CharAttr a;
    if (sans) { a.mask |= CA_FAM; a.fam = 1; }
    if (bold) { a.mask |= CA_BOLD; a.bold = true; }
    if (italic) { a.mask |= CA_ITALIC; a.italic = true; }
    if (color) { a.mask |= CA_COLOR; a.color = color; }
    if (size) { a.mask |= CA_SIZE; a.size = (uint16_t)size; }
    if (hilite) { a.mask |= CA_HILITE; a.hilite = hilite; }
    return attrs::intern(a);
}
static void ask_suggestions()
{
    AK.sugg.clear();
    while ((int)AK.sugg.size() < 4) {
        int k = (int)(plat::random32() % (uint32_t)N_TRY);
        if (std::find(AK.sugg.begin(), AK.sugg.end(), k) == AK.sugg.end()) AK.sugg.push_back(k);
    }
}
static void ask_link(WPage &pg, Para &q, int p, const std::string &title, int id, uint16_t at)
{
    int a = (int)q.t.size();
    put(q, title, at);
    pg.links.push_back({p, a, (int)q.t.size(), id, false});
}
// the conversation -> the CYD's page
static void build_ask_page(WPage &pg)
{
    start_page(pg);
    AK.last_q_para = -1;
    Para t = para(S_TITLE);
    put(t, "Ask", 0);
    push_para(pg, t);
    Para d = para(S_SUBTITLE);
    put(d, AK.ready ? "Answers from " + wd::info().name + ", on the SD card. No internet, no AI model." :
                      std::string("The Ask index is not on the SD card: copy wiki/simple/ask to it."), 0);
    push_para(pg, d);
    if (AK.log.empty()) {
        Para b = para(S_BODY);
        put(b, "Type a question on the Cardputer and press Enter. I look for it in the encyclopedia's facts and sentences, "
               "and show the sentence the answer comes from. I can also do sums and convert units.", attr_ask(false, false, 0, 22));
        push_para(pg, b);
        Para h = para(S_H2);
        put(h, "Try asking", 0);
        push_para(pg, h);
        for (size_t i = 0; i < AK.sugg.size(); i++) {
            Para q = para(S_BODY);
            q.pa.mask |= PA_LIST | PA_AFTER;
            q.pa.list = LS_BULLET;
            q.pa.after = 60;
            int p = (int)pg.doc.P.size();
            int a = (int)q.t.size();
            put(q, ASK_TRY[AK.sugg[i]], attr_ask(false, false, LINK_RGB, 24));
            pg.links.push_back({p, a, (int)q.t.size(), -100 - AK.sugg[i], false});   // a tap asks it
            push_para(pg, q);
        }
        end_page(pg);
        return;
    }
    char b[128];
    for (size_t k = 0; k < AK.log.size(); k++) {
        const AskItem &it = AK.log[k];
        // the question, on the right
        Para qp = para(S_BODY);
        qp.pa.mask |= PA_ALIGN | PA_INDL | PA_BEFORE | PA_AFTER;
        qp.pa.align = AL_RIGHT;
        qp.pa.ind_l = 1100;
        qp.pa.before = k ? 260 : 120;
        qp.pa.after = 100;
        put(qp, " " + it.q + " ", attr_ask(false, false, 0x1B3A6B, 24, ASK_Q_BG));
        AK.last_q_para = (int)pg.doc.P.size();
        push_para(pg, qp);
        if (!it.done) {
            Para w = para(S_BODY);
            put(w, "Thinking\x85", attr_ask(false, true, 0x72777D, 22));
            push_para(pg, w);
            continue;
        }
        const ask::Answer &a = it.a;
        bool unsure = (a.kind == ask::K_SENTENCE && a.conf < 50) || a.kind == ask::K_NONE;
        // what the answer is, and the answer in a few words
        if (!a.label.empty() && a.kind != ask::K_DEFINE) {
            Para l = para(S_BODY);
            l.pa.mask |= PA_AFTER;
            l.pa.after = 0;
            std::string up;
            for (char c : a.label) up += (char)toupper((unsigned char)c);
            put(l, up, attr_ask(true, false, 0x72777D, 17));
            push_para(pg, l);
        }
        if (!a.headline.empty()) {
            Para h = para(S_BODY);
            h.pa.mask |= PA_AFTER;
            h.pa.after = 60;
            if (a.kind == ask::K_DEFINE) put(h, a.headline, attr_ask(false, false, 0x000000, 36, 0, false));
            else put(h, a.headline, attr_ask(true, false, 0x000000, unsure ? 28 : 34));
            push_para(pg, h);
            if (a.kind == ask::K_DEFINE && !a.label.empty() && a.text.compare(0, std::min<size_t>(a.label.size(), 25), a.label.substr(0, 25)) != 0) {
                Para s = para(S_BODY);
                s.pa.mask |= PA_AFTER;
                s.pa.after = 60;
                put(s, a.label, attr_ask(false, true, 0x54595D, 20));
                push_para(pg, s);
            }
        }
        if (unsure && a.kind != ask::K_NONE) {
            Para n = para(S_BODY);
            n.pa.mask |= PA_AFTER;
            n.pa.after = 40;
            put(n, "I'm not sure. This is the closest I found:", attr_ask(false, true, 0xB32424, 19));
            push_para(pg, n);
        }
        // the sentence, the answer marked in it
        Para s = para(S_BODY);
        s.pa.mask |= PA_AFTER;
        s.pa.after = 60;
        uint16_t plain = attr_ask(false, false, ASK_SANS_TEXT, 22);
        if (a.hl_a >= 0 && a.hl_b <= (int)a.text.size() && a.hl_a < a.hl_b) {
            put(s, a.text.substr(0, a.hl_a), plain);
            put(s, a.text.substr(a.hl_a, a.hl_b - a.hl_a), attr_ask(true, false, ASK_SANS_TEXT, 22, ASK_MARK));
            put(s, a.text.substr(a.hl_b), plain);
        } else put(s, a.text, plain);
        push_para(pg, s);
        // where it is from
        if (a.article >= 0 || !a.also.empty()) {
            Para f = para(S_FOOTER);
            int p = (int)pg.doc.P.size();
            uint16_t dim = attr_ask(false, false, 0x72777D, 18), lk = attr_ask(false, false, LINK_RGB, 18);
            if (a.article >= 0) {
                put(f, "From ", dim);
                ask_link(pg, f, p, wd::title(a.article), a.article, attr_ask(true, false, LINK_RGB, 18));
            }
            int shown = 0;
            for (int x : a.also) {
                if (shown >= 3) break;
                put(f, shown ? " \x95 " : (a.article >= 0 ? "   See also: " : "See: "), dim);
                ask_link(pg, f, p, wd::title(x), x, lk);
                shown++;
            }
            if (a.ms) { snprintf(b, sizeof b, "   %.1f s", a.ms / 1000.0f); put(f, b, attr_ask(false, false, 0xA2A9B1, 16)); }
            push_para(pg, f);
        }
    }
    end_page(pg);
    AK.scroll_last = true;
}
static void show_ask(bool push)
{
    if (push && ST.sc != SC_ASK) { ST.back.push_back(here()); if (ST.back.size() > 40) ST.back.erase(ST.back.begin()); }
    ST.sc = SC_ASK;
    AK.list = false;
    AK.sel = 0;
    if (AK.sugg.empty()) ask_suggestions();
    build_ask_page(PG);
    ST.ui_dirty = true;
}
static void ask_submit(const std::string &q)
{
    std::string s = q;
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.empty() || AK.busy) return;
    AskItem it;
    it.q = s;
    AK.log.push_back(it);
    if (AK.log.size() > 8) AK.log.erase(AK.log.begin());
    AK.past.erase(std::remove(AK.past.begin(), AK.past.end(), s), AK.past.end());
    AK.past.insert(AK.past.begin(), s);
    if (AK.past.size() > 30) AK.past.resize(30);
    AK.q.clear();
    AK.recall = -1;
    AK.list = false;
    AK.pending = true;
    AK.step = "Reading the question";
    AK.steps = 0;
    build_ask_page(PG);
    ST.ui_dirty = true;
}
static void ask_step(const char *what)
{
    AK.step = what;
    AK.steps++;
    ST.ui_dirty = true;
    plat::present();
}
static void ask_run()
{
    AK.pending = false;
    AK.busy = true;
    sync_cyd();
    plat::present();
    AskItem &it = AK.log.back();
    try {
        it.a = ask::answer(it.q, AK.ctx, ask_step);
    } catch (const std::bad_alloc &) {
        it.a = ask::Answer();
        it.a.kind = ask::K_NONE;
        it.a.text = "That question needed more memory than the Cardputer has free. Try it in fewer words.";
    }
    it.done = true;
    AK.busy = false;
    printf("[ask] \"%s\" -> %s (%u ms, %u KB free)\n", it.q.c_str(), it.a.headline.c_str(), (unsigned)it.a.ms, (unsigned)(plat::free_ram() / 1024));
    save_state();
    build_ask_page(PG);
    ST.ui_dirty = true;
}
// the articles the last answer points at
static std::vector<int> ask_sources()
{
    std::vector<int> v;
    if (AK.log.empty() || !AK.log.back().done) return v;
    const ask::Answer &a = AK.log.back().a;
    if (a.article >= 0) v.push_back(a.article);
    for (int x : a.also) if (std::find(v.begin(), v.end(), x) == v.end()) v.push_back(x);
    return v;
}
static std::vector<std::string> wrap(const std::string &s, int font, int maxw, int max_lines)
{
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size() && (int)out.size() < max_lines) {
        while (i < s.size() && s[i] == ' ') i++;
        size_t best = i, j = i;
        while (j <= s.size()) {
            if (j == s.size() || s[j] == ' ') {
                if (textn_w(s.c_str() + i, (int)(j - i), font) > maxw) break;
                best = j;
            }
            j++;
        }
        if (best == i) {   // one long word: as much as fits
            best = i + 1;
            while (best < s.size() && textn_w(s.c_str() + i, (int)(best - i + 1), font) <= maxw) best++;
        }
        std::string line = s.substr(i, best - i);
        if ((int)out.size() == max_lines - 1 && best < s.size()) line = fit((line + " " + s.substr(best)).c_str(), maxw, font);
        out.push_back(line);
        i = best;
    }
    return out;
}
static void icon_ask(int x, int y, uint16_t c, uint16_t bg)
{
    round_rect(x, y, 15, 11, c, c);
    tri(x + 3, y + 10, x + 7, y + 10, x + 3, y + 14, c);
    text_center(x + 7, y + 9, "?", bg, gfx::B);
}
static void draw_ask()
{
    rect(0, 0, W, 18, C(col::BG));
    icon_ask(5, 2, C(col::ACCENT), C(col::BG));
    text(26, 13, "Ask", C(col::TEXT), gfx::R);
    text(27, 13, "Ask", C(col::TEXT), gfx::R);
    text_right(W - 4, 12, AK.ready ? "offline \x95 Simple Wikipedia" : "no Ask index on the card", C(AK.ready ? col::FAINT : col::WARN), gfx::T);
    hline(0, 18, W, C(col::LINE));
    const int y0 = 20, y1 = 104;
    if (AK.busy || AK.pending) {
        int dots = (int)(plat::ms() / 300) % 4;
        std::string t = std::string("Thinking") + std::string(dots, '.');
        text(10, 46, t.c_str(), C(col::TEXT), gfx::B);
        text(10, 62, AK.step.c_str(), C(col::DIM), gfx::T, W - 20);
        rect(10, 70, W - 20, 3, C(col::LINE));
        rect(10, 70, (W - 20) * std::min(AK.steps + 1, 8) / 8, 3, C(col::ACCENT));
        if (!AK.log.empty()) text(10, 92, fit(("\x93" + AK.log.back().q + "\x94").c_str(), W - 20, gfx::T), C(col::FAINT), gfx::T);
    } else if (AK.list) {
        std::vector<int> v = ask_sources();
        int keep = ST.sel, keep_top = ST.top;
        ST.sel = AK.sel;
        list_rows(y0, y1 + 1, 21, (int)v.size(), [&v](int i, int y, bool sel) {
            text(6, y + 10, wd::title(v[i]).c_str(), C(sel ? col::LINK : col::TEXT), gfx::B, W - 14);
            text(6, y + 19, wd::desc(v[i]).c_str(), C(col::DIM), gfx::T, W - 14);
            hline(6, y + 20, W - 12, C(col::LINE));
        });
        AK.sel = ST.sel;
        ST.sel = keep; ST.top = keep_top;
    } else if (!AK.log.empty() && AK.log.back().done) {
        const ask::Answer &a = AK.log.back().a;
        int y = y0 + 1;
        bool unsure = (a.kind == ask::K_SENTENCE && a.conf < 50) || a.kind == ask::K_NONE;
        std::string label = a.kind == ask::K_DEFINE ? std::string() : a.label;
        if (unsure && a.kind != ask::K_NONE) label = "Not sure \x95 closest found";
        if (!label.empty()) {
            std::string up;
            for (char c : label) up += (char)toupper((unsigned char)c);
            text(8, y + 8, up.c_str(), C(unsure ? col::WARN : col::FAINT), gfx::T, W - 16);
            y += 10;
        }
        int text_lines = 6;
        if (!a.headline.empty()) {
            std::vector<std::string> hl = wrap(a.headline, gfx::B, W - 16, 2);
            for (auto &l : hl) { text(8, y + 12, l.c_str(), C(col::TEXT), gfx::B); text(9, y + 12, l.c_str(), C(col::TEXT), gfx::B); y += 14; }
            y += 2;
            text_lines = 4 - (int)hl.size() + 1;
        }
        int src_h = a.article >= 0 ? 11 : 0;
        int room = (y1 - src_h - y) / 11;
        std::vector<std::string> tl = wrap(a.text, gfx::T, W - 16, std::max(1, std::min(room, text_lines + 2)));
        for (auto &l : tl) { text(8, y + 9, l.c_str(), C(col::DIM), gfx::T); y += 11; }
        if (a.article >= 0) {
            std::string s = "\x97 " + wd::title(a.article);
            text(8, y1 - 2, s.c_str(), C(col::LINK), gfx::T, W - 70);
            char b[24];
            snprintf(b, sizeof b, "%.1f s", a.ms / 1000.0f);
            text_right(W - 8, y1 - 2, b, C(col::BORDER), gfx::T);
        }
    } else {
        text(8, y0 + 12, "Ask anything. I answer from the", C(col::DIM), gfx::T);
        text(8, y0 + 23, "encyclopedia on the card, offline.", C(col::DIM), gfx::T);
        for (size_t i = 0; i < AK.sugg.size(); i++) {
            int y = y0 + 30 + (int)i * 13;
            bool sel = (int)i == AK.sugg_sel;
            if (sel) { rect(0, y, W, 13, C(col::SEL)); rect(0, y, 2, 13, C(col::SEL_EDGE)); }
            text(10, y + 10, ASK_TRY[AK.sugg[i]], C(sel ? col::LINK : col::TEXT), gfx::S, W - 20);
        }
    }
    // the question box
    bool focus = !AK.list && !AK.busy;
    round_rect(4, 106, W - 8, 16, C(col::BG), C(focus ? col::ACCENT : col::BORDER));
    if (focus) round_rect(5, 107, W - 10, 14, C(col::BG), C(col::ACCENT));
    if (AK.q.empty()) text(10, 118, AK.busy ? "" : "Ask a question\x85", C(col::FAINT), gfx::S);
    else {
        const char *s = AK.q.c_str();
        while (text_w(s, gfx::S) > W - 24) s++;
        int x = text(10, 118, s, C(col::TEXT), gfx::S);
        if (focus && (plat::ms() / 500) % 2 == 0) vline(x + 1, 109, 10, C(col::TEXT));
    }
    if (AK.q.empty() && focus && (plat::ms() / 500) % 2 == 0) vline(9, 109, 10, C(col::TEXT));
    if (AK.busy) status("Looking it up in the encyclopedia\x85");
    else if (AK.list) status("Enter reads it \x95 ; . choose \x95 Tab or Esc back");
    else if (!AK.log.empty()) status("Enter asks \x95 Tab: sources \x95 Fn+; . earlier questions");
    else status("Type, Enter asks \x95 Fn+; . choose a suggestion");
}
static void ask_key(const Event &e)
{
    if (AK.busy || AK.pending) return;
    if (AK.list) {
        std::vector<int> v = ask_sources();
        if (e.key == K_TAB || e.key == K_GRAVE) { AK.list = false; return; }
        if (up(e)) { AK.sel = std::max(0, AK.sel - 1); return; }
        if (down(e)) { AK.sel = std::min((int)v.size() - 1, AK.sel + 1); return; }
        if (e.key == K_LBRACKET) { scroll_by(-120); return; }
        if (e.key == K_RBRACKET) { scroll_by(120); return; }
        if (e.key == K_ENTER) { if (AK.sel < (int)v.size()) open_article(v[AK.sel]); return; }
        if (e.ch && !e.ctrl && !e.alt && isalnum((unsigned char)e.ch)) { AK.list = false; AK.q += e.ch; return; }
        return;
    }
    if (e.key == K_TAB) { if (!ask_sources().empty()) { AK.list = true; AK.sel = 0; } else notify("No sources yet: ask a question first"); return; }
    if (e.key == K_ENTER) {
        if (!AK.q.empty()) ask_submit(AK.q);
        else if (AK.log.empty() && AK.sugg_sel >= 0) ask_submit(ASK_TRY[AK.sugg[AK.sugg_sel]]);
        else if (!AK.log.empty() && AK.log.back().a.article >= 0) open_article(AK.log.back().a.article);
        return;
    }
    if (e.key == K_GRAVE && !e.fn) {
        if (!AK.q.empty()) { AK.q.clear(); AK.recall = -1; return; }
#ifndef ASK_APP
        go_back();
#endif
        return;
    }
    if (e.key == K_BS) {
        if (e.fn) AK.q.clear();
        else if (!AK.q.empty()) AK.q.pop_back();
        return;
    }
    // Fn+; Fn+.: the suggestions, or the questions asked before
    if (e.fn && (e.key == K_SEMI || e.key == K_DOT)) {
        int d = e.key == K_SEMI ? -1 : 1;
        if (AK.log.empty() && AK.q.empty()) {
            AK.sugg_sel = std::max(0, std::min((int)AK.sugg.size() - 1, AK.sugg_sel + d));
            return;
        }
        if (AK.past.empty()) return;
        AK.recall = std::max(-1, std::min((int)AK.past.size() - 1, AK.recall - d));
        AK.q = AK.recall >= 0 ? AK.past[AK.recall] : std::string();
        return;
    }
    if (e.fn && (e.key == K_COMMA || e.key == K_SLASH)) { scroll_by(e.key == K_COMMA ? -120 : 120); return; }
    if (e.alt && e.key == K_R) {
        // something to read: a random article, told about
        for (int k = 0; k < 30; k++) {
            int id = (int)(plat::random32() % (uint32_t)wd::count());
            if (wd::desc(id).size() > 25) { ask_submit("Tell me about " + wd::title(id)); return; }
        }
        return;
    }
    if (e.ch && !e.ctrl && !e.alt && (uint8_t)e.ch >= 0x20 && AK.q.size() < 160) { AK.q += e.ch; AK.recall = -1; return; }
}

static void follow(const Link &l)
{
    if (!l.cat && l.target <= -100) { int k = -100 - l.target; if (k < N_TRY) ask_submit(ASK_TRY[k]); return; }
    if (l.cat) open_cat(l.target);
    else open_article(l.target);
}
static void open_selected()
{
    switch (ST.sc) {
        case SC_HOME:
            switch (ST.sel) {
                case 0: show_ask(); break;
                case 1: open_cat(0); break;
                case 2: random_article(); break;
                case 3: go_screen(SC_LIST); ST.list = 0; ST.want_preview = -1; break;
                case 4: go_screen(SC_LIST); ST.list = 1; ST.want_preview = -1; break;
                case 5: go_screen(SC_SETTINGS); break;
                case 6: go_screen(SC_ABOUT); break;
            }
            break;
        case SC_SEARCH:
            if (!ST.hits.empty()) open_article(ST.hits[std::min(ST.sel, (int)ST.hits.size() - 1)].id);
            break;
        case SC_BROWSE: {
            int id;
            bool is_cat;
            std::string name, detail;
            if (browse_item(ST.sel, &id, &is_cat, &name, &detail)) { if (is_cat) open_cat(id); else open_article(id); }
            break;
        }
        case SC_LIST: {
            const std::vector<int> &l = cur_list();
            if (ST.sel < (int)l.size()) open_article(l[ST.sel]);
            break;
        }
        default: break;
    }
}
namespace wiki {
void key(const Event &e)
{
    ST.ui_dirty = true;
    if (e.key == K_G0) return;
#ifdef ASK_APP
    if (e.key == K_OPT) { ST.back.clear(); show_ask(false); return; }
#else
    if (e.key == K_OPT) { show_home(); return; }
#endif
    if (ST.sc == SC_ASK && !(e.ctrl && (e.key == K_EQUAL || e.key == K_MINUS))) { ask_key(e); return; }
    // anywhere: zoom, random, save
    if (e.ctrl && (e.key == K_EQUAL || e.key == K_MINUS)) {
        ST.zoom = std::max(50, std::min(200, ST.zoom + (e.key == K_EQUAL ? 10 : -10)));
        save_state();
        ST.view_dirty = true;
        notify("Text size " + std::to_string(ST.zoom) + "%", 900);
        return;
    }
    if (e.alt && e.key == K_R) { random_article(); return; }
    if (e.alt && e.key == K_S && ST.sc == SC_ARTICLE && PG.article >= 0) {
        int id = PG.article;
        if (is_saved(id)) { ST.saved.erase(std::remove(ST.saved.begin(), ST.saved.end(), id), ST.saved.end()); notify("Removed from saved articles"); }
        else { ST.saved.insert(ST.saved.begin(), id); notify("Saved: Opt > Saved articles"); }
        save_state();
        return;
    }
    switch (ST.sc) {
        case SC_HOME:
            if (up(e)) { move_sel(N_HOME, -1); return; }
            if (down(e)) { move_sel(N_HOME, 1); return; }
            if (e.key == K_ENTER) { open_selected(); return; }
            if (e.ch && e.ch != '`' && !e.ctrl && !e.alt && (isalnum((unsigned char)e.ch))) { start_search(e.ch); return; }
            return;
        case SC_SEARCH:
            if (e.key == K_GRAVE) { go_back(); return; }
            if (up(e) || (e.fn && e.key == K_SEMI)) { move_sel((int)ST.hits.size(), -1); return; }
            if (down(e) || (e.fn && e.key == K_DOT)) { move_sel((int)ST.hits.size(), 1); return; }
            if (e.key == K_ENTER) { if (ST.typed_at) run_search(); open_selected(); return; }
            if (e.key == K_BS) { if (!ST.query.empty()) { ST.query.pop_back(); ST.typed_at = plat::ms(); } if (ST.query.empty()) go_back(); return; }
            if (e.ch && !e.ctrl && !e.alt && e.ch != ';' && e.ch != '.' && e.ch != ',' && e.ch != '/') { start_search(e.ch); return; }
            return;
        case SC_BROWSE:
            if (esc(e)) { go_back(); return; }
            if (up(e)) { move_sel(browse_count(), -1); return; }
            if (down(e)) { move_sel(browse_count(), 1); return; }
            if (e.key == K_LBRACKET) { move_sel(browse_count(), -7); return; }
            if (e.key == K_RBRACKET) { move_sel(browse_count(), 7); return; }
            if (e.key == K_ENTER) { open_selected(); return; }
            if (e.ch && isalnum((unsigned char)e.ch) && !e.ctrl && !e.alt) { start_search(e.ch); return; }
            return;
        case SC_ARTICLE: {
            float line = 14 * ST.zoom / 100.0f * 1.4f, pagepx = WR_H - PG.view.top - 30;
            if (e.key == K_TAB) { ST.toc_focus = !ST.toc_focus; ST.toc_sel = std::max(0, current_section() + 1); return; }
            if (ST.toc_focus) {
                if (esc(e)) { ST.toc_focus = false; return; }
                if (up(e)) { ST.toc_sel = std::max(0, ST.toc_sel - 1); return; }
                if (down(e)) { ST.toc_sel = std::min((int)AX.toc.size(), ST.toc_sel + 1); return; }
                if (e.key == K_ENTER) {
                    jump_section(ST.toc_sel - 1);
                    ST.toc_focus = false;
                    return;
                }
                return;
            }
            if (esc(e)) { go_back(); return; }
            view_layout(PG.doc, PG.view);
            bool at_top = PG.view.sy <= 0.5f, at_end = PG.view.sy >= max_sy() - 0.5f;
            if (up(e)) { if (at_top && part_step(-1)) return; scroll_by(-line * 2); return; }
            if (down(e)) { if (at_end && part_step(1)) return; scroll_by(line * 2); return; }
            if (e.key == K_LBRACKET) { if (at_top && part_step(-1)) return; scroll_by(-pagepx); return; }
            if (e.key == K_RBRACKET || e.key == K_SPACE) { if (at_end && part_step(1)) return; scroll_by(pagepx); return; }
            if (e.fn && e.key == K_MINUS) { jump_section(-1); return; }
            if (e.fn && e.key == K_EQUAL) { if (AX.starts.size() > 1 && PG.part + 1 < (int)AX.starts.size()) build_part(PG, (int)AX.starts.size() - 1); view_layout(PG.doc, PG.view); PG.view.sy = 1e9f; view_clamp(PG.view); ST.view_dirty = true; return; }
            if (left(e)) { link_step(-1); return; }
            if (right(e)) { link_step(1); return; }
            if (e.key == K_ENTER) { if (PG.focus >= 0 && PG.focus < (int)PG.links.size()) follow(PG.links[PG.focus]); else link_step(1); return; }
            if (e.ch && isalnum((unsigned char)e.ch) && !e.ctrl && !e.alt) { start_search(e.ch); return; }
            return;
        }
        case SC_LIST: {
            std::vector<int> &l = ST.list ? ST.saved : ST.history;
            if (esc(e)) { go_back(); return; }
            if (up(e)) { move_sel((int)l.size(), -1); return; }
            if (down(e)) { move_sel((int)l.size(), 1); return; }
            if (e.key == K_ENTER) { open_selected(); return; }
            if (e.fn && e.key == K_BS) {
                if (ST.list && ST.sel < (int)l.size()) l.erase(l.begin() + ST.sel);
                else if (!ST.list) l.clear();
                save_state();
                ST.want_preview = -1;
                return;
            }
            return;
        }
        case SC_SETTINGS: {
            if (esc(e)) { go_back(); return; }
            if (up(e)) { move_sel(3, -1); return; }
            if (down(e)) { move_sel(3, 1); return; }
            int d = left(e) ? -1 : right(e) ? 1 : 0;
            if (d && ST.sel == 0) { ST.zoom = std::max(50, std::min(200, ST.zoom + d * 10)); ST.view_dirty = true; save_state(); }
            if (d && ST.sel == 1) { ST.bright = std::max(10, std::min(100, ST.bright + d * 10)); uint8_t b = (uint8_t)(ST.bright * 255 / 100); plat::send(W_BRIGHT, &b, 1); plat::brightness(ST.bright); save_state(); }
            if (e.key == K_ENTER && ST.sel == 2) { ST.history.clear(); save_state(); notify("History cleared"); }
            return;
        }
        case SC_ABOUT:
            if (esc(e) || e.key == K_ENTER) go_back();
            return;
        case SC_ASK:
            ask_key(e);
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
            float want = ST.t_sy0 - (y - ST.t_y0);
            view_layout(PG.doc, PG.view);
            // pulled well past either end of a part: the next / previous part
            if (ST.sc == SC_ARTICLE && want > max_sy() + 60 && part_step(1)) { ST.t_sy0 = 0; ST.t_y0 = y; return; }
            if (ST.sc == SC_ARTICLE && want < -60 && part_step(-1)) { ST.t_sy0 = PG.view.sy; ST.t_y0 = y; return; }
            PG.view.sy = want;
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
        if (!view_hit(PG.doc, PG.view, ST.t_x0, ST.t_y0, &p)) return;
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
        // a tap on a preview: open it
        if (!PG.full && PG.article >= 0) open_article(PG.article);
    }
}

// ---------------------------------------------------------------- start and time
void init()
{
    ST.dir = std::string(plat::root()) + "/wiki/simple";
    ST.have_data = wd::open(ST.dir);
    AK.ready = ST.have_data && ask::open(ST.dir);
    load_state();
    plat::brightness(ST.bright);
#ifdef ASK_APP
    show_ask(false);
#else
    show_home();
#endif
    if (!ST.have_data) notify("No encyclopedia found in /wiki/simple", 6000);
}
void tick()
{
    uint32_t now = plat::ms();
    if (ST.msg_until && (int32_t)(now - ST.msg_until) > 0) { ST.msg.clear(); ST.msg_until = 0; ST.ui_dirty = true; }
    if (ST.sc == SC_ASK && AK.pending) ask_run();
    // search a moment after the typing stops
    if (ST.sc == SC_SEARCH && ST.typed_at && now - ST.typed_at > 180) run_search();
    // the preview of what is chosen, once the choice rests
    if ((ST.sc == SC_SEARCH || ST.sc == SC_BROWSE || ST.sc == SC_LIST) && now - ST.sel_at > 220) {
        int want = -1;
        bool cat = false;
        if (ST.sc == SC_SEARCH && ST.sel < (int)ST.hits.size()) want = ST.hits[ST.sel].id;
        else if (ST.sc == SC_LIST && ST.sel < (int)cur_list().size()) want = cur_list()[ST.sel];
        else if (ST.sc == SC_BROWSE) {
            int id; bool ic; std::string nm, dt;
            if (browse_item(ST.sel, &id, &ic, &nm, &dt)) { want = id; cat = ic; }
        }
        int key = cat ? -1000 - want : want;
        if (want >= 0 && key != ST.want_preview) {
            ST.want_preview = key;
            if (cat) {
                wd::Cat c;
                std::vector<std::pair<int, std::string>> a;
                if (wd::cat(want, c)) { wd::cat_articles(c, 0, std::min(c.n_art, 40), a); build_category_page(PG, c, a); }
            } else build_preview(PG, want);
        }
    }
    sync_cyd();
    static uint32_t ping_at, blink_at;
    if (now - ping_at > 500) { ping_at = now; plat::send(W_PING, nullptr, 0); }
    if ((ST.sc == SC_HOME || ST.sc == SC_SEARCH || ST.sc == SC_ASK) && now - blink_at > 500) { blink_at = now; ST.ui_dirty = true; }
}
void before_home() { save_state(); }
bool screen_dirty() { return ST.ui_dirty; }
void draw()
{
    clear(C(col::BG));
    switch (ST.sc) {
        case SC_HOME: draw_home(); break;
        case SC_SEARCH: draw_search(); break;
        case SC_BROWSE: draw_browse(); break;
        case SC_ARTICLE: draw_article(); break;
        case SC_LIST: draw_list(); break;
        case SC_SETTINGS: draw_settings(); break;
        case SC_ABOUT: draw_about(); break;
        case SC_ASK: draw_ask(); break;
    }
    ST.ui_dirty = false;
}
}  // namespace wiki
