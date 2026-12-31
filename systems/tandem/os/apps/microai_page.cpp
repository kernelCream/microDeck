// Laying out and drawing Markdown (microai/page.h).
#include "microai/page.h"
#include "theme.h"
#include "util.h"
#include <algorithm>
#include <ctype.h>
#include <string.h>

namespace md {
static const Font &font(Face f) { return f == BOLD ? F12B : f == ITALIC ? F12I : f == BIG ? F16 : F12; }
static const TermFont &code_font() { return mono_font(3); }
static int wide(uint32_t cp, Face f) { return f == MONO ? code_font().w : letter_w(cp, font(f)); }
static int wide(const char *s, size_t n, Face f) { int w = 0; const char *e = s + n; while (s < e) w += wide(utf8_next(s), f); return w; }

// ---------------------------------------------------------------- letters
static void utf8(std::string &o, uint32_t c)
{
    if (c < 0x80) o += (char)c;
    else if (c < 0x800) o += (char)(0xC0 | c >> 6), o += (char)(0x80 | (c & 63));
    else if (c < 0x10000) o += (char)(0xE0 | c >> 12), o += (char)(0x80 | (c >> 6 & 63)), o += (char)(0x80 | (c & 63));
    else o += (char)(0xF0 | c >> 18), o += (char)(0x80 | (c >> 12 & 63)), o += (char)(0x80 | (c >> 6 & 63)), o += (char)(0x80 | (c & 63));
}
// What the fonts lack becomes something they have; pictures (emoji) are left out.
void Doc::put(uint32_t c)
{
    static const struct { uint32_t c; const char *s; } AS[] = {
        {0x2002, " "}, {0x2003, " "}, {0x2009, " "}, {0x200A, " "}, {0x202F, "\xC2\xA0"}, {0x2010, "-"}, {0x2011, "-"}, {0x2015, "\xE2\x80\x94"}, {0x2043, "\xE2\x80\xA2"}, {0x2219, "\xC2\xB7"}, {0x22C5, "\xC2\xB7"},
        {0x21D2, "\xE2\x86\x92"}, {0x27F6, "\xE2\x86\x92"}, {0x2794, "\xE2\x86\x92"}, {0x21D0, "\xE2\x86\x90"}, {0x2245, "\xE2\x89\x88"}, {0x2261, "="}, {0x2217, "*"}, {0x2705, "\xE2\x9C\x93"}, {0x2714, "\xE2\x9C\x93"},
        {0x274C, "\xE2\x9C\x97"}, {0x2718, "\xE2\x9C\x97"}, {0x2B50, "\xE2\x98\x85"}, {0x2606, "\xE2\x98\x85"}, {0x2044, "/"}, {0x2215, "/"}, {0x2208, " in "}, {0x2229, "&"}, {0x2016, "||"}, {0x201A, ","}, {0x201E, "\""}, {0x2039, "<"}, {0x203A, ">"}};
    if (c == '\t') c = ' ';
    if (c < 0x20 || c == 0x7F || (c >= 0x200B && c <= 0x200F) || c == 0x2060 || c == 0xFEFF || c == 0xAD) return;
    if (c >= 0x7F && !has_letter(c, F12)) {
        for (auto &a : AS) if (a.c == c) { out += a.s; return; }
        if ((c >= 0x1F000 && c < 0x20000) || (c >= 0x2600 && c < 0x27C0) || (c >= 0x2B00 && c < 0x2C00) || (c >= 0xFE00 && c < 0xFE10) || c == 0x20E3) return;
        c = '?';
    }
    utf8(out, c);
}

// ---------------------------------------------------------------- inside a line
static bool space(char c) { return c == ' ' || c == '\n' || c == '\t'; }
static bool word(char c) { return isalnum((uint8_t)c) || (uint8_t)c >= 0x80; }

void Doc::inlines(const std::string &s, size_t a, size_t b, Face base, bool open, std::vector<Run> *r)
{
    bool bold = false, ital = false;
    const auto run = [&](Face f, bool dim) {   // from here on in this face
        if (!r->empty() && r->back().off + r->back().n == out.size() && r->back().face == f && r->back().dim == dim) return;
        r->push_back({(uint32_t)out.size(), 0, f, dim});
    };
    const auto now = [&] { return base == BIG ? BIG : bold || base == BOLD ? BOLD : ital ? ITALIC : base; };
    const auto end = [&] { if (!r->empty()) r->back().n = (uint32_t)out.size() - r->back().off; };
    const auto turn = [&] { end(), run(now(), false); };
    const auto closes = [&](size_t i, char c, size_t n) {   // the same mark later on, after a letter
        for (size_t k = i; k + n <= b; k++) {
            if (s[k] == '\\') { k++; continue; }
            if (s[k] != c) continue;
            size_t m = 1;
            while (k + m < b && s[k + m] == c) m++;
            if (k > i && !space(s[k - 1]) && (m == n || m == 3) && (c != '_' || k + m >= b || !word(s[k + m]))) return true;
            k += m - 1;
        }
        return open;
    };
    run(now(), false);
    for (size_t i = a; i < b;) {
        const char c = s[i];
        if (c == '\\' && i + 1 < b && ispunct((uint8_t)s[i + 1])) { put((uint8_t)s[i + 1]), i += 2; continue; }
        if (c == '`') {
            size_t n = 1;
            while (i + n < b && s[i + n] == '`') n++;
            const std::string mark(n, '`');
            size_t e = s.find(mark, i + n);
            if (e == std::string::npos || e >= b) e = open ? b : std::string::npos;
            if (e != std::string::npos) {
                size_t p = i + n, q = e;
                if (q > p + 2 && s[p] == ' ' && s[q - 1] == ' ') p++, q--;
                end(), run(MONO, false);
                const char *t = s.c_str() + p, *te = s.c_str() + q;
                while (t < te) { const uint32_t cp = utf8_next(t); put(cp == '\n' ? ' ' : cp); }
                turn(), i = std::min(b, e + n);
                continue;
            }
            out.append(mark), i += n;
            continue;
        }
        if (c == '*' || c == '_') {
            size_t n = 1;
            while (i + n < b && s[i + n] == c) n++;
            const bool before = i > a && !space(s[i - 1]), after = i + n < b && !space(s[i + n]);
            const bool inword = c == '_' && i > a && word(s[i - 1]) && i + n < b && word(s[i + n]);
            const size_t most = n;
            const bool times = c == '*' && n == 1 && i > a && isdigit((uint8_t)s[i - 1]) && i + 1 < b && isdigit((uint8_t)s[i + 1]);   // 2*3
            if (!inword && !times && n <= 3) {
                if (n >= 2 && bold && before) bold = false, n -= 2, i += 2;
                if (n && n != 2 && ital && before) ital = false, n--, i++;
                if (n >= 2 && !bold && after && closes(i + n, c, 2)) bold = true, n -= 2, i += 2;
                if (n == 1 && !ital && after && closes(i + n, c, 1)) ital = true, n--, i++;
            }
            if (n != most) turn();
            out.append(n, c), i += n;
            continue;
        }
        if (c == '~' && i + 1 < b && s[i + 1] == '~') { i += 2; continue; }
        if (deep < 3 && (c == '[' || (c == '!' && i + 1 < b && s[i + 1] == '[')) && !(i > a && s[i - 1] == ']')) {   // [words](address): both, the address softer
            const size_t t = i + (c == '!') + 1;
            size_t m = t;
            for (int deep = 1; m < b; m++) { if (s[m] == '[') deep++; else if (s[m] == ']' && !--deep) break; }
            if (m + 1 < b && s[m + 1] == '(') {
                size_t e = m + 2;
                for (int deep = 1; e < b; e++) { if (s[e] == '(') deep++; else if (s[e] == ')' && !--deep) break; }
                if (e < b || open) {
                    end();
                    deep++, inlines(s, t, m, now(), open, r), deep--;
                    const std::string to = s.substr(m + 2, std::min(e, b) - m - 2), says = s.substr(t, m - t);
                    if (!to.empty() && to != says && to.find("://") != std::string::npos && e < b) {
                        end(), run(now() == BIG ? BIG : TEXT, true);
                        out += " (" + util::trim(to.substr(to.find("://") + 3, to.find(' ') == std::string::npos ? std::string::npos : to.find(' ') - to.find("://") - 3)) + ")";
                    }
                    turn(), i = std::min(b, e + 1);
                    continue;
                }
            }
        }
        if (c == '<') {
            const std::string t = util::lower(s.substr(i, std::min<size_t>(6, b - i)));
            if (t.compare(0, 4, "<br>") == 0 || t.compare(0, 5, "<br/>") == 0 || t == "<br />") { while (out.size() && out.back() == ' ') out.pop_back(); out += '\n', i = s.find('>', i) + 1; continue; }
            if (t.compare(0, 5, "<http") == 0) { const size_t e = s.find('>', i); if (e != std::string::npos && e < b) { out.append(s, i + 1, e - i - 1), i = e + 1; continue; } }
            if (t.compare(0, 5, "<sub>") == 0 || t.compare(0, 5, "<sup>") == 0) { if (t[3] == 'p') out += '^'; i += 5; continue; }
            if (t == "</sub>" || t == "</sup>") { i += 6; continue; }
        }
        if (c == '&') {
            static const struct { const char *n; char c; } E[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&#39;", '\''}, {"&nbsp;", ' '}};
            bool did = false;
            for (auto &q : E) if (!did && s.compare(i, strlen(q.n), q.n) == 0) out += q.c, i += strlen(q.n), did = true;
            if (did) continue;
        }
        if (c == '\n') {   // two spaces or a \ before it: a new line, else a space
            const bool hard = i >= a + 2 && s[i - 1] == ' ' && s[i - 2] == ' ';
            while (!out.empty() && out.back() == ' ' && out.size() > r->back().off) out.pop_back();
            out += hard ? '\n' : ' ', i++;
            while (i < b && s[i] == ' ') i++;
            continue;
        }
        const char *p = s.c_str() + i;
        put(utf8_next(p));
        i = (size_t)(p - s.c_str());
    }
    end();
    r->erase(std::remove_if(r->begin(), r->end(), [](const Run &q) { return !q.n; }), r->end());
}

// ---------------------------------------------------------------- words into lines
int Doc::flow(const std::vector<Run> &r, int x0, int w, int y, int lh)
{
    struct At { size_t run; uint32_t off; };
    const auto lay = [&](At a, At e) {   // what's between the two on the line at y
        int x = x0;
        for (size_t k = a.run; k < r.size() && k <= e.run; k++) {
            const uint32_t from = k == a.run ? a.off : r[k].off, to = k == e.run ? e.off : r[k].off + r[k].n;
            for (uint32_t p = from; p < to;) {   // a Frag holds up to 32 KB
                uint32_t n = std::min<uint32_t>(to - p, 30000);
                while (n > 1 && p + n < to && ((uint8_t)out[p + n] & 0xC0) == 0x80) n--;
                frags.push_back({(int16_t)x, (int16_t)n, y, p, r[k].face, r[k].dim});
                x += wide(out.data() + p, n, r[k].face), p += n;
            }
        }
    };
    if (r.empty()) return y;
    At line = {0, r[0].off}, brk = {0, 0};
    int x = 0, xb = 0;
    bool can = false;
    for (size_t k = 0; k < r.size(); k++) {
        for (uint32_t p = r[k].off; p < r[k].off + r[k].n;) {
            const char *s = out.c_str() + p, *q = s;
            const uint32_t cp = utf8_next(q), next = p + (uint32_t)(q - s);
            if (cp == '\n') { lay(line, {k, p}), y += lh, line = {k, next}, x = 0, can = false, p = next; continue; }
            const int cw = wide(cp, r[k].face);
            if (cp == ' ') { x += cw, p = next, brk = {k, next}, xb = x, can = true; continue; }
            if (x + cw > w && x > 0) {
                if (can) lay(line, brk), line = brk, x -= xb;
                else lay(line, {k, p}), line = {k, p}, x = 0;
                y += lh, can = false;
                continue;   // the same letter again: what's left may still be too wide
            }
            x += cw, p = next;
            if ((cp == '-' || cp == '/' || cp == 0x2013 || cp == 0x2014) && next < out.size() && (cp != '-' || isalpha((uint8_t)out[next]))) brk = {k, next}, xb = x, can = true;
        }
    }
    lay(line, {r.size() - 1, r.back().off + r.back().n});
    return y + lh;
}

// ---------------------------------------------------------------- tables
static std::vector<std::string> cells(const std::string &l)
{
    std::vector<std::string> v(1);
    std::string t = util::trim(l);
    if (!t.empty() && t[0] == '|') t.erase(0, 1);
    bool code = false;
    for (size_t i = 0; i < t.size(); i++) {
        if (t[i] == '\\' && i + 1 < t.size() && t[i + 1] == '|') { v.back() += '|', i++; continue; }
        if (t[i] == '`') code = !code;
        if (t[i] == '|' && !code) { if (i + 1 < t.size()) v.push_back(""); } else v.back() += t[i];
    }
    for (auto &c : v) c = util::trim(c);
    return v;
}
static bool dashes(const std::string &l)   // the line under a table's head
{
    bool any = false, bar = false;
    for (char c : l) { if (c == '-') any = true; else if (c == '|') bar = true; else if (c != ':' && c != ' ') return false; }
    return any && bar;
}
int Doc::table(const std::vector<std::string> &rows, int y, bool open)
{
    struct Cell { std::vector<Run> r; int full = 0, word = 0; };
    std::vector<std::vector<Cell>> t;
    size_t n = 0;
    bool head = false;
    for (size_t i = 0; i < rows.size(); i++) {
        if (dashes(rows[i])) { head |= t.size() == 1; continue; }
        t.push_back({});
        for (auto &c : cells(rows[i])) {
            Cell k;
            inlines(c, 0, c.size(), t.size() == 1 ? BOLD : TEXT, open && i + 1 == rows.size(), &k.r);
            int w = 0;
            for (auto &q : k.r) for (const char *p = out.c_str() + q.off, *e = p + q.n; p < e;) { const uint32_t cp = utf8_next(p); const int cw = wide(cp, q.face); k.full += cw; w = cp == ' ' ? 0 : w + cw; k.word = std::max(k.word, w); }
            t.back().push_back(std::move(k));
        }
        n = std::max(n, t.back().size());
    }
    if (t.empty()) return y;
    constexpr int GAP = 12, PAD = 3;
    std::vector<int> full(n), word(n), w(n);
    int fulls = 0, words = 0;
    for (auto &row : t) for (size_t c = 0; c < row.size(); c++) full[c] = std::max(full[c], row[c].full), word[c] = std::max(word[c], row[c].word);
    for (size_t c = 0; c < n; c++) fulls += full[c], words += word[c];
    const int room = width - GAP * (int)(n - 1);
    y += 2;
    if (words > room || n > 6) {   // too wide for columns: a row becomes a few lines, each cell after its column's name
        for (size_t i = head ? 1 : 0; i < t.size(); i++) {
            for (size_t c = 0; c < t[i].size(); c++) {
                std::vector<Run> r;
                if (!c) { r = t[i][0].r; for (auto &q : r) if (q.face == TEXT) q.face = BOLD; }
                else {
                    if (head && c < t[0].size()) for (auto q : t[0][c].r) q.dim = true, q.face = q.face == BOLD ? TEXT : q.face, r.push_back(q);
                    if (!r.empty()) { r.push_back({(uint32_t)out.size(), 2, TEXT, true}); out += ": "; }
                    r.insert(r.end(), t[i][c].r.begin(), t[i][c].r.end());
                }
                y = flow(r, c ? 10 : 0, width - (c ? 10 : 0), y, LH);
            }
            y += 3;
            frags.push_back({0, (int16_t)width, y, 0, LINE, true});
            y += 4;
        }
        if (head && t.size() == 1) for (auto &c : t[0]) y = flow(c.r, 0, width, y, LH);   // only its head has come yet
        return y;
    }
    if (fulls <= room) w = full;
    else {   // each its longest word, and what's over by how much they'd like
        const int want = fulls - words, spare = room - words;
        for (size_t c = 0; c < n; c++) w[c] = word[c] + (want ? (full[c] - word[c]) * spare / want : 0);
    }
    int all = GAP * (int)(n - 1);
    for (int v : w) all += v;
    for (size_t i = 0; i < t.size(); i++) {
        int x = 0, below = y + PAD + LH;
        for (size_t c = 0; c < t[i].size(); c++) { below = std::max(below, flow(t[i][c].r, x, w[c] + 1, y + PAD, LH)); x += w[c] + GAP; }
        y = below + PAD - 1;
        frags.push_back({0, (int16_t)all, y, 0, LINE, i > 0 || !head});
        y++;
    }
    return y + 4;
}

// ---------------------------------------------------------------- blocks
static size_t indent(const std::string &s, size_t a, size_t b) { size_t n = 0; for (; a < b; a++) if (s[a] == ' ') n++; else if (s[a] == '\t') n += 4; else break; return n; }
static size_t marker(const std::string &s, size_t p, size_t b, int *num)   // of a list: how long it is, with its space; 0: none
{
    *num = -1;
    if (p + 1 < b && strchr("-*+", s[p]) && s[p + 1] == ' ') return 2;
    size_t d = p;
    while (d < b && d - p < 4 && isdigit((uint8_t)s[d])) d++;
    if (d == p || d + 1 >= b || (s[d] != '.' && s[d] != ')') || s[d + 1] != ' ') return 0;
    *num = atoi(s.c_str() + p);
    return d - p + 2;
}
static size_t fence(const std::string &s, size_t p, size_t b) { size_t n = 0; while (p + n < b && (s[p + n] == '`' || s[p + n] == '~') && s[p + n] == s[p]) n++; return n >= 3 ? n : 0; }
static bool rule(const std::string &s, size_t p, size_t b)
{
    int n = 0;
    for (size_t i = p; i < b; i++) { if (s[i] == ' ') continue; if (s[i] != s[p] || !strchr("-*_", s[i])) return false; n++; }
    return n >= 3;
}

void Doc::set(const std::string &s, int w, bool more, bool open)
{
    size_t at = 0;
    if (more && w == width && !blocks.empty() && blocks.back().src <= s.size()) {   // from the last block but one on: a line that's still coming can turn out to belong to it
        const Block b = blocks[blocks.size() - std::min<size_t>(2, blocks.size())];
        blocks.resize(blocks.size() - std::min<size_t>(2, blocks.size())), out.resize(b.out), frags.resize(b.frag), at = b.src;
    } else blocks.clear(), out.clear(), frags.clear();
    width = w;
    const size_t end = s.size();
    const auto eol = [&](size_t i) { const size_t e = s.find('\n', i); return e == std::string::npos ? end : e; };
    const auto skip = [&](size_t i, size_t e) { while (i < e && (s[i] == ' ' || s[i] == '\t')) i++; return i; };
    std::vector<Run> r;
    while (at < end) {
        size_t e = eol(at), p = skip(at, e);
        if (p == e) { at = e + 1; continue; }
        Block b = {PARA, 0, 0, 0, (uint32_t)at, (uint32_t)out.size(), (uint32_t)frags.size()};
        const Block *last = blocks.empty() ? nullptr : &blocks.back();
        const size_t in = indent(s, at, e);
        int num = -1, y = last ? last->y + last->h : 0;
        size_t mk = 0, f = 0, hashes = 0;
        if (last && last->kind == ITEM && !marker(s, p, e, &num) && in < 2) y += 4;   // a list is over
        while (p + hashes < e && s[p + hashes] == '#') hashes++;
        const auto starts = [&](size_t i, size_t j) {   // a line that begins something else, so the paragraph ends before it
            int q;
            size_t h = 0;
            while (i + h < j && s[i + h] == '#') h++;
            return i == j || fence(s, i, j) || rule(s, i, j) || (h && h < 7 && i + h < j && s[i + h] == ' ') || s[i] == '>' || s[i] == '|' || marker(s, i, j, &q);
        };
        r.clear();
        if ((f = fence(s, p, e))) {
            b.kind = CODE, y += 5;
            const char q = s[p];
            size_t i = e + 1;
            y += 5;
            const int cols = std::max(4, (w - 14) / code_font().w);
            while (i < end) {
                const size_t j = eol(i), k = skip(i, j);
                if (k < j && s[k] == q && fence(s, k, j) >= f && skip(k + fence(s, k, j), j) == j) { i = j + 1; break; }
                size_t c = i;
                for (size_t u = 0; u < in && c < j && s[c] == ' '; u++) c++;
                const char *t = s.c_str() + c, *te = s.c_str() + j;
                do {   // a long line goes on below, a little further in
                    const uint32_t o = (uint32_t)out.size();
                    const bool on = t > s.c_str() + c;
                    for (int n = on ? 2 : 0; n < cols && t < te; n++) { if (*t == '\t') { out += "    ", n += 3, t++; } else { const uint32_t cp = utf8_next(t); if (cp != '\r') utf8(out, cp); } }
                    if (out.size() > o) frags.push_back({(int16_t)(7 + (on ? 2 * code_font().w : 0)), (int16_t)(out.size() - o), y, o, MONO, false});
                    y += CODE_LH;
                } while (t < te);
                i = j + 1;
            }
            y += 10, at = std::min(i, end);
        } else if (hashes && hashes < 7 && p + hashes < e && s[p + hashes] == ' ') {
            b.kind = HEAD, b.level = (uint8_t)hashes;
            size_t q = e;
            while (q > p && (s[q - 1] == ' ' || s[q - 1] == '#')) q--;
            const Face face = hashes < 3 ? BIG : BOLD;
            if (q > p + hashes) inlines(s, p + hashes + 1, std::max(q, p + hashes + 1), face, open && e == end, &r);
            y = flow(r, 0, w, y + (last ? hashes < 3 ? 6 : 3 : 0), face == BIG ? 21 : LH) + 3, at = e + 1;
        } else if (rule(s, p, e)) {
            b.kind = RULE;
            frags.push_back({0, (int16_t)w, y + 5, 0, LINE, false});
            y += 13, at = e + 1;
        } else if (s[p] == '>') {
            b.kind = QUOTE;
            std::string t;
            size_t i = at;
            while (i < end) {
                const size_t j = eol(i), k = skip(i, j);
                if (k == j || s[k] != '>') break;
                t += s.substr(k + 1 + (k + 1 < j && s[k + 1] == ' '), j > k + 1 ? j - k - 1 - (s[k + 1] == ' ') : 0) + "  \n";   // its lines as they are
                i = j + 1;
            }
            while (!t.empty() && space(t.back())) t.pop_back();
            inlines(t, 0, t.size(), TEXT, open && i >= end, &r);
            for (auto &q : r) q.dim = true;
            y = flow(r, 12, w - 12, y, LH) + 6, at = std::min(i, end);
        } else if ([&] {
                       const size_t j = e < end ? eol(e + 1) : end;
                       return s.find('|', p) < e && (s[p] == '|' || (e < end && dashes(s.substr(e + 1, j - e - 1))));
                   }()) {
            b.kind = TABLE;
            std::vector<std::string> rows;
            size_t i = at;
            while (i < end) { const size_t j = eol(i); if (s.find('|', i) >= j) break; rows.push_back(s.substr(i, j - i)), i = j + 1; }
            y = table(rows, y, open && i >= end), at = std::min(i, end);
        } else {
            mk = marker(s, p, e, &num);
            int x = 0;
            size_t from = p;
            if (mk) {
                b.kind = ITEM, b.level = (uint8_t)std::min<size_t>(4, in / 2);
                if (last && last->kind == ITEM) {   // how deep, from what's above it: some write two spaces, some four
                    const uint8_t was = last->level;
                    if (b.level > was + 1) b.level = (uint8_t)(was + 1);
                }
                x = b.level * 12 + (num < 0 ? 12 : num > 99 ? 27 : num > 9 ? 21 : 16), from = p + mk;
                if (last && last->kind == PARA) y -= 2;
                const bool box = from + 3 < e && s[from] == '[' && strchr(" xX", s[from + 1]) && s[from + 2] == ']' && s[from + 3] == ' ';
                if (box) frags.push_back({(int16_t)(x - 12), 0, y, 0, s[from + 1] == ' ' ? BOX : TICKED, false}), from += 4, x += 3;
                else if (num < 0) frags.push_back({(int16_t)(x - 12), 0, y, 0, b.level & 1 ? RING : DOT, true});
                else { const std::string t = std::to_string(num) + "."; frags.push_back({(int16_t)(x - 4 - wide(t.data(), t.size(), TEXT)), (int16_t)t.size(), y, (uint32_t)out.size(), TEXT, true}); out += t; }
            } else if (last && last->kind == ITEM && in >= 2) x = std::min<int>(4, (int)in / 2 - 1) * 12 + 14, b.level = 1;   // goes with the item above
            size_t i = e + 1, to = e;
            while (i < end) { const size_t j = eol(i), k = skip(i, j); if (starts(k, j)) break; to = j, i = j + 1; }
            while (to > from && space(s[to - 1])) to--;
            inlines(s, from, std::max(from, to), TEXT, open && i >= end, &r);
            const int y1 = r.empty() ? y + LH : flow(r, x, std::max(20, w - x), y, LH);
            y = y1 + (mk ? 2 : 6), at = std::min(i, end);
        }
        b.y = last ? last->y + last->h : 0, b.h = y - b.y;
        blocks.push_back(b);
    }
    height = blocks.empty() ? 0 : blocks.back().y + blocks.back().h;
}

void Doc::plain(const std::string &s, int w)
{
    blocks.clear(), out.clear(), frags.clear(), width = w;
    for (const char *p = s.c_str(); *p;) { const uint32_t c = utf8_next(p); if (c == '\n') out += '\n'; else put(c); }
    while (!out.empty() && space(out.back())) out.pop_back();
    height = out.empty() ? LH : flow({{0, (uint32_t)out.size(), TEXT, false}}, 0, w, 0, LH);
    blocks.push_back({PARA, 0, 0, height, 0, 0, 0});
}
int Doc::widest() const { int m = 0; for (auto &f : frags) m = std::max(m, f.x + (f.face < LINE ? wide(out.data() + f.off, (size_t)f.n, f.face) : f.face == LINE ? f.n : 0)); return m; }

// ---------------------------------------------------------------- drawing
void Doc::draw(Gfx &g, int x, int y, Color ink) const
{
    const int top = g.clip.y - y, bot = g.clip.b() - y;
    size_t i = 0;
    while (i < blocks.size() && blocks[i].y + blocks[i].h <= top) i++;
    for (; i < blocks.size() && blocks[i].y < bot; i++) {
        const Block &b = blocks[i];
        if (b.kind == CODE) g.round({x, y + b.y + 1, width, b.h - 7}, RAD, th.card);
        if (b.kind == QUOTE) g.round({x + 2, y + b.y + 1, 3, b.h - 8}, 1, th.accent, 20);
        const size_t e = i + 1 < blocks.size() ? blocks[i + 1].frag : frags.size();
        for (size_t k = b.frag; k < e; k++) {
            const Frag &f = frags[k];
            if (f.y + 24 < top || f.y > bot) continue;
            const int fx = x + f.x, fy = y + f.y;
            const Color c = f.dim ? th.dim : ink;
            switch (f.face) {
                case MONO:
                    if (b.kind == CODE) { g.mono(fx, fy + 1, out.data() + f.off, f.n, code_font(), c); break; }
                    g.round({fx - 1, fy + 2, wide(out.data() + f.off, (size_t)f.n, MONO) + 2, 13}, 3, th.card);
                    g.mono(fx, fy + 4, out.data() + f.off, f.n, code_font(), c);
                    break;
                case LINE: g.hline(fx, fy, f.n, f.dim ? th.line : th.faint); break;
                case DOT: g.circle((float)fx + 4, (float)fy + 8.5f, 2.2f, c); break;
                case RING: g.ring((float)fx + 4, (float)fy + 8.5f, 2.4f, 1, c); break;
                case BOX: case TICKED: g.round_box({fx, fy + 3, 11, 11}, 3, f.face == BOX ? th.dim : th.accent, f.face == BOX ? th.bg : th.accent); if (f.face == TICKED) g.line((float)fx + 2.5f, (float)fy + 8.5f, (float)fx + 4.5f, (float)fy + 11, 1.4f, th.on_accent), g.line((float)fx + 4.5f, (float)fy + 11, (float)fx + 8.5f, (float)fy + 6, 1.4f, th.on_accent); break;
                default: g.text(fx, fy, out.substr(f.off, (size_t)f.n), font(f.face), c);
            }
        }
    }
}

std::string code_in(const std::string &s)
{
    std::string found, now;
    char q = 0;
    size_t f = 0;
    for (size_t i = 0; i < s.size();) {
        const size_t e = std::min(s.find('\n', i), s.size());
        size_t p = i;
        while (p < e && s[p] == ' ') p++;
        const size_t n = fence(s, p, e);
        if (!q && n) q = s[p], f = n, now.clear();
        else if (q && n >= f && s[p] == q && util::trim(s.substr(p + n, e - p - n)).empty()) q = 0, found = now;
        else if (q) now += s.substr(i, e - i) + "\n";
        i = e + 1;
    }
    return q && !now.empty() ? now : found;
}
}  // namespace md
