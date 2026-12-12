// MicroKnowledge: the five apps. Encyclopedia, Notes, Learn, Reference, Flashcards, and the pages
// they share: the reader (a document on the CYD, its contents on the Cardputer), the note editor
// (you type below, the note shows formatted above) and a study session.
#include "kn_core.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <time.h>
#include <algorithm>

namespace kn {

using namespace kbd;
static const char *APP_NAME[KA_COUNT] = {"MicroKnowledge", "Encyclopedia", "Notes", "Learn", "Reference", "Flashcards"};
static const char *STAR = "\xE2\x98\x85", *CHECK = "\xE2\x9C\x93", *PLUS = "+", *DOT = "\xC2\xB7", *ARROW = "\xE2\x96\xB8";

static std::string itos(long n) { char b[24]; snprintf(b, sizeof b, "%ld", n); return b; }
static std::string plural(long n, const char *one, const char *many) { return (n == 1 ? std::string("1 ") + one : lib::thousands(n) + " " + many); }
static std::string date_of(uint32_t t)
{
    if (!t) return "";
    time_t tt = t;
    struct tm tm;
    gmtime_r(&tt, &tm);
    static const char *M[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char b[24];
    snprintf(b, sizeof b, "%d %s", tm.tm_mday, M[tm.tm_mon]);
    return b;
}
static std::string kind_of(const std::string &key)
{
    if (!key.compare(0, 2, "w:")) return "Encyclopedia";
    if (!key.compare(0, 2, "r:")) return "Reference";
    if (!key.compare(0, 2, "l:")) return "Lesson";
    if (!key.compare(0, 2, "n:")) return "Note";
    if (!key.compare(0, 2, "d:")) return "Deck";
    return "";
}

// ================================================================ the reader
struct Reader : Page {
    std::string id_key, title, sub, crumb;
    std::string md;
    std::vector<lib::Section> secs;
    uint32_t top_off = 0, anchor = 0;
    int pct = 0;
    uint8_t fl = 0;
    bool loaded = false;

    virtual bool load() = 0;
    virtual void add_actions(ListPage *m) { (void)m; }
    virtual bool own_key(const Event &e) { (void)e; return false; }
    virtual std::string cyd_right_text() { return ""; }
    virtual std::string foot() { return "; . scroll   , / links   Tab contents"; }
    virtual void release() {}

    void ensure()
    {
        if (loaded) return;
        loaded = load();
        if (!loaded) { md = "# Can't open this\n\nIt may have been moved or deleted from the SD card.\n"; title = "Can't open this"; secs.clear(); }
    }
    void show() override
    {
        bool fresh = !loaded;
        ensure();
        cyd_title(app, crumb, cyd_right_text());
        uint32_t a = fresh ? (anchor ? anchor : top_off) : std::max<uint32_t>(top_off, 1);
        cyd_doc(md, KV_DOC, a);
        cyd_cmd(KC_REPORT);
        if (anchor) top_off = anchor;
        anchor = 0;
    }
    void save_place() { if (!id_key.empty() && loaded) lib::set_place(id_key, pct >= 99 ? 0 : top_off); }
    void cover(bool light) override
    {
        save_place();
        if (!light) { md.clear(); md.shrink_to_fit(); loaded = false; release(); }
    }
    void close() override { save_place(); }
    void pos(uint32_t off, int p, uint8_t f) override { top_off = off, pct = p, fl = f; redraw(); }
    int current_sec() const
    {
        int c = -1;
        for (size_t i = 0; i < secs.size(); i++) if (secs[i].off <= top_off + 2) c = (int)i;
        return c;
    }
    void open_menu()
    {
        ListPage *m = menu_page("Contents");
        bool fav = lib::is_fav(id_key);
        std::string k = id_key, t = title;
        add_act(m, fav ? "Remove from saved" : "Save", [k, t]() { lib::toggle_fav(k, t); toast(lib::is_fav(k) ? "Saved" : "Removed from saved"); }, fav ? STAR : "");
        add_actions(m);
        add_act(m, "Back to the top", []() { cyd_cmd(KC_TOP); });
        if (!secs.empty()) {
            Item h;
            h.head = true;
            h.title = "Contents";
            m->items.push_back(h);
            int cur = current_sec();
            for (size_t i = 0; i < secs.size(); i++) {
                Item it;
                it.title = std::string(secs[i].level > 2 ? "    " : "") + secs[i].title;
                it.n = (int)secs[i].off;
                it.key = "sec";
                uint32_t off = secs[i].off;
                it.act = [off]() { cyd_cmd(KC_ANCHOR, (int32_t)std::max<uint32_t>(off, 1)); };
                m->items.push_back(it);
                if ((int)i == cur) m->sel = (int)m->items.size() - 1;
            }
        }
        m->on_sel = [](const Item &it) { if (it.key == "sec") cyd_cmd(KC_ANCHOR, std::max(it.n, 1)); };
        m->hint = "Enter go   ` back";
        push(m, true);
    }
    void key(const Event &e) override
    {
        if (own_key(e)) return;
        if (e.key == K_TAB) { open_menu(); return; }
        if (e.key == K_LBRACKET || e.nav == N_PGUP) { cyd_cmd(KC_PAGE, -1); return; }
        if (e.key == K_RBRACKET || e.nav == N_PGDN || e.key == K_SPACE) { cyd_cmd(KC_PAGE, 1); return; }
        switch (e.nav) {
            case N_UP: cyd_cmd(KC_SCROLL, -44); return;
            case N_DOWN: cyd_cmd(KC_SCROLL, 44); return;
            case N_LEFT: cyd_cmd(KC_LINK, -1); return;
            case N_RIGHT: cyd_cmd(KC_LINK, 1); return;
            case N_OK: if (fl & KP_PICKED) cyd_cmd(KC_FOLLOW); else cyd_cmd(KC_PAGE, 1); return;
            case N_BACK:
                if (fl & KP_PICKED) { cyd_cmd(KC_UNPICK); fl &= ~KP_PICKED; redraw(); return; }
                pop();
                return;
            default: break;
        }
        if (e.ctrl) return;
        if (e.key == K_F) { lib::toggle_fav(id_key, title); toast(lib::is_fav(id_key) ? "Saved" : "Removed from saved"); }
        else if (e.key == K_T) cyd_cmd(KC_TOP);
    }
    void draw(Gfx &g) override
    {
        std::string r = itos(pct) + "%";
        if (lib::is_fav(id_key)) r = std::string(STAR) + "  " + r;
        draw_head(g, APP_NAME[app], r);
        kui::text_fit(g, MX, 20, title.c_str(), afont::HEAD_S, th::TEXT, W - 2 * MX);
        int y = 38;
        if (!sub.empty()) { kui::text_fit(g, MX, y, sub.c_str(), afont::SMALL, th::DIM, W - 2 * MX); y += 16; }
        kui::progress(g, MX, y + 2, W - 2 * MX, pct, th::DIM);
        y += 8;
        int cur = current_sec();
        int rows = (FOOT_Y - 2 - y) / 14;
        if (!secs.empty() && rows > 0) {
            int first = std::max(0, std::min(cur - 1, (int)secs.size() - rows));
            for (int i = 0; i < rows && first + i < (int)secs.size(); i++) {
                const lib::Section &s = secs[first + i];
                bool on = first + i == cur;
                int x = MX + (s.level > 2 ? 10 : 0);
                if (on) kui::text(g, MX - 2, y + i * 14, ARROW, afont::SMALL, th::TEXT);
                kui::text_fit(g, x + 8, y + i * 14, s.title.c_str(), afont::SMALL, on ? th::TEXT : th::FAINT, W - MX - x - 10);
            }
        } else if (rows > 0) {
            kui::para(g, MX, y, W - 2 * MX, "; . scroll the page above, [ ] a page at a time. , / pick a link, Enter follows it.", afont::SMALL, th::FAINT, 14, rows);
        }
        draw_foot(g, (fl & KP_PICKED) ? "Enter follow the link   ` unpick" : foot());
    }
};

struct WikiReader : Reader {
    int id;
    std::vector<int> targets, cats;
    explicit WikiReader(int i) : id(i)
    {
        app = KA_WIKI;
        id_key = "w:" + itos(i);
        top_off = lib::place(id_key);
        crumb = lib::wiki_name();
    }
    bool load() override
    {
        lib::WikiDoc d;
        if (!lib::wiki_doc(id, d, false)) return false;
        md = std::move(d.md);
        secs = std::move(d.secs);
        targets = std::move(d.targets);
        cats = std::move(d.cats);
        title = d.title;
        sub = d.desc;
        lib::visited(id_key, title);
        return true;
    }
    void release() override { targets.clear(); targets.shrink_to_fit(); }
    void follow(const std::string &k) override
    {
        if (!k.empty() && isdigit((unsigned char)k[0])) {
            ensure();
            size_t n = (size_t)atoi(k.c_str());
            if (n < targets.size()) push(new WikiReader(targets[n]));
            return;
        }
        open_key(k);
    }
    void add_actions(ListPage *m) override;
    bool own_key(const Event &e) override;
    std::string foot() override { return "; . scroll  , / links  Tab more  R related"; }
};

static std::string read_rel(const char *dir, const std::string &p)
{
    std::string t;
    lib::read_file(lib::path(dir) + p, t, 200 * 1024);
    return t;
}

struct RefReader : Reader {
    std::string path;
    RefReader(const std::string &p, uint32_t at) : path(p)
    {
        app = KA_REF;
        id_key = "r:" + p;
        top_off = lib::place(id_key);
        anchor = at;
        int g = lib::guide_of(p);
        crumb = g >= 0 ? lib::guides()[g].shelf : "";
    }
    bool load() override
    {
        if (!lib::read_file(lib::path("/knowledge/reference/") + path, md, 200 * 1024)) return false;
        title = lib::title_of(md, lib::file_title(path));
        lib::sections_of(md, secs);
        if (!secs.empty() && secs[0].level == 1) secs.erase(secs.begin());
        int g = lib::guide_of(path);
        sub = g >= 0 ? lib::guides()[g].shelf : "";
        lib::visited(id_key, title);
        return true;
    }
};

struct LessonReader : Reader {
    int ci, li;
    LessonReader(int c, int l) : ci(c), li(l)
    {
        app = KA_LEARN;
        auto &C = lib::courses()[ci];
        id_key = "l:" + C.dir + "/" + C.lessons[li].file;
        top_off = lib::place(id_key);
        crumb = C.name;
    }
    bool load() override
    {
        auto &C = lib::courses()[ci];
        if (!lib::read_file(lib::path("/knowledge/learn/") + C.dir + "/" + C.lessons[li].file, md, 200 * 1024)) return false;
        title = lib::title_of(md, C.lessons[li].title);
        sub = C.name + "  " + DOT + "  lesson " + itos(li + 1) + " of " + itos((int)C.lessons.size());
        if (li + 1 < (int)C.lessons.size()) md += "\n\n---\n\n*Next: " + C.lessons[li + 1].title + ". At the end, Enter marks this lesson done and opens the next.*\n";
        else md += "\n\n---\n\n*The last lesson. At the end, Enter marks the course done.*\n";
        lib::sections_of(md, secs);
        if (!secs.empty() && secs[0].level == 1) secs.erase(secs.begin());
        lib::visited(id_key, title);
        return true;
    }
    std::string cyd_right_text() override
    {
        auto &C = lib::courses()[ci];
        return (C.lessons[li].done ? std::string(CHECK) + " " : std::string()) + itos(li + 1) + " of " + itos((int)C.lessons.size());
    }
    std::string foot() override { return (fl & KP_END) ? "Enter: done, next lesson   M mark" : "; . scroll   [ ] page   Tab contents"; }
    void finish()
    {
        lib::set_done(ci, li, true);
        auto &C = lib::courses()[ci];
        pct = 100;
        if (li + 1 < (int)C.lessons.size()) { toast("Lesson done"); replace(new LessonReader(ci, li + 1)); }
        else { toast("Course complete: well done"); pop(); }
    }
    bool own_key(const Event &e) override
    {
        bool at_end = fl & KP_END;
        if (at_end && !(fl & KP_PICKED) && (e.key == K_ENTER || e.key == K_SPACE)) { finish(); return true; }
        if (e.key == K_M && !e.ctrl) {
            bool d = !lib::courses()[ci].lessons[li].done;
            lib::set_done(ci, li, d);
            toast(d ? "Marked done" : "Marked not done");
            cyd_right(cyd_right_text());
            return true;
        }
        if (e.key == K_N && !e.ctrl && li + 1 < (int)lib::courses()[ci].lessons.size()) { replace(new LessonReader(ci, li + 1)); return true; }
        if (e.key == K_P && !e.ctrl && li > 0) { replace(new LessonReader(ci, li - 1)); return true; }
        return false;
    }
    void add_actions(ListPage *m) override
    {
        int c = ci, l = li;
        add_act(m, "Mark done, next lesson", [this]() { finish(); });
        if (l > 0) add_act(m, "Previous lesson", [c, l]() { replace(new LessonReader(c, l - 1)); });
        if (lib::courses()[c].cards) add_act(m, "Study this course's cards", [c]() { open_key("d:learn/" + lib::courses()[c].dir + "/cards.txt"); });
    }
};

// a note as the CYD shows it: a plain first line becomes its title (how many bytes went in front: *shift)
static std::string note_md(const std::string &text, int *shift)
{
    if (shift) *shift = 0;
    size_t k = 0;
    while (k < text.size() && (text[k] == '\n' || text[k] == ' ')) k++;
    if (k >= text.size()) return text;
    char c = text[k];
    if (c == '#' || c == '-' || c == '*' || c == '>' || c == '|' || c == '`' || isdigit((unsigned char)c) || k > 0) return text;
    if (shift) *shift = 2;
    return "# " + text;
}

// ================================================================ the note editor
struct NoteEditor : Page {
    std::string path, folder, text;
    int cur = 0, first = 0, want_x = -1, shift = 0;
    bool changed = false, doc_due = false, cur_due = false, wrap_ok = false;
    uint32_t edit_at = 0, cur_at = 0;
    std::vector<int> starts;
    static constexpr int LH = 15, LINES = 6, TW = W - 2 * MX - 4;

    NoteEditor(const std::string &p, const std::string &initial, bool fresh) : path(p)
    {
        app = KA_NOTES;
        size_t sl = p.rfind('/');
        folder = sl == std::string::npos ? "" : p.substr(0, sl);
        if (fresh) { text = initial; changed = !text.empty(); }
        else lib::note_load(p, text);
        cur = (int)text.size();
        if (!fresh) { // open at the top of an existing note, past its title
            size_t nl = text.find('\n');
            cur = nl == std::string::npos ? (int)text.size() : (int)nl;
        }
    }
    std::string title() const { return lib::note_title(text); }
    std::string crumb() const { return folder.empty() ? title() : folder + "  " + std::string(DOT) + "  " + title(); }

    void rewrap()
    {
        if (wrap_ok) return;
        wrap_ok = true;
        starts.clear();
        starts.push_back(0);
        int n = (int)text.size(), x = 0, brk = -1, a = 0;
        for (int i = 0; i < n;) {
            int len;
            uint32_t cp = afont::utf8(text.data() + i, n - i, &len);
            if (cp == '\n') { starts.push_back(i + 1); a = i + 1; x = 0; brk = -1; i += len; continue; }
            int cw = afont::advance(afont::SMALL, cp);
            if (cp == ' ') brk = i + 1;
            if (x + cw > TW && x > 0) {
                int s = brk > a ? brk : i;
                starts.push_back(s);
                a = s;
                x = afont::width(afont::SMALL, text.data() + s, i - s);
                brk = -1;
            }
            x += cw;
            i += len;
        }
    }
    int line_of(int p)
    {
        rewrap();
        int k = (int)(std::upper_bound(starts.begin(), starts.end(), p) - starts.begin()) - 1;
        // the end of a wrapped line belongs to the line it ends
        return k < 0 ? 0 : k;
    }
    int line_end(int k)
    {
        int e = k + 1 < (int)starts.size() ? starts[k + 1] : (int)text.size();
        if (e > starts[k] && e <= (int)text.size() && e > 0 && text[e - 1] == '\n') e--;
        return e;
    }
    int x_of(int p) { int k = line_of(p); return afont::width(afont::SMALL, text.data() + starts[k], p - starts[k]); }
    int at_x(int k, int x)
    {
        int a = starts[k], e = line_end(k), xx = 0;
        while (a < e) {
            int len;
            int cw = afont::advance(afont::SMALL, afont::utf8(text.data() + a, e - a, &len));
            if (xx + cw / 2 > x) break;
            xx += cw;
            a += len;
        }
        return a;
    }
    int prev_char(int p) const { if (p <= 0) return 0; p--; while (p > 0 && ((uint8_t)text[p] & 0xC0) == 0x80) p--; return p; }
    int next_char(int p) const { int n = (int)text.size(); if (p >= n) return n; p++; while (p < n && ((uint8_t)text[p] & 0xC0) == 0x80) p++; return p; }

    void edited()
    {
        changed = true;
        wrap_ok = false;
        doc_due = true;
        edit_at = now_ms();
        want_x = -1;
        redraw();
    }
    void moved(bool keep_x = false)
    {
        if (!keep_x) want_x = -1;
        cur_due = true;
        cur_at = now_ms();
        redraw();
    }
    void insert(const std::string &s)
    {
        text.insert(cur, s);
        cur += (int)s.size();
        edited();
    }
    void save()
    {
        if (!changed) return;
        if (text.find_first_not_of(" \n\r\t") == std::string::npos) { lib::note_delete(path); lib::forget("n:" + path); changed = false; return; }
        if (lib::note_save(path, text)) { changed = false; lib::visited("n:" + path, title()); }
        else toast("Couldn't save to the SD card");
        redraw();
    }
    void send_doc()
    {
        doc_due = false;
        cyd_title(KA_NOTES, crumb(), "Writing");
        int sh = 0;
        std::string md = note_md(text, &sh);
        shift = sh;
        cyd_doc(text.empty() ? std::string("*Start typing. The first line is the note's title.*") : md, KV_DOC, 0);
        cyd_cmd(KC_CURSOR, cur + shift);
        cur_due = false;
    }
    void show() override { wrap_ok = false; send_doc(); }
    void cover(bool light) override { if (!light) save(); }
    void close() override
    {
        changed = changed || text.find_first_not_of(" \n\r\t") == std::string::npos;
        save();
    }
    void tick(uint32_t now) override
    {
        if (doc_due && now - edit_at > 300) send_doc();
        if (cur_due && now - cur_at > 120) { cur_due = false; cyd_cmd(KC_CURSOR, cur + shift); }
        if (changed && now - edit_at > 1500) save();
    }
    void follow(const std::string &k) override { save(); open_key(k); }

    // the [[link]] the cursor is in, "" none
    std::string link_here()
    {
        int a = cur;
        while (a > 0 && text[a - 1] != '\n') { if (a >= 2 && text[a - 1] == '[' && text[a - 2] == '[') break; a--; }
        if (a < 2 || text[a - 1] != '[' || text[a - 2] != '[') return "";
        size_t e = text.find("]]", a);
        size_t nl = text.find('\n', a);
        if (e == std::string::npos || (nl != std::string::npos && nl < e) || (int)e + 2 < cur) return "";
        return text.substr(a, e - a);
    }
    // a "- [ ]" line ticked, or a line made a task
    void tick_line()
    {
        int a = cur;
        while (a > 0 && text[a - 1] != '\n') a--;
        int s = a;
        while (s < (int)text.size() && text[s] == ' ') s++;
        if (!text.compare(s, 6, "- [ ] ")) text[s + 3] = 'x';
        else if (!text.compare(s, 6, "- [x] ") || !text.compare(s, 6, "- [X] ")) text[s + 3] = ' ';
        else { text.insert(s, "- [ ] "); if (cur >= s) cur += 6; }
        edited();
    }
    // Enter: a list carries on (an empty item ends it)
    void newline()
    {
        int a = cur;
        while (a > 0 && text[a - 1] != '\n') a--;
        int s = a;
        while (s < cur && text[s] == ' ') s++;
        std::string ind = text.substr(a, s - a), mk;
        const char *p = text.c_str() + s;
        int rest = cur - s;
        if (rest >= 6 && (!strncmp(p, "- [ ] ", 6) || !strncmp(p, "- [x] ", 6))) mk = "- [ ] ";
        else if (rest >= 2 && (p[0] == '-' || p[0] == '*' || p[0] == '+') && p[1] == ' ') mk = std::string(1, p[0]) + " ";
        else {
            int d = 0;
            while (d < rest && d < 3 && isdigit((unsigned char)p[d])) d++;
            if (d && d + 1 < rest + 1 && (p[d] == '.' || p[d] == ')') && d + 1 < (int)text.size() - s && p[d + 1] == ' ') mk = itos(atoi(p) + 1) + p[d] + " ";
        }
        if (!mk.empty()) {
            int ml = mk[0] == '-' && mk.size() == 6 ? 6 : (int)(strchr(p, ' ') - p) + 1;
            if (cur - s <= ml) { text.erase(a, cur - a); cur = a; edited(); return; }   // an empty item: the list ends
        }
        insert("\n" + ind + mk);
    }

    void open_menu();
    void key(const Event &e) override
    {
        if ((e.key == K_GRAVE && !e.shift && !e.fn) || e.key == K_G0) { save(); pop(); return; }
        if (e.key == K_TAB) { open_menu(); return; }
        rewrap();
        int n = (int)text.size();
        if (e.fn || (e.ctrl && (e.key == K_SEMI || e.key == K_DOT || e.key == K_COMMA || e.key == K_SLASH))) {
            int k = line_of(cur);
            switch (e.key) {
                case K_SEMI: case K_DOT: {
                    int d = e.key == K_SEMI ? -1 : 1;
                    if (e.ctrl) { cur = d < 0 ? 0 : n; moved(); return; }
                    if (want_x < 0) want_x = x_of(cur);
                    int nk = k + d;
                    if (nk < 0) cur = 0;
                    else if (nk >= (int)starts.size()) cur = n;
                    else cur = at_x(nk, want_x);
                    moved(true);
                    return;
                }
                case K_COMMA: cur = e.ctrl ? starts[k] : prev_char(cur); moved(); return;
                case K_SLASH: cur = e.ctrl ? line_end(k) : next_char(cur); moved(); return;
                case K_LBRACKET: case K_RBRACKET: {
                    int d = e.key == K_LBRACKET ? -1 : 1;
                    if (want_x < 0) want_x = x_of(cur);
                    int nk = std::max(0, std::min((int)starts.size() - 1, k + d * (LINES - 1)));
                    cur = at_x(nk, want_x);
                    moved(true);
                    return;
                }
                case K_BS: if (cur < n) { text.erase(cur, next_char(cur) - cur); edited(); } return;
                default: break;
            }
        }
        if (e.key == K_ENTER) {
            if (e.ctrl) tick_line();
            else if (e.shift) insert("\n");
            else newline();
            return;
        }
        if (e.key == K_BS) {
            if (e.ctrl) {
                int p = cur;
                while (p > 0 && (text[p - 1] == ' ' || text[p - 1] == '\n')) p--;
                while (p > 0 && text[p - 1] != ' ' && text[p - 1] != '\n') p--;
                text.erase(p, cur - p);
                cur = p;
                edited();
            } else if (cur > 0) {
                int p = prev_char(cur);
                text.erase(p, cur - p);
                cur = p;
                edited();
            }
            return;
        }
        if (e.ctrl && e.key == K_L) { std::string l = link_here(); if (!l.empty()) { save(); open_key(l); } else toast("Put the cursor in a [[link]] first"); return; }
        if (e.ctrl && e.key == K_S) { changed = true; save(); toast("Saved"); return; }
        if (e.ch && !e.ctrl && text.size() < 60000) insert(std::string(1, e.ch));
    }
    void draw(Gfx &g) override
    {
        rewrap();
        draw_head(g, title(), changed ? "Editing" : "Saved");
        int k = line_of(cur);
        if (k < first) first = k;
        if (k >= first + LINES) first = k - LINES + 1;
        int y0 = HEAD + 2;
        bool blink = (now_ms() - std::max(edit_at, cur_at)) % 1060 < 640;
        if (text.empty()) kui::text(g, MX + 2, y0, "Start typing: the first line is the title", afont::SMALL, th::FAINT);
        for (int i = 0; i < LINES && first + i < (int)starts.size(); i++) {
            int a = starts[first + i], e = line_end(first + i);
            // a heading's line, bright; the rest a little softer
            int ls = a;
            while (ls > 0 && text[ls - 1] != '\n') ls--;
            bool head = ls < (int)text.size() && text[ls] == '#';
            int y = y0 + i * LH;
            kui::text(g, MX + 2, y, text.data() + a, e - a, head ? afont::SMALL_B : afont::SMALL, head ? th::TEXT : th::c565(215, 215, 220));
            if (first + i == k && blink) g.fill(MX + 2 + afont::width(head ? afont::SMALL_B : afont::SMALL, text.data() + a, cur - a), y + 1, 1, LH - 2, th::TEXT);
        }
        if ((int)starts.size() > LINES) {
            int nl = (int)starts.size(), bh = std::max(8, LINES * LH * LINES / nl), by = y0 + (LINES * LH - bh) * first / std::max(1, nl - LINES);
            g.fill(W - 2, by, 2, bh, kui::BAR);
        }
        draw_foot(g, "Fn ;.,/ move   Ctrl Enter tick   Tab menu   ` done");
    }
};

// ================================================================ studying
struct StudyPage : Page {
    std::string name, deck;
    std::vector<lib::Card> cards;
    std::vector<int> queue;
    size_t at = 0;
    bool revealed = false, practice = false;
    int reviewed = 0, again = 0, since_save = 0;

    StudyPage(const std::string &deck_key, const std::string &nm, std::vector<lib::Card> &&cs, bool all) : name(nm), deck(deck_key), cards(std::move(cs)), practice(all)
    {
        app = KA_CARDS;
        std::vector<std::pair<int, int>> due;
        std::vector<int> fresh;
        for (size_t i = 0; i < cards.size(); i++) {
            lib::Srs s;
            if (all) queue.push_back((int)i);
            else if (!lib::srs_get(cards[i].id, &s)) fresh.push_back((int)i);
            else if (s.due <= lib::today()) due.push_back({s.due, (int)i});
        }
        if (all) {
            for (size_t i = queue.size(); i > 1; i--) std::swap(queue[i - 1], queue[(size_t)rand() % i]);
        } else {
            std::stable_sort(due.begin(), due.end());
            for (auto &d : due) queue.push_back(d.second);
            for (size_t i = 0; i < fresh.size() && i < 20; i++) queue.push_back(fresh[i]);
        }
    }
    bool done() const { return at >= queue.size(); }
    const lib::Card &card() const { return cards[queue[at]]; }
    std::string left() const { return done() ? std::string("done") : itos((long)(queue.size() - at)) + " left"; }
    void tell()
    {
        cyd_title(KA_CARDS, name, left());
        if (done()) {
            cyd_reveal(false);
            std::string md = "# " + std::string(queue.empty() ? "Nothing due" : "Well done") + "\n\n";
            if (queue.empty()) md += "Every card in this deck is waiting for a later day. Tab, then *Practise all cards*, goes through them anyway.\n";
            else md += plural(reviewed, "card", "cards") + " reviewed" + (again ? ", " + itos(again) + " to see again soon." : ".") + "\n";
            cyd_doc(md, KV_CARD, 0);
            return;
        }
        cyd_reveal(revealed);
        std::string md = card().front;
        if (revealed) md += "\n\n---\n\n" + card().back;
        cyd_doc(md, KV_CARD, 0);
    }
    void show() override { tell(); }
    void close() override { lib::srs_save(); cyd_reveal(false); }
    void answer(int grade)
    {
        if (!practice) lib::srs_answer(card().id, grade);
        reviewed++;
        if (grade == 1) {   // again: a few cards later
            again++;
            int c = queue[at];
            size_t to = std::min(queue.size(), at + 4);
            queue.insert(queue.begin() + to, c);
        }
        at++;
        revealed = false;
        if (++since_save >= 5 || done()) { lib::srs_save(); since_save = 0; }
        tell();
        redraw();
    }
    void tap(int, int) override
    {
        if (!done() && !revealed) { revealed = true; tell(); redraw(); }
    }
    void key(const Event &e) override
    {
        if (e.nav == N_BACK) { pop(); return; }
        if (done()) { if (e.key == K_ENTER || e.key == K_SPACE) pop(); return; }
        if (!revealed) {
            if (e.key == K_ENTER || e.key == K_SPACE || e.nav == N_DOWN) { revealed = true; tell(); }
            return;
        }
        if (e.key >= K_1 && e.key <= K_4) answer(e.key - K_1 + 1);
        else if (e.key == K_ENTER || e.key == K_SPACE) answer(3);
    }
    static std::string days(int d) { return d <= 0 ? "now" : d < 31 ? itos(d) + "d" : d < 365 ? itos(d / 30) + "mo" : itos(d / 365) + "y"; }
    void draw(Gfx &g) override
    {
        draw_head(g, name, left() + (practice ? "  (practice)" : ""));
        if (done()) {
            kui::text(g, W / 2, 34, queue.empty() ? "Nothing due today" : "All done", afont::HEAD_S, th::TEXT, kui::CENTER);
            std::string s = queue.empty() ? "Come back on another day, or practise from the menu." : plural(reviewed, "card", "cards") + " reviewed";
            kui::para(g, MX + 8, 58, W - 2 * MX - 16, s.c_str(), afont::SMALL, th::DIM, 15, 3);
            draw_foot(g, "Enter or ` back");
            return;
        }
        const lib::Card &c = card();
        kui::text(g, MX, 20, revealed ? "Answer" : "Question", afont::SMALL_B, th::FAINT);
        std::string body = lib::plain(revealed ? c.back : c.front, 300);
        kui::para(g, MX, 36, W - 2 * MX, body.c_str(), afont::SMALL, th::TEXT, 15, revealed ? 3 : 5);
        if (revealed) {
            static const char *L[4] = {"Again", "Hard", "Good", "Easy"};
            int cw = (W - 2 * MX) / 4;
            for (int i = 0; i < 4; i++) {
                int x = MX + i * cw;
                g.sround(x + 1, 84, cw - 3, 32, 5, i == 2 ? kui::SEL_BG : th::c565(24, 24, 27));
                std::string l = itos(i + 1) + " " + L[i];
                kui::text(g, x + cw / 2 - 1, 87, l.c_str(), afont::SMALL_B, i == 2 ? th::TEXT : th::DIM, kui::CENTER);
                std::string d = practice ? std::string("-") : i == 0 ? std::string("soon") : days(lib::srs_next_ivl(c.id, i + 1));
                kui::text(g, x + cw / 2 - 1, 101, d.c_str(), afont::SMALL, th::FAINT, kui::CENTER);
            }
            draw_foot(g, "1 to 4: how well you knew it   Enter good");
        } else draw_foot(g, "Space or Enter: show the answer   ` stop");
    }
};

static void study_deck(const std::string &path, bool all)
{
    std::vector<lib::Card> cs;
    std::string name;
    if (!lib::deck_load(path, cs, &name) || cs.empty()) { toast("This deck has no cards yet"); return; }
    if (name.empty()) {
        name = lib::file_title(path.substr(path.rfind('/') + 1));
        if (!path.compare(0, 6, "learn/")) { size_t a = 6, b = path.find('/', a); int ci = lib::course_of(path.substr(a, b - a)); if (ci >= 0) name = lib::courses()[ci].name; }
    }
    push(new StudyPage("d:" + path, name, std::move(cs), all));
}

// ================================================================ keys, previews, search
static void new_note(const std::string &folder, const std::string &initial)
{
    std::string p = lib::note_new_path(folder, plat::now());
    NoteEditor *ed = new NoteEditor(p, initial, true);
    push(ed);
}

bool open_key(const std::string &k, uint32_t anchor)
{
    if (k.size() > 2 && k[1] == ':') {
        std::string v = k.substr(2);
        switch (k[0]) {
            case 'w': {
                int id = isdigit((unsigned char)v[0]) ? atoi(v.c_str()) : lib::wiki_find(v);
                if (id < 0) { std::vector<lib::Hit> h; lib::wiki_search(v, 1, h); if (!h.empty()) id = h[0].id; }
                if (id < 0) { toast("Not in the encyclopedia: " + v); return false; }
                push(new WikiReader(id));
                return true;
            }
            case 'r': {
                size_t at = v.find('@');
                if (at != std::string::npos) { anchor = (uint32_t)atol(v.c_str() + at + 1); v = v.substr(0, at); }
                push(new RefReader(v, anchor));
                return true;
            }
            case 'l': {
                size_t sl = v.find('/');
                int ci = lib::course_of(v.substr(0, sl));
                if (ci < 0) break;
                auto &C = lib::courses()[ci];
                for (size_t i = 0; i < C.lessons.size(); i++) if (C.lessons[i].file == v.substr(sl + 1)) { push(new LessonReader(ci, (int)i)); return true; }
                break;
            }
            case 'n': push(new NoteEditor(v, "", false)); return true;
            case 'd': study_deck(v, false); return true;
            default: break;
        }
    }
    if (!k.compare(0, 4, "app:")) { open_app(atoi(k.c_str() + 4)); return true; }
    if (k.empty() || isdigit((unsigned char)k[0])) return false;
    // a title: a note, a guide, a lesson, then the encyclopedia
    std::string fk = lib::fold(k);
    std::vector<lib::Note> notes;
    lib::notes_all(notes);
    for (auto &n : notes) if (lib::fold(n.title) == fk) { push(new NoteEditor(n.path, "", false)); return true; }
    for (auto &g : lib::guides()) if (lib::fold(g.title) == fk) { push(new RefReader(g.path, 0)); return true; }
    auto &cs = lib::courses();
    for (size_t c = 0; c < cs.size(); c++)
        for (size_t l = 0; l < cs[c].lessons.size(); l++) if (lib::fold(cs[c].lessons[l].title) == fk) { push(new LessonReader((int)c, (int)l)); return true; }
    int id = lib::wiki_find(k);
    if (id < 0) {
        std::vector<lib::Hit> h;
        lib::wiki_search(k, 1, h);
        if (!h.empty()) id = h[0].id;
    }
    if (id >= 0) { push(new WikiReader(id)); return true; }
    toast("Nothing called \"" + k + "\"");
    return false;
}

static std::string deck_md(const std::string &path)
{
    std::vector<lib::Card> cs;
    std::string name;
    lib::deck_load(path, cs, &name);
    int due = 0, fresh = 0, known = 0;
    for (auto &c : cs) {
        lib::Srs s;
        if (!lib::srs_get(c.id, &s)) fresh++;
        else { if (s.due <= lib::today()) due++; if (s.ivl >= 21) known++; }
    }
    if (name.empty()) name = lib::file_title(path.substr(path.rfind('/') + 1));
    std::string md = "# " + name + "\n\n*" + plural((long)cs.size(), "card", "cards") + "*\n\n";
    md += "| Due today | New | Well known |\n|---|\n| " + itos(due) + " | " + itos(fresh) + " | " + itos(known) + " |\n\n";
    if (!cs.empty()) {
        md += "## A few of them\n\n";
        for (size_t i = 0; i < cs.size() && i < 8; i++) md += "- **" + lib::plain(cs[i].front, 60) + "**  " + lib::plain(cs[i].back, 60) + "\n";
    }
    return md;
}

std::string preview_of(const std::string &k)
{
    if (k.size() < 3 || k[1] != ':') return "";
    std::string v = k.substr(2);
    switch (k[0]) {
        case 'w': { lib::WikiDoc d; if (lib::wiki_doc(atoi(v.c_str()), d, true)) return d.md; return ""; }
        case 'r': { size_t at = v.find('@'); return read_rel("/knowledge/reference/", at == std::string::npos ? v : v.substr(0, at)); }
        case 'l': return read_rel("/knowledge/learn/", v);
        case 'n': { std::string t; lib::note_load(v, t); return t.empty() ? std::string("*An empty note*") : note_md(t, nullptr); }
        case 'd': return deck_md(v);
        case 'f': {
            std::vector<lib::Note> ns;
            lib::notes_list(v, ns);
            std::string md = "# " + v + "\n\n*" + plural((long)ns.size(), "note", "notes") + "*\n\n";
            for (auto &n : ns) md += "- " + n.title + "\n";
            return md;
        }
        case 'c': {
            std::string name;
            std::vector<lib::Topic> subs;
            std::vector<lib::Hit> arts;
            if (!lib::wiki_topic(atoi(v.c_str()), name, subs, arts, 20)) return "";
            std::string md = "# " + name + "\n\n";
            if (!subs.empty()) { md += "## Smaller topics\n\n"; for (size_t i = 0; i < subs.size() && i < 12; i++) md += "- " + subs[i].name + "\n"; md += "\n"; }
            if (!arts.empty()) { md += "## Articles\n\n"; for (auto &a : arts) md += "- " + a.title + "\n"; }
            return md;
        }
    }
    return "";
}

void search_all(const std::string &q, std::vector<Item> &out, bool notes_too)
{
    out.clear();
    std::string fq = lib::fold(q);
    auto head = [&](const char *t) { Item h; h.head = true; h.title = t; out.push_back(h); };
    std::vector<lib::Hit> wh;
    lib::wiki_search(q, 6, wh);
    if (!wh.empty()) { head("Encyclopedia"); for (auto &h : wh) { Item i; i.title = h.title; i.detail = h.detail; i.key = "w:" + itos(h.id); out.push_back(i); } }
    std::vector<lib::RefHit> rh;
    lib::ref_search(q, 5, rh);
    if (!rh.empty()) {
        head("Reference");
        for (auto &h : rh) {
            const lib::Guide &g = lib::guides()[h.guide];
            Item i;
            if (h.sec < 0) { i.title = g.title; i.detail = g.shelf; i.key = "r:" + g.path; }
            else { i.title = g.secs[h.sec].title; i.detail = g.title; i.key = "r:" + g.path + "@" + itos(std::max<uint32_t>(g.secs[h.sec].off, 1)); }
            out.push_back(i);
        }
    }
    std::vector<std::pair<int, Item>> ls;
    for (auto &c : lib::courses())
        for (auto &l : c.lessons) {
            int s = lib::match(fq, l.title);
            if (s) { Item i; i.title = l.title; i.detail = c.name; i.key = "l:" + c.dir + "/" + l.file; i.mark = l.done ? CHECK : nullptr; ls.push_back({s, i}); }
        }
    std::stable_sort(ls.begin(), ls.end(), [](const std::pair<int, Item> &a, const std::pair<int, Item> &b) { return a.first > b.first; });
    if (!ls.empty()) { head("Learn"); for (size_t i = 0; i < ls.size() && i < 4; i++) out.push_back(ls[i].second); }
    if (notes_too) {
        std::vector<lib::Note> nh;
        lib::notes_search(q, 5, nh);
        if (!nh.empty()) { head("Notes"); for (auto &n : nh) { Item i; i.title = n.title; i.detail = date_of(n.mtime); i.key = "n:" + n.path; out.push_back(i); } }
    }
    std::vector<lib::Deck> ds;
    lib::decks_scan(ds);
    bool any = false;
    for (auto &d : ds)
        if (lib::match(fq, d.name)) {
            if (!any) head("Flashcards");
            any = true;
            Item i;
            i.title = d.name;
            i.detail = plural(d.total, "card", "cards");
            i.key = "d:" + d.path;
            out.push_back(i);
        }
}

// ================================================================ the encyclopedia
static ListPage *wiki_list(const std::string &name)
{
    ListPage *p = new ListPage();
    p->app = KA_WIKI;
    p->name = name;
    p->preview = [](const Item &it) { return preview_of(it.key); };
    return p;
}

static ListPage *topic_page(int id)
{
    ListPage *p = wiki_list("Topics");
    p->fill = [id](ListPage &pg) {
        std::string name;
        std::vector<lib::Topic> subs;
        std::vector<lib::Hit> arts;
        lib::wiki_topic(id, name, subs, arts, 200);
        pg.name = name;
        for (auto &s : subs) {
            Item i;
            i.title = s.name;
            i.detail = s.n_sub ? plural(s.n_sub, "topic", "topics") : plural(s.n_art, "article", "articles");
            i.key = "c:" + itos(s.id);
            i.mark = ARROW;
            pg.items.push_back(i);
        }
        for (auto &a : arts) { Item i; i.title = a.title; i.key = "w:" + itos(a.id); pg.items.push_back(i); }
    };
    p->open = [](const Item &it) {
        if (!it.key.compare(0, 2, "c:")) push(topic_page(atoi(it.key.c_str() + 2)));
        else open_key(it.key);
    };
    return p;
}

static ListPage *saved_page(bool history, uint8_t app)
{
    ListPage *p = new ListPage();
    p->app = app;
    p->name = history ? "History" : "Saved";
    p->empty = history ? "Nothing read yet." : "Nothing saved yet. In a page, F (or Tab, Save) keeps it here.";
    p->fill = [history](ListPage &pg) {
        for (auto &e : history ? lib::history() : lib::favs()) { Item i; i.title = e.title; i.detail = kind_of(e.key); i.key = e.key; pg.items.push_back(i); }
    };
    p->preview = [](const Item &it) { return preview_of(it.key); };
    p->keys = [history](const Event &e, Item *it) {
        if (e.key == K_BS && it && !history) { lib::toggle_fav(it->key, it->title); toast("Removed from saved"); top()->refresh(); return true; }
        return false;
    };
    if (!history) p->hint = "Enter open   Del remove   ` back";
    return p;
}

void WikiReader::add_actions(ListPage *m)
{
    int i = id;
    std::string t = title;
    std::vector<int> tg = targets, cs = cats;
    add_act(m, "Related articles", [i, t, tg, cs]() {
        ListPage *p = wiki_list("Related to " + t);
        p->fill = [tg, cs](ListPage &pg) {
            if (!tg.empty()) {
                Item h; h.head = true; h.title = "Linked from it"; pg.items.push_back(h);
                for (size_t k = 0; k < tg.size() && k < 40; k++) { Item x; x.title = lib::wiki_title(tg[k]); x.key = "w:" + itos(tg[k]); pg.items.push_back(x); }
            }
            for (size_t c = 0; c < cs.size() && c < 3; c++) {
                std::string name;
                std::vector<lib::Topic> subs;
                std::vector<lib::Hit> arts;
                if (!lib::wiki_topic(cs[c], name, subs, arts, 16) || arts.empty()) continue;
                Item h; h.head = true; h.title = "In " + name; pg.items.push_back(h);
                for (auto &a : arts) { Item x; x.title = a.title; x.key = "w:" + itos(a.id); pg.items.push_back(x); }
            }
        };
        push(p);
    }, "R");
    add_act(m, "New note about this", [t]() { new_note("", "# " + t + "\n\nAbout [[" + t + "]]: \n"); }, "N");
    add_act(m, "Notes that mention it", [t]() {
        ListPage *p = new ListPage();
        p->app = KA_NOTES;
        p->name = "Notes about " + t;
        p->empty = "No note mentions it yet.";
        p->fill = [t](ListPage &pg) {
            std::vector<lib::Note> ns;
            lib::notes_search(t, 30, ns);
            for (auto &n : ns) { Item x; x.title = n.title; x.detail = date_of(n.mtime); x.key = "n:" + n.path; pg.items.push_back(x); }
        };
        p->preview = [](const Item &it) { return preview_of(it.key); };
        push(p);
    });
    (void)i;
}
bool WikiReader::own_key(const Event &e)
{
    if (e.ctrl) return false;
    if (e.key == K_R || e.key == K_N) {
        ListPage *m = menu_page("x");
        add_actions(m);
        Item it = m->items[e.key == K_R ? 0 : 1];
        delete m;
        if (it.act) it.act();
        return true;
    }
    return false;
}

static ListPage *wiki_home()
{
    ListPage *p = wiki_list(lib::wiki_name());
    p->searchable = true;
    p->hint = "Type to search   Enter open   ` back";
    p->fill = [](ListPage &pg) {
        if (!lib::wiki_ok()) return;
        auto act = [&](const char *t, const std::string &d, std::function<void()> a) { Item i; i.title = t; i.detail = d; i.act = a; pg.items.push_back(i); };
        act("Topics", "browse by subject", []() { push(topic_page(0)); });
        act("Saved", itos((long)lib::favs().size()), []() { push(saved_page(false, KA_WIKI)); });
        act("History", itos((long)lib::history().size()), []() { push(saved_page(true, KA_WIKI)); });
        act("Random article", "", []() { int r = lib::wiki_random(); if (r >= 0) push(new WikiReader(r)); });
        int n = 0;
        for (auto &h : lib::history()) {
            if (h.key.compare(0, 2, "w:")) continue;
            if (!n++) { Item hd; hd.head = true; hd.title = "Read lately"; pg.items.push_back(hd); }
            Item i; i.title = h.title; i.key = h.key; pg.items.push_back(i);
            if (n >= 8) break;
        }
    };
    p->search = [](const std::string &q, std::vector<Item> &out) {
        std::vector<lib::Hit> h;
        lib::wiki_search(q, 40, h);
        for (auto &x : h) { Item i; i.title = x.title; i.detail = x.detail; i.key = "w:" + itos(x.id); out.push_back(i); }
    };
    p->about = []() {
        if (!lib::wiki_ok())
            return std::string("# Encyclopedia\n\nNo encyclopedia on the SD card yet.\n\nMicroKnowledge reads **TinyDeck Wiki's** pack: copy the folder `wiki/simple` "
                               "(made by `tools/mkwiki.py` in tinydeck-wiki from a Wikipedia dump) to the card's top level, as `/wiki/simple`.\n");
        return "# " + lib::wiki_name() + "\n\n*" + lib::thousands(lib::wiki_count()) +
               " articles, all on the SD card*\n\nType on the Cardputer to search titles. Pick a result and its opening shows here; Enter opens the whole article.\n\n"
               "## Reading\n\n- `;` `.` scroll, `[` `]` a page\n- `,` `/` pick a link, Enter follows it\n- Tab: contents, related articles, a note about it\n- F saves it\n";
    };
    p->empty = "No encyclopedia on the SD card: see the screen above.";
    return p;
}

// ================================================================ notes
static ListPage *notes_page(const std::string &folder);
static void note_actions(ListPage *m, const std::string &folder, const Item *it)
{
    add_act(m, "New note", [folder]() { new_note(folder, ""); }, "Ctrl N");
    if (folder.empty()) add_act(m, "New folder", []() {
        ask_text("New folder", "A name for the folder (it goes in /notes on the SD card).", "", [](const std::string &n) {
            if (lib::folder_new(n)) { toast("Folder made"); top()->refresh(); }
            else toast("Couldn't make that folder");
        });
    });
    if (it && !it->key.compare(0, 2, "n:")) {
        std::string p = it->key.substr(2), t = it->title;
        add_act(m, "Move \"" + t + "\" to a folder", [p]() {
            ListPage *f = menu_page("Move to");
            std::vector<lib::Note> top_;
            lib::notes_list("", top_);
            add_act(f, "Notes (no folder)", [p]() { std::string np; if (lib::note_move(p, "", np)) { lib::forget("n:" + p); toast("Moved"); top()->refresh(); } });
            for (auto &n : top_)
                if (n.folder) { std::string d = n.path; add_act(f, d, [p, d]() { std::string np; if (lib::note_move(p, d, np)) { lib::forget("n:" + p); toast("Moved to " + d); top()->refresh(); } }); }
            push(f, true);
        });
        add_act(m, "Delete \"" + t + "\"", [p, t]() {
            ask_yes("Delete note", "Delete \"" + t + "\"? It can't be brought back.", [p]() { lib::note_delete(p); lib::forget("n:" + p); toast("Deleted"); top()->refresh(); });
        }, "Del");
    }
}
static ListPage *notes_page(const std::string &folder)
{
    ListPage *p = new ListPage();
    p->app = KA_NOTES;
    p->name = folder.empty() ? "Notes" : folder;
    p->title = folder.empty() ? "Your notebook" : folder;
    p->searchable = true;
    p->hint = "Type to search   Ctrl N new   Tab more";
    p->fill = [folder](ListPage &pg) {
        Item nw;
        nw.title = "New note";
        nw.mark = PLUS;
        nw.act = [folder]() { new_note(folder, ""); };
        pg.items.push_back(nw);
        std::vector<lib::Note> ns;
        lib::notes_list(folder, ns);
        for (auto &n : ns) {
            Item i;
            i.title = n.title;
            if (n.folder) { i.detail = plural(n.count, "note", "notes"); i.key = "f:" + n.path; i.mark = ARROW; }
            else { i.detail = date_of(n.mtime); i.key = "n:" + n.path; }
            pg.items.push_back(i);
        }
        pg.right = plural((long)ns.size(), "note", "notes");
    };
    p->search = [](const std::string &q, std::vector<Item> &out) {
        std::vector<lib::Note> ns;
        lib::notes_search(q, 40, ns);
        for (auto &n : ns) { Item i; i.title = n.title; i.detail = date_of(n.mtime); i.key = "n:" + n.path; out.push_back(i); }
    };
    p->open = [](const Item &it) {
        if (it.act) it.act();
        else if (!it.key.compare(0, 2, "f:")) push(notes_page(it.key.substr(2)));
        else open_key(it.key);
    };
    p->preview = [](const Item &it) { return it.act ? std::string() : preview_of(it.key); };
    p->about = []() {
        return std::string("# Notes\n\nYour notebook, on the SD card in `/notes` (TinyDeck Notes' folder too).\n\n"
                           "- Write in **Markdown**: `#` headings, `-` lists, `- [ ]` to do, `**bold**`.\n"
                           "- Link to anything with `[[double brackets]]`: an article, a guide, another note.\n"
                           "- The note shows here, formatted, as you type it.\n");
    };
    p->keys = [folder](const Event &e, Item *it) {
        if (e.ctrl && e.key == K_N) { new_note(folder, ""); return true; }
        ListPage *pg = (ListPage *)top();
        if (e.key == K_BS && it && pg->query.empty() && !it->key.compare(0, 2, "n:")) {
            std::string p = it->key.substr(2), t = it->title;
            ask_yes("Delete note", "Delete \"" + t + "\"? It can't be brought back.", [p]() { lib::note_delete(p); lib::forget("n:" + p); toast("Deleted"); top()->refresh(); });
            return true;
        }
        return false;
    };
    p->menu = [folder]() {
        ListPage *pg = (ListPage *)top();
        Item *it = pg->picked();
        Item copy = it ? *it : Item();
        ListPage *m = menu_page("Notes");
        note_actions(m, folder, it ? &copy : nullptr);
        push(m, true);
    };
    return p;
}

void NoteEditor::open_menu()
{
    ListPage *m = menu_page("Note");
    NoteEditor *ed = this;
    auto pick_link = [ed](bool wiki) {
        ListPage *p = new ListPage();
        p->app = KA_NOTES;
        p->name = wiki ? "Link to an article" : "Link to a page";
        p->searchable = true;
        p->empty = "Type what to link to.";
        p->hint = "Type to search   Enter link it   ` back";
        if (wiki) p->search = [](const std::string &q, std::vector<Item> &out) {
            std::vector<lib::Hit> h;
            lib::wiki_search(q, 30, h);
            for (auto &x : h) { Item i; i.title = x.title; i.detail = x.detail; i.key = "w:" + itos(x.id); out.push_back(i); }
        };
        else p->search = [](const std::string &q, std::vector<Item> &out) { search_all(q, out, true); };
        p->preview = [](const Item &it) { return preview_of(it.key); };
        p->open = [ed](const Item &it) {
            std::string t = it.title;
            pop();
            ed->insert("[[" + t + "]]");
        };
        push(p);
    };
    add_act(m, "Link to an article", [pick_link]() { pick_link(true); });
    add_act(m, "Link to a note, guide or lesson", [pick_link]() { pick_link(false); });
    std::string l = link_here();
    if (!l.empty()) add_act(m, "Open [[" + l + "]]", [ed, l]() { ed->save(); open_key(l); }, "Ctrl L");
    add_act(m, "Tick / untick this line", [ed]() { ed->tick_line(); }, "Ctrl Enter");
    if (text.find(" :: ") != std::string::npos || text.find("\nQ:") != std::string::npos) {
        add_act(m, "Study this note's cards", [ed]() {
            std::vector<lib::Card> cs;
            lib::cards_parse(ed->text, "n:" + ed->path, cs, nullptr);
            if (cs.empty()) { toast("Write cards as: question :: answer"); return; }
            ed->save();
            push(new StudyPage("n:" + ed->path, ed->title(), std::move(cs), false));
        });
    }
    std::string p = path, t = title();
    add_act(m, "Delete this note", [ed, p, t]() {
        ask_yes("Delete note", "Delete \"" + t + "\"? It can't be brought back.", [ed, p]() {
            lib::note_delete(p);
            lib::forget("n:" + p);
            NoteEditor *e = ed;
            e->text.clear();
            e->changed = false;
            pop();
            toast("Deleted");
        });
    });
    push(m, true);
}

// ================================================================ learn
static std::string course_md(int ci)
{
    auto &C = lib::courses()[ci];
    std::string md = "# " + C.name + "\n\n*" + (C.subject.empty() ? std::string("Course") : C.subject) + (C.level.empty() ? "" : "  " + std::string(DOT) + "  " + C.level) +
                     "  " + DOT + "  " + itos(C.done) + " of " + plural((long)C.lessons.size(), "lesson", "lessons") + " done*\n\n";
    if (!C.about.empty()) md += C.about + "\n\n";
    md += "## Lessons\n\n";
    for (size_t i = 0; i < C.lessons.size(); i++) md += std::string("- [") + (C.lessons[i].done ? "x" : " ") + "] " + C.lessons[i].title + "\n";
    if (C.cards) md += "\nThis course has flash cards: Tab, then *Study the cards*.\n";
    return md;
}
static int next_lesson(int ci)
{
    auto &C = lib::courses()[ci];
    for (size_t i = 0; i < C.lessons.size(); i++) if (!C.lessons[i].done) return (int)i;
    return -1;
}
static ListPage *course_page(int ci)
{
    ListPage *p = new ListPage();
    p->app = KA_LEARN;
    p->name = lib::courses()[ci].name;
    p->fill = [ci](ListPage &pg) {
        auto &C = lib::courses()[ci];
        int nx = next_lesson(ci);
        pg.right = itos(C.done) + "/" + itos((long)C.lessons.size());
        if (nx >= 0) { Item c; c.title = (C.done ? "Continue: " : "Start: ") + C.lessons[nx].title; c.mark = ARROW; c.n = nx; pg.items.push_back(c); }
        for (size_t i = 0; i < C.lessons.size(); i++) {
            Item it;
            it.title = C.lessons[i].title;
            it.detail = itos((long)i + 1);
            it.mark = C.lessons[i].done ? CHECK : nullptr;
            it.n = (int)i;
            it.key = "l:" + C.dir + "/" + C.lessons[i].file;
            pg.items.push_back(it);
        }
    };
    p->open = [ci](const Item &it) { push(new LessonReader(ci, it.n)); };
    p->preview = [ci](const Item &it) { return it.key.empty() ? course_md(ci) : preview_of(it.key); };
    p->hint = "Enter open   Tab more   ` back";
    p->menu = [ci]() {
        ListPage *m = menu_page("Course");
        auto &C = lib::courses()[ci];
        if (C.cards) add_act(m, "Study the cards", [ci]() { study_deck("learn/" + lib::courses()[ci].dir + "/cards.txt", false); });
        add_act(m, "Start again (clear its ticks)", [ci]() {
            ask_yes("Start again", "Clear every tick in this course?", [ci]() {
                for (size_t i = 0; i < lib::courses()[ci].lessons.size(); i++) lib::set_done(ci, (int)i, false);
                top()->refresh();
            });
        });
        push(m, true);
    };
    return p;
}
static ListPage *learn_home()
{
    ListPage *p = new ListPage();
    p->app = KA_LEARN;
    p->name = "Learn";
    p->title = "Courses";
    p->searchable = true;
    p->fill = [](ListPage &pg) {
        auto &cs = lib::courses();
        pg.right = itos(lib::learn_percent()) + "% done";
        // where you were: the latest lesson read
        for (auto &h : lib::history()) {
            if (h.key.compare(0, 2, "l:")) continue;
            size_t sl = h.key.find('/', 2);
            int ci = lib::course_of(h.key.substr(2, sl - 2));
            int nx = ci >= 0 ? next_lesson(ci) : -1;
            if (nx >= 0) { Item c; c.title = "Continue: " + cs[ci].lessons[nx].title; c.detail = cs[ci].name; c.mark = ARROW; c.key = "l:" + cs[ci].dir + "/" + cs[ci].lessons[nx].file; pg.items.push_back(c); }
            break;
        }
        std::string subject = "\x01";
        for (size_t i = 0; i < cs.size(); i++) {
            if (cs[i].subject != subject) { subject = cs[i].subject; Item h; h.head = true; h.title = subject.empty() ? "Courses" : subject; pg.items.push_back(h); }
            Item it;
            it.title = cs[i].name;
            it.detail = itos(cs[i].done) + "/" + itos((long)cs[i].lessons.size());
            it.progress = cs[i].lessons.empty() ? 0 : cs[i].done * 100 / (int)cs[i].lessons.size();
            it.n = (int)i;
            it.key = "course";
            pg.items.push_back(it);
        }
    };
    p->search = [](const std::string &q, std::vector<Item> &out) {
        std::string fq = lib::fold(q);
        auto &cs = lib::courses();
        for (size_t c = 0; c < cs.size(); c++) {
            if (lib::match(fq, cs[c].name) || lib::match(fq, cs[c].subject)) { Item i; i.title = cs[c].name; i.detail = "course"; i.n = (int)c; i.key = "course"; out.push_back(i); }
            for (auto &l : cs[c].lessons) if (lib::match(fq, l.title)) { Item i; i.title = l.title; i.detail = cs[c].name; i.key = "l:" + cs[c].dir + "/" + l.file; i.mark = l.done ? CHECK : nullptr; out.push_back(i); }
        }
    };
    p->open = [](const Item &it) { if (it.key == "course") push(course_page(it.n)); else open_key(it.key); };
    p->preview = [](const Item &it) { return it.key == "course" ? course_md(it.n) : preview_of(it.key); };
    p->empty = "No courses on the SD card yet: see the screen above.";
    p->about = []() {
        return std::string("# Learn\n\nCourses live in `/knowledge/learn` on the SD card: a folder each, with `course.txt` "
                           "(name, subject, about) and its lessons as Markdown files, in file-name order. A `cards.txt` beside them "
                           "becomes the course's flash cards.\n");
    };
    return p;
}

// ================================================================ reference
static ListPage *shelf_page(int si)
{
    ListPage *p = new ListPage();
    p->app = KA_REF;
    p->name = lib::shelves()[si].name;
    p->fill = [si](ListPage &pg) {
        for (int g : lib::shelves()[si].guides) {
            const lib::Guide &gd = lib::guides()[g];
            Item i;
            i.title = gd.title;
            i.detail = plural((long)gd.secs.size(), "part", "parts");
            i.key = "r:" + gd.path;
            i.mark = lib::is_fav(i.key) ? STAR : nullptr;
            pg.items.push_back(i);
        }
    };
    p->preview = [](const Item &it) { return preview_of(it.key); };
    return p;
}
static ListPage *ref_home()
{
    ListPage *p = new ListPage();
    p->app = KA_REF;
    p->name = "Reference";
    p->title = "Shelves";
    p->searchable = true;
    p->fill = [](ListPage &pg) {
        auto &sh = lib::shelves();
        pg.right = plural((long)lib::guides().size(), "guide", "guides");
        for (size_t i = 0; i < sh.size(); i++) { Item it; it.title = sh[i].name; it.detail = plural((long)sh[i].guides.size(), "guide", "guides"); it.n = (int)i; it.key = "shelf"; pg.items.push_back(it); }
    };
    p->search = [](const std::string &q, std::vector<Item> &out) {
        std::vector<lib::RefHit> rh;
        lib::ref_search(q, 40, rh);
        for (auto &h : rh) {
            const lib::Guide &g = lib::guides()[h.guide];
            Item i;
            if (h.sec < 0) { i.title = g.title; i.detail = g.shelf; i.key = "r:" + g.path; }
            else { i.title = g.secs[h.sec].title; i.detail = g.title; i.key = "r:" + g.path + "@" + itos(std::max<uint32_t>(g.secs[h.sec].off, 1)); }
            out.push_back(i);
        }
    };
    p->open = [](const Item &it) { if (it.key == "shelf") push(shelf_page(it.n)); else open_key(it.key); };
    p->preview = [](const Item &it) {
        if (it.key == "shelf") {
            const lib::Shelf &s = lib::shelves()[it.n];
            std::string md = "# " + s.name + "\n\n";
            for (int g : s.guides) {
                md += "- [[" + lib::guides()[g].title + "]]";
                std::string parts;
                for (size_t k = 0; k < lib::guides()[g].secs.size() && k < 4; k++) parts += (k ? ", " : "") + lib::guides()[g].secs[k].title;
                if (!parts.empty()) md += "  *" + parts + "*";
                md += "\n";
            }
            return md;
        }
        return preview_of(it.key);
    };
    p->on_sel = [](const Item &it) {
        size_t at = it.key.find('@');
        if (at != std::string::npos) cyd_cmd(KC_ANCHOR, atoi(it.key.c_str() + at + 1));
    };
    p->empty = "No guides on the SD card yet: see the screen above.";
    p->about = []() {
        return std::string("# Reference\n\nGuides live in `/knowledge/reference` on the SD card: Markdown files, in a folder for each shelf.\n");
    };
    return p;
}

// ================================================================ flash cards
static ListPage *cards_home()
{
    ListPage *p = new ListPage();
    p->app = KA_CARDS;
    p->name = "Flashcards";
    p->title = "Decks";
    p->fill = [](ListPage &pg) {
        std::vector<lib::Deck> ds;
        lib::decks_scan(ds);
        int due = 0;
        for (auto &d : ds) {
            Item i;
            i.title = d.name;
            i.detail = d.due ? itos(d.due) + " due" : d.fresh ? itos(std::min(d.fresh, 20)) + " new" : "done for today";
            i.progress = d.total ? (d.total - d.fresh) * 100 / d.total : 0;
            i.key = "d:" + d.path;
            due += d.due;
            pg.items.push_back(i);
        }
        pg.right = due ? itos(due) + " due" : "";
    };
    p->open = [](const Item &it) { study_deck(it.key.substr(2), false); };
    p->preview = [](const Item &it) { return preview_of(it.key); };
    p->hint = "Enter study   Tab more   ` back";
    p->empty = "No decks yet. Tab, then New deck, or put deck files in /knowledge/cards.";
    p->about = []() {
        return std::string("# Flashcards\n\nDecks live in `/knowledge/cards` on the SD card, one text file each:\n\n"
                           "```\nfront<Tab>back\nfront :: back\nQ: a question\nA: its answer\n```\n\n"
                           "Anki's *Notes in plain text* export works as it is. Cards come back when you're about to forget them: "
                           "the better you knew one, the longer it waits.\n");
    };
    p->menu = []() {
        ListPage *pg = (ListPage *)top();
        Item *it = pg->picked();
        std::string path = it ? it->key.substr(2) : "";
        ListPage *m = menu_page("Flashcards");
        if (it) {
            add_act(m, "Practise all its cards", [path]() { study_deck(path, true); }, "no schedule");
            add_act(m, "Add a card to " + it->title, [path]() {
                ask_text("New card: front", "The question, or the word to learn.", "", [path](const std::string &front) {
                    if (front.empty()) return;
                    ask_text("New card: back", "The answer for: " + front, "", [path, front](const std::string &back) {
                        if (back.empty()) return;
                        if (lib::deck_add(path, front, back)) toast("Card added");
                        else toast("Couldn't write the deck");
                    });
                });
            });
            add_act(m, "Browse its cards", [path]() {
                ListPage *b = new ListPage();
                b->app = KA_CARDS;
                b->name = "Cards";
                b->searchable = true;
                b->preview_view = KV_CARD;
                b->fill = [path](ListPage &bp) {
                    std::vector<lib::Card> cs;
                    lib::deck_load(path, cs);
                    for (auto &c : cs) {
                        Item i;
                        i.title = lib::plain(c.front, 80);
                        i.detail = lib::plain(c.back, 60);
                        i.key = c.front + "\n\n---\n\n" + c.back;
                        lib::Srs s;
                        i.mark = lib::srs_get(c.id, &s) && s.ivl >= 21 ? CHECK : nullptr;
                        bp.items.push_back(i);
                    }
                };
                b->search = [path](const std::string &q, std::vector<Item> &out) {
                    std::vector<lib::Card> cs;
                    lib::deck_load(path, cs);
                    std::string fq = lib::fold(q);
                    for (auto &c : cs)
                        if (lib::match(fq, c.front) || lib::match(fq, c.back)) { Item i; i.title = lib::plain(c.front, 80); i.detail = lib::plain(c.back, 60); i.key = c.front + "\n\n---\n\n" + c.back; out.push_back(i); }
                };
                b->preview = [](const Item &it) { return it.key; };
                b->open = [](const Item &) {};
                b->hint = "; . look through   ` back";
                push(b);
            });
        }
        add_act(m, "New deck", []() {
            ask_text("New deck", "A name for the deck (a file in /knowledge/cards).", "", [](const std::string &n) {
                std::string p;
                if (lib::deck_new(n, p)) { toast("Deck made: Tab, Add a card"); top()->refresh(); }
                else toast("Couldn't make that deck");
            });
        });
        push(m, true);
    };
    return p;
}

// ================================================================ home
void home_stats(KHome &h)
{
    uint8_t sel = h.sel;
    memset(&h, 0, sizeof h);
    h.sel = sel;
    auto set = [&](int i, const std::string &a, const std::string &b, int p) {
        snprintf(h.tile[i].stat, sizeof h.tile[i].stat, "%s", a.c_str());
        snprintf(h.tile[i].sub, sizeof h.tile[i].sub, "%s", b.c_str());
        h.tile[i].progress = (int8_t)p;
    };
    int saved = 0;
    for (auto &f : lib::favs()) saved += !f.key.compare(0, 2, "w:");
    set(0, lib::wiki_ok() ? lib::thousands(lib::wiki_count()) + " articles" : "not on the card", saved ? itos(saved) + " saved" : "", -1);
    int folders = 0, notes = lib::notes_count(&folders);
    set(1, plural(notes, "note", "notes"), folders ? plural(folders, "folder", "folders") : "", -1);
    auto &cs = lib::courses();
    set(2, plural((long)cs.size(), "course", "courses"), cs.empty() ? "" : itos(lib::learn_percent()) + "% done", cs.empty() ? -1 : lib::learn_percent());
    set(3, plural((long)lib::guides().size(), "guide", "guides"), plural((long)lib::shelves().size(), "shelf", "shelves"), -1);
    int decks = 0, due = lib::cards_due_total(&decks);
    set(4, due ? itos(due) + " due today" : "nothing due", plural(decks, "deck", "decks"), -1);
    if (!lib::history().empty()) snprintf(h.cont, sizeof h.cont, "Continue  %s  %s", DOT, lib::history()[0].title.c_str());
    snprintf(h.line, sizeof h.line, "%s", "Type on the keyboard to search everything");
}

static ListPage *home_page()
{
    ListPage *p = new ListPage();
    p->app = KA_HOME;
    p->name = "MicroKnowledge";
    p->title = "Search";
    p->searchable = true;
    p->hint = "Type to search everything   Enter open";
    p->fill = [](ListPage &pg) {
        home_refresh();
        const KHome &h = home_now();
        if (!lib::history().empty()) {
            Item c;
            c.title = lib::history()[0].title;
            c.detail = "continue";
            c.key = lib::history()[0].key;
            c.mark = ARROW;
            c.n = 0;
            pg.items.push_back(c);
        }
        for (int a = 1; a < KA_COUNT; a++) {
            Item i;
            i.title = APP_NAME[a];
            i.detail = h.tile[a - 1].stat;
            i.n = a;
            i.act = [a]() { open_app(a); };
            pg.items.push_back(i);
        }
        uint32_t t = plat::now();
        if (t) { char b[8]; kui::fmt_hm(t, b, sizeof b); pg.right = b; }
        else pg.right = "study day " + itos(lib::today());
    };
    p->search = [](const std::string &q, std::vector<Item> &out) { search_all(q, out, true); };
    p->preview = [](const Item &it) { return preview_of(it.key); };
    p->on_show = []() { cyd_home(); };
    p->on_sel = [](const Item &it) {
        ListPage *pg = (ListPage *)top();
        if (pg->query.empty()) home_pick(it.act ? it.n : 0);
        else {
            size_t at = it.key.find('@');
            if (at != std::string::npos) cyd_cmd(KC_ANCHOR, atoi(it.key.c_str() + at + 1));
        }
    };
    return p;
}

void open_app(int a)
{
    switch (a) {
        case KA_HOME:
            if (!top()) push(home_page());
            else while (top() && top()->app != KA_HOME) pop();
            return;
        case KA_WIKI: push(wiki_home()); return;
        case KA_NOTES: push(notes_page("")); return;
        case KA_LEARN: push(learn_home()); return;
        case KA_REF: push(ref_home()); return;
        case KA_CARDS: push(cards_home()); return;
    }
}

}  // namespace kn
