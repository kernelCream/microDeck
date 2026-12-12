#include "kn_lib.h"
#include "wdata.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>
#include <algorithm>
#include <map>

namespace lib {

static std::string s_root = "/sd";

void init(const char *root)
{
    s_root = root;
    mkdir(path("/knowledge").c_str(), 0777);
    mkdir(path("/knowledge/cards").c_str(), 0777);
    mkdir(path("/knowledge/reference").c_str(), 0777);
    mkdir(path("/knowledge/learn").c_str(), 0777);
    mkdir(path("/notes").c_str(), 0777);
    wd::open(path("/wiki/simple"));
    load_state();
}
std::string path(const char *rel) { return s_root + rel; }

bool read_file(const std::string &p, std::string &out, size_t max)
{
    out.clear();
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) return false;
    char b[1024];
    size_t n;
    while (out.size() < max && (n = fread(b, 1, sizeof b, f)) > 0) out.append(b, std::min(n, max - out.size()));
    fclose(f);
    return true;
}

bool write_file(const std::string &p, const std::string &data)
{
    std::string tmp = p + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = fclose(f) == 0 && ok;
    if (!ok) { remove(tmp.c_str()); return false; }
    remove(p.c_str());
    return rename(tmp.c_str(), p.c_str()) == 0;
}

static bool is_dir(const std::string &p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
// the names in a folder (no dot files), sorted; dirs: folders only, else files only
static void list_dir(const std::string &p, bool dirs, std::vector<std::string> &out)
{
    out.clear();
    DIR *d = opendir(p.c_str());
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        bool dir = e->d_type == DT_DIR;
        if (e->d_type == DT_UNKNOWN) dir = is_dir(p + "/" + e->d_name);
        if (dir == dirs) out.push_back(e->d_name);
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const std::string &a, const std::string &b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
}
static bool ends_with(const std::string &s, const char *e)
{
    size_t n = strlen(e);
    return s.size() >= n && !strcasecmp(s.c_str() + s.size() - n, e);
}

// ================================================================ text
// Latin-1 letters 0xC0..0xFF without their accents
static const char FOLD[64] = {'a', 'a', 'a', 'a', 'a', 'a', 'a', 'c', 'e', 'e', 'e', 'e', 'i', 'i', 'i', 'i', 'd', 'n', 'o', 'o', 'o', 'o',
                              'o', 'x', 'o', 'u', 'u', 'u', 'u', 'y', 't', 's', 'a', 'a', 'a', 'a', 'a', 'a', 'a', 'c', 'e', 'e', 'e', 'e',
                              'i', 'i', 'i', 'i', 'd', 'n', 'o', 'o', 'o', 'o', 'o', ' ', 'o', 'u', 'u', 'u', 'u', 'y', 't', 'y'};
std::string fold(const std::string &s)
{
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x80) { o += (char)tolower(c); continue; }
        if ((c == 0xC3) && i + 1 < s.size()) {
            unsigned char d = (unsigned char)s[i + 1];
            if (d >= 0x80 && d <= 0xBF) { o += FOLD[d - 0x80]; i++; continue; }
        }
        o += (char)c;
    }
    return o;
}

int match(const std::string &fq, const std::string &text)
{
    if (fq.empty()) return 0;
    std::string ft = fold(text);
    int score = 1;
    size_t a = 0;
    while (a < fq.size()) {
        while (a < fq.size() && fq[a] == ' ') a++;
        size_t b = a;
        while (b < fq.size() && fq[b] != ' ') b++;
        if (b > a) {
            std::string w = fq.substr(a, b - a);
            size_t at = ft.find(w);
            if (at == std::string::npos) return 0;
            bool word_start = at == 0 || !isalnum((unsigned char)ft[at - 1]);
            if (!word_start) {   // a later place where it starts a word
                size_t k = at;
                while ((k = ft.find(w, k + 1)) != std::string::npos) if (!isalnum((unsigned char)ft[k - 1])) { word_start = true; break; }
            }
            score += word_start ? 4 : 1;
        }
        a = b;
    }
    if (ft.compare(0, fq.size(), fq) == 0) score += 20;
    if (ft == fq) score += 20;
    score += std::max(0, 10 - (int)ft.size() / 8);   // shorter titles first
    return score;
}

void sections_of(const std::string &md, std::vector<Section> &out)
{
    out.clear();
    bool code = false;
    size_t a = 0;
    while (a < md.size()) {
        size_t b = md.find('\n', a);
        if (b == std::string::npos) b = md.size();
        const char *p = md.c_str() + a;
        size_t n = b - a;
        if (n >= 3 && !strncmp(p, "```", 3)) code = !code;
        else if (!code && n >= 2 && p[0] == '#') {
            int h = 0;
            while (h < (int)n && p[h] == '#') h++;
            if (h <= 6 && h < (int)n && p[h] == ' ') {
                std::string t(p + h + 1, n - h - 1);
                while (!t.empty() && (t.back() == '\r' || t.back() == ' ')) t.pop_back();
                out.push_back({plain(t, 80), (uint32_t)a, h});
            }
        }
        a = b + 1;
    }
}

std::string plain(const std::string &md, size_t max)
{
    std::string o;
    for (size_t i = 0; i < md.size() && o.size() < max; i++) {
        char c = md[i];
        if (c == '\n' || c == '\r') { if (!o.empty() && o.back() != ' ') o += ' '; continue; }
        if (c == '*' || c == '`' || c == '_' && (i == 0 || md[i - 1] == ' ' || i + 1 == md.size() || md[i + 1] == ' ')) continue;
        if (c == '\\' && i + 1 < md.size() && ispunct((unsigned char)md[i + 1])) { o += md[++i]; continue; }
        if (c == '[') {   // [text](key) -> text; [[text]] -> text
            if (i + 1 < md.size() && md[i + 1] == '[') { i++; continue; }
            continue;
        }
        if (c == ']') {
            if (i + 1 < md.size() && md[i + 1] == ']') { i++; continue; }
            if (i + 1 < md.size() && md[i + 1] == '(') {
                size_t e = md.find(')', i);
                if (e != std::string::npos) { i = e; continue; }
            }
            continue;
        }
        o += c;
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}

std::string title_of(const std::string &md, const std::string &fallback)
{
    size_t a = 0;
    while (a < md.size()) {
        size_t b = md.find('\n', a);
        if (b == std::string::npos) b = md.size();
        std::string l = md.substr(a, b - a);
        size_t k = 0;
        while (k < l.size() && (l[k] == '#' || l[k] == ' ')) k++;
        l = l.substr(k);
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (!l.empty()) return plain(l, 70);
        a = b + 1;
    }
    return fallback;
}

std::string file_title(const std::string &name)
{
    std::string s = name;
    size_t dot = s.rfind('.');
    if (dot != std::string::npos && dot > 0) s = s.substr(0, dot);
    size_t k = 0;
    while (k < s.size() && isdigit((unsigned char)s[k])) k++;
    if (k > 0 && k < s.size() && (s[k] == ' ' || s[k] == '-' || s[k] == '_')) s = s.substr(k + 1);
    for (char &c : s) if (c == '_') c = ' ';
    return s;
}

std::string thousands(long n)
{
    char b[24];
    snprintf(b, sizeof b, "%ld", n);
    std::string s = b, o;
    int k = 0;
    for (int i = (int)s.size() - 1; i >= 0; i--) {
        o.insert(o.begin(), s[i]);
        if (++k % 3 == 0 && i > 0 && isdigit((unsigned char)s[i - 1])) o.insert(o.begin(), ',');
    }
    return o;
}

// ================================================================ state
static std::vector<Entry> s_favs, s_hist;
static std::vector<std::pair<std::string, uint32_t>> s_places;
static std::vector<std::string> s_done;
static int s_day = 1, s_clock_day = 0;
static uint32_t s_seen = 0;
static bool s_state_dirty;

static std::vector<std::string> split_tabs(const std::string &l)
{
    std::vector<std::string> v;
    size_t a = 0;
    while (true) {
        size_t b = l.find('\t', a);
        v.push_back(l.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) break;
        a = b + 1;
    }
    return v;
}

void load_state()
{
    std::string t;
    if (!read_file(path("/knowledge/state.txt"), t)) return;
    s_favs.clear(), s_hist.clear(), s_places.clear(), s_done.clear();
    size_t a = 0;
    while (a < t.size()) {
        size_t b = t.find('\n', a);
        if (b == std::string::npos) b = t.size();
        std::string l = t.substr(a, b - a);
        a = b + 1;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        auto v = split_tabs(l);
        if (v.size() < 2) continue;
        const std::string &k = v[0];
        if (k == "day") s_day = atoi(v[1].c_str());
        else if (k == "clockday") s_clock_day = atoi(v[1].c_str());
        else if (k == "seen") s_seen = (uint32_t)strtoul(v[1].c_str(), nullptr, 10);
        else if (k == "fav" && v.size() >= 3) s_favs.push_back({v[1], v[2]});
        else if (k == "hist" && v.size() >= 3) s_hist.push_back({v[1], v[2]});
        else if (k == "place" && v.size() >= 3) s_places.push_back({v[1], (uint32_t)strtoul(v[2].c_str(), nullptr, 10)});
        else if (k == "done") s_done.push_back(v[1]);
    }
    if (s_day < 1) s_day = 1;
}

void save_state()
{
    std::string o = "# MicroKnowledge: favourites, history, where you stopped, lessons done\n";
    char b[64];
    snprintf(b, sizeof b, "day\t%d\nclockday\t%d\nseen\t%u\n", s_day, s_clock_day, (unsigned)s_seen);
    o += b;
    for (auto &e : s_favs) o += "fav\t" + e.key + "\t" + e.title + "\n";
    for (auto &e : s_hist) o += "hist\t" + e.key + "\t" + e.title + "\n";
    for (auto &p : s_places) { snprintf(b, sizeof b, "\t%u\n", (unsigned)p.second); o += "place\t" + p.first + b; }
    for (auto &d : s_done) o += "done\t" + d + "\n";
    write_file(path("/knowledge/state.txt"), o);
    s_state_dirty = false;
}

static std::string clean_title(const std::string &t)
{
    std::string s = t;
    for (char &c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}
bool is_fav(const std::string &key)
{
    for (auto &e : s_favs) if (e.key == key) return true;
    return false;
}
void toggle_fav(const std::string &key, const std::string &title)
{
    for (size_t i = 0; i < s_favs.size(); i++)
        if (s_favs[i].key == key) { s_favs.erase(s_favs.begin() + i); save_state(); return; }
    s_favs.insert(s_favs.begin(), {key, clean_title(title)});
    save_state();
}
const std::vector<Entry> &favs() { return s_favs; }
void visited(const std::string &key, const std::string &title)
{
    for (size_t i = 0; i < s_hist.size(); i++) if (s_hist[i].key == key) { s_hist.erase(s_hist.begin() + i); break; }
    s_hist.insert(s_hist.begin(), {key, clean_title(title)});
    if (s_hist.size() > 60) s_hist.resize(60);
    save_state();
}
const std::vector<Entry> &history() { return s_hist; }
uint32_t place(const std::string &key)
{
    for (auto &p : s_places) if (p.first == key) return p.second;
    return 0;
}
void set_place(const std::string &key, uint32_t off)
{
    for (size_t i = 0; i < s_places.size(); i++)
        if (s_places[i].first == key) {
            if (s_places[i].second == off) return;
            s_places.erase(s_places.begin() + i);
            break;
        }
    if (off) s_places.insert(s_places.begin(), {key, off});
    if (s_places.size() > 200) s_places.resize(200);
    save_state();
}
void forget(const std::string &key)
{
    auto drop = [&](std::vector<Entry> &v) { v.erase(std::remove_if(v.begin(), v.end(), [&](const Entry &e) { return e.key == key; }), v.end()); };
    drop(s_favs);
    drop(s_hist);
    s_places.erase(std::remove_if(s_places.begin(), s_places.end(), [&](const std::pair<std::string, uint32_t> &p) { return p.first == key; }), s_places.end());
    save_state();
}

int today() { return s_day; }
void tick_day(uint32_t local_now)
{
    // the clock that runs from power-on (and across apps): it starts again after a power cut
    uint32_t mono = (uint32_t)time(nullptr);
    int before = s_day;
    if (local_now > 1700000000) {
        int rd = (int)(local_now / 86400);
        if (s_clock_day && rd > s_clock_day) s_day += std::min(rd - s_clock_day, 3650);
        s_clock_day = rd;
    } else if (s_seen && (mono < s_seen || mono - s_seen > 8 * 3600)) {
        s_day++;   // no clock: switched off and on again (or 8 hours on), a new study day
    }
    bool moved = s_seen == 0 || mono / 600 != s_seen / 600;
    s_seen = mono;
    if (s_day != before || moved) save_state();
}

// ================================================================ the encyclopedia
bool wiki_ok() { return wd::is_open(); }
int wiki_count() { return wd::count(); }

// Windows-1252 -> UTF-8
static const uint16_t CP1252[32] = {0x20AC, 0x81, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x8D, 0x017D, 0x8F,
                                    0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x9D, 0x017E, 0x0178};
static void put_cp(std::string &o, uint8_t c)
{
    uint32_t u = c < 0x80 ? c : c < 0xA0 ? CP1252[c - 0x80] : c;
    if (u < 0x80) o += (char)u;
    else if (u < 0x800) { o += (char)(0xC0 | (u >> 6)); o += (char)(0x80 | (u & 63)); }
    else { o += (char)(0xE0 | (u >> 12)); o += (char)(0x80 | ((u >> 6) & 63)); o += (char)(0x80 | (u & 63)); }
}
static std::string utf8(const std::string &s)
{
    std::string o;
    o.reserve(s.size() + 8);
    for (unsigned char c : s) put_cp(o, c);
    return o;
}
std::string wiki_name() { return wd::is_open() ? utf8(wd::info().name) : std::string("Encyclopedia"); }
std::string wiki_title(int id) { return utf8(wd::title(id)); }
std::string wiki_desc(int id) { return utf8(wd::desc(id)); }

// a piece of an article's text as Markdown: its marks escaped, its bold / italic / links turned over
static void inline_md(std::string &o, const char *p, size_t n, std::vector<int> &targets, bool in_table)
{
    bool bold = false, ital = false, link = false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (c == 0x02) { o += "**"; bold = !bold; continue; }
        if (c == 0x03) { o += "*"; ital = !ital; continue; }
        if (c == 0x04 && i + 4 < n) {
            int id = (int)wd::dec_id((const uint8_t *)p + i + 1);
            i += 4;
            int k = -1;
            for (size_t j = 0; j < targets.size(); j++) if (targets[j] == id) { k = (int)j; break; }
            if (k < 0) { k = (int)targets.size(); targets.push_back(id); }
            o += '[';
            link = true;
            // the key goes in at the end (0x05): keep it on the side
            o += '\x01';
            char b[12];
            snprintf(b, sizeof b, "%d", k);
            o += b;
            o += '\x01';
            continue;
        }
        if (c == 0x05) {
            if (link) {   // move the key from where it waits to after the text
                size_t a = o.rfind('\x01');
                size_t s0 = a != std::string::npos ? o.rfind('\x01', a - 1) : std::string::npos;
                if (s0 != std::string::npos) {
                    std::string key = o.substr(s0 + 1, a - s0 - 1);
                    o.erase(s0, a - s0 + 1);
                    o += "](" + key + ")";
                } else o += "]";
            }
            link = false;
            continue;
        }
        if (c < 0x20) continue;
        if (c == '*' || c == '_' || c == '`' || c == '[' || c == ']' || c == '\\' || (in_table && c == '|')) o += '\\';
        put_cp(o, c);
    }
    if (link) {   // a link left open: just its text
        size_t a = o.rfind('\x01');
        size_t s0 = a != std::string::npos ? o.rfind('\x01', a - 1) : std::string::npos;
        if (s0 != std::string::npos) o.erase(s0, a - s0 + 1);
        o += "](0)";
    }
    if (bold) o += "**";
    if (ital) o += "*";
}
// a paragraph's start that Markdown would read as a block: escaped
static void para_start(std::string &o, const char *p, size_t n)
{
    if (!n) return;
    char c = p[0];
    if (c == '#' || c == '>' || c == '|' || ((c == '-' || c == '+') && n > 1 && p[1] == ' ')) { o += '\\'; return; }
}
// "1. Paris": a paragraph, not a list: its dot escaped (o: the Markdown from `at` on)
static void para_digits(std::string &o, size_t at)
{
    size_t d = at;
    while (d < o.size() && d - at < 4 && isdigit((unsigned char)o[d])) d++;
    if (d > at && d + 1 < o.size() && (o[d] == '.' || o[d] == ')') && o[d + 1] == ' ') o.insert(d, 1, '\\');
}

bool wiki_doc(int id, WikiDoc &d, bool lead_only)
{
    d = WikiDoc();
    std::string raw;
    if (!wd::article(id, raw)) return false;
    d.cut = raw.find("(This article is long: the rest is not shown.)") != std::string::npos;
    std::string &o = d.md;
    o.reserve(lead_only ? 3000 : raw.size() + raw.size() / 8);
    size_t a = 0;
    int line_no = 0;
    enum { NONE, LIST, TABLE } blk = NONE;
    int num[8] = {0};
    bool infobox = false;
    while (a < raw.size()) {
        size_t b = raw.find('\n', a);
        if (b == std::string::npos) b = raw.size();
        const char *p = raw.c_str() + a;
        size_t n = b - a;
        a = b + 1;
        line_no++;
        if (line_no == 1) {
            d.title = utf8(std::string(p, n));
            o += "# ";
            inline_md(o, p, n, d.targets, false);
            o += "\n";
            continue;
        }
        if (line_no == 2) {
            d.desc = utf8(std::string(p, n));
            if (n) { o += "*"; inline_md(o, p, n, d.targets, false); o += "*\n"; }
            o += "\n";
            continue;
        }
        if (!n) continue;
        unsigned char c = (unsigned char)p[0];
        bool row = c == 0x13 || c == 0x14 || c == 0x16;
        bool item = c == 0x11 || c == 0x12;
        if (blk == TABLE && !row) { o += "\n"; blk = NONE; infobox = false; }
        if (blk == LIST && !item) { o += "\n"; blk = NONE; }
        if (c != 0x12) for (int &k : num) k = 0;
        if (lead_only && (c == 0x10 || o.size() > 2600)) break;
        switch (c) {
            case 0x10: {   // a heading
                int lv = n > 1 ? p[1] - '0' : 2;
                std::string h = lv <= 2 ? "## " : "### ";
                size_t at = o.size();
                o += h;
                inline_md(o, p + 2, n > 2 ? n - 2 : 0, d.targets, false);
                d.secs.push_back({plain(o.substr(at + h.size()), 80), (uint32_t)at, lv <= 2 ? 2 : 3});
                o += "\n\n";
                break;
            }
            case 0x11: case 0x12: {   // list items
                int depth = n > 1 ? p[1] - '0' : 1;
                if (depth < 1) depth = 1;
                if (depth > 4) depth = 4;
                o.append((depth - 1) * 2, ' ');
                if (c == 0x11) o += "- ";
                else {
                    char nb[8];
                    snprintf(nb, sizeof nb, "%d. ", ++num[depth]);
                    for (int k = depth + 1; k < 8; k++) num[k] = 0;
                    o += nb;
                }
                inline_md(o, p + 2, n > 2 ? n - 2 : 0, d.targets, false);
                o += "\n";
                blk = LIST;
                break;
            }
            case 0x18:   // indented
                o += "> ";
                inline_md(o, p + 1, n - 1, d.targets, false);
                o += "\n\n";
                break;
            case 0x15:   // an infobox
                if (lead_only) { infobox = true; break; }
                o += "**";
                inline_md(o, p + 1, n - 1, d.targets, false);
                o += "**\n";
                blk = TABLE;
                infobox = true;
                break;
            case 0x17:   // a table
                if (lead_only) break;
                blk = TABLE;
                break;
            case 0x13: case 0x14: case 0x16: {   // table rows: cells by tabs
                if (lead_only) break;
                o += "| ";
                size_t s = 1;
                while (s <= n) {
                    size_t e = s;
                    while (e < n && p[e] != '\t') e++;
                    inline_md(o, p + s, e - s, d.targets, true);
                    o += e < n ? " | " : " |";
                    s = e + 1;
                }
                o += "\n";
                if (c == 0x16) o += "|---|\n";
                blk = TABLE;
                break;
            }
            case 0x19:   // its categories
                for (size_t k = 1; k + 3 < n; k += 4) d.cats.push_back((int)wd::dec_id((const uint8_t *)p + k));
                break;
            default:
                if (c < 0x20 && c != 0x02 && c != 0x03 && c != 0x04) break;
                {
                    size_t at = o.size();
                    para_start(o, p, n);
                    inline_md(o, p, n, d.targets, false);
                    para_digits(o, at);
                }
                o += "\n\n";
                break;
        }
        (void)infobox;
    }
    if (d.cut && !lead_only) o += "\n> This article is long: the rest isn't kept on the card.\n";
    if (lead_only) {
        while (!o.empty() && o.back() == '\n') o.pop_back();
        o += "\n";
    }
    return true;
}

int wiki_find(const std::string &title)
{
    if (!wd::is_open() || title.empty()) return -1;
    auto ex = wd::exact(wd::search_key(title), 1);
    if (!ex.empty()) return ex[0].id;
    return -1;
}

void wiki_search(const std::string &q, int max, std::vector<Hit> &out)
{
    out.clear();
    if (!wd::is_open() || q.empty()) return;
    auto hits = wd::search(q, max);
    for (auto &h : hits) {
        Hit x;
        x.id = h.id;
        x.title = utf8(h.title);
        x.detail = h.via.empty() ? utf8(wd::desc(h.id)) : "also called " + utf8(h.via);
        out.push_back(x);
    }
}

bool wiki_topic(int id, std::string &name, std::vector<Topic> &subs, std::vector<Hit> &arts, int max_arts)
{
    subs.clear(), arts.clear();
    wd::Cat c;
    if (!wd::is_open() || !wd::cat(id, c)) return false;
    name = id == 0 ? std::string("Topics") : utf8(c.name);
    for (auto &s : c.subs) subs.push_back({s.id, utf8(s.name), s.n_art, s.n_sub});
    std::vector<std::pair<int, std::string>> v;
    if (c.n_art > 0) wd::cat_articles(c, 0, std::min(c.n_art, max_arts), v);
    for (auto &x : v) arts.push_back({x.first, utf8(x.second), ""});
    return true;
}

int wiki_random() { return wd::is_open() && wd::count() > 0 ? (int)(((uint32_t)rand() * 2654435761u) % (uint32_t)wd::count()) : -1; }

// ================================================================ the reference library
static std::vector<Guide> s_guides;
static std::vector<Shelf> s_shelves;
static bool s_ref_done;

void ref_scan()
{
    if (s_ref_done) return;
    s_ref_done = true;
    s_guides.clear(), s_shelves.clear();
    std::string base = path("/knowledge/reference");
    std::vector<std::string> dirs, files;
    list_dir(base, true, dirs);
    dirs.insert(dirs.begin(), "");   // guides at the top level go on a shelf of their own
    for (auto &dname : dirs) {
        std::string dp = dname.empty() ? base : base + "/" + dname;
        list_dir(dp, false, files);
        Shelf sh;
        sh.name = dname.empty() ? "General" : file_title(dname);
        for (auto &f : files) {
            if (!ends_with(f, ".md") && !ends_with(f, ".txt")) continue;
            std::string text;
            if (!read_file(dp + "/" + f, text, 256 * 1024)) continue;
            Guide g;
            g.path = dname.empty() ? f : dname + "/" + f;
            g.title = title_of(text, file_title(f));
            g.shelf = sh.name;
            g.size = text.size();
            sections_of(text, g.secs);
            if (!g.secs.empty() && g.secs[0].level == 1) g.secs.erase(g.secs.begin());   // the title itself
            sh.guides.push_back((int)s_guides.size());
            s_guides.push_back(std::move(g));
        }
        if (!sh.guides.empty()) s_shelves.push_back(std::move(sh));
    }
}
const std::vector<Guide> &guides() { ref_scan(); return s_guides; }
const std::vector<Shelf> &shelves() { ref_scan(); return s_shelves; }
int guide_of(const std::string &p)
{
    ref_scan();
    for (size_t i = 0; i < s_guides.size(); i++) if (s_guides[i].path == p) return (int)i;
    return -1;
}
void ref_search(const std::string &q, int max, std::vector<RefHit> &out)
{
    out.clear();
    ref_scan();
    std::string fq = fold(q);
    for (size_t g = 0; g < s_guides.size(); g++) {
        int s = match(fq, s_guides[g].title);
        if (s) out.push_back({(int)g, -1, s * 3 + 10});
        for (size_t k = 0; k < s_guides[g].secs.size(); k++) {
            int t = match(fq, s_guides[g].secs[k].title);
            if (t) out.push_back({(int)g, (int)k, t * 2});
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const RefHit &a, const RefHit &b) { return a.score > b.score; });
    if ((int)out.size() > max) out.resize(max);
}

// ================================================================ courses
static std::vector<Course> s_courses;
static bool s_learn_done;

static bool lesson_done(const std::string &k)
{
    for (auto &d : s_done) if (d == k) return true;
    return false;
}

void learn_scan()
{
    s_learn_done = true;
    s_courses.clear();
    std::string base = path("/knowledge/learn");
    std::vector<std::string> dirs, files;
    list_dir(base, true, dirs);
    for (auto &dname : dirs) {
        Course c;
        c.dir = dname;
        c.name = file_title(dname);
        std::string info;
        if (read_file(base + "/" + dname + "/course.txt", info, 8192)) {
            size_t a = 0;
            bool about = false;
            while (a < info.size()) {
                size_t b = info.find('\n', a);
                if (b == std::string::npos) b = info.size();
                std::string l = info.substr(a, b - a);
                a = b + 1;
                if (!l.empty() && l.back() == '\r') l.pop_back();
                if (about) { c.about += (c.about.empty() ? "" : "\n") + l; continue; }
                if (l.empty()) { about = true; continue; }
                size_t eq = l.find('=');
                if (eq == std::string::npos) continue;
                std::string k = l.substr(0, eq), v = l.substr(eq + 1);
                while (!v.empty() && v[0] == ' ') v.erase(0, 1);
                while (!k.empty() && k.back() == ' ') k.pop_back();
                if (k == "name") c.name = v;
                else if (k == "subject") c.subject = v;
                else if (k == "level") c.level = v;
                else if (k == "about") c.about = v;
            }
        }
        list_dir(base + "/" + dname, false, files);
        for (auto &f : files) {
            if (!ends_with(f, ".md") || f[0] == '_') continue;
            std::string head;
            read_file(base + "/" + dname + "/" + f, head, 400);
            Lesson l;
            l.file = f;
            l.title = title_of(head, file_title(f));
            l.done = lesson_done(dname + "/" + f);
            c.done += l.done;
            c.lessons.push_back(l);
        }
        struct stat st;
        c.cards = stat((base + "/" + dname + "/cards.txt").c_str(), &st) == 0;
        if (!c.lessons.empty()) s_courses.push_back(std::move(c));
    }
    std::stable_sort(s_courses.begin(), s_courses.end(), [](const Course &a, const Course &b) { return a.subject < b.subject; });
}
std::vector<Course> &courses() { if (!s_learn_done) learn_scan(); return s_courses; }
int course_of(const std::string &dir)
{
    auto &cs = courses();
    for (size_t i = 0; i < cs.size(); i++) if (cs[i].dir == dir) return (int)i;
    return -1;
}
void set_done(int ci, int li, bool done)
{
    auto &cs = courses();
    if (ci < 0 || ci >= (int)cs.size() || li < 0 || li >= (int)cs[ci].lessons.size()) return;
    Lesson &l = cs[ci].lessons[li];
    if (l.done == done) return;
    l.done = done;
    cs[ci].done += done ? 1 : -1;
    std::string k = cs[ci].dir + "/" + l.file;
    if (done) s_done.push_back(k);
    else s_done.erase(std::remove(s_done.begin(), s_done.end(), k), s_done.end());
    save_state();
}
int learn_percent()
{
    int n = 0, d = 0;
    for (auto &c : courses()) { n += (int)c.lessons.size(); d += c.done; }
    return n ? d * 100 / n : 0;
}

// ================================================================ notes
static bool is_note(const std::string &f) { return ends_with(f, ".txt") || ends_with(f, ".md"); }

std::string note_title(const std::string &text)
{
    std::string t = title_of(text, "");
    if (t.empty()) return "Untitled";
    if (t.size() > 60) t = t.substr(0, 60);
    return t;
}

static void note_info(const std::string &rel, Note &n)
{
    std::string full = path("/notes/") + rel;
    struct stat st;
    n.path = rel;
    if (stat(full.c_str(), &st) == 0) {
        n.size = (long)st.st_size;
        n.mtime = st.st_mtime > 1700000000 ? (uint32_t)st.st_mtime : 0;
    }
    std::string head;
    read_file(full, head, 300);
    n.title = note_title(head);
}

void notes_list(const std::string &folder, std::vector<Note> &out)
{
    out.clear();
    std::string base = path("/notes") + (folder.empty() ? "" : "/" + folder);
    std::vector<std::string> v;
    if (folder.empty()) {
        list_dir(base, true, v);
        for (auto &d : v) {
            Note n;
            n.folder = true;
            n.path = d;
            n.title = d;
            std::vector<std::string> f;
            list_dir(base + "/" + d, false, f);
            for (auto &x : f) n.count += is_note(x);
            out.push_back(n);
        }
    }
    size_t first = out.size();
    list_dir(base, false, v);
    for (auto &f : v) {
        if (!is_note(f)) continue;
        Note n;
        note_info(folder.empty() ? f : folder + "/" + f, n);
        out.push_back(n);
    }
    std::stable_sort(out.begin() + first, out.end(), [](const Note &a, const Note &b) {
        if (a.mtime != b.mtime) return a.mtime > b.mtime;
        return strcasecmp(a.title.c_str(), b.title.c_str()) < 0;
    });
}

void notes_all(std::vector<Note> &out)
{
    std::vector<Note> top, sub;
    notes_list("", top);
    out.clear();
    for (auto &n : top) {
        if (!n.folder) { out.push_back(n); continue; }
        notes_list(n.path, sub);
        for (auto &s : sub) out.push_back(s);
    }
}

bool note_load(const std::string &p, std::string &text) { return read_file(path("/notes/") + p, text, 60 * 1024); }
bool note_save(const std::string &p, const std::string &text) { return write_file(path("/notes/") + p, text); }
bool note_delete(const std::string &p) { return remove((path("/notes/") + p).c_str()) == 0; }
bool note_move(const std::string &p, const std::string &folder, std::string &np)
{
    size_t sl = p.rfind('/');
    std::string name = sl == std::string::npos ? p : p.substr(sl + 1);
    np = folder.empty() ? name : folder + "/" + name;
    if (np == p) return true;
    return rename((path("/notes/") + p).c_str(), (path("/notes/") + np).c_str()) == 0;
}
std::string note_new_path(const std::string &folder, uint32_t local_now)
{
    std::string base = folder.empty() ? "" : folder + "/";
    char name[48];
    struct stat st;
    if (local_now > 1700000000) {
        time_t t = local_now;
        struct tm tm;
        gmtime_r(&t, &tm);
        strftime(name, sizeof name, "note-%Y%m%d-%H%M%S.txt", &tm);
        if (stat((path("/notes/") + base + name).c_str(), &st) != 0) return base + name;
    }
    for (int i = 1; i < 10000; i++) {
        snprintf(name, sizeof name, "note-%04d.txt", i);
        if (stat((path("/notes/") + base + name).c_str(), &st) != 0) return base + name;
    }
    return base + "note.txt";
}
bool folder_new(const std::string &name)
{
    std::string n;
    for (char c : name) if (!strchr("/\\:*?\"<>|", c)) n += c;
    while (!n.empty() && (n.back() == ' ' || n.back() == '.')) n.pop_back();
    if (n.empty() || n[0] == '.') return false;
    return mkdir((path("/notes/") + n).c_str(), 0777) == 0;
}

void notes_search(const std::string &q, int max, std::vector<Note> &out)
{
    out.clear();
    std::string fq = fold(q);
    std::vector<Note> all;
    notes_all(all);
    std::vector<std::pair<int, Note>> sc;
    for (auto &n : all) {
        int s = match(fq, n.title) * 4;
        if (!s && fq.size() >= 2) {
            std::string t;
            if (note_load(n.path, t) && match(fq, t)) s = 1;
        }
        if (s) sc.push_back({s, n});
    }
    std::stable_sort(sc.begin(), sc.end(), [](const std::pair<int, Note> &a, const std::pair<int, Note> &b) { return a.first > b.first; });
    for (auto &x : sc) { if ((int)out.size() >= max) break; out.push_back(x.second); }
}

int notes_count(int *folders)
{
    std::vector<Note> top;
    notes_list("", top);
    int n = 0, f = 0;
    for (auto &x : top) { if (x.folder) { f++; n += x.count; } else n++; }
    if (folders) *folders = f;
    return n;
}

// ================================================================ flash cards
static uint32_t fnv(const std::string &s)
{
    uint32_t h = 2166136261u;
    for (unsigned char c : s) h = (h ^ c) * 16777619u;
    return h ? h : 1;
}

// a field from a deck file: Anki's HTML and the \n written out turned into plain lines
static std::string field(const std::string &s0)
{
    std::string s, o;
    // HTML line breaks and blocks
    for (size_t i = 0; i < s0.size(); i++) {
        if (s0[i] == '<') {
            size_t e = s0.find('>', i);
            if (e != std::string::npos && e - i < 40) {
                std::string tag = fold(s0.substr(i + 1, e - i - 1));
                if (tag == "br" || tag == "br/" || tag == "br /" || tag == "div" || tag == "/div" || tag == "p" || tag == "/p") s += '\n';
                else if (tag == "b" || tag == "/b" || tag == "strong" || tag == "/strong") s += "**";
                else if (tag == "i" || tag == "/i" || tag == "em" || tag == "/em") s += "*";
                i = e;
                continue;
            }
        }
        if (s0[i] == '\\' && i + 1 < s0.size() && s0[i + 1] == 'n') { s += '\n'; i++; continue; }
        s += s0[i];
    }
    static const char *const ENT[][2] = {{"&nbsp;", " "}, {"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}};
    for (auto &e : ENT) {
        size_t k;
        while ((k = s.find(e[0])) != std::string::npos) s.replace(k, strlen(e[0]), e[1]);
    }
    // quotes around a whole field (CSV)
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\n' || s[a] == '\r')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\n' || s[b - 1] == '\r')) b--;
    return s.substr(a, b - a);
}

void cards_parse(const std::string &text, const std::string &deck_key, std::vector<Card> &out, std::string *name)
{
    out.clear();
    std::string q, a;
    int mode = 0;   // 1: in a Q:, 2: in an A:
    bool any = false;
    auto flush = [&]() {
        if (mode && !q.empty() && !a.empty()) {
            Card c{field(q), field(a), 0};
            c.id = fnv(deck_key + "\x1f" + c.front);
            out.push_back(c);
        }
        q.clear(), a.clear(), mode = 0;
    };
    size_t p = 0;
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        std::string l = text.substr(p, e - p);
        p = e + 1;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l.empty()) { if (mode == 2) flush(); continue; }
        if (l[0] == '#') {
            if (!any && name && l.size() > 2 && l[1] == ' ' && name->empty()) *name = l.substr(2);
            continue;
        }
        any = true;
        if (!strncasecmp(l.c_str(), "Q:", 2)) { flush(); q = l.substr(2); mode = 1; continue; }
        if (!strncasecmp(l.c_str(), "A:", 2) && mode == 1) { a = l.substr(2); mode = 2; continue; }
        if (mode == 1) { q += "\n" + l; continue; }
        if (mode == 2) { a += "\n" + l; continue; }
        size_t t = l.find('\t'), sep = 1;
        if (t == std::string::npos) { t = l.find(" :: "); sep = 4; }
        if (t == std::string::npos) continue;
        std::string back = l.substr(t + sep);
        size_t t2 = back.find('\t');
        if (t2 != std::string::npos) back = back.substr(0, t2);
        Card c{field(l.substr(0, t)), field(back), 0};
        if (c.front.empty() || c.back.empty()) continue;
        c.id = fnv(deck_key + "\x1f" + c.front);
        out.push_back(c);
    }
    flush();
}

bool deck_load(const std::string &p, std::vector<Card> &out, std::string *name)
{
    std::string t;
    out.clear();
    if (!read_file(path("/knowledge/") + p, t, 512 * 1024)) return false;
    cards_parse(t, "d:" + p, out, name);
    return true;
}

bool deck_add(const std::string &p, const std::string &front, const std::string &back)
{
    auto one = [](const std::string &s) {
        std::string o;
        for (char c : s) { if (c == '\n') o += "\\n"; else if (c == '\t') o += ' '; else o += c; }
        return o;
    };
    FILE *f = fopen((path("/knowledge/") + p).c_str(), "ab");
    if (!f) return false;
    std::string l = one(front) + "\t" + one(back) + "\n";
    bool ok = fwrite(l.data(), 1, l.size(), f) == l.size();
    fclose(f);
    return ok;
}

bool deck_new(const std::string &name, std::string &p)
{
    std::string n;
    for (char c : name) if (!strchr("/\\:*?\"<>|", c)) n += c;
    while (!n.empty() && (n.back() == ' ' || n.back() == '.')) n.pop_back();
    if (n.empty()) return false;
    p = "cards/" + n + ".txt";
    struct stat st;
    if (stat((path("/knowledge/") + p).c_str(), &st) == 0) return true;
    return write_file(path("/knowledge/") + p, "# " + n + "\n# One card a line: front, a Tab, back. Or: front :: back\n");
}

static std::map<uint32_t, Srs> s_srs;
static bool s_srs_loaded, s_srs_dirty;
static void srs_load()
{
    if (s_srs_loaded) return;
    s_srs_loaded = true;
    std::string t;
    if (!read_file(path("/knowledge/srs.txt"), t, 2 << 20)) return;
    size_t a = 0;
    while (a < t.size()) {
        size_t b = t.find('\n', a);
        if (b == std::string::npos) b = t.size();
        unsigned id, reps, ivl, ease, lapses;
        int due;
        if (t[a] != '#' && sscanf(t.c_str() + a, "%x %u %u %u %d %u", &id, &reps, &ivl, &ease, &due, &lapses) == 6)
            s_srs[id] = {(uint16_t)reps, (uint16_t)ivl, (uint16_t)ease, (uint16_t)lapses, due};
        a = b + 1;
    }
}
bool srs_get(uint32_t id, Srs *out)
{
    srs_load();
    auto it = s_srs.find(id);
    if (it == s_srs.end()) return false;
    if (out) *out = it->second;
    return true;
}
bool srs_due(uint32_t id)
{
    Srs s;
    return srs_get(id, &s) && s.due <= today();
}
static Srs next_state(const Srs *have, int grade)
{
    Srs s = have ? *have : Srs{0, 0, 250, 0, today()};
    int ivl = s.ivl;
    switch (grade) {
        case 1:
            if (s.reps) s.lapses++;
            s.reps = 0, ivl = 0;
            s.ease = (uint16_t)std::max(130, s.ease - 20);
            break;
        case 2:
            ivl = s.reps == 0 ? 1 : std::max(1, ivl * 12 / 10);
            s.ease = (uint16_t)std::max(130, s.ease - 15);
            s.reps++;
            break;
        case 3:
            ivl = s.reps == 0 ? 1 : s.reps == 1 ? 3 : std::max(ivl + 1, ivl * s.ease / 100);
            s.reps++;
            break;
        default:
            ivl = s.reps == 0 ? 3 : std::max(ivl + 2, ivl * s.ease * 13 / 1000);
            s.ease = (uint16_t)std::min(400, s.ease + 15);
            s.reps++;
            break;
    }
    s.ivl = (uint16_t)std::min(ivl, 3650);
    s.due = today() + s.ivl;
    return s;
}
void srs_answer(uint32_t id, int grade)
{
    srs_load();
    auto it = s_srs.find(id);
    s_srs[id] = next_state(it == s_srs.end() ? nullptr : &it->second, grade);
    s_srs_dirty = true;
}
int srs_next_ivl(uint32_t id, int grade)
{
    srs_load();
    auto it = s_srs.find(id);
    return next_state(it == s_srs.end() ? nullptr : &it->second, grade).ivl;
}
void srs_save()
{
    if (!s_srs_dirty) return;
    std::string o = "# MicroKnowledge flash cards: id reps interval(days) ease(%) due(study day) lapses\n";
    char b[64];
    for (auto &x : s_srs) {
        snprintf(b, sizeof b, "%08x %u %u %u %d %u\n", (unsigned)x.first, x.second.reps, x.second.ivl, x.second.ease, (int)x.second.due, x.second.lapses);
        o += b;
    }
    if (write_file(path("/knowledge/srs.txt"), o)) s_srs_dirty = false;
}

void decks_scan(std::vector<Deck> &out)
{
    out.clear();
    std::vector<std::string> files;
    list_dir(path("/knowledge/cards"), false, files);
    std::vector<Card> cards;
    auto add = [&](const std::string &p, const std::string &fallback, bool course) {
        Deck d;
        d.path = p;
        d.course = course;
        std::string name;
        if (!deck_load(p, cards, &name)) return;
        d.name = course ? fallback : (name.empty() ? fallback : name);
        d.total = (int)cards.size();
        for (auto &c : cards) {
            Srs s;
            if (!srs_get(c.id, &s)) d.fresh++;
            else if (s.due <= today()) d.due++;
        }
        out.push_back(d);
    };
    for (auto &f : files)
        if (ends_with(f, ".txt") || ends_with(f, ".tsv") || ends_with(f, ".csv")) add("cards/" + f, file_title(f), false);
    for (auto &c : courses())
        if (c.cards) add("learn/" + c.dir + "/cards.txt", c.name, true);
}

int cards_due_total(int *decks)
{
    std::vector<Deck> v;
    decks_scan(v);
    int n = 0;
    for (auto &d : v) n += d.due;
    if (decks) *decks = (int)v.size();
    return n;
}

}  // namespace lib
