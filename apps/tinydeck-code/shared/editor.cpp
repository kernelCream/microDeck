#include "editor.h"
#include "code.h"
#include <algorithm>
#include <ctype.h>
#include <string.h>

bool is_ident_char(char c) { return isalnum((unsigned char)c) || c == '_'; }

// ================================================================ the lexer
static bool word_in(const char *w, int n, const char *const *list)
{
    for (; *list; list++)
        if ((int)strlen(*list) == n && !memcmp(*list, w, n)) return true;
    return false;
}
static const char *const KW_CONTROL[] = {"break", "do", "else", "elseif", "end", "for", "goto", "if", "in", "repeat", "return", "then", "until", "while", "function", nullptr};
static const char *const KW_STORAGE[] = {"local", "true", "false", "nil", "self", "and", "or", "not", nullptr};
static const char *const MODULES[] = {"string", "math", "table", "os", "io", "coroutine", "utf8", "scr", "lcd", "snd", "key", "sys", "fs", nullptr};
static const char *const BUILTINS[] = {"print", "pairs", "ipairs", "type", "tostring", "tonumber", "error", "assert", "pcall", "xpcall", "select",
                                       "next", "rawget", "rawset", "rawequal", "rawlen", "setmetatable", "getmetatable", "require", "load",
                                       "collectgarbage", "unpack", "btn", "btnp", "touch", "cls", "time", "sleep", "rnd", "flr", nullptr};

static int long_bracket(const char *s, int n, int i)   // at "[" "="* "[": returns the level, else -1
{
    if (i >= n || s[i] != '[') return -1;
    int j = i + 1, lvl = 0;
    while (j < n && s[j] == '=') { j++; lvl++; }
    return j < n && s[j] == '[' ? lvl : -1;
}
static int find_close(const char *s, int n, int i, int lvl)   // the index after "]" "="*lvl "]", or -1
{
    for (; i < n; i++) {
        if (s[i] != ']') continue;
        int j = i + 1, k = 0;
        while (j < n && s[j] == '=' && k < lvl) { j++; k++; }
        if (k == lvl && j < n && s[j] == ']') return j + 1;
    }
    return -1;
}

static uint8_t lex_lua(const char *s, int n, uint8_t state, uint8_t *st)
{
    int i = 0;
    if (state) {   // inside a long comment or string
        int lvl = state & 31;
        uint8_t style = (state & 0x40) ? ST_COMMENT : ST_STRING;
        int e = find_close(s, n, 0, lvl);
        int stop = e < 0 ? n : e;
        memset(st, style, stop);
        if (e < 0) return state;
        i = e;
    }
    bool funcname = false;   // after "function": the name is a function's
    while (i < n) {
        char c = s[i];
        if (c == ' ' || c == '\t') { st[i++] = ST_TEXT; continue; }
        if (c == '-' && i + 1 < n && s[i + 1] == '-') {
            int lvl = long_bracket(s, n, i + 2);
            if (lvl >= 0) {
                int e = find_close(s, n, i + 2, lvl);
                int stop = e < 0 ? n : e;
                memset(st + i, ST_COMMENT, stop - i);
                if (e < 0) return (uint8_t)(0x40 | lvl);
                i = e;
                continue;
            }
            memset(st + i, ST_COMMENT, n - i);
            return 0;
        }
        if (c == '"' || c == '\'') {
            st[i++] = ST_STRING;
            while (i < n) {
                if (s[i] == '\\' && i + 1 < n) {
                    int k = 2;
                    if (s[i + 1] == 'x') k = 4;
                    else if (isdigit((unsigned char)s[i + 1])) { while (k < 4 && i + k < n && isdigit((unsigned char)s[i + k])) k++; }
                    else if (s[i + 1] == 'u') { while (i + k < n && s[i + k - 1] != '}') k++; }
                    for (int j = 0; j < k && i < n; j++) st[i++] = ST_ESCAPE;
                    continue;
                }
                st[i] = ST_STRING;
                if (s[i++] == c) break;
            }
            continue;
        }
        if (c == '[') {
            int lvl = long_bracket(s, n, i);
            if (lvl >= 0) {
                int e = find_close(s, n, i, lvl);
                int stop = e < 0 ? n : e;
                memset(st + i, ST_STRING, stop - i);
                if (e < 0) return (uint8_t)(0x80 | lvl);
                i = e;
                continue;
            }
        }
        if (isdigit((unsigned char)c) || (c == '.' && i + 1 < n && isdigit((unsigned char)s[i + 1]))) {
            int j = i;
            if (c == '0' && j + 1 < n && (s[j + 1] == 'x' || s[j + 1] == 'X')) {
                j += 2;
                while (j < n && (isxdigit((unsigned char)s[j]) || s[j] == '.')) j++;
                if (j < n && (s[j] == 'p' || s[j] == 'P')) { j++; if (j < n && (s[j] == '+' || s[j] == '-')) j++; while (j < n && isdigit((unsigned char)s[j])) j++; }
            } else {
                while (j < n && (isdigit((unsigned char)s[j]) || s[j] == '.')) j++;
                if (j < n && (s[j] == 'e' || s[j] == 'E')) { j++; if (j < n && (s[j] == '+' || s[j] == '-')) j++; while (j < n && isdigit((unsigned char)s[j])) j++; }
            }
            memset(st + i, ST_NUMBER, j - i);
            i = j;
            continue;
        }
        if (isalpha((unsigned char)c) || c == '_') {
            int j = i;
            while (j < n && is_ident_char(s[j])) j++;
            int len = j - i;
            const char *w = s + i;
            // what comes next, past spaces
            int k = j;
            while (k < n && s[k] == ' ') k++;
            char next = k < n ? s[k] : 0;
            bool after_dot = i > 0 && (s[i - 1] == '.' || s[i - 1] == ':') && !(i > 1 && s[i - 2] == '.');
            uint8_t style;
            if (!after_dot && word_in(w, len, KW_CONTROL)) {
                style = ST_KEYWORD;
                if (len == 8 && !memcmp(w, "function", 8)) funcname = true;
            } else if (!after_dot && word_in(w, len, KW_STORAGE)) style = ST_STORAGE;
            else if (funcname) style = (next == '.' || next == ':') ? ST_TYPE : ST_FUNC;
            else if (next == '(' || next == '"' || next == '{' || (next == '\'' && !after_dot)) style = ST_FUNC;
            else if (!after_dot && word_in(w, len, MODULES)) style = ST_TYPE;
            else if (!after_dot && word_in(w, len, BUILTINS)) style = ST_FUNC;
            else {
                bool caps = len >= 2;
                for (int q = 0; q < len && caps; q++) caps = !islower((unsigned char)w[q]);
                bool letter = false;
                for (int q = 0; q < len; q++) letter |= isupper((unsigned char)w[q]) != 0;
                style = caps && letter ? ST_CONST : ST_VAR;
            }
            memset(st + i, style, len);
            i = j;
            continue;
        }
        if (c == '(' ) funcname = false;
        st[i++] = (c == '(' || c == ')' || c == '[' || c == ']' || c == '{' || c == '}') ? ST_PUNCT : ST_TEXT;
    }
    return 0;
}

static uint8_t lex_md(const char *s, int n, uint8_t state, uint8_t *st)
{
    bool fence = n >= 3 && !memcmp(s, "```", 3);
    if (state == 1 || fence) {
        memset(st, fence ? ST_DIM : ST_STRING, n);
        return fence ? (uint8_t)(state ^ 1) : state;
    }
    int i = 0;
    while (i < n && s[i] == ' ') st[i++] = ST_TEXT;
    if (i < n && s[i] == '#') { memset(st, ST_HEAD, n); return 0; }
    if (i < n && s[i] == '>') { memset(st + i, ST_COMMENT, n - i); return 0; }
    if (i + 1 < n && (s[i] == '-' || s[i] == '*' || s[i] == '+') && s[i + 1] == ' ') { st[i++] = ST_STORAGE; }
    while (i < n) {
        if (s[i] == '`') {
            int j = i + 1;
            while (j < n && s[j] != '`') j++;
            if (j < n) j++;
            memset(st + i, ST_STRING, j - i);
            i = j;
        } else if (s[i] == '*' && i + 1 < n && s[i + 1] == '*') {
            int j = i + 2;
            while (j + 1 < n && !(s[j] == '*' && s[j + 1] == '*')) j++;
            j = j + 1 < n ? j + 2 : n;
            memset(st + i, ST_KEYWORD, j - i);
            i = j;
        } else if (s[i] == '[') {
            int j = i;
            while (j < n && s[j] != ')') j++;
            if (j < n) j++;
            memset(st + i, ST_VAR, j - i);
            i = j;
        } else st[i++] = ST_TEXT;
    }
    return 0;
}

uint8_t lex_line(Lang lang, const char *s, int n, uint8_t state, uint8_t *st)
{
    if (lang == LANG_LUA) return lex_lua(s, n, state, st);
    if (lang == LANG_MD) return lex_md(s, n, state, st);
    memset(st, ST_TEXT, n);
    return 0;
}

// ================================================================ contents
static Pos end_of(Pos at, const std::string &s)
{
    size_t nl = s.rfind('\n');
    if (nl == std::string::npos) return Pos(at.line, at.col + (int)s.size());
    int k = (int)std::count(s.begin(), s.end(), '\n');
    return Pos(at.line + k, (int)(s.size() - nl - 1));
}

void Buffer::set_text(const std::string &s)
{
    L.clear();
    size_t a = 0;
    for (;;) {
        size_t b = s.find('\n', a);
        std::string ln = s.substr(a, b == std::string::npos ? std::string::npos : b - a);
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        // tabs become spaces (the editor works in spaces)
        for (size_t t; (t = ln.find('\t')) != std::string::npos;) ln.replace(t, 1, std::string(indent - (t % indent), ' '));
        L.push_back(ln);
        if (b == std::string::npos) break;
        a = b + 1;
    }
    if (L.empty()) L.push_back("");
    cur = anc = Pos();
    sel = false;
    U.clear(); R.clear();
    saved_depth = 0;
    dirty = false;
    lstate_ok = 0;
    top = hs = 0;
    version++;
}
std::string Buffer::text() const
{
    std::string s;
    for (size_t i = 0; i < L.size(); i++) { s += L[i]; if (i + 1 < L.size()) s += '\n'; }
    return s;
}
std::string Buffer::get(Pos a, Pos b) const
{
    if (b < a) std::swap(a, b);
    if (a.line == b.line) return L[a.line].substr(a.col, b.col - a.col);
    std::string s = L[a.line].substr(a.col);
    for (int i = a.line + 1; i < b.line; i++) { s += '\n'; s += L[i]; }
    s += '\n';
    s += L[b.line].substr(0, b.col);
    return s;
}
void Buffer::clamp(Pos &p) const
{
    if (p.line < 0) p = Pos(0, 0);
    if (p.line >= lines()) p = Pos(lines() - 1, (int)L.back().size());
    if (p.col < 0) p.col = 0;
    if (p.col > (int)L[p.line].size()) p.col = (int)L[p.line].size();
}
void Buffer::touched(int line)
{
    if (lstate_ok > line + 1) lstate_ok = line + 1;
    version++;
}
Pos Buffer::raw_insert(Pos at, const std::string &s)
{
    std::string tail = L[at.line].substr(at.col);
    L[at.line].erase(at.col);
    size_t a = 0;
    int line = at.line;
    for (;;) {
        size_t b = s.find('\n', a);
        if (b == std::string::npos) {
            L[line] += s.substr(a);
            break;
        }
        L[line] += s.substr(a, b - a);
        L.insert(L.begin() + line + 1, std::string());
        line++;
        a = b + 1;
    }
    Pos e(line, (int)L[line].size());
    L[line] += tail;
    touched(at.line);
    return e;
}
void Buffer::raw_erase(Pos a, Pos b)
{
    if (a.line == b.line) L[a.line].erase(a.col, b.col - a.col);
    else {
        L[a.line] = L[a.line].substr(0, a.col) + L[b.line].substr(b.col);
        L.erase(L.begin() + a.line + 1, L.begin() + b.line + 1);
    }
    touched(a.line);
}

// ================================================================ undoable changes
struct Group {   // the changes made while one of these lives undo as one
    Buffer &b;
    explicit Group(Buffer &buf) : b(buf) { if (!b.hold++) { b.coalescing = false; b.group++; } }
    ~Group() { if (!--b.hold) b.coalescing = false; }
};
void Buffer::replace(Pos a, Pos b, const std::string &s, bool coalesce)
{
    if (readonly) return;
    clamp(a); clamp(b);
    if (b < a) std::swap(a, b);
    Edit e;
    e.at = a;
    e.removed = get(a, b);
    e.inserted = s;
    e.cur0 = cur; e.anc0 = anc; e.sel0 = sel;
    if (!hold && !(coalesce && coalescing && !U.empty())) group++;
    e.group = group;
    coalescing = coalesce;
    raw_erase(a, b);
    Pos end = raw_insert(a, s);
    cur = anc = end;
    sel = false;
    want = -1;
    e.cur1 = end;
    U.push_back(e);
    if (U.size() > 400) { U.erase(U.begin(), U.begin() + 100); saved_depth -= 100; }
    R.clear();
    dirty = true;
}
bool Buffer::undo()
{
    if (U.empty()) return false;
    uint32_t g = U.back().group;
    while (!U.empty() && U.back().group == g) {
        Edit e = U.back();
        U.pop_back();
        raw_erase(e.at, end_of(e.at, e.inserted));
        raw_insert(e.at, e.removed);
        cur = e.cur0; anc = e.anc0; sel = e.sel0;
        R.push_back(e);
    }
    coalescing = false;
    dirty = (int)U.size() != saved_depth;
    want = -1;
    return true;
}
bool Buffer::redo()
{
    if (R.empty()) return false;
    uint32_t g = R.back().group;
    while (!R.empty() && R.back().group == g) {
        Edit e = R.back();
        R.pop_back();
        raw_erase(e.at, end_of(e.at, e.removed));
        raw_insert(e.at, e.inserted);
        cur = anc = e.cur1; sel = false;
        U.push_back(e);
    }
    coalescing = false;
    dirty = (int)U.size() != saved_depth;
    return true;
}

// ================================================================ selection and moving
void Buffer::range(Pos &a, Pos &b) const
{
    if (!has_sel()) { a = b = cur; return; }
    a = cur < anc ? cur : anc;
    b = cur < anc ? anc : cur;
}
void Buffer::move_to(Pos p, bool extend)
{
    clamp(p);
    if (extend) { if (!sel) { anc = cur; sel = true; } }
    else sel = false;
    cur = p;
    if (!extend) anc = cur;
    coalescing = false;
}
void Buffer::select_all() { anc = Pos(0, 0); cur = Pos(lines() - 1, (int)L.back().size()); sel = true; }
std::string Buffer::selected() const { Pos a, b; range(a, b); return get(a, b); }

void Buffer::left(bool extend)
{
    if (!extend && has_sel()) { Pos a, b; range(a, b); move_to(a, false); return; }
    Pos p = cur;
    if (p.col > 0) p.col--;
    else if (p.line > 0) p = Pos(p.line - 1, (int)L[p.line - 1].size());
    move_to(p, extend);
    want = -1;
}
void Buffer::right(bool extend)
{
    if (!extend && has_sel()) { Pos a, b; range(a, b); move_to(b, false); return; }
    Pos p = cur;
    if (p.col < (int)L[p.line].size()) p.col++;
    else if (p.line + 1 < lines()) p = Pos(p.line + 1, 0);
    move_to(p, extend);
    want = -1;
}
void Buffer::up(int n, bool extend)
{
    if (want < 0) want = cur.col;
    Pos p(cur.line - n, want);
    if (p.line < 0) p = Pos(0, n == 1 ? 0 : want);
    int w = want;
    move_to(p, extend);
    want = w;
}
void Buffer::down(int n, bool extend)
{
    if (want < 0) want = cur.col;
    Pos p(cur.line + n, want);
    if (p.line >= lines()) p = Pos(lines() - 1, n == 1 ? (int)L.back().size() : want);
    int w = want;
    move_to(p, extend);
    want = w;
}
void Buffer::home(bool extend)
{
    int first = indent_of(cur.line);
    move_to(Pos(cur.line, cur.col == first ? 0 : first), extend);
    want = -1;
}
void Buffer::end(bool extend) { move_to(Pos(cur.line, (int)L[cur.line].size()), extend); want = -1; }

static int cls(char c) { return is_ident_char(c) ? 2 : (c == ' ' ? 0 : 1); }
void Buffer::word_left(bool extend)
{
    Pos p = cur;
    if (p.col == 0) { left(extend); return; }
    const std::string &s = L[p.line];
    int i = p.col;
    while (i > 0 && s[i - 1] == ' ') i--;
    if (i > 0) { int k = cls(s[i - 1]); while (i > 0 && cls(s[i - 1]) == k) i--; }
    move_to(Pos(p.line, i), extend);
    want = -1;
}
void Buffer::word_right(bool extend)
{
    Pos p = cur;
    const std::string &s = L[p.line];
    if (p.col >= (int)s.size()) { right(extend); return; }
    int i = p.col, n = (int)s.size();
    while (i < n && s[i] == ' ') i++;
    if (i < n) { int k = cls(s[i]); while (i < n && cls(s[i]) == k) i++; }
    move_to(Pos(p.line, i), extend);
    want = -1;
}
std::string Buffer::word_at(Pos p, int *c0, int *c1) const
{
    const std::string &s = L[p.line];
    int a = p.col, b = p.col;
    while (a > 0 && is_ident_char(s[a - 1])) a--;
    while (b < (int)s.size() && is_ident_char(s[b])) b++;
    if (c0) *c0 = a;
    if (c1) *c1 = b;
    return s.substr(a, b - a);
}
bool Buffer::select_word_or_next()
{
    if (!has_sel()) {
        int a, b;
        if (word_at(cur, &a, &b).empty()) return false;
        anc = Pos(cur.line, a); cur = Pos(cur.line, b); sel = true;
        return true;
    }
    Pos a, b, fa, fb;
    range(a, b);
    if (!find(get(a, b), b, true, true, &fa, &fb)) return false;
    anc = fa; cur = fb; sel = true;
    return true;
}

// ================================================================ editing commands
int Buffer::indent_of(int line) const
{
    const std::string &s = L[line];
    int i = 0;
    while (i < (int)s.size() && s[i] == ' ') i++;
    return i;
}
static bool blank(const std::string &s) { return s.find_first_not_of(' ') == std::string::npos; }

// how many levels a Lua line opens (>0) beyond its own indent
static int lua_opens(const std::string &s)
{
    int net = 0, i = 0, n = (int)s.size();
    std::vector<uint8_t> st(n + 1);
    lex_lua(s.c_str(), n, 0, st.data());
    while (i < n) {
        if (st[i] == ST_KEYWORD && (i == 0 || !is_ident_char(s[i - 1]))) {
            int j = i;
            while (j < n && is_ident_char(s[j])) j++;
            std::string w = s.substr(i, j - i);
            if (w == "function" || w == "do" || w == "then" || w == "repeat" || w == "else") net++;
            else if (w == "end" || w == "until") net--;
            i = j;
            continue;
        }
        if (st[i] == ST_PUNCT) {
            if (s[i] == '(' || s[i] == '{' || s[i] == '[') net++;
            else net--;
        }
        i++;
    }
    // a line that starts by closing ("end)", "}") was already dedented: don't count that against it
    int k = 0;
    while (k < n && s[k] == ' ') k++;
    if (k < n && (s.compare(k, 3, "end") == 0 || s[k] == '}' || s[k] == ')' || s.compare(k, 4, "else") == 0 || s.compare(k, 5, "until") == 0))
        net++;
    return net;
}

void Buffer::type(const std::string &s)
{
    if (readonly || s.empty()) return;
    static const char *OPEN = "([{\"'", *CLOSE = ")]}\"'";
    char c = s.size() == 1 ? s[0] : 0;
    const char *op = c ? strchr(OPEN, c) : nullptr;
    if (has_sel()) {
        Pos a, b;
        range(a, b);
        if (op && lang != LANG_TEXT) {   // wrap the selection
            std::string in = get(a, b);
            Group g(*this);
            replace(a, b, std::string(1, c) + in + CLOSE[op - OPEN]);
            anc = Pos(a.line, a.col + 1);
            cur = end_of(anc, in);
            sel = true;
            return;
        }
        replace(a, b, s);
        return;
    }
    std::string &ln = L[cur.line];
    char next = cur.col < (int)ln.size() ? ln[cur.col] : 0;
    char prev = cur.col > 0 ? ln[cur.col - 1] : 0;
    // step over a closer that is already there
    if (c && strchr(CLOSE, c) && next == c) {
        uint8_t st[2];
        bool in_str = false;
        if (c == '"' || c == '\'') {
            std::vector<uint8_t> sv(ln.size() + 1);
            lex_styles(cur.line, sv.data());
            in_str = sv[cur.col] == ST_STRING;
        }
        (void)st;
        if (c != '"' && c != '\'' ? true : in_str) { move_to(Pos(cur.line, cur.col + 1), false); return; }
    }
    if (op && lang == LANG_LUA) {
        bool quote = c == '"' || c == '\'';
        bool ok = !next || next == ' ' || strchr(")]},;", next);
        if (quote) {
            std::vector<uint8_t> sv(ln.size() + 1, 0);
            lex_styles(cur.line, sv.data());
            bool in_str = cur.col > 0 && (sv[cur.col - 1] == ST_STRING || sv[cur.col - 1] == ST_COMMENT) && !(cur.col == (int)ln.size() && prev == c);
            ok = ok && !is_ident_char(prev) && !in_str;
        }
        if (ok) {
            replace(cur, cur, std::string(1, c) + CLOSE[op - OPEN], true);
            cur = anc = Pos(cur.line, cur.col - 1);
            return;
        }
    }
    replace(cur, cur, s, c && c != ' ');
    // a word that closes a block, typed at the start of a line: back out one level
    if (lang == LANG_LUA && cur.line > 0) {
        const std::string &l2 = L[cur.line];
        int ind = indent_of(cur.line);
        std::string w = l2.substr(ind, cur.col - ind);
        bool closer = (w == "end" || w == "else" || w == "elseif" || w == "until" || w == "}" || w == ")") && cur.col == (int)l2.size();
        if (closer) {
            int p = cur.line - 1;
            while (p > 0 && blank(L[p])) p--;
            int want_ind = indent_of(p) - (lua_opens(L[p]) > 0 ? 0 : indent);
            if (want_ind < 0) want_ind = 0;
            if (want_ind != ind) {
                Pos c0 = cur;
                replace(Pos(cur.line, 0), Pos(cur.line, ind), std::string(want_ind, ' '), true);
                cur = anc = Pos(c0.line, c0.col + want_ind - ind);
            }
        }
    }
}

void Buffer::newline()
{
    if (readonly) return;
    Group g(*this);
    if (has_sel()) { Pos a, b; range(a, b); replace(a, b, ""); }
    const std::string ln = L[cur.line];
    int base = std::min(indent_of(cur.line), cur.col);
    std::string before = ln.substr(0, cur.col), after = ln.substr(cur.col);
    // the spaces after the cursor go
    int sp = 0;
    while (sp < (int)after.size() && after[sp] == ' ') sp++;
    int lvl = base;
    bool opens = false;
    if (lang == LANG_LUA) { opens = lua_opens(before) > 0; if (opens) lvl += indent; }
    else if (!before.empty() && strchr("([{", before.back())) { opens = true; lvl += indent; }
    char prev = before.empty() ? 0 : before.back(), next = after.empty() ? 0 : after[sp < (int)after.size() ? sp : 0];
    bool between = (prev == '(' && next == ')') || (prev == '{' && next == '}') || (prev == '[' && next == ']');
    if (between) {
        replace(cur, Pos(cur.line, cur.col + sp), "\n" + std::string(lvl, ' ') + "\n" + std::string(base, ' '));
        cur = anc = Pos(cur.line - 1, lvl);
        return;
    }
    // Lua: a block opened at the end of the text, with nothing closing it below: close it
    if (lang == LANG_LUA && opens && after.find_first_not_of(' ') == std::string::npos) {
        std::string t = before;
        while (!t.empty() && t.back() == ' ') t.pop_back();
        bool block = false;
        auto ends = [&](const char *w) { size_t n = strlen(w); return t.size() >= n && !t.compare(t.size() - n, n, w) && (t.size() == n || !is_ident_char(t[t.size() - n - 1])); };
        if (ends("then") || ends("do") || ends("repeat")) block = true;
        if (!block && t.find("function") != std::string::npos && !t.empty() && t.back() == ')') block = true;
        if (block) {
            int nx = cur.line + 1;
            while (nx < lines() && blank(L[nx])) nx++;
            bool closed = nx < lines() && indent_of(nx) == base &&
                          (L[nx].compare(base, 3, "end") == 0 || L[nx].compare(base, 4, "else") == 0 || L[nx].compare(base, 5, "until") == 0);
            bool deeper = nx < lines() && indent_of(nx) > base;
            if (!closed && !deeper) {
                bool rep = ends("repeat");
                std::string close = rep ? "until " : "end";
                // inside a call or table ("f(function() ... end)") keep what followed
                replace(cur, Pos(cur.line, (int)ln.size()), "\n" + std::string(lvl, ' ') + "\n" + std::string(base, ' ') + close + after.substr(sp));
                cur = anc = Pos(cur.line - 1, lvl);
                return;
            }
        }
    }
    replace(cur, Pos(cur.line, cur.col + sp), "\n" + std::string(lvl, ' '));
    // a line of nothing but spaces left behind: VS Code trims it
    if (blank(L[cur.line - 1]) && !L[cur.line - 1].empty()) {
        Pos c0 = cur;
        replace(Pos(cur.line - 1, 0), Pos(cur.line - 1, (int)L[cur.line - 1].size()), "");
        cur = anc = c0;
    }
}

void Buffer::backspace()
{
    if (readonly) return;
    if (has_sel()) { Pos a, b; range(a, b); replace(a, b, ""); return; }
    if (cur.col == 0) {
        if (cur.line == 0) return;
        replace(Pos(cur.line - 1, (int)L[cur.line - 1].size()), cur, "");
        return;
    }
    const std::string &ln = L[cur.line];
    int ind = indent_of(cur.line);
    if (cur.col <= ind && cur.col > 0) {   // in the indent: back to the previous stop
        int to = ((cur.col - 1) / indent) * indent;
        replace(Pos(cur.line, to), cur, "", true);
        return;
    }
    char p = ln[cur.col - 1], n = cur.col < (int)ln.size() ? ln[cur.col] : 0;
    if ((p == '(' && n == ')') || (p == '[' && n == ']') || (p == '{' && n == '}') || (p == '"' && n == '"') || (p == '\'' && n == '\'')) {
        replace(Pos(cur.line, cur.col - 1), Pos(cur.line, cur.col + 1), "", true);
        return;
    }
    replace(Pos(cur.line, cur.col - 1), cur, "", true);
}
void Buffer::del()
{
    if (readonly) return;
    if (has_sel()) { Pos a, b; range(a, b); replace(a, b, ""); return; }
    if (cur.col >= (int)L[cur.line].size()) {
        if (cur.line + 1 >= lines()) return;
        replace(cur, Pos(cur.line + 1, 0), "");
        return;
    }
    Pos c = cur;
    replace(cur, Pos(cur.line, cur.col + 1), "", true);
    cur = anc = c;
}
void Buffer::tab(bool shift)
{
    if (readonly) return;
    Pos a, b;
    range(a, b);
    bool multi = has_sel() && a.line != b.line;
    if (!shift && !multi) {
        if (has_sel()) replace(a, b, "");
        int n = indent - (cur.col % indent);
        replace(cur, cur, std::string(n, ' '), true);
        return;
    }
    int l1 = b.line;
    if (multi && b.col == 0) l1--;
    Group g(*this);
    Pos c0 = cur, a0 = anc;
    bool s0 = sel;
    int dc = 0, da = 0;
    for (int l = a.line; l <= l1; l++) {
        int ind = indent_of(l);
        int to = shift ? std::max(0, ((ind - 1) / indent) * indent) : (ind / indent + 1) * indent;
        if (shift && ind == 0) continue;
        if (blank(L[l]) && !shift) continue;
        replace(Pos(l, 0), Pos(l, ind), std::string(to, ' '));
        if (l == c0.line) dc = to - ind;
        if (l == a0.line) da = to - ind;
    }
    cur = Pos(c0.line, std::max(0, c0.col + dc));
    anc = Pos(a0.line, std::max(0, a0.col + da));
    sel = s0;
    clamp(cur); clamp(anc);
}
void Buffer::toggle_comment()
{
    if (readonly || lang == LANG_TEXT) return;
    const char *mark = lang == LANG_LUA ? "--" : "<!--";
    Pos a, b;
    range(a, b);
    int l1 = b.line;
    if (has_sel() && b.col == 0 && b.line > a.line) l1--;
    bool all = true;
    int minind = 1 << 20;
    for (int l = a.line; l <= l1; l++) {
        if (blank(L[l])) continue;
        int ind = indent_of(l);
        minind = std::min(minind, ind);
        if (L[l].compare(ind, strlen(mark), mark) != 0) all = false;
    }
    if (minind == (1 << 20)) return;
    Group g(*this);
    Pos c0 = cur, a0 = anc;
    bool s0 = sel;
    int dc = 0, da = 0;
    for (int l = a.line; l <= l1; l++) {
        if (blank(L[l])) continue;
        int d = 0;
        if (all) {
            int ind = indent_of(l);
            int n = (int)strlen(mark) + (L[l].compare(ind + strlen(mark), 1, " ") == 0 ? 1 : 0);
            if (lang == LANG_MD) {
                size_t e = L[l].rfind("-->");
                if (e != std::string::npos) replace(Pos(l, (int)e - (e > 0 && L[l][e - 1] == ' ' ? 1 : 0)), Pos(l, (int)e + 3), "");
            }
            replace(Pos(l, ind), Pos(l, ind + n), "");
            d = -n;
        } else {
            replace(Pos(l, minind), Pos(l, minind), std::string(mark) + " ");
            if (lang == LANG_MD) replace(Pos(l, (int)L[l].size()), Pos(l, (int)L[l].size()), " -->");
            d = (int)strlen(mark) + 1;
        }
        if (l == c0.line) dc = d;
        if (l == a0.line) da = d;
    }
    cur = Pos(c0.line, std::max(0, c0.col + dc));
    anc = Pos(a0.line, std::max(0, a0.col + da));
    sel = s0;
    clamp(cur); clamp(anc);
}
void Buffer::move_lines(int dir)
{
    if (readonly) return;
    Pos a, b;
    range(a, b);
    int l0 = a.line, l1 = b.line;
    if (has_sel() && b.col == 0 && l1 > l0) l1--;
    if ((dir < 0 && l0 == 0) || (dir > 0 && l1 + 1 >= lines())) return;
    Pos c0 = cur, a0 = anc;
    bool s0 = sel;
    std::string block = get(Pos(l0, 0), Pos(l1, (int)L[l1].size()));
    Group g(*this);
    if (dir < 0) {
        std::string above = L[l0 - 1];
        replace(Pos(l0 - 1, 0), Pos(l1, (int)L[l1].size()), block + "\n" + above);
    } else {
        std::string below = L[l1 + 1];
        replace(Pos(l0, 0), Pos(l1 + 1, (int)L[l1 + 1].size()), below + "\n" + block);
    }
    cur = Pos(c0.line + dir, c0.col);
    anc = Pos(a0.line + dir, a0.col);
    sel = s0;
}
void Buffer::copy_lines(int dir)
{
    if (readonly) return;
    Pos a, b;
    range(a, b);
    int l0 = a.line, l1 = b.line;
    if (has_sel() && b.col == 0 && l1 > l0) l1--;
    Pos c0 = cur, a0 = anc;
    bool s0 = sel;
    std::string block = get(Pos(l0, 0), Pos(l1, (int)L[l1].size()));
    replace(Pos(l1, (int)L[l1].size()), Pos(l1, (int)L[l1].size()), "\n" + block);
    int d = dir > 0 ? l1 - l0 + 1 : 0;
    cur = Pos(c0.line + d, c0.col);
    anc = Pos(a0.line + d, a0.col);
    sel = s0;
}
void Buffer::delete_line()
{
    if (readonly) return;
    Pos a, b;
    range(a, b);
    int l0 = a.line, l1 = b.line;
    int col = cur.col;
    if (l1 + 1 < lines()) replace(Pos(l0, 0), Pos(l1 + 1, 0), "");
    else if (l0 > 0) replace(Pos(l0 - 1, (int)L[l0 - 1].size()), Pos(l1, (int)L[l1].size()), "");
    else replace(Pos(0, 0), Pos(l1, (int)L[l1].size()), "");
    Pos p(std::min(l0, lines() - 1), col);
    clamp(p);
    cur = anc = p;
}
std::string Buffer::cut_or_copy(bool cut, bool *whole_line)
{
    if (has_sel()) {
        *whole_line = false;
        std::string s = selected();
        if (cut && !readonly) { Pos a, b; range(a, b); replace(a, b, ""); }
        return s;
    }
    *whole_line = true;
    std::string s = L[cur.line] + "\n";
    if (cut && !readonly) delete_line();
    return s;
}
void Buffer::paste(const std::string &s, bool whole_line)
{
    if (readonly) return;
    if (whole_line && !has_sel()) {
        Pos c0 = cur;
        replace(Pos(cur.line, 0), Pos(cur.line, 0), s);
        cur = anc = Pos(c0.line + (int)std::count(s.begin(), s.end(), '\n'), c0.col);
        clamp(cur);
        anc = cur;
        return;
    }
    Pos a, b;
    range(a, b);
    replace(a, b, s);
}

// ================================================================ find
int Buffer::find_in(const std::string &hay, const std::string &q, int from, bool fwd, bool mc) const
{
    int n = (int)hay.size(), m = (int)q.size();
    if (!m || m > n) return -1;
    auto eq = [&](int i) {
        for (int k = 0; k < m; k++) {
            char a = hay[i + k], b = q[k];
            if (mc ? a != b : tolower((unsigned char)a) != tolower((unsigned char)b)) return false;
        }
        return true;
    };
    if (fwd) { for (int i = std::max(0, from); i + m <= n; i++) if (eq(i)) return i; }
    else { for (int i = std::min(from, n - m); i >= 0; i--) if (eq(i)) return i; }
    return -1;
}
bool Buffer::find(const std::string &q, Pos from, bool forward, bool mc, Pos *a, Pos *b) const
{
    if (q.empty() || q.find('\n') != std::string::npos) return false;
    int n = lines();
    for (int k = 0; k <= n; k++) {
        int l = forward ? (from.line + k) % n : ((from.line - k) % n + n) % n;
        int start = k == 0 ? from.col : (forward ? 0 : (int)L[l].size());
        if (k == n) start = forward ? 0 : (int)L[l].size();
        int i = find_in(L[l], q, forward ? start : start - 1, forward, mc);
        if (k == n && forward && i >= from.col) i = -1;
        if (i >= 0) { *a = Pos(l, i); *b = Pos(l, i + (int)q.size()); return true; }
    }
    return false;
}
int Buffer::count(const std::string &q, bool mc) const
{
    int c = 0;
    if (q.empty()) return 0;
    for (auto &l : L)
        for (int i = find_in(l, q, 0, true, mc); i >= 0; i = find_in(l, q, i + (int)q.size(), true, mc)) c++;
    return c;
}
int Buffer::replace_all(const std::string &q, const std::string &with, bool mc)
{
    int c = 0;
    Group g(*this);
    for (int l = 0; l < lines(); l++)
        for (int i = find_in(L[l], q, 0, true, mc); i >= 0; i = find_in(L[l], q, i + (int)with.size(), true, mc)) {
            replace(Pos(l, i), Pos(l, i + (int)q.size()), with);
            c++;
        }
    return c;
}

// ================================================================ for the view
uint8_t Buffer::state_at(int line)
{
    if ((int)lstate.size() < lines() + 1) lstate.resize(lines() + 1);
    if (lstate_ok < 1) { lstate[0] = 0; lstate_ok = 1; }
    static std::vector<uint8_t> tmp;
    while (lstate_ok <= line) {
        int l = lstate_ok - 1;
        tmp.resize(L[l].size() + 1);
        lstate[lstate_ok] = lex_line(lang, L[l].data(), (int)L[l].size(), lstate[l], tmp.data());
        lstate_ok++;
    }
    return lstate[line];
}
void Buffer::lex_styles(int line, uint8_t *styles)
{
    uint8_t s = state_at(line);
    lex_line(lang, L[line].data(), (int)L[line].size(), s, styles);
}
bool Buffer::bracket_pair(Pos *pa, Pos *pb)
{
    static const char *BR = "()[]{}";
    std::vector<uint8_t> st;
    auto styles = [&](int l) { st.assign(L[l].size() + 1, 0); lex_styles(l, st.data()); };
    // the bracket just after the cursor, else just before
    Pos at(-1, -1);
    styles(cur.line);
    const std::string &ln = L[cur.line];
    if (cur.col < (int)ln.size() && strchr(BR, ln[cur.col]) && st[cur.col] == ST_PUNCT) at = cur;
    else if (cur.col > 0 && strchr(BR, ln[cur.col - 1]) && st[cur.col - 1] == ST_PUNCT) at = Pos(cur.line, cur.col - 1);
    if (at.line < 0) return false;
    char c = L[at.line][at.col];
    int k = (int)(strchr(BR, c) - BR);
    char open = BR[k & ~1], close = BR[k | 1];
    bool fwd = !(k & 1);
    int depth = 0;
    Pos p = at;
    for (int steps = 0; steps < 400; steps++) {
        styles(p.line);
        const std::string &s = L[p.line];
        if (fwd) {
            for (int i = (p == at ? at.col : 0); i < (int)s.size(); i++) {
                if (st[i] != ST_PUNCT) continue;
                if (s[i] == open) depth++;
                else if (s[i] == close && --depth == 0) { *pa = at; *pb = Pos(p.line, i); return true; }
            }
            if (p.line + 1 >= lines()) return false;
            p = Pos(p.line + 1, 0);
        } else {
            for (int i = (p == at ? at.col : (int)s.size() - 1); i >= 0; i--) {
                if (st[i] != ST_PUNCT) continue;
                if (s[i] == close) depth++;
                else if (s[i] == open && --depth == 0) { *pa = at; *pb = Pos(p.line, i); return true; }
            }
            if (p.line == 0) return false;
            p = Pos(p.line - 1, 0);
            p.col = -1;
            p = Pos(p.line, (int)L[p.line].size());
        }
    }
    return false;
}
int Buffer::guide_indent(int line) const
{
    if (!blank(L[line])) return indent_of(line);
    int p = line - 1, n = line + 1;
    while (p >= 0 && blank(L[p])) p--;
    while (n < lines() && blank(L[n])) n++;
    int a = p >= 0 ? indent_of(p) : 0, b = n < lines() ? indent_of(n) : 0;
    return std::max(a, b);
}
void Buffer::outline(std::vector<Outline> &out) const
{
    out.clear();
    if (lang == LANG_MD) {
        for (int l = 0; l < lines(); l++)
            if (!L[l].empty() && L[l][0] == '#') out.push_back({l, L[l].substr(L[l].find_first_not_of("# ") == std::string::npos ? 0 : L[l].find_first_not_of("# ")), 0});
        return;
    }
    if (lang != LANG_LUA) return;
    for (int l = 0; l < lines(); l++) {
        const std::string &s = L[l];
        int i = indent_of(l);
        uint8_t kind = 0;
        auto at = [&](const char *w) { size_t n = strlen(w); if (s.compare(i, n, w) == 0) { i += (int)n; return true; } return false; };
        if (at("local function ")) kind = 1;
        else if (at("function ")) kind = 0;
        else {
            // NAME = function(
            int j = i;
            if (s.compare(j, 6, "local ") == 0) j += 6;
            int k = j;
            while (k < (int)s.size() && (is_ident_char(s[k]) || s[k] == '.')) k++;
            if (k == j) continue;
            int e = k;
            while (e < (int)s.size() && s[e] == ' ') e++;
            if (e < (int)s.size() && s[e] == '=') {
                e++;
                while (e < (int)s.size() && s[e] == ' ') e++;
                if (s.compare(e, 8, "function") == 0) out.push_back({l, s.substr(j, k - j), (uint8_t)(s[j - 1] == ' ' && j > i ? 1 : 0)});
            }
            continue;
        }
        int k = i;
        while (k < (int)s.size() && (is_ident_char(s[k]) || s[k] == '.' || s[k] == ':')) k++;
        if (k > i) {
            std::string nm = s.substr(i, k - i);
            if (nm.find(':') != std::string::npos) kind = 2;
            out.push_back({l, nm, kind});
        }
    }
}
void Buffer::scroll_to_cursor(int rows, int cols)
{
    if (cur.line < top) top = cur.line;
    if (cur.line >= top + rows) top = cur.line - rows + 1;
    if (top > std::max(0, lines() - 1)) top = std::max(0, lines() - 1);
    if (top < 0) top = 0;
    if (cur.col < hs) hs = std::max(0, cur.col - 6);
    if (cur.col >= hs + cols) hs = cur.col - cols + 6;
    if (hs > 250) hs = 250;
}
void Buffer::words(std::vector<std::string> &out, const std::string &skip) const
{
    for (int l = 0; l < lines() && out.size() < 400; l++) {
        const std::string &s = L[l];
        for (int i = 0; i < (int)s.size();) {
            if (!is_ident_char(s[i]) || isdigit((unsigned char)s[i])) { i++; continue; }
            int j = i;
            while (j < (int)s.size() && is_ident_char(s[j])) j++;
            if (j - i >= 3) {
                std::string w = s.substr(i, j - i);
                if (w != skip && std::find(out.begin(), out.end(), w) == out.end()) out.push_back(w);
            }
            i = j;
        }
    }
}

// ================================================================ format
// how a line changes the block depth: openers minus closers; "else" both closes and opens, "elseif"
// closes (its "then" opens)
static int raw_net(const std::string &s, bool *starts_closer)
{
    int net = 0, i = 0, n = (int)s.size();
    std::vector<uint8_t> st(n + 1);
    lex_lua(s.c_str(), n, 0, st.data());
    *starts_closer = false;
    bool first = true;
    while (i < n) {
        if (s[i] == ' ') { i++; continue; }
        if (st[i] == ST_KEYWORD && (i == 0 || !is_ident_char(s[i - 1]))) {
            int j = i;
            while (j < n && is_ident_char(s[j])) j++;
            std::string w = s.substr(i, j - i);
            if (w == "function" || w == "do" || w == "then" || w == "repeat") net++;
            else if (w == "end" || w == "until" || w == "elseif") net--;
            if (first && (w == "end" || w == "until" || w == "else" || w == "elseif")) *starts_closer = true;
            first = false;
            i = j;
            continue;
        }
        if (st[i] == ST_PUNCT) {
            if (s[i] == '(' || s[i] == '{' || s[i] == '[') net++;
            else { net--; if (first) *starts_closer = true; }
        }
        first = false;
        i++;
    }
    return net;
}
int Buffer::format()
{
    if (lang != LANG_LUA || readonly) return 0;
    Group g(*this);
    int level = 0, changed = 0;
    Pos c0 = cur;
    int dcur = 0;
    for (int l = 0; l < lines(); l++) {
        if (state_at(l) != 0) continue;   // inside a long string or comment: as it is
        int ind = indent_of(l);
        if (ind == (int)L[l].size()) {   // blank: no spaces
            if (!L[l].empty()) { replace(Pos(l, 0), Pos(l, ind), ""); changed++; if (l == c0.line) dcur = -ind; }
            continue;
        }
        bool closer;
        int net = raw_net(L[l], &closer);
        int lvl = level - (closer ? 1 : 0);
        if (lvl < 0) lvl = 0;
        int want = lvl * indent;
        if (want != ind) {
            replace(Pos(l, 0), Pos(l, ind), std::string(want, ' '));
            changed++;
            if (l == c0.line) dcur = want - ind;
        }
        level += net;
        if (level < 0) level = 0;
    }
    cur = anc = Pos(c0.line, std::max(0, c0.col + dcur));
    sel = false;
    clamp(cur);
    anc = cur;
    return changed;
}
