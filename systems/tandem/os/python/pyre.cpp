// Regular expressions with Python's syntax, for lib/re.py: groups (named, plain, not captured), lazy and counted repeats,
// looking ahead and behind, references back, and the flags I M S X A. Texts are UTF-8 (or bytes); places are byte offsets.
#include "bridge.h"
#include <string.h>
#include <memory>
#include <string>
#include <vector>
#include "os.h"

namespace {
enum { F_I = 2, F_M = 8, F_S = 16, F_X = 64, F_A = 256, F_BYTES = 1 << 16 };
enum Op : uint8_t { CHAR, ANY, SET, SPLIT, JMP, SAVE, BOL, EOL, START, END, WORDB, NWORDB, BREF, LOOK, MARK, CHK, MANY, DONE };
struct Inst { Op op; bool lazy = false, neg = false; int x = 0, y = 0, z = 0; };   // MANY: x to y times (y < 0: any) what the next one takes
struct Set { std::vector<std::pair<int, int>> r; std::string cls; bool neg = false; };
struct Node { enum T : uint8_t { ONE, CAT, ALT, REP, GROUP, LOOKED, NOTHING } t; Inst one; int a = 0, b = 0; bool lazy = false, neg = false; std::vector<std::unique_ptr<Node>> k; };
using NodeP = std::unique_ptr<Node>;

int fold(int c) { return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7) || (c >= 0x391 && c <= 0x3A9) || (c >= 0x410 && c <= 0x42F) ? c + 32 : c >= 0x400 && c <= 0x40F ? c + 80 : c; }
}  // namespace

struct pyx {
    std::vector<Inst> p;
    std::vector<Set> sets;
    std::vector<std::pair<std::string, int>> names;
    int flags = 0, groups = 0, loops = 0, first = -1;

    int next(const char *s, size_t n, size_t &i) const   // the character at i, and past it
    {
        const unsigned char c = (unsigned char)s[i++];
        if (c < 0xC0 || (flags & F_BYTES)) return c;
        int v = c < 0xE0 ? c & 31 : c < 0xF0 ? c & 15 : c & 7;
        for (int k = c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3; k && i < n && ((unsigned char)s[i] & 0xC0) == 0x80; k--) v = v << 6 | (s[i++] & 63);
        return v;
    }
    void back(const char *s, size_t &i) const { i--; if (!(flags & F_BYTES)) while (i && ((unsigned char)s[i] & 0xC0) == 0x80) i--; }
    bool word(int c) const { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (c >= 0xAA && !(flags & (F_BYTES | F_A))); }
    bool in_class(char k, int c) const
    {
        switch (k) {
            case 'd': return c >= '0' && c <= '9';
            case 'D': return !(c >= '0' && c <= '9');
            case 's': return c == ' ' || (c >= 9 && c <= 13) || (c == 0xA0 && !(flags & (F_BYTES | F_A)));
            case 'S': return !in_class('s', c);
            case 'w': return word(c);
            default: return !word(c);
        }
    }
    bool has(const Set &t, int c) const
    {
        for (int turn = 0; turn < (flags & F_I ? 3 : 1); turn++) {
            const int v = turn == 1 ? fold(c) : turn == 2 ? (c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x3B1 && c <= 0x3C9) || (c >= 0x430 && c <= 0x44F) ? c - 32 : c : c;
            for (auto &r : t.r) if (v >= r.first && v <= r.second) return !t.neg;
        }
        for (char k : t.cls) if (in_class(k, c)) return !t.neg;
        return t.neg;
    }
    bool takes(const Inst &i, int c) const { return i.op == CHAR ? (flags & F_I ? fold(c) : c) == i.x : i.op == ANY ? c != '\n' || (flags & F_S) : has(sets[(size_t)i.x], c); }
    int run(const char *s, size_t n, size_t at, int pc, long *caps, int mode) const;
};

namespace {
struct Maker {
    pyx &re;
    const std::string &s;
    size_t i = 0;
    std::string err;
    int depth = 0;
    std::vector<bool> closed;
    Maker(pyx &r, const std::string &p) : re(r), s(p) {}
    bool more() const { return i < s.size(); }
    NodeP fail(const char *m) { if (err.empty()) err = std::string(m) + " at position " + std::to_string(i); return nullptr; }
    static NodeP node(Node::T t) { auto n = std::make_unique<Node>(); n->t = t; return n; }
    static NodeP one(Op op, int x = 0) { auto n = node(Node::ONE); n->one.op = op, n->one.x = x; return n; }
    void skip()   // the flag X: spaces and comments mean nothing
    {
        while ((re.flags & F_X) && more()) {
            if (s[i] == ' ' || (s[i] >= 9 && s[i] <= 13)) i++;
            else if (s[i] == '#') while (more() && s[i] != '\n') i++;
            else break;
        }
    }
    int hex(int digits)
    {
        int v = 0;
        for (; digits; digits--, i++) {
            const int c = more() ? s[i] | 32 : 0;
            if (c >= '0' + 0 && (s[i] >= '0' && s[i] <= '9')) v = v * 16 + s[i] - '0';
            else if (c >= 'a' && c <= 'f') v = v * 16 + c - 'a' + 10;
            else { fail("incomplete escape"); return -1; }
        }
        return v;
    }
    // after a backslash: a character's number, or -1 with *cls a class's letter
    int escape(char *cls)
    {
        *cls = 0;
        const char c = s[i];
        if (strchr("dDsSwW", c)) { i++, *cls = c; return -1; }
        if ((unsigned char)c >= 0x80) return re.next(s.data(), s.size(), i);
        i++;
        switch (c) {
            case 'n': return '\n';
            case 't': return '\t';
            case 'r': return '\r';
            case 'f': return '\f';
            case 'v': return '\v';
            case 'a': return 7;
            case 'x': return hex(2);
            case 'u': return hex(4);
            case 'U': return hex(8);
            case '0': { int v = 0; for (int k = 0; k < 2 && more() && s[i] >= '0' && s[i] <= '7'; k++) v = v * 8 + s[i++] - '0'; return v; }
            default: break;
        }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) { i -= 2; fail((std::string("bad escape \\") + c).c_str()); return -1; }
        return (unsigned char)c;
    }
    NodeP set()
    {
        Set t;
        if (more() && s[i] == '^') t.neg = true, i++;
        for (bool any = false;; any = true) {
            if (!more()) return fail("unterminated character set");
            if (s[i] == ']' && any) { i++; break; }
            char cls = 0;
            int lo;
            if (s[i] == '\\' && i + 1 < s.size()) { i++; if (s[i] == 'b') lo = 8, i++; else lo = escape(&cls); if (!err.empty()) return nullptr; }
            else lo = re.next(s.data(), s.size(), i);
            if (cls) { t.cls += cls; continue; }
            int hi = lo;
            if (i + 1 < s.size() && s[i] == '-' && s[i + 1] != ']') {
                i++;
                if (s[i] == '\\' && i + 1 < s.size()) { i++; hi = escape(&cls); if (!err.empty()) return nullptr; } else hi = re.next(s.data(), s.size(), i);
                if (cls || hi < lo) return fail("bad character range");
            }
            t.r.push_back({lo, hi});
        }
        re.sets.push_back(t);
        return one(SET, (int)re.sets.size() - 1);
    }
    std::string name(char end)
    {
        const size_t e = s.find(end, i);
        if (e == std::string::npos || e == i) { fail("missing group name"); return ""; }
        const std::string n = s.substr(i, e - i);
        i = e + 1;
        return n;
    }
    int named(const std::string &n) { for (auto &x : re.names) if (x.first == n) return x.second; return -1; }
    static int flag(char c) { switch (c) { case 'i': return F_I; case 'm': return F_M; case 's': return F_S; case 'x': return F_X; case 'a': return F_A; case 'u': case 'L': return 0; default: return -1; } }
    NodeP group()
    {
        int num = -1;
        NodeP n;
        if (more() && s[i] == '?') {
            if (++i >= s.size()) return fail("unexpected end of pattern");
            const char c = s[i++];
            if (c == '#') { while (more() && s[i] != ')') i++; if (!more()) return fail("missing ), unterminated comment"); i++; return node(Node::NOTHING); }
            if (c == ':') {}
            else if (c == '=' || c == '!') { n = node(Node::LOOKED); n->neg = c == '!'; }
            else if (c == '<' && more() && (s[i] == '=' || s[i] == '!')) { n = node(Node::LOOKED); n->neg = s[i++] == '!'; n->a = 1; }
            else if (c == 'P' && more() && s[i] == '=') {
                i++;
                const std::string g = name(')');
                const int k = named(g);
                return k < 0 ? fail(("unknown group name '" + g + "'").c_str()) : one(BREF, k);
            } else if (c == 'P' && more() && s[i] == '<') {
                i++;
                const std::string g = name('>');
                if (!err.empty()) return nullptr;
                if (named(g) >= 0) return fail(("redefinition of group name '" + g + "'").c_str());
                num = ++re.groups;
                re.names.push_back({g, num});
            } else {
                for (i--; more() && s[i] != ')' && s[i] != ':'; i++) { const int f = flag(s[i]); if (f < 0) return fail("unknown extension"); re.flags |= f; }
                if (!more()) return fail("missing )");
                if (s[i++] == ')') return node(Node::NOTHING);
            }
        } else num = ++re.groups;
        if (num > 99) return fail("too many groups");
        if (num >= 0) closed.resize((size_t)num + 1);
        if (++depth > 60) return fail("too many groups in groups");
        NodeP in = alt();
        depth--;
        if (!in) return nullptr;
        if (!more() || s[i] != ')') return fail("missing ), unterminated subpattern");
        i++;
        if (n) { n->k.push_back(std::move(in)); return n; }
        if (num < 0) return in;
        closed[(size_t)num] = true;
        n = node(Node::GROUP);
        n->a = num;
        n->k.push_back(std::move(in));
        return n;
    }
    NodeP atom()
    {
        const char c = s[i];
        if (c == '(') { i++; return group(); }
        if (c == '[') { i++; return set(); }
        if (c == '.') { i++; return one(ANY); }
        if (c == '^') { i++; return one(re.flags & F_M ? BOL : START); }
        if (c == '$') { i++; return one(EOL); }
        if (c == '*' || c == '+' || c == '?') return fail("nothing to repeat");
        if (c != '\\') { const int v = re.next(s.data(), s.size(), i); return one(CHAR, re.flags & F_I ? fold(v) : v); }
        if (++i >= s.size()) return fail("bad escape (end of pattern)");
        switch (s[i]) {
            case 'b': i++; return one(WORDB);
            case 'B': i++; return one(NWORDB);
            case 'A': i++; return one(START);
            case 'Z': i++; return one(END);
            default: break;
        }
        if (s[i] >= '1' && s[i] <= '9') {
            int g = s[i++] - '0';
            if (more() && s[i] >= '0' && s[i] <= '9') g = g * 10 + s[i++] - '0';
            return g > re.groups || !closed[(size_t)g] ? fail(("invalid group reference " + std::to_string(g)).c_str()) : one(BREF, g);
        }
        char cls;
        const int v = escape(&cls);
        if (!err.empty()) return nullptr;
        if (cls) { Set t; t.cls = cls; re.sets.push_back(t); return one(SET, (int)re.sets.size() - 1); }
        return one(CHAR, re.flags & F_I ? fold(v) : v);
    }
    bool counts(int *lo, int *hi)   // {2} {2,} {,3} {2,3}, or it's only a brace
    {
        size_t j = i + 1;
        auto num = [&](int *v) { const size_t a = j; long n = 0; while (j < s.size() && s[j] >= '0' && s[j] <= '9') n = std::min(100000L, n * 10 + s[j++] - '0'); *v = (int)n; return j > a; };
        const bool a = num(lo);
        if (!a) *lo = 0;
        *hi = *lo;
        if (j < s.size() && s[j] == ',') { j++; if (!num(hi)) *hi = -1; else if (*hi < *lo) { fail("min repeat greater than max repeat"); return false; } }
        else if (!a) return false;
        if (j >= s.size() || s[j] != '}') return false;
        i = j + 1;
        return true;
    }
    NodeP alt()
    {
        NodeP a = node(Node::ALT);
        for (;;) {
            NodeP c = node(Node::CAT);
            for (skip(); more() && s[i] != '|' && s[i] != ')'; skip()) {
                NodeP x = atom();
                if (!x) return nullptr;
                skip();
                bool did = false;
                while (more()) {
                    int lo, hi;
                    if (s[i] == '*') lo = 0, hi = -1, i++;
                    else if (s[i] == '+') lo = 1, hi = -1, i++;
                    else if (s[i] == '?') lo = 0, hi = 1, i++;
                    else if (s[i] != '{' || !counts(&lo, &hi)) { if (!err.empty()) return nullptr; break; }
                    if (did) return fail("multiple repeat");
                    if (x->t == Node::NOTHING) return fail("nothing to repeat");
                    NodeP r = node(Node::REP);
                    r->a = lo, r->b = hi;
                    if (more() && s[i] == '?') r->lazy = true, i++;
                    r->k.push_back(std::move(x));
                    x = std::move(r), did = true;
                }
                c->k.push_back(std::move(x));
            }
            a->k.push_back(std::move(c));
            if (!more() || s[i] != '|') break;
            i++;
        }
        if (a->k.size() == 1) return std::move(a->k[0]);
        return a;
    }
    // how many characters it takes: the least and the most (-1: no end)
    void width(const Node &n, int *lo, int *hi)
    {
        *lo = *hi = 0;
        if (n.t == Node::ONE) { const bool c = n.one.op == CHAR || n.one.op == ANY || n.one.op == SET; *lo = c, *hi = n.one.op == BREF ? -1 : c; return; }
        if (n.t == Node::LOOKED || n.t == Node::NOTHING) return;
        for (size_t k = 0; k < n.k.size(); k++) {
            int a, b;
            width(*n.k[k], &a, &b);
            if (n.t == Node::REP) { a = std::min(100000, a * n.a); b = b < 0 || n.b < 0 ? (b ? -1 : 0) : std::min(100000, b * n.b); }
            if (n.t == Node::ALT && k) *lo = std::min(*lo, a), *hi = *hi < 0 || b < 0 ? -1 : std::max(*hi, b);
            else *lo += a, *hi = *hi < 0 || b < 0 ? -1 : *hi + b;
        }
    }
    int put(Op op, int x = 0, int y = 0) { Inst v; v.op = op, v.x = x, v.y = y; re.p.push_back(v); return (int)re.p.size() - 1; }
    int here() const { return (int)re.p.size(); }
    bool make(const Node &n)
    {
        if (re.p.size() > 20000) { fail("the pattern is too big"); return false; }
        switch (n.t) {
            case Node::NOTHING: return true;
            case Node::ONE: re.p.push_back(n.one); return true;
            case Node::CAT: for (auto &c : n.k) if (!make(*c)) return false; return true;
            case Node::GROUP: put(SAVE, n.a * 2); if (!make(*n.k[0])) return false; put(SAVE, n.a * 2 + 1); return true;
            case Node::ALT: {
                std::vector<int> outs;
                for (size_t k = 0; k < n.k.size(); k++) {
                    const bool last = k + 1 == n.k.size();
                    const int sp = last ? -1 : put(SPLIT, here() + 1);
                    if (!make(*n.k[k])) return false;
                    if (!last) outs.push_back(put(JMP)), re.p[(size_t)sp].y = here();
                }
                for (int o : outs) re.p[(size_t)o].x = here();
                return true;
            }
            case Node::LOOKED: {
                int lo, hi;
                width(*n.k[0], &lo, &hi);
                if (n.a && lo != hi) { fail("look-behind requires fixed-width pattern"); return false; }
                const int l = put(LOOK, 0, n.a ? lo : 0);
                re.p[(size_t)l].neg = n.neg;
                if (!make(*n.k[0])) return false;
                put(DONE);
                re.p[(size_t)l].x = here();
                return true;
            }
            case Node::REP: {
                const Node &c = *n.k[0];
                if (c.t == Node::ONE && (c.one.op == CHAR || c.one.op == ANY || c.one.op == SET)) {
                    const int m = put(MANY, n.a, n.b);
                    re.p[(size_t)m].lazy = n.lazy;
                    re.p.push_back(c.one);
                    return true;
                }
                for (int k = 0; k < n.a; k++) if (!make(c)) return false;
                auto split = [&]() { const int sp = put(SPLIT, here() + 1); re.p[(size_t)sp].lazy = n.lazy; return sp; };
                if (n.b < 0) {
                    const int id = re.loops++, sp = split();
                    put(MARK, id);
                    if (!make(c)) return false;
                    put(CHK, id), put(JMP, sp);
                    re.p[(size_t)sp].y = here();
                } else {
                    std::vector<int> v;
                    for (int k = n.a; k < n.b; k++) { v.push_back(split()); if (!make(c)) return false; }
                    for (int sp : v) re.p[(size_t)sp].y = here();
                }
                return true;
            }
        }
        return true;
    }
};
}  // namespace

// From `at` only. mode 2: it has to reach the end; 3: it has to take something. 1 it fits, 0 not, below 0 a signal came.
int pyx::run(const char *s, size_t n, size_t at, int pc0, long *caps, int mode) const
{
    enum { GO, CAP, LOOP, LESS, MORE };   // what to go back to: another way, a capture's old value, a loop's, one fewer, one more
    struct Way { uint8_t kind; int pc; size_t sp; long v; };
    std::vector<Way> st;
    std::vector<long> loop((size_t)loops, -1);
    const int last = 2 * (groups + 1);   // which group ended last
    int pc = pc0;
    size_t sp = at;
    uint32_t steps = 0;
    for (;;) {
        bool ok = true;
        if (!(++steps & 0x3FFF)) {
            if ((os::self()->sigpend & os::self()->sigcatch) || os::check()) return -EINTR;
            if (st.size() > 60000) return -ENOMEM;
        }
        const Inst &in = p[(size_t)pc];
        switch (in.op) {
            case CHAR: case ANY: case SET: { size_t t = sp; ok = sp < n && takes(in, next(s, n, t)); if (ok) sp = t, pc++; break; }
            case SPLIT: st.push_back({GO, in.lazy ? in.x : in.y, sp, 0}); pc = in.lazy ? in.y : in.x; break;
            case JMP: pc = in.x; break;
            case SAVE:
                st.push_back({CAP, in.x, 0, caps[in.x]}), caps[in.x] = (long)sp;
                if (in.x & 1) st.push_back({CAP, last, 0, caps[last]}), caps[last] = in.x / 2;
                pc++;
                break;
            case START: ok = sp == 0; pc++; break;
            case END: ok = sp == n; pc++; break;
            case BOL: ok = sp == 0 || s[sp - 1] == '\n'; pc++; break;
            case EOL: ok = sp == n || (s[sp] == '\n' && (sp + 1 == n || (flags & F_M))); pc++; break;
            case WORDB: case NWORDB: {
                bool a = false, b = false;
                if (sp) { size_t t = sp; back(s, t); a = word(next(s, n, t)); }
                if (sp < n) { size_t t = sp; b = word(next(s, n, t)); }
                ok = (a != b) == (in.op == WORDB);
                pc++;
                break;
            }
            case BREF: {
                const long a = caps[in.x * 2], b = caps[in.x * 2 + 1];
                ok = a >= 0 && b >= 0 && sp + (size_t)(b - a) <= n;
                for (long k = 0; ok && k < b - a; k++) ok = flags & F_I ? fold((unsigned char)s[a + k]) == fold((unsigned char)s[sp + (size_t)k]) : s[a + k] == s[sp + (size_t)k];
                if (ok) sp += (size_t)(b - a), pc++;
                break;
            }
            case LOOK: {
                size_t t = sp;
                int k = in.y;
                for (; k && t; k--) back(s, t);
                long c2[201];
                const size_t cn = sizeof(long) * (size_t)(last + 1);
                memcpy(c2, caps, cn);
                const int r = k ? 0 : run(s, n, t, pc + 1, c2, 0);
                if (r < 0) return r;
                ok = (r != 0) != in.neg;
                if (ok && r) for (int g = 2; g <= last; g++) if (c2[g] != caps[g]) st.push_back({CAP, g, 0, caps[g]}), caps[g] = c2[g];
                pc = in.x;
                break;
            }
            case MARK: st.push_back({LOOP, in.x, 0, loop[(size_t)in.x]}); loop[(size_t)in.x] = (long)sp; pc++; break;
            case CHK: pc = loop[(size_t)in.x] == (long)sp ? p[(size_t)p[(size_t)pc + 1].x].y : pc + 1; break;   // a turn that took nothing is the last
            case MANY: {
                const Inst &c = p[(size_t)pc + 1];
                int k = 0;
                size_t low = sp;
                for (const int most = in.lazy ? in.x : in.y; most < 0 || k < most; k++) {
                    if (sp >= n) break;
                    size_t t = sp;
                    if (!takes(c, next(s, n, t))) break;
                    sp = t;
                    if (k + 1 == in.x) low = sp;
                }
                ok = k >= in.x;
                if (!ok) break;
                if (in.lazy) { if (in.y < 0 || k < in.y) st.push_back({MORE, pc, sp, in.y < 0 ? -1 : in.y - k}); }
                else if (sp > low) st.push_back({LESS, pc, sp, (long)low});
                pc += 2;
                break;
            }
            case DONE: if ((mode == 2 && sp != n) || (mode == 3 && sp == at)) { ok = false; break; } caps[1] = (long)sp; return 1;
        }
        while (!ok) {
            if (st.empty()) return 0;
            Way &w = st.back();
            if (w.kind == CAP) { caps[w.pc] = w.v; st.pop_back(); continue; }
            if (w.kind == LOOP) { loop[(size_t)w.pc] = w.v; st.pop_back(); continue; }
            ok = true;
            pc = w.pc, sp = w.sp;
            if (w.kind == GO) st.pop_back();
            else if (w.kind == LESS) {
                back(s, sp);
                pc += 2;
                if (sp > (size_t)w.v) w.sp = sp; else st.pop_back();
            } else {
                size_t t = sp;
                if (sp >= n || !takes(p[(size_t)pc + 1], next(s, n, t))) { ok = false; st.pop_back(); continue; }
                sp = t, pc += 2;
                if (w.v > 0 && --w.v == 0) st.pop_back(); else w.sp = sp;
            }
        }
    }
}

extern "C" pyx *pyx_new(const char *pat, size_t n, int flags, char *err, size_t en)
{
    auto *r = new pyx;
    r->flags = flags;
    const std::string s(pat, n);
    Maker m(*r, s);
    NodeP root = m.alt();
    if (root && m.more()) root = m.fail("unbalanced parenthesis");
    if (!root || !m.make(*root)) { snprintf(err, en, "%s", m.err.c_str()); delete r; return nullptr; }
    m.put(DONE);
    if (r->p[0].op == CHAR && !(r->flags & F_I) && r->p[0].x < 0x80) r->first = r->p[0].x;
    return r;
}
extern "C" void pyx_free(pyx *r) { delete r; }
extern "C" int pyx_groups(const pyx *r) { return r->groups; }
extern "C" int pyx_flags(const pyx *r) { return r->flags & 0xFFFF; }
extern "C" int pyx_name(const pyx *r, int i, const char **name) { if (i >= (int)r->names.size()) return -1; *name = r->names[(size_t)i].first.c_str(); return r->names[(size_t)i].second; }
extern "C" int pyx_exec(const pyx *r, const char *s, size_t n, size_t at, int mode, long *caps)   // mode 0 match, 1 search, 2 fullmatch, 3 search, but not for nothing at `at`
{
    for (size_t i = at; i <= n;) {
        if ((mode & 1) && r->first >= 0) { const char *f = i < n ? (const char *)memchr(s + i, r->first, n - i) : nullptr; if (!f) return 0; i = (size_t)(f - s); }
        for (int k = 0; k <= 2 * (r->groups + 1); k++) caps[k] = -1;
        const int e = r->run(s, n, i, 0, caps, mode == 3 && i > at ? 1 : mode);
        if (e) { caps[0] = (long)i; return e; }
        if (!(mode & 1) || i == n) return 0;
        r->next(s, n, i);
    }
    return 0;
}
