#include "util.h"
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include <stdio.h>
#include <memory>

namespace util {

// ---------------------------------------------------------------- fnmatch
static bool class_match(const char *name, int c)
{
    if (!strcmp(name, "alpha")) return isalpha(c);
    if (!strcmp(name, "digit")) return isdigit(c);
    if (!strcmp(name, "alnum")) return isalnum(c);
    if (!strcmp(name, "upper")) return isupper(c);
    if (!strcmp(name, "lower")) return islower(c);
    if (!strcmp(name, "space")) return isspace(c);
    if (!strcmp(name, "blank")) return c == ' ' || c == '\t';
    if (!strcmp(name, "punct")) return ispunct(c);
    if (!strcmp(name, "print")) return isprint(c);
    if (!strcmp(name, "graph")) return isgraph(c);
    if (!strcmp(name, "cntrl")) return iscntrl(c);
    if (!strcmp(name, "xdigit")) return isxdigit(c);
    if (!strcmp(name, "word")) return isalnum(c) || c == '_';
    return false;
}

// Parses a bracket expression at p (just after '['). Returns the position after ']' or nullptr if
// the bracket is not closed. *hit says whether c is in the set.
static const char *bracket(const char *p, int c, bool fold, bool *hit, bool noescape)
{
    bool neg = false;
    if (*p == '!' || *p == '^') { neg = true; p++; }
    bool m = false;
    bool first = true;
    int lc = fold ? tolower(c) : c;
    while (*p && (first || *p != ']')) {
        first = false;
        if (p[0] == '[' && p[1] == ':') {
            const char *e = strstr(p + 2, ":]");
            if (!e) return nullptr;
            std::string nm(p + 2, e - p - 2);
            if (class_match(nm.c_str(), c) || (fold && (class_match(nm.c_str(), tolower(c)) || class_match(nm.c_str(), toupper(c))))) m = true;
            p = e + 2;
            continue;
        }
        int lo = (unsigned char)*p;
        if (lo == '\\' && !noescape && p[1]) { p++; lo = (unsigned char)*p; }
        p++;
        int hi = lo;
        if (p[0] == '-' && p[1] && p[1] != ']') {
            p++;
            hi = (unsigned char)*p;
            if (hi == '\\' && !noescape && p[1]) { p++; hi = (unsigned char)*p; }
            p++;
        }
        if (fold) {
            if ((lc >= tolower(lo) && lc <= tolower(hi)) || (c >= lo && c <= hi) || (toupper(c) >= lo && toupper(c) <= hi)) m = true;
        } else if (c >= lo && c <= hi) m = true;
    }
    if (*p != ']') return nullptr;
    *hit = m != neg;
    return p + 1;
}

bool fnmatch(const char *pat, const char *str, int flags)
{
    const char *p = pat, *s = str;
    const char *star_p = nullptr, *star_s = nullptr;
    bool fold = flags & FNM_CASEFOLD_, path = flags & FNM_PATHNAME_, noesc = flags & FNM_NOESCAPE_;
    if ((flags & FNM_PERIOD_) && *s == '.' && *p != '.') return false;
    while (*s) {
        if (*p == '*') {
            while (*p == '*') p++;
            star_p = p;
            star_s = s;
            continue;
        }
        bool ok = false;
        const char *np = p + 1;
        if (*p == '?') ok = !(path && *s == '/');
        else if (*p == '[') {
            bool hit;
            const char *e = bracket(p + 1, (unsigned char)*s, fold, &hit, noesc);
            if (e) { ok = hit && !(path && *s == '/'); np = e; }
            else ok = *s == '[';
        } else if (*p == '\\' && !noesc && p[1]) {
            ok = fold ? tolower((unsigned char)p[1]) == tolower((unsigned char)*s) : p[1] == *s;
            np = p + 2;
        } else if (*p) {
            ok = fold ? tolower((unsigned char)*p) == tolower((unsigned char)*s) : *p == *s;
        }
        if (ok) { p = np; s++; continue; }
        if (star_p && !(path && *star_s == '/')) {
            p = star_p;
            s = ++star_s;
            continue;
        }
        return false;
    }
    while (*p == '*') p++;
    return *p == 0;
}

bool has_glob(const std::string &s)
{
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\') { i++; continue; }
        if (s[i] == '*' || s[i] == '?') return true;
        if (s[i] == '[' && s.find(']', i + 2) != std::string::npos) return true;
    }
    return false;
}

// ---------------------------------------------------------------- regex
enum Op : uint8_t { I_CHAR, I_ANY, I_SET, I_SPLIT, I_JMP, I_SAVE, I_BOL, I_EOL, I_WORDB, I_NWORDB, I_WBEG, I_WEND, I_BREF, I_MARK, I_CHK, I_MATCH, I_BUFBEG, I_BUFEND };

struct RNode {
    enum T { CHAR, ANY, SET, BOL, EOL, WORDB, NWORDB, WBEG, WEND, BREF, GROUP, CAT, ALT, REP, EMPTY, BUFBEG, BUFEND } t;
    int c = 0, set = -1, neg = 0, grp = 0, min = 0, max = 0;
    std::vector<std::unique_ptr<RNode>> k;
    explicit RNode(T tt) : t(tt) {}
};

struct ReCompiler {
    const std::string &s;
    size_t i = 0;
    int flags;
    Regex &re;
    std::string err;
    int ngroups = 0;
    ReCompiler(const std::string &p, int f, Regex &r) : s(p), flags(f), re(r) {}

    bool icase() const { return flags & RE_ICASE; }

    int new_set(std::vector<uint8_t> &bm)
    {
        re.sets_.push_back(bm);
        return (int)re.sets_.size() - 1;
    }
    static void setbit(std::vector<uint8_t> &bm, int c) { bm[(c >> 3) & 31] |= (uint8_t)(1 << (c & 7)); }

    std::unique_ptr<RNode> class_node(int kind)   // \w \s \d and their negations
    {
        std::vector<uint8_t> bm(32, 0);
        for (int c = 0; c < 256; c++) {
            bool in = kind == 'w' || kind == 'W' ? (c < 128 && (isalnum(c) || c == '_')) || c >= 128
                      : kind == 's' || kind == 'S' ? (c < 128 && isspace(c))
                                                   : (c >= '0' && c <= '9');
            if (in) setbit(bm, c);
        }
        auto n = std::make_unique<RNode>(RNode::SET);
        n->set = new_set(bm);
        n->neg = isupper(kind) ? 1 : 0;
        return n;
    }

    std::unique_ptr<RNode> parse_bracket()
    {
        // at s[i] just after '['
        std::vector<uint8_t> bm(32, 0);
        bool neg = false;
        if (i < s.size() && s[i] == '^') { neg = true; i++; }
        bool first = true;
        while (i < s.size() && (first || s[i] != ']')) {
            first = false;
            if (s[i] == '[' && i + 1 < s.size() && (s[i + 1] == ':' || s[i + 1] == '=' || s[i + 1] == '.')) {
                char kind = s[i + 1];
                size_t e = s.find(std::string(1, kind) + "]", i + 2);
                if (e == std::string::npos) { err = "Unmatched [, [^, [:, [., or [="; return nullptr; }
                std::string nm = s.substr(i + 2, e - i - 2);
                i = e + 2;
                if (kind == ':') {
                    bool known = false;
                    for (const char *k : {"alpha", "digit", "alnum", "upper", "lower", "space", "blank", "punct", "print", "graph", "cntrl", "xdigit"})
                        if (nm == k) known = true;
                    if (!known) { err = "Invalid character class name"; return nullptr; }
                    for (int c = 0; c < 128; c++)
                        if (class_match(nm.c_str(), c) || (icase() && (nm == "upper" || nm == "lower") && isalpha(c))) setbit(bm, c);
                } else {
                    for (char c : nm) setbit(bm, (unsigned char)c);
                }
                continue;
            }
            int lo = (unsigned char)s[i++];
            int hi = lo;
            if (i + 1 < s.size() && s[i] == '-' && s[i + 1] != ']') {
                hi = (unsigned char)s[i + 1];
                i += 2;
                if (hi < lo) { err = "Invalid range end"; return nullptr; }
            }
            for (int c = lo; c <= hi; c++) {
                setbit(bm, c);
                if (icase() && isalpha(c)) { setbit(bm, tolower(c)); setbit(bm, toupper(c)); }
            }
        }
        if (i >= s.size()) { err = "Unmatched [, [^, [:, [., or [="; return nullptr; }
        i++;   // ]
        auto n = std::make_unique<RNode>(RNode::SET);
        n->set = new_set(bm);
        n->neg = neg;
        return n;
    }

    std::unique_ptr<RNode> lit(int c)
    {
        auto n = std::make_unique<RNode>(RNode::CHAR);
        n->c = icase() ? tolower(c) : c;
        return n;
    }

    std::unique_ptr<RNode> parse_atom()
    {
        char c = s[i];
        if (c == '(') {
            i++;
            int g = ++ngroups;
            auto inner = parse_alt();
            if (!inner) return nullptr;
            if (i >= s.size() || s[i] != ')') { err = "Unmatched ( or \\("; return nullptr; }
            i++;
            auto n = std::make_unique<RNode>(RNode::GROUP);
            n->grp = g;
            n->k.push_back(std::move(inner));
            return n;
        }
        if (c == '[') { i++; return parse_bracket(); }
        if (c == '.') { i++; return std::make_unique<RNode>(RNode::ANY); }
        if (c == '^') { i++; return std::make_unique<RNode>(RNode::BOL); }
        if (c == '$') { i++; return std::make_unique<RNode>(RNode::EOL); }
        if (c == '\\') {
            if (i + 1 >= s.size()) { err = "Trailing backslash"; return nullptr; }
            char e = s[i + 1];
            i += 2;
            switch (e) {
                case 'w': case 'W': case 's': case 'S': case 'd': case 'D': return class_node(e);
                case 'b': return std::make_unique<RNode>(RNode::WORDB);
                case 'B': return std::make_unique<RNode>(RNode::NWORDB);
                case '<': return std::make_unique<RNode>(RNode::WBEG);
                case '>': return std::make_unique<RNode>(RNode::WEND);
                case '`': return std::make_unique<RNode>(RNode::BUFBEG);
                case '\'': return std::make_unique<RNode>(RNode::BUFEND);
                case 'n': return lit('\n');
                case 't': return lit('\t');
                default:
                    if (e >= '1' && e <= '9') {
                        if (e - '0' > ngroups) { err = "Invalid back reference"; return nullptr; }
                        auto n = std::make_unique<RNode>(RNode::BREF);
                        n->grp = e - '0';
                        return n;
                    }
                    return lit((unsigned char)e);
            }
        }
        i++;
        return lit((unsigned char)c);
    }

    std::unique_ptr<RNode> parse_repeat()
    {
        // a leading * (nothing to repeat) is literal, as in GNU
        if (s[i] == '*' || s[i] == '+' || s[i] == '?') {
            int c = (unsigned char)s[i++];
            return lit(c);
        }
        auto a = parse_atom();
        if (!a) return nullptr;
        while (i < s.size()) {
            char q = s[i];
            int mn, mx;
            if (q == '*') { mn = 0; mx = -1; i++; }
            else if (q == '+') { mn = 1; mx = -1; i++; }
            else if (q == '?') { mn = 0; mx = 1; i++; }
            else if (q == '{' && i + 1 < s.size() && isdigit((unsigned char)s[i + 1])) {
                size_t j = i + 1;
                mn = 0;
                while (j < s.size() && isdigit((unsigned char)s[j])) mn = mn * 10 + (s[j++] - '0');
                mx = mn;
                if (j < s.size() && s[j] == ',') {
                    j++;
                    if (j < s.size() && isdigit((unsigned char)s[j])) {
                        mx = 0;
                        while (j < s.size() && isdigit((unsigned char)s[j])) mx = mx * 10 + (s[j++] - '0');
                    } else mx = -1;
                }
                if (j >= s.size() || s[j] != '}') { err = "Unmatched \\{"; return nullptr; }
                if ((mx >= 0 && mx < mn) || mn > 255 || mx > 255) { err = "Invalid content of \\{\\}"; return nullptr; }
                i = j + 1;
            } else break;
            if (a->t == RNode::BOL || a->t == RNode::EOL) continue;
            auto r = std::make_unique<RNode>(RNode::REP);
            r->min = mn;
            r->max = mx;
            r->k.push_back(std::move(a));
            a = std::move(r);
        }
        return a;
    }

    std::unique_ptr<RNode> parse_cat()
    {
        auto n = std::make_unique<RNode>(RNode::CAT);
        while (i < s.size() && s[i] != '|' && s[i] != ')') {
            auto a = parse_repeat();
            if (!a) return nullptr;
            n->k.push_back(std::move(a));
        }
        return n;
    }

    std::unique_ptr<RNode> parse_alt()
    {
        auto first = parse_cat();
        if (!first) return nullptr;
        if (i >= s.size() || s[i] != '|') return first;
        auto n = std::make_unique<RNode>(RNode::ALT);
        n->k.push_back(std::move(first));
        while (i < s.size() && s[i] == '|') {
            i++;
            auto b = parse_cat();
            if (!b) return nullptr;
            n->k.push_back(std::move(b));
        }
        return n;
    }

    std::vector<Regex::Inst> &P() { return re.prog_; }
    int emit(uint8_t op, int x = 0, int y = 0, int a = 0, int neg = 0)
    {
        P().push_back({op, (uint8_t)neg, (int16_t)a, x, y});
        return (int)P().size() - 1;
    }

    bool gen(const RNode *n)
    {
        if (P().size() > 30000) { err = "Regular expression too big"; return false; }
        switch (n->t) {
            case RNode::CHAR: emit(I_CHAR, n->c); break;
            case RNode::ANY: emit(I_ANY); break;
            case RNode::SET: emit(I_SET, n->set, 0, 0, n->neg); break;
            case RNode::BOL: emit(I_BOL); break;
            case RNode::EOL: emit(I_EOL); break;
            case RNode::WORDB: emit(I_WORDB); break;
            case RNode::NWORDB: emit(I_NWORDB); break;
            case RNode::WBEG: emit(I_WBEG); break;
            case RNode::WEND: emit(I_WEND); break;
            case RNode::BUFBEG: emit(I_BUFBEG); break;
            case RNode::BUFEND: emit(I_BUFEND); break;
            case RNode::BREF: emit(I_BREF, n->grp); break;
            case RNode::EMPTY: break;
            case RNode::GROUP:
                emit(I_SAVE, n->grp * 2);
                if (!gen(n->k[0].get())) return false;
                emit(I_SAVE, n->grp * 2 + 1);
                break;
            case RNode::CAT:
                for (auto &c : n->k)
                    if (!gen(c.get())) return false;
                break;
            case RNode::ALT: {
                std::vector<int> jumps;
                for (size_t b = 0; b < n->k.size(); b++) {
                    if (b + 1 < n->k.size()) {
                        int sp = emit(I_SPLIT);
                        P()[sp].x = sp + 1;
                        if (!gen(n->k[b].get())) return false;
                        jumps.push_back(emit(I_JMP));
                        P()[sp].y = (int)P().size();
                    } else if (!gen(n->k[b].get())) return false;
                }
                for (int j : jumps) P()[j].x = (int)P().size();
                break;
            }
            case RNode::REP: {
                const RNode *c = n->k[0].get();
                for (int r = 0; r < n->min; r++)
                    if (!gen(c)) return false;
                if (n->max < 0) {
                    int loop = emit(I_SPLIT);
                    int lid = re.nloops_++;
                    P()[loop].x = loop + 1;
                    emit(I_MARK, lid);
                    if (!gen(c)) return false;
                    emit(I_CHK, lid);
                    emit(I_JMP, loop);
                    P()[loop].y = (int)P().size();
                } else {
                    std::vector<int> splits;
                    for (int r = n->min; r < n->max; r++) {
                        int sp = emit(I_SPLIT);
                        P()[sp].x = sp + 1;
                        splits.push_back(sp);
                        if (!gen(c)) return false;
                    }
                    for (int sp : splits) P()[sp].y = (int)P().size();
                }
                break;
            }
        }
        return true;
    }
};

// GNU BRE -> ERE: \( \) \{ \} \| \+ \? become operators, their bare forms become literals.
static std::string bre_to_ere(const std::string &b)
{
    std::string o;
    bool at_start = true;   // start of the RE or of a group/alternative: * and ^ rules
    for (size_t i = 0; i < b.size(); i++) {
        char c = b[i];
        if (c == '[') {
            size_t j = i + 1;
            if (j < b.size() && b[j] == '^') j++;
            if (j < b.size() && b[j] == ']') j++;
            while (j < b.size() && b[j] != ']') {
                if (b[j] == '[' && j + 1 < b.size() && (b[j + 1] == ':' || b[j + 1] == '=' || b[j + 1] == '.')) {
                    size_t e = b.find(std::string(1, b[j + 1]) + "]", j + 2);
                    j = e == std::string::npos ? b.size() : e + 2;
                } else j++;
            }
            o += b.substr(i, j - i + 1);
            i = j;
            at_start = false;
            continue;
        }
        if (c == '\\' && i + 1 < b.size()) {
            char e = b[++i];
            if (e == '(' || e == ')' || e == '{' || e == '}' || e == '|' || e == '+' || e == '?') {
                o += e;
                at_start = e == '(' || e == '|';
            } else {
                o += '\\';
                o += e;
                at_start = false;
            }
            continue;
        }
        if (c == '(' || c == ')' || c == '{' || c == '}' || c == '|' || c == '+' || c == '?') { o += '\\'; o += c; at_start = false; continue; }
        if (c == '*' && at_start) { o += "\\*"; at_start = false; continue; }
        if (c == '^' && !at_start) { o += "\\^"; continue; }
        if (c == '^') { o += '^'; continue; }   // keeps at_start for a following '*'
        if (c == '$') {
            bool end = i + 1 == b.size() || (i + 2 < b.size() + 1 && b[i + 1] == '\\' && i + 2 < b.size() && (b[i + 2] == ')' || b[i + 2] == '|'));
            o += end ? "$" : "\\$";
            at_start = false;
            continue;
        }
        o += c;
        at_start = false;
    }
    return o;
}

bool Regex::compile(const std::string &pattern, int flags, std::string *err)
{
    prog_.clear();
    sets_.clear();
    nloops_ = 0;
    flags_ = flags;
    std::string p = (flags & RE_EXTENDED) ? pattern : bre_to_ere(pattern);
    ReCompiler c(p, flags, *this);
    std::unique_ptr<RNode> root;
    if (p.empty()) root = std::make_unique<RNode>(RNode::EMPTY);
    else {
        root = c.parse_alt();
        if (root && c.i < p.size()) { c.err = "Unmatched ) or \\)"; root.reset(); }
    }
    if (!root) {
        if (err) *err = c.err;
        prog_.clear();
        return false;
    }
    ngroups_ = c.ngroups;
    c.emit(I_SAVE, 0);
    if (!c.gen(root.get())) {
        if (err) *err = c.err;
        prog_.clear();
        return false;
    }
    c.emit(I_SAVE, 1);
    c.emit(I_MATCH);
    // fast paths: anchored at ^, or a literal first byte
    anchored_ = prog_.size() > 1 && prog_[1].op == I_BOL && !(flags & RE_NEWLINE);
    first_ = (prog_.size() > 1 && prog_[1].op == I_CHAR && !(flags & RE_ICASE)) ? prog_[1].x : -1;
    return true;
}

static inline bool wordc(unsigned char c) { return isalnum(c) || c == '_' || c >= 128; }

bool Regex::run(const char *s, size_t n, size_t sp0, size_t start0, Match *m, bool notbol) const
{
    struct Ent { int kind; int pc; size_t sp; int slot; long val; };
    std::vector<Ent> st;
    st.reserve(32);
    long caps[20];
    for (auto &c : caps) c = -1;
    std::vector<long> loops(nloops_ + 1, -1);
    st.push_back({0, 0, sp0, 0, 0});
    long steps = 0;
    const bool fold = flags_ & RE_ICASE, nl = flags_ & RE_NEWLINE;
    while (!st.empty()) {
        Ent e = st.back();
        st.pop_back();
        if (e.kind == 1) { caps[e.slot] = e.val; continue; }
        if (e.kind == 2) { loops[e.slot] = e.val; continue; }
        int pc = e.pc;
        size_t sp = e.sp;
        for (;;) {
            if (++steps > 4000000) return false;
            const Inst &in = prog_[pc];
            bool ok = true;
            switch (in.op) {
                case I_CHAR:
                    if (sp < n && (fold ? tolower((unsigned char)s[sp]) : (unsigned char)s[sp]) == in.x) { sp++; pc++; continue; }
                    ok = false;
                    break;
                case I_ANY:
                    if (sp < n && !(nl && s[sp] == '\n')) {
                        unsigned char c = (unsigned char)s[sp++];
                        if (c >= 0xC0)
                            while (sp < n && ((unsigned char)s[sp] & 0xC0) == 0x80) sp++;
                        pc++;
                        continue;
                    }
                    ok = false;
                    break;
                case I_SET:
                    if (sp < n) {
                        unsigned char c = (unsigned char)s[sp];
                        bool in_set = (sets_[in.x][c >> 3] >> (c & 7)) & 1;
                        if (in.neg) in_set = !in_set && !(nl && c == '\n');
                        if (in_set) {
                            sp++;
                            if (in.neg && c >= 0xC0)
                                while (sp < n && ((unsigned char)s[sp] & 0xC0) == 0x80) sp++;
                            pc++;
                            continue;
                        }
                    }
                    ok = false;
                    break;
                case I_SPLIT:
                    st.push_back({0, in.y, sp, 0, 0});
                    pc = in.x;
                    continue;
                case I_JMP: pc = in.x; continue;
                case I_SAVE:
                    st.push_back({1, 0, 0, in.x, caps[in.x]});
                    caps[in.x] = (long)sp;
                    pc++;
                    continue;
                case I_MARK:
                    st.push_back({2, 0, 0, in.x, loops[in.x]});
                    loops[in.x] = (long)sp;
                    pc++;
                    continue;
                case I_CHK:
                    if ((long)sp == loops[in.x]) ok = false;   // an empty iteration: stop looping
                    else { pc++; continue; }
                    break;
                case I_BOL:
                    if ((sp == start0 && !notbol) || (sp == 0 && !notbol) || (nl && sp > 0 && s[sp - 1] == '\n')) { pc++; continue; }
                    ok = false;
                    break;
                case I_EOL:
                    if (sp == n || (nl && s[sp] == '\n')) { pc++; continue; }
                    ok = false;
                    break;
                case I_BUFBEG:
                    if (sp == 0) { pc++; continue; }
                    ok = false;
                    break;
                case I_BUFEND:
                    if (sp == n) { pc++; continue; }
                    ok = false;
                    break;
                case I_WORDB:
                case I_NWORDB:
                case I_WBEG:
                case I_WEND: {
                    bool a = sp > 0 && wordc((unsigned char)s[sp - 1]);
                    bool b = sp < n && wordc((unsigned char)s[sp]);
                    bool r = in.op == I_WORDB ? a != b : in.op == I_NWORDB ? a == b : in.op == I_WBEG ? (!a && b) : (a && !b);
                    if (r) { pc++; continue; }
                    ok = false;
                    break;
                }
                case I_BREF: {
                    long so = caps[in.x * 2], eo = caps[in.x * 2 + 1];
                    if (so < 0 || eo < 0) { ok = false; break; }
                    size_t len = (size_t)(eo - so);
                    if (sp + len > n) { ok = false; break; }
                    bool eq = true;
                    for (size_t k = 0; k < len && eq; k++)
                        eq = fold ? tolower((unsigned char)s[so + k]) == tolower((unsigned char)s[sp + k]) : s[so + k] == s[sp + k];
                    if (!eq) { ok = false; break; }
                    sp += len;
                    pc++;
                    continue;
                }
                case I_MATCH:
                    if (m) {
                        for (int g = 0; g < 10; g++) {
                            m->so[g] = g <= ngroups_ ? (int)caps[g * 2] : -1;
                            m->eo[g] = g <= ngroups_ ? (int)caps[g * 2 + 1] : -1;
                            if (m->so[g] < 0 || m->eo[g] < 0) m->so[g] = m->eo[g] = -1;
                        }
                    }
                    return true;
            }
            if (!ok) break;
        }
    }
    return false;
}

bool Regex::search(const char *s, size_t n, size_t start, Match *m, bool notbol) const
{
    if (prog_.empty()) return false;
    for (size_t sp = start; sp <= n; sp++) {
        if (first_ >= 0) {
            const void *f = sp < n ? memchr(s + sp, first_, n - sp) : nullptr;
            if (!f) return false;
            sp = (const char *)f - s;
        }
        if (run(s, n, sp, start, m, notbol)) return true;
        if (anchored_) return false;
    }
    return false;
}

bool Regex::search(const std::string &s, Match *m) const { return search(s.data(), s.size(), 0, m); }

// ---------------------------------------------------------------- strings
std::vector<std::string> split(const std::string &s, char sep)
{
    std::vector<std::string> v;
    size_t i = 0;
    for (;;) {
        size_t j = s.find(sep, i);
        v.push_back(s.substr(i, j == std::string::npos ? std::string::npos : j - i));
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return v;
}
std::vector<std::string> split_ws(const std::string &s)
{
    std::vector<std::string> v;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && isspace((unsigned char)s[i])) i++;
        size_t j = i;
        while (j < s.size() && !isspace((unsigned char)s[j])) j++;
        if (j > i) v.push_back(s.substr(i, j - i));
        i = j;
    }
    return v;
}
std::string trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a])) a++;
    while (b > a && isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}
std::string join(const std::vector<std::string> &v, const std::string &sep)
{
    std::string r;
    for (size_t i = 0; i < v.size(); i++) {
        if (i) r += sep;
        r += v[i];
    }
    return r;
}
bool starts_with(const std::string &s, const std::string &p) { return s.compare(0, p.size(), p) == 0; }
bool ends_with(const std::string &s, const std::string &p) { return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0; }
std::string lower(std::string s)
{
    for (auto &c : s) c = (char)tolower((unsigned char)c);
    return s;
}
std::string upper(std::string s)
{
    for (auto &c : s) c = (char)toupper((unsigned char)c);
    return s;
}
bool to_long(const std::string &s, long long *v, int base)
{
    std::string t = trim(s);
    if (t.empty()) return false;
    char *e;
    errno = 0;
    long long r = strtoll(t.c_str(), &e, base);
    if (*e || errno) return false;
    *v = r;
    return true;
}
bool to_double(const std::string &s, double *v)
{
    std::string t = trim(s);
    if (t.empty()) return false;
    char *e;
    double r = strtod(t.c_str(), &e);
    if (*e) return false;
    *v = r;
    return true;
}

static void put_utf8(std::string &o, unsigned cp)
{
    if (cp < 0x80) o += (char)cp;
    else if (cp < 0x800) { o += (char)(0xC0 | cp >> 6); o += (char)(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { o += (char)(0xE0 | cp >> 12); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63)); }
    else { o += (char)(0xF0 | cp >> 18); o += (char)(0x80 | ((cp >> 12) & 63)); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63)); }
}

std::string unescape(const std::string &s, bool *stop, bool printf_style)
{
    std::string o;
    if (stop) *stop = false;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '\\' || i + 1 >= s.size()) { o += s[i]; continue; }
        char c = s[++i];
        switch (c) {
            case 'a': o += '\a'; break;
            case 'b': o += '\b'; break;
            case 'e': case 'E': o += '\033'; break;
            case 'f': o += '\f'; break;
            case 'n': o += '\n'; break;
            case 'r': o += '\r'; break;
            case 't': o += '\t'; break;
            case 'v': o += '\v'; break;
            case '\\': o += '\\'; break;
            case 'c':
                if (stop) { *stop = true; return o; }
                o += "\\c";
                break;
            case 'x': {
                int v = 0, k = 0;
                while (k < 2 && i + 1 < s.size() && isxdigit((unsigned char)s[i + 1])) {
                    char h = s[++i];
                    v = v * 16 + (isdigit((unsigned char)h) ? h - '0' : tolower(h) - 'a' + 10);
                    k++;
                }
                if (!k) o += "\\x";
                else o += (char)v;
                break;
            }
            case 'u': case 'U': {
                int max = c == 'u' ? 4 : 8, k = 0;
                unsigned v = 0;
                while (k < max && i + 1 < s.size() && isxdigit((unsigned char)s[i + 1])) {
                    char h = s[++i];
                    v = v * 16 + (isdigit((unsigned char)h) ? h - '0' : tolower(h) - 'a' + 10);
                    k++;
                }
                if (!k) { o += '\\'; o += c; }
                else put_utf8(o, v);
                break;
            }
            default:
                if (c >= '0' && c <= '7') {
                    // echo: \0nnn (up to 3 digits after the 0); printf: \nnn
                    int v = 0, k = 0, max = 3;
                    if (!printf_style) {
                        if (c != '0') { o += '\\'; o += c; break; }
                    } else {
                        i--;
                    }
                    while (k < max && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '7') { v = v * 8 + (s[++i] - '0'); k++; }
                    o += (char)v;
                } else if (c == '"' && printf_style) {
                    o += '"';
                } else {
                    o += '\\';
                    o += c;
                }
        }
    }
    return o;
}

std::string shell_quote(const std::string &s)
{
    if (s.empty()) return "''";
    bool safe = true;
    for (char c : s)
        if (!(isalnum((unsigned char)c) || strchr("@%+=:,./-_", c))) safe = false;
    if (safe) return s;
    std::string o = "'";
    for (char c : s) {
        if (c == '\'') o += "'\\''";
        else o += c;
    }
    return o + "'";
}

size_t utf8_len(const std::string &s)
{
    size_t n = 0;
    for (unsigned char c : s)
        if ((c & 0xC0) != 0x80) n++;
    return n;
}

int utf8_width(const std::string &s)
{
    int w = 0;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        unsigned cp = c;
        int len = 1;
        if (c >= 0xF0) { cp = c & 7; len = 4; }
        else if (c >= 0xE0) { cp = c & 15; len = 3; }
        else if (c >= 0xC0) { cp = c & 31; len = 2; }
        for (int k = 1; k < len && i + k < s.size(); k++) cp = cp << 6 | ((unsigned char)s[i + k] & 63);
        i += len;
        if (cp >= 0x300 && cp < 0x370) continue;   // combining
        bool wide = (cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
                    (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
                    (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1FAFF);
        w += wide ? 2 : 1;
    }
    return w;
}

std::string json_escape(const std::string &s)
{
    std::string o;
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    char b[8];
                    snprintf(b, sizeof b, "\\u%04x", c);
                    o += b;
                } else o += (char)c;
        }
    }
    return o;
}

}  // namespace util
