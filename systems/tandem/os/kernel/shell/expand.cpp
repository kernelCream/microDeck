// Word expansion in bash order: brace, tilde, parameter/arithmetic/command substitution, word
// splitting, pathname expansion, quote removal.
#include "shell.h"
#include "../vfs.h"
#include "../util.h"
#include "../users.h"
#include "../procfs.h"
#include "../port.h"
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include <time.h>
#include <algorithm>

namespace sh {

// Character categories while expanding
enum : char { C_Q = 'Q', C_L = 'L', C_E = 'E', C_B = 'B', C_MARK = 'q' };

struct Exp {
    std::string v, c;   // value and per-char category
    void add(const std::string &s, char cat)
    {
        v += s;
        c.append(s.size(), cat);
    }
    void add(char ch, char cat)
    {
        v += ch;
        c += cat;
    }
    void mark() { v += '\0'; c += C_MARK; }
};

bool valid_name(const std::string &s)
{
    if (s.empty() || !(isalpha((unsigned char)s[0]) || s[0] == '_')) return false;
    for (char c : s)
        if (!(isalnum((unsigned char)c) || c == '_')) return false;
    return true;
}

// ---------------------------------------------------------------- brace expansion
static size_t skip_quoted(const std::string &w, size_t i)
{
    char q = w[i];
    if (q == '\'') {
        size_t e = w.find('\'', i + 1);
        return e == std::string::npos ? w.size() : e + 1;
    }
    for (size_t j = i + 1; j < w.size(); j++) {
        if (w[j] == '\\') { j++; continue; }
        if (w[j] == q) return j + 1;
    }
    return w.size();
}

static bool seq_part(const std::string &s, long long *v, bool *is_char, int *width)
{
    if (s.size() == 1 && isalpha((unsigned char)s[0])) { *v = (unsigned char)s[0]; *is_char = true; *width = 0; return true; }
    long long x;
    if (!util::to_long(s, &x)) return false;
    *v = x;
    *is_char = false;
    size_t d = (s[0] == '-' || s[0] == '+') ? 1 : 0;
    *width = (s.size() > d + 1 && s[d] == '0') ? (int)s.size() : 0;
    return true;
}

static std::vector<std::string> brace_expand(const std::string &w)
{
    // find a top-level {...} with a comma or ..
    for (size_t i = 0; i < w.size(); i++) {
        char c = w[i];
        if (c == '\\') { i++; continue; }
        if (c == '\'' || c == '"') { i = skip_quoted(w, i) - 1; continue; }
        if (c == '$' && i + 1 < w.size() && w[i + 1] == '{') {
            int d = 0;
            for (size_t j = i + 1; j < w.size(); j++) {
                if (w[j] == '{') d++;
                else if (w[j] == '}' && --d == 0) { i = j; break; }
            }
            continue;
        }
        if (c != '{') continue;
        int depth = 0;
        std::vector<size_t> commas;
        size_t close = std::string::npos;
        for (size_t j = i; j < w.size(); j++) {
            char d = w[j];
            if (d == '\\') { j++; continue; }
            if (d == '\'' || d == '"') { j = skip_quoted(w, j) - 1; continue; }
            if (d == '{') depth++;
            else if (d == '}') {
                if (--depth == 0) { close = j; break; }
            } else if (d == ',' && depth == 1) commas.push_back(j);
        }
        if (close == std::string::npos) return {w};
        std::string pre = w.substr(0, i), post = w.substr(close + 1), mid = w.substr(i + 1, close - i - 1);
        std::vector<std::string> alts;
        if (!commas.empty()) {
            size_t st = i + 1;
            for (size_t cpos : commas) { alts.push_back(w.substr(st, cpos - st)); st = cpos + 1; }
            alts.push_back(w.substr(st, close - st));
        } else {
            // {a..b[..step]}
            auto parts = util::split(mid, '.');
            std::vector<std::string> p;
            size_t k = 0;
            bool okseq = true;
            // split on ".." exactly
            p.clear();
            size_t st = 0;
            for (;;) {
                size_t e = mid.find("..", st);
                p.push_back(mid.substr(st, e == std::string::npos ? std::string::npos : e - st));
                if (e == std::string::npos) break;
                st = e + 2;
            }
            (void)parts;
            (void)k;
            if (p.size() < 2 || p.size() > 3) okseq = false;
            long long a = 0, b = 0, step = 1;
            bool ca = false, cb = false;
            int wa = 0, wb = 0;
            if (okseq) okseq = seq_part(p[0], &a, &ca, &wa) && seq_part(p[1], &b, &cb, &wb) && ca == cb;
            if (okseq && p.size() == 3) okseq = util::to_long(p[2], &step);
            if (!okseq) {
                // not an expansion: keep the braces, try later ones
                auto rest = brace_expand(post);
                std::vector<std::string> out;
                for (auto &r : rest) out.push_back(pre + "{" + mid + "}" + r);
                return out;
            }
            if (step == 0) step = 1;
            if (step < 0) step = -step;
            int width = std::max(wa, wb);
            if (a <= b)
                for (long long x = a; x <= b && alts.size() < 100000; x += step) alts.push_back(ca ? std::string(1, (char)x) : os::format("%0*lld", width, x));
            else
                for (long long x = a; x >= b && alts.size() < 100000; x -= step) alts.push_back(ca ? std::string(1, (char)x) : os::format("%0*lld", width, x));
        }
        std::vector<std::string> out;
        auto rest = brace_expand(post);
        for (auto &a : alts)
            for (auto &x : brace_expand(a))
                for (auto &r : rest) out.push_back(pre + x + r);
        return out;
    }
    return {w};
}

// ---------------------------------------------------------------- variables
static std::string num(long long v) { return std::to_string(v); }

std::string Shell::get(const std::string &n) const
{
    if (n.empty()) return "";
    if (isdigit((unsigned char)n[0])) {
        int k = atoi(n.c_str());
        if (k == 0) return arg0;
        return k <= (int)pos.size() ? pos[k - 1] : "";
    }
    if (n.size() == 1) {
        switch (n[0]) {
            case '?': return num(status);
            case '$': {
                // $$ is the shell's pid even in subshells
                auto it = vars.find("\x01pid");
                return it != vars.end() ? it->second.v[0] : num(os::self()->pid);
            }
            case '!': return last_bg ? num(last_bg) : "";
            case '#': return num((long long)pos.size());
            case '-': {
                std::string f;
                if (o_errexit) f += 'e';
                if (o_noglob) f += 'f';
                if (o_hashall) f += 'h';
                if (interactive_) f += 'i';
                if (o_monitor) f += 'm';
                if (o_noexec) f += 'n';
                if (o_nounset) f += 'u';
                if (o_verbose) f += 'v';
                if (o_xtrace) f += 'x';
                f += "B";
                if (o_noclobber) f += 'C';
                if (s_expand_aliases && interactive_) f += 'H';
                return f;
            }
            case '*': case '@': {
                std::string sep = " ";
                auto it = vars.find("IFS");
                if (it != vars.end()) sep = it->second.v[0].empty() ? "" : it->second.v[0].substr(0, 1);
                return util::join(pos, sep);
            }
            case '_': {
                auto it = vars.find("_");
                return it != vars.end() ? it->second.v[0] : "";
            }
        }
    }
    if (n == "RANDOM") {
        uint16_t r;
        port::random_bytes(&r, 2);
        return num(r & 0x7fff);
    }
    if (n == "SRANDOM") {
        uint32_t r;
        port::random_bytes(&r, 4);
        return num(r);
    }
    if (n == "SECONDS") return num((os::millis() - start_ms) / 1000);
    if (n == "EPOCHSECONDS") return num((long long)time(nullptr));
    if (n == "EPOCHREALTIME") {
        uint64_t us = os::micros();
        return os::format("%lld.%06u", (long long)time(nullptr), (unsigned)(us % 1000000));
    }
    if (n == "LINENO") return num(lineno);
    if (n == "BASHPID") return num(os::self()->pid);
    if (n == "PPID") return num(os::self()->ppid);
    if (n == "UID") return num(os::self()->uid);
    if (n == "EUID") return num(os::self()->euid);
    if (n == "PIPESTATUS") return pipestatus.empty() ? "0" : num(pipestatus[0]);
    if (n == "FUNCNAME") return funcname.empty() ? "" : funcname.back();
    if (n == "COLUMNS" || n == "LINES") {
        auto it = vars.find(n);
        if (it != vars.end() && it->second.set) return it->second.v[0];
        int r, c;
        os::tty_winsize(&r, &c);
        return num(n == "COLUMNS" ? c : r);
    }
    if (n == "HOSTNAME") return procfs::hostname();
    if (n == "BASH_SUBSHELL") return is_subshell ? "1" : "0";
    if (n == "HISTCMD") return num((long long)history.size() + hist_base);
    auto it = vars.find(n);
    if (it == vars.end() || !it->second.set) return "";
    if (it->second.is_assoc) {
        auto a = it->second.assoc.find("0");
        return a == it->second.assoc.end() ? "" : a->second;
    }
    return it->second.v.empty() ? "" : it->second.v[0];
}

bool Shell::isset(const std::string &n) const
{
    if (n.empty()) return false;
    if (isdigit((unsigned char)n[0])) {
        int k = atoi(n.c_str());
        return k == 0 || k <= (int)pos.size();
    }
    if (n.size() == 1 && strchr("?$#-*@!_", n[0])) return n[0] != '!' || last_bg;
    static const char *const dyn[] = {"RANDOM", "SRANDOM", "SECONDS", "LINENO", "BASHPID", "PPID", "UID", "EUID", "HOSTNAME",
                                      "COLUMNS", "LINES", "EPOCHSECONDS", "EPOCHREALTIME", "BASH_SUBSHELL", "HISTCMD", nullptr};
    for (int i = 0; dyn[i]; i++)
        if (n == dyn[i]) return true;
    auto it = vars.find(n);
    return it != vars.end() && it->second.set;
}

Var *Shell::find_var(const std::string &n)
{
    auto it = vars.find(n);
    return it == vars.end() ? nullptr : &it->second;
}

int Shell::set(const std::string &n, const std::string &val, bool local)
{
    if (local) declare_local(n);
    Var &v = vars[n];
    if (v.readonly) return -1;
    std::string x = val;
    if (v.integer) {
        bool ok;
        x = num(arith(val, &ok));
    }
    if (v.lower) x = util::lower(x);
    if (v.upper) x = util::upper(x);
    if (v.v.empty()) v.v.push_back(x);
    else v.v[0] = x;
    v.set = true;
    if (o_allexport) v.exported = true;
    if (v.exported) os::self()->setenv(n, x);
    if (n == "PATH") hash.clear();
    if (n == "TZ") {
        setenv("TZ", x.c_str(), 1);
        tzset();
    }
    return 0;
}

int Shell::set_array(const std::string &n, const std::vector<std::string> &vals)
{
    Var &v = vars[n];
    if (v.readonly) return -1;
    v.v = vals;
    v.array = true;
    v.set = true;
    return 0;
}

void Shell::unset(const std::string &n)
{
    auto it = vars.find(n);
    if (it == vars.end()) return;
    if (it->second.readonly) return;
    if (!locals.empty() && locals.back().count(n)) {
        // a local stays declared but unset in this scope
        it->second.set = false;
        it->second.v.clear();
    } else vars.erase(it);
    os::self()->unsetenv(n);
}

void Shell::declare_local(const std::string &n)
{
    if (locals.empty()) return;
    auto &scope = locals.back();
    if (scope.count(n)) return;
    auto it = vars.find(n);
    if (it == vars.end()) scope[n] = {false, Var()};
    else scope[n] = {true, it->second};
    Var nv;
    if (it != vars.end()) nv.exported = it->second.exported;
    nv.set = false;
    vars[n] = nv;
}

void Shell::export_var(const std::string &n, bool on)
{
    Var &v = vars[n];
    v.exported = on;
    if (on && v.set) os::self()->setenv(n, v.v.empty() ? "" : v.v[0]);
    if (!on) os::self()->unsetenv(n);
    if (on && !v.set) {
        // export of an unset name marks it; it is passed on once assigned
    }
}

std::vector<std::string> Shell::environ() const
{
    std::vector<std::string> e;
    for (auto &kv : vars)
        if (kv.second.exported && kv.second.set && kv.first[0] != '\x01') e.push_back(kv.first + "=" + (kv.second.v.empty() ? "" : kv.second.v[0]));
    return e;
}

void Shell::import_env(const std::vector<std::string> &env)
{
    for (auto &e : env) {
        size_t eq = e.find('=');
        if (eq == std::string::npos) continue;
        std::string n = e.substr(0, eq);
        if (!valid_name(n)) continue;
        Var v;
        v.v.push_back(e.substr(eq + 1));
        v.exported = true;
        vars[n] = v;
    }
}

// ---------------------------------------------------------------- arithmetic
namespace {
struct Arith {
    Shell &sh;
    const std::string &s;
    size_t i = 0;
    bool ok = true;
    bool noeval = 0;
    std::string err;
    int depth;
    Arith(Shell &h, const std::string &str, int d) : sh(h), s(str), depth(d) {}

    void ws() { while (i < s.size() && isspace((unsigned char)s[i])) i++; }
    bool fail(const std::string &m)
    {
        if (ok) { ok = false; err = m; }
        return false;
    }
    bool peek(const char *op)
    {
        ws();
        return !s.compare(i, strlen(op), op);
    }
    bool eat(const char *op)
    {
        if (peek(op)) { i += strlen(op); return true; }
        return false;
    }

    long long varval(const std::string &name, const std::string &idx)
    {
        std::string v;
        if (idx.empty()) v = sh.get(name);
        else {
            Var *var = sh.find_var(name);
            if (var && var->is_assoc) {
                auto it = var->assoc.find(idx);
                v = it == var->assoc.end() ? "" : it->second;
            } else {
                long long k = sub(idx);
                if (var && k >= 0 && k < (long long)var->v.size()) v = var->v[k];
                else if (var && k < 0 && -k <= (long long)var->v.size()) v = var->v[var->v.size() + k];
            }
        }
        v = util::trim(v);
        if (v.empty()) return 0;
        long long r;
        if (parse_number(v, &r)) return r;
        if (depth > 32) { fail("expression recursion level exceeded"); return 0; }
        bool k;
        long long x = sh.arith(v, &k);
        if (!k) ok = false;
        return x;
    }
    long long sub(const std::string &e)
    {
        bool k;
        long long v = sh.arith(e, &k);
        if (!k) ok = false;
        return v;
    }
    void assign(const std::string &name, const std::string &idx, long long v)
    {
        if (noeval) return;
        if (idx.empty()) {
            if (sh.set(name, num(v)) < 0) fail(name + ": readonly variable");
            return;
        }
        Var &var = sh.vars[name];
        if (var.is_assoc) { var.assoc[idx] = num(v); var.set = true; return; }
        long long k = sub(idx);
        if (k < 0) k += (long long)var.v.size();
        if (k < 0) { fail("bad array subscript"); return; }
        if ((size_t)k >= var.v.size()) var.v.resize(k + 1);
        var.v[k] = num(v);
        var.array = true;
        var.set = true;
    }

    static bool parse_number(const std::string &t, long long *out)
    {
        const char *p = t.c_str();
        bool neg = false;
        if (*p == '-' || *p == '+') { neg = *p == '-'; p++; }
        if (!isdigit((unsigned char)*p)) return false;
        long long v = 0;
        const char *hash = strchr(p, '#');
        int base = 10;
        if (hash) {
            base = atoi(p);
            if (base < 2 || base > 64) return false;
            p = hash + 1;
        } else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { base = 16; p += 2; }
        else if (p[0] == '0' && p[1]) { base = 8; p++; }
        if (!*p) return false;
        for (; *p; p++) {
            int d;
            char c = *p;
            if (isdigit((unsigned char)c)) d = c - '0';
            else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'Z') d = base <= 36 ? c - 'A' + 10 : c - 'A' + 36;
            else if (c == '@') d = 62;
            else if (c == '_') d = 63;
            else return false;
            if (d >= base) return false;
            v = v * base + d;
        }
        *out = neg ? -v : v;
        return true;
    }

    // primary with lvalue support
    long long unary()
    {
        ws();
        if (eat("++") || eat("--")) {
            bool inc = s[i - 1] == '+';
            std::string nm, idx;
            if (!lvalue(&nm, &idx)) { fail("syntax error: operand expected"); return 0; }
            long long v = varval(nm, idx) + (inc ? 1 : -1);
            assign(nm, idx, v);
            return v;
        }
        if (eat("!")) return !unary();
        if (eat("~")) return ~unary();
        if (peek("-") && !peek("-=")) { i++; return -unary(); }
        if (peek("+") && !peek("+=")) { i++; return unary(); }
        return postfix();
    }

    bool lvalue(std::string *nm, std::string *idx)
    {
        ws();
        size_t st = i;
        while (i < s.size() && (isalnum((unsigned char)s[i]) || s[i] == '_')) i++;
        if (i == st || isdigit((unsigned char)s[st])) { i = st; return false; }
        *nm = s.substr(st, i - st);
        idx->clear();
        if (i < s.size() && s[i] == '[') {
            int d = 0;
            size_t j = i;
            for (; j < s.size(); j++) {
                if (s[j] == '[') d++;
                else if (s[j] == ']' && --d == 0) break;
            }
            if (j >= s.size()) { fail("bad array subscript"); return false; }
            *idx = s.substr(i + 1, j - i - 1);
            i = j + 1;
        }
        return true;
    }

    long long postfix()
    {
        ws();
        if (i >= s.size()) { fail("syntax error: operand expected"); return 0; }
        if (s[i] == '(') {
            i++;
            long long v = comma();
            if (!eat(")")) fail("syntax error: missing `)'");
            return v;
        }
        if (isdigit((unsigned char)s[i])) {
            size_t st = i;
            while (i < s.size() && (isalnum((unsigned char)s[i]) || s[i] == '#' || s[i] == '_' || s[i] == '@')) i++;
            long long v;
            if (!parse_number(s.substr(st, i - st), &v)) { fail("value too great for base (error token is \"" + s.substr(st, i - st) + "\")"); return 0; }
            return v;
        }
        std::string nm, idx;
        if (!lvalue(&nm, &idx)) {
            fail("syntax error: operand expected (error token is \"" + s.substr(i) + "\")");
            return 0;
        }
        ws();
        // assignment operators
        static const char *const AOPS[] = {"<<=", ">>=", "**=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", nullptr};
        for (int k = 0; AOPS[k]; k++) {
            if (eat(AOPS[k])) {
                long long r = assignment();
                long long l = varval(nm, idx), v = 0;
                std::string o = AOPS[k];
                if (o == "+=") v = l + r;
                else if (o == "-=") v = l - r;
                else if (o == "*=") v = l * r;
                else if (o == "**=") { v = 1; for (long long e = 0; e < r; e++) v *= l; }
                else if (o == "/=" || o == "%=") {
                    if (r == 0) { fail("division by 0 (error token is \"" + std::to_string(r) + "\")"); return 0; }
                    v = o == "/=" ? l / r : l % r;
                } else if (o == "&=") v = l & r;
                else if (o == "|=") v = l | r;
                else if (o == "^=") v = l ^ r;
                else if (o == "<<=") v = l << r;
                else v = l >> r;
                assign(nm, idx, v);
                return v;
            }
        }
        if (peek("=") && !peek("==")) {
            i++;
            long long r = assignment();
            assign(nm, idx, r);
            return r;
        }
        if (eat("++")) { long long v = varval(nm, idx); assign(nm, idx, v + 1); return v; }
        if (eat("--")) { long long v = varval(nm, idx); assign(nm, idx, v - 1); return v; }
        return varval(nm, idx);
    }

    long long power()
    {
        long long b = unary();
        if (eat("**")) {
            long long e = power();
            if (e < 0) { fail("exponent less than 0"); return 0; }
            long long r = 1;
            while (e-- > 0) r *= b;
            return r;
        }
        return b;
    }
    long long mul()
    {
        long long v = power();
        for (;;) {
            if (peek("*=") || peek("/=") || peek("%=")) return v;
            if (eat("*")) v *= power();
            else if (eat("/") || eat("%")) {
                bool div = s[i - 1] == '/';
                long long r = power();
                if (r == 0) {
                    if (!noeval) { fail("division by 0 (error token is \"0\")"); return 0; }
                    r = 1;
                }
                v = div ? v / r : v % r;
            } else return v;
        }
    }
    long long add()
    {
        long long v = mul();
        for (;;) {
            if (peek("+=") || peek("-=") || peek("++") || peek("--")) return v;
            if (eat("+")) v += mul();
            else if (eat("-")) v -= mul();
            else return v;
        }
    }
    long long shift()
    {
        long long v = add();
        for (;;) {
            if (peek("<<=") || peek(">>=")) return v;
            if (eat("<<")) v <<= add();
            else if (eat(">>")) v >>= add();
            else return v;
        }
    }
    long long rel()
    {
        long long v = shift();
        for (;;) {
            if (eat("<=")) v = v <= shift();
            else if (eat(">=")) v = v >= shift();
            else if (peek("<") && !peek("<<")) { i++; v = v < shift(); }
            else if (peek(">") && !peek(">>")) { i++; v = v > shift(); }
            else return v;
        }
    }
    long long eq()
    {
        long long v = rel();
        for (;;) {
            if (eat("==")) v = v == rel();
            else if (eat("!=")) v = v != rel();
            else return v;
        }
    }
    long long band()
    {
        long long v = eq();
        while (peek("&") && !peek("&&") && !peek("&=")) { i++; v &= eq(); }
        return v;
    }
    long long bxor()
    {
        long long v = band();
        while (peek("^") && !peek("^=")) { i++; v ^= band(); }
        return v;
    }
    long long bor()
    {
        long long v = bxor();
        while (peek("|") && !peek("||") && !peek("|=")) { i++; v |= bxor(); }
        return v;
    }
    long long land()
    {
        long long v = bor();
        while (eat("&&")) {
            bool save = noeval;
            if (!v) noeval = true;
            long long r = bor();
            noeval = save;
            v = v && r;
        }
        return v;
    }
    long long lor()
    {
        long long v = land();
        while (eat("||")) {
            bool save = noeval;
            if (v) noeval = true;
            long long r = land();
            noeval = save;
            v = v || r;
        }
        return v;
    }
    long long cond()
    {
        long long c = lor();
        if (eat("?")) {
            bool save = noeval;
            if (!c) noeval = true;
            long long a = assignment();
            noeval = save;
            if (!eat(":")) { fail("syntax error: `:' expected for conditional expression"); return 0; }
            if (c) noeval = true;
            long long b = assignment();
            noeval = save;
            return c ? a : b;
        }
        return c;
    }
    long long assignment() { return cond(); }
    long long comma()
    {
        long long v = assignment();
        while (eat(",")) v = assignment();
        return v;
    }
};
}  // namespace

long long Shell::arith(const std::string &expr, bool *okp)
{
    static thread_local int depth = 0;
    std::string e = util::trim(expr);
    if (e.empty()) { if (okp) *okp = true; return 0; }
    depth++;
    Arith a(*this, e, depth);
    long long v = a.comma();
    a.ws();
    if (a.ok && a.i < e.size()) a.fail("syntax error in expression (error token is \"" + e.substr(a.i) + "\")");
    depth--;
    if (!a.ok) {
        if (depth == 0 || okp == nullptr) os::eprintf("%s: %s: %s\n", arg0.c_str(), e.c_str(), a.err.c_str());
        expand_error = true;
        if (okp) *okp = false;
        return 0;
    }
    if (okp) *okp = true;
    return v;
}

// ---------------------------------------------------------------- the expander
namespace {

struct Expander {
    Shell &sh;
    bool assign_mode = false;   // tilde after = and :
    bool error = false;
    Expander(Shell &s) : sh(s) {}

    void err(const std::string &m)
    {
        os::eprintf("%s: %s\n", sh.arg0.c_str(), m.c_str());
        error = true;
        sh.expand_error = true;
    }

    // values of name[sub]: multiple for @ / *
    bool values(const std::string &name, const std::string &sub, bool has_sub, std::vector<std::string> *out, bool *multi, bool *star)
    {
        *multi = false;
        *star = false;
        out->clear();
        if (!has_sub) {
            if (name == "@" || name == "*") {
                *multi = true;
                *star = name == "*";
                *out = sh.pos;
                return true;
            }
            if (!sh.isset(name)) return false;
            Var *v = sh.find_var(name);
            if (v && v->is_assoc) {
                auto it = v->assoc.find("0");
                if (it == v->assoc.end()) return false;
                out->push_back(it->second);
                return true;
            }
            out->push_back(sh.get(name));
            return true;
        }
        Var *v = sh.find_var(name);
        if (sub == "@" || sub == "*") {
            *multi = true;
            *star = sub == "*";
            if (name == "PIPESTATUS") {
                for (int s : sh.pipestatus) out->push_back(num(s));
                return true;
            }
            if (name == "FUNCNAME") { for (auto it = sh.funcname.rbegin(); it != sh.funcname.rend(); ++it) out->push_back(*it); return true; }
            if (!v || !v->set) return false;
            if (v->is_assoc) for (auto &kv : v->assoc) out->push_back(kv.second);
            else *out = v->v;
            return true;
        }
        if (name == "PIPESTATUS") {
            long long k = sh.arith(sub);
            if (k >= 0 && k < (long long)sh.pipestatus.size()) { out->push_back(num(sh.pipestatus[k])); return true; }
            return false;
        }
        if (!v || !v->set) return false;
        if (v->is_assoc) {
            std::string key = sh.expand_str(sub);
            auto it = v->assoc.find(key);
            if (it == v->assoc.end()) return false;
            out->push_back(it->second);
            return true;
        }
        bool ok;
        long long k = sh.arith(sub, &ok);
        if (!ok) { error = true; return false; }
        if (k < 0) k += (long long)v->v.size();
        if (k < 0 || k >= (long long)v->v.size()) return false;
        out->push_back(v->v[k]);
        return true;
    }

    std::string ifs_first()
    {
        if (!sh.isset("IFS")) return " ";
        std::string f = sh.get("IFS");
        return f.empty() ? "" : f.substr(0, 1);
    }

    // emit a list of values: quoted "$@" -> separate fields; "$*" -> joined
    void emit_values(Exp &o, const std::vector<std::string> &vals, bool multi, bool star, bool inq)
    {
        if (!multi) {
            if (!vals.empty()) o.add(vals[0], inq ? C_Q : C_E);
            return;
        }
        if (inq && star) {
            o.add(util::join(vals, ifs_first()), C_Q);
            return;
        }
        for (size_t k = 0; k < vals.size(); k++) {
            if (k) o.add('\0', C_B);
            o.add(vals[k], inq ? C_Q : C_E);
            if (inq && vals[k].empty()) o.mark();
        }
    }

    // pattern removal / replacement helpers
    static std::string remove_prefix(const std::string &v, const std::string &pat, bool longest)
    {
        if (longest) {
            for (size_t n = v.size() + 1; n-- > 0;)
                if (util::fnmatch(pat.c_str(), v.substr(0, n).c_str())) return v.substr(n);
        } else {
            for (size_t n = 0; n <= v.size(); n++)
                if (util::fnmatch(pat.c_str(), v.substr(0, n).c_str())) return v.substr(n);
        }
        return v;
    }
    static std::string remove_suffix(const std::string &v, const std::string &pat, bool longest)
    {
        if (longest) {
            for (size_t n = 0; n <= v.size(); n++)
                if (util::fnmatch(pat.c_str(), v.substr(n).c_str())) return v.substr(0, n);
        } else {
            for (size_t n = v.size() + 1; n-- > 0;)
                if (util::fnmatch(pat.c_str(), v.substr(n).c_str())) return v.substr(0, n);
        }
        return v;
    }
    static std::string replace(const std::string &v, const std::string &pat, const std::string &rep, int mode /*0 first,1 all,2 prefix,3 suffix*/)
    {
        if (pat.empty()) return v;
        if (mode == 2) {
            for (size_t n = v.size() + 1; n-- > 0;)
                if (util::fnmatch(pat.c_str(), v.substr(0, n).c_str())) return rep + v.substr(n);
            return v;
        }
        if (mode == 3) {
            for (size_t n = 0; n <= v.size(); n++)
                if (util::fnmatch(pat.c_str(), v.substr(n).c_str())) return v.substr(0, n) + rep;
            return v;
        }
        std::string out;
        size_t i = 0;
        bool done = false;
        while (i < v.size()) {
            size_t best = 0;
            bool hit = false;
            if (!done) {
                for (size_t n = v.size() - i; n > 0; n--)
                    if (util::fnmatch(pat.c_str(), v.substr(i, n).c_str())) { best = n; hit = true; break; }
            }
            if (hit) {
                out += rep;
                i += best;
                if (mode == 0) done = true;
            } else out += v[i++];
        }
        return out;
    }

    static std::string case_mod(const std::string &v, const std::string &op, const std::string &pat)
    {
        std::string r = v;
        bool up = op[0] == '^', all = op.size() == 2;
        for (size_t k = 0; k < r.size(); k++) {
            std::string ch(1, r[k]);
            if (pat.empty() || util::fnmatch(pat.c_str(), ch.c_str())) r[k] = (char)(up ? toupper((unsigned char)r[k]) : tolower((unsigned char)r[k]));
            if (!all) break;
        }
        return r;
    }

    // ${...}: inner text without the braces
    void param(Exp &o, const std::string &in, bool inq)
    {
        size_t i = 0;
        bool len = false, indirect = false;
        if (in.size() > 1 && in[0] == '#' && in[1] != ':' && !(in.size() == 2 && false)) {
            // ${#} is $#, ${#name} is a length
            if (!(in.size() >= 2 && (in[1] == '-' || in[1] == '=' || in[1] == '?' || in[1] == '+') && in.size() > 2 && !isalnum((unsigned char)in[2]) && false)) {
                len = true;
                i = 1;
            }
        }
        if (!len && in.size() > 1 && in[0] == '!') { indirect = true; i = 1; }
        // the name
        size_t st = i;
        if (i < in.size() && (isalpha((unsigned char)in[i]) || in[i] == '_')) {
            while (i < in.size() && (isalnum((unsigned char)in[i]) || in[i] == '_')) i++;
        } else if (i < in.size() && isdigit((unsigned char)in[i])) {
            while (i < in.size() && isdigit((unsigned char)in[i])) i++;
        } else if (i < in.size() && strchr("@*#?-$!0_", in[i])) {
            i++;
        }
        std::string name = in.substr(st, i - st);
        if (name.empty()) {
            if (len && in == "#") { o.add(sh.get("#"), inq ? C_Q : C_E); return; }
            err("${" + in + "}: bad substitution");
            return;
        }
        std::string sub;
        bool has_sub = false;
        if (i < in.size() && in[i] == '[') {
            int d = 0;
            size_t j = i;
            for (; j < in.size(); j++) {
                if (in[j] == '[') d++;
                else if (in[j] == ']' && --d == 0) break;
            }
            if (j >= in.size()) { err("${" + in + "}: bad substitution"); return; }
            sub = in.substr(i + 1, j - i - 1);
            has_sub = true;
            i = j + 1;
        }
        std::string rest = in.substr(i);

        if (indirect) {
            // ${!prefix*} / ${!prefix@}: names; ${!arr[@]}: keys; ${!name}: indirection
            if (!has_sub && (rest == "*" || rest == "@")) {
                std::vector<std::string> names;
                for (auto &kv : sh.vars)
                    if (kv.second.set && !kv.first.compare(0, name.size(), name) && kv.first[0] != '\x01') names.push_back(kv.first);
                emit_values(o, names, true, rest == "*", inq);
                return;
            }
            if (has_sub && (sub == "@" || sub == "*")) {
                std::vector<std::string> keys;
                Var *v = sh.find_var(name);
                if (v && v->is_assoc) for (auto &kv : v->assoc) keys.push_back(kv.first);
                else if (v) for (size_t k = 0; k < v->v.size(); k++) keys.push_back(num((long long)k));
                emit_values(o, keys, true, sub == "*", inq);
                return;
            }
            std::string target = sh.get(name);
            if (has_sub) {
                std::vector<std::string> vv;
                bool m, s;
                values(name, sub, true, &vv, &m, &s);
                target = vv.empty() ? "" : vv[0];
            }
            if (target.empty()) {
                if (rest.empty()) return;
            }
            std::string inner = target + rest;
            param(o, inner, inq);
            return;
        }

        std::vector<std::string> vals;
        bool multi, star;
        bool isset = values(name, sub, has_sub, &vals, &multi, &star);
        if (error) return;
        if (len) {
            if (!rest.empty()) { err("${" + in + "}: bad substitution"); return; }
            if (multi) { o.add(num((long long)vals.size()), inq ? C_Q : C_E); return; }
            if (!isset && sh.o_nounset) { err(name + ": unbound variable"); return; }
            o.add(num(vals.empty() ? 0 : (long long)util::utf8_len(vals[0])), inq ? C_Q : C_E);
            return;
        }
        if (rest.empty()) {
            if (!isset && sh.o_nounset && !(name == "@" || name == "*")) { err(name + ": unbound variable"); return; }
            emit_values(o, vals, multi, star, inq);
            return;
        }
        // operators
        bool colon = rest[0] == ':';
        char op = colon && rest.size() > 1 ? rest[1] : rest[0];
        if (colon && !(op == '-' || op == '=' || op == '?' || op == '+')) {
            // ${v:off[:len]}
            std::string spec = rest.substr(1);
            std::string offs = spec, lens;
            bool has_len = false;
            // split at a top-level ':' (not inside ?: arithmetic in parens)
            int d = 0;
            for (size_t k = 0; k < spec.size(); k++) {
                if (spec[k] == '(') d++;
                else if (spec[k] == ')') d--;
                else if (spec[k] == ':' && d == 0) { offs = spec.substr(0, k); lens = spec.substr(k + 1); has_len = true; break; }
            }
            long long off = sh.arith(sh.expand_str(offs));
            long long ln = has_len ? sh.arith(sh.expand_str(lens)) : 0;
            if (multi) {
                std::vector<std::string> v = vals;
                std::vector<std::string> pv;
                if (name == "@" || name == "*") {
                    v.insert(v.begin(), sh.arg0);
                }
                long long n = (long long)v.size();
                if (off < 0) off += n;
                if (off < 0) off = 0;
                long long end = has_len ? (ln < 0 ? n + ln : off + ln) : n;
                for (long long k = off; k < end && k < n; k++) pv.push_back(v[k]);
                emit_values(o, pv, true, star, inq);
                return;
            }
            std::string v = vals.empty() ? "" : vals[0];
            long long n = (long long)v.size();
            if (off < 0) off += n;
            if (off < 0 || off > n) return;
            long long end = has_len ? (ln < 0 ? n + ln : off + ln) : n;
            if (end > n) end = n;
            if (end < off) { if (has_len && ln < 0) err(lens + ": substring expression < 0"); return; }
            o.add(v.substr(off, end - off), inq ? C_Q : C_E);
            return;
        }
        std::string word = rest.substr(colon ? 2 : 1);
        bool empty = !isset || (colon && (multi ? vals.empty() : vals.empty() || vals[0].empty()));
        switch (op) {
            case '-':
                if (empty) word_into(o, word, inq);
                else emit_values(o, vals, multi, star, inq);
                return;
            case '=':
                if (empty) {
                    std::string w = sh.expand_str(word);
                    if (sh.set(name, w) < 0) { err(name + ": readonly variable"); return; }
                    o.add(w, inq ? C_Q : C_E);
                } else emit_values(o, vals, multi, star, inq);
                return;
            case '?':
                if (empty) {
                    std::string w = sh.expand_str(word);
                    err(name + ": " + (w.empty() ? (isset ? "parameter null or not set" : "parameter null or not set") : w));
                    if (!sh.interactive_) sh.exiting = true, sh.exit_code = 1;
                } else emit_values(o, vals, multi, star, inq);
                return;
            case '+':
                if (!empty) word_into(o, word, inq);
                return;
        }
        if (!isset && sh.o_nounset) { err(name + ": unbound variable"); return; }
        std::vector<std::string> res;
        if (op == '#' || op == '%') {
            bool longest = rest.size() > 1 && rest[1] == op;
            std::string pat = sh.expand_pattern(rest.substr(longest ? 2 : 1));
            for (auto &v : vals) res.push_back(op == '#' ? remove_prefix(v, pat, longest) : remove_suffix(v, pat, longest));
        } else if (op == '/') {
            std::string body = rest.substr(1);
            int mode = 0;
            if (!body.empty() && body[0] == '/') { mode = 1; body = body.substr(1); }
            else if (!body.empty() && body[0] == '#') { mode = 2; body = body.substr(1); }
            else if (!body.empty() && body[0] == '%') { mode = 3; body = body.substr(1); }
            // split at the first unescaped /
            std::string pat = body, rep;
            for (size_t k = 0; k < body.size(); k++) {
                if (body[k] == '\\') { k++; continue; }
                if (body[k] == '/') { pat = body.substr(0, k); rep = body.substr(k + 1); break; }
            }
            std::string p = sh.expand_pattern(pat), r = sh.expand_str(rep);
            for (auto &v : vals) res.push_back(replace(v, p, r, mode));
        } else if (op == '^' || op == ',') {
            bool two = rest.size() > 1 && rest[1] == op;
            std::string pat = sh.expand_pattern(rest.substr(two ? 2 : 1));
            for (auto &v : vals) res.push_back(case_mod(v, two ? std::string(2, op) : std::string(1, op), pat));
        } else if (op == '@') {
            char t = rest.size() > 1 ? rest[1] : 0;
            for (auto &v : vals) {
                if (t == 'Q') res.push_back(util::shell_quote(v));
                else if (t == 'U') res.push_back(util::upper(v));
                else if (t == 'L') res.push_back(util::lower(v));
                else if (t == 'u') { std::string x = v; if (!x.empty()) x[0] = (char)toupper((unsigned char)x[0]); res.push_back(x); }
                else if (t == 'E') res.push_back(util::unescape(v));
                else if (t == 'P') res.push_back(sh.prompt(v));
                else if (t == 'a') {
                    Var *var = sh.find_var(name);
                    std::string a;
                    if (var) {
                        if (var->is_assoc) a += 'A';
                        else if (var->array) a += 'a';
                        if (var->integer) a += 'i';
                        if (var->readonly) a += 'r';
                        if (var->exported) a += 'x';
                    }
                    res.push_back(a);
                } else { err("${" + in + "}: bad substitution"); return; }
            }
        } else {
            err("${" + in + "}: bad substitution");
            return;
        }
        emit_values(o, res, multi, star, inq);
    }

    // the word part of ${v:-word}: expanded with the quoting of its context
    void word_into(Exp &o, const std::string &word, bool inq)
    {
        Exp sub;
        scan(sub, word, inq, false);
        if (inq) {
            for (size_t k = 0; k < sub.v.size(); k++)
                if (sub.c[k] != C_MARK) { o.v += sub.v[k]; o.c += sub.c[k] == C_B ? C_B : C_Q; }
            if (sub.v.empty()) o.mark();
        } else {
            o.v += sub.v;
            o.c += sub.c;
        }
    }

    std::string cmdsub(const std::string &src)
    {
        std::string r = sh.command_subst(src);
        while (!r.empty() && r.back() == '\n') r.pop_back();
        return r;
    }

    // scan text; inq: inside double quotes
    void scan(Exp &o, const std::string &w, bool inq, bool top)
    {
        size_t i = 0;
        if (top && !inq) {
            // tilde prefix
            if (!w.empty() && w[0] == '~') i = tilde_at(o, w, 0);
        }
        while (i < w.size() && !error) {
            char c = w[i];
            if (c == '\\') {
                if (i + 1 >= w.size()) { o.add('\\', inq ? C_Q : C_L); i++; continue; }
                char d = w[i + 1];
                if (inq && !(d == '$' || d == '`' || d == '"' || d == '\\' || d == '\n')) { o.add('\\', C_Q); i++; continue; }
                if (d == '\n') { i += 2; continue; }
                o.add(d, C_Q);
                i += 2;
                continue;
            }
            if (c == '\'' && !inq) {
                size_t e = w.find('\'', i + 1);
                if (e == std::string::npos) e = w.size();
                o.add(w.substr(i + 1, e - i - 1), C_Q);
                o.mark();
                i = e + 1;
                continue;
            }
            if (c == '"' && !inq) {
                size_t e = i + 1;
                for (; e < w.size(); e++) {
                    if (w[e] == '\\') { e++; continue; }
                    if (w[e] == '"') break;
                    if (w[e] == '`') { size_t b = w.find('`', e + 1); while (b != std::string::npos && w[b - 1] == '\\') b = w.find('`', b + 1); e = b == std::string::npos ? w.size() : b; continue; }
                    if (w[e] == '$' && e + 1 < w.size() && (w[e + 1] == '(' || w[e + 1] == '{')) { e = match(w, e + 1) - 1; continue; }
                }
                std::string inner = w.substr(i + 1, e - i - 1);
                size_t before = o.v.size();
                scan(o, inner, true, false);
                // "$@" with no parameters vanishes completely
                bool only_at = inner == "$@" || inner == "${@}" || (inner.size() > 5 && inner.compare(inner.size() - 4, 4, "[@]}") == 0 && inner[0] == '$' && inner[1] == '{' && inner.find('$', 1) == std::string::npos);
                if (!(only_at && o.v.size() == before)) o.mark();
                i = e + 1;
                continue;
            }
            if (c == '`') {
                size_t e = i + 1;
                std::string inner;
                for (; e < w.size(); e++) {
                    if (w[e] == '\\' && e + 1 < w.size() && (w[e + 1] == '`' || w[e + 1] == '\\' || w[e + 1] == '$')) { inner += w[++e]; continue; }
                    if (w[e] == '`') break;
                    inner += w[e];
                }
                o.add(cmdsub(inner), inq ? C_Q : C_E);
                i = e + 1;
                continue;
            }
            if (c == '$' && i + 1 < w.size()) {
                char d = w[i + 1];
                if (d == '(') {
                    if (i + 2 < w.size() && w[i + 2] == '(') {
                        size_t e = match(w, i + 1);
                        if (e >= 2 && w[e - 2] == ')' && w[e - 1] == ')') {
                            std::string ex = w.substr(i + 3, e - i - 5);
                            bool ok;
                            long long v = sh.arith(sh.expand_str(ex), &ok);
                            if (!ok) { error = true; return; }
                            o.add(num(v), inq ? C_Q : C_E);
                            i = e;
                            continue;
                        }
                    }
                    size_t e = match(w, i + 1);
                    o.add(cmdsub(w.substr(i + 2, e - i - 3)), inq ? C_Q : C_E);
                    i = e;
                    continue;
                }
                if (d == '{') {
                    size_t e = match(w, i + 1);
                    param(o, w.substr(i + 2, e - i - 3), inq);
                    i = e;
                    continue;
                }
                if (d == '\'' && !inq) {
                    size_t e = i + 2;
                    std::string raw;
                    for (; e < w.size() && w[e] != '\''; e++) {
                        if (w[e] == '\\' && e + 1 < w.size()) { raw += w[e]; raw += w[++e]; continue; }
                        raw += w[e];
                    }
                    std::string val;
                    for (size_t k = 0; k < raw.size(); k++) {
                        if (raw[k] == '\\' && k + 1 < raw.size() && raw[k + 1] == '\'') { val += '\''; k++; }
                        else if (raw[k] == '\\' && k + 1 < raw.size() && raw[k + 1] == '"') { val += '"'; k++; }
                        else val += raw[k];
                    }
                    o.add(util::unescape(val), C_Q);
                    o.mark();
                    i = e + 1;
                    continue;
                }
                if (d == '"' && !inq) { i++; continue; }   // $"..." is "..."
                if (isalpha((unsigned char)d) || d == '_') {
                    size_t e = i + 1;
                    while (e < w.size() && (isalnum((unsigned char)w[e]) || w[e] == '_')) e++;
                    std::string nm = w.substr(i + 1, e - i - 1);
                    if (!sh.isset(nm) && sh.o_nounset) { err(nm + ": unbound variable"); return; }
                    Var *v = sh.find_var(nm);
                    if (v && v->is_assoc) { auto it = v->assoc.find("0"); o.add(it == v->assoc.end() ? "" : it->second, inq ? C_Q : C_E); }
                    else o.add(sh.get(nm), inq ? C_Q : C_E);
                    i = e;
                    continue;
                }
                if (isdigit((unsigned char)d)) {
                    std::string nm(1, d);
                    if (!sh.isset(nm) && sh.o_nounset) { err(nm + ": unbound variable"); return; }
                    o.add(sh.get(nm), inq ? C_Q : C_E);
                    i += 2;
                    continue;
                }
                if (d == '@' || d == '*') {
                    emit_values(o, sh.pos, true, d == '*', inq);
                    i += 2;
                    continue;
                }
                if (strchr("?$#-!_", d)) {
                    o.add(sh.get(std::string(1, d)), inq ? C_Q : C_E);
                    i += 2;
                    continue;
                }
            }
            if ((c == '<' || c == '>') && !inq && top && i == 0 && i + 1 < w.size() && w[i + 1] == '(') {
                size_t e = match(w, i + 1);
                o.add(sh_proc_subst(w.substr(i + 2, e - i - 3), c == '<'), C_Q);
                i = e;
                continue;
            }
            if (!inq && assign_mode && (c == ':' || c == '=') && i + 1 < w.size() && w[i + 1] == '~') {
                o.add(c, C_L);
                i = tilde_at(o, w, i + 1);
                continue;
            }
            o.add(c, inq ? C_Q : C_L);
            i++;
        }
    }

    std::string sh_proc_subst(const std::string &cmd, bool input);

    // matching close for ( or { at w[k]; returns index after it
    static size_t match(const std::string &w, size_t k)
    {
        char open = w[k], close = open == '(' ? ')' : '}';
        int d = 0;
        for (size_t j = k; j < w.size(); j++) {
            char c = w[j];
            if (c == '\\') { j++; continue; }
            if (c == '\'' && open == '(') {
                size_t e = w.find('\'', j + 1);
                if (e == std::string::npos) return w.size();
                j = e;
                continue;
            }
            if (c == '"') {
                for (j++; j < w.size() && w[j] != '"'; j++)
                    if (w[j] == '\\') j++;
                continue;
            }
            if (c == '\'' && open == '{') {
                size_t e = w.find('\'', j + 1);
                if (e == std::string::npos) return w.size();
                j = e;
                continue;
            }
            if (c == open) d++;
            else if (c == close && --d == 0) return j + 1;
        }
        return w.size();
    }

    size_t tilde_at(Exp &o, const std::string &w, size_t i)
    {
        size_t e = i + 1;
        while (e < w.size() && w[e] != '/' && !(assign_mode && w[e] == ':')) {
            char c = w[e];
            if (c == '\'' || c == '"' || c == '\\' || c == '$' || c == '`') return (o.add('~', C_L), i + 1);
            e++;
        }
        std::string user = w.substr(i + 1, e - i - 1);
        std::string home;
        if (user.empty()) home = sh.get("HOME");
        else if (user == "+") home = sh.get("PWD");
        else if (user == "-") home = sh.get("OLDPWD");
        else {
            users::User u;
            if (!users::by_name(user, &u)) { o.add("~" + user, C_L); return e; }
            home = u.home;
        }
        o.add(home, C_Q);
        return e;
    }
};

}  // namespace

// ---------------------------------------------------------------- glob
std::vector<std::string> Shell::glob(const std::string &pattern)
{
    std::vector<std::string> results;
    bool abs = !pattern.empty() && pattern[0] == '/';
    std::vector<std::string> comps;
    for (auto &c : util::split(pattern, '/'))
        if (!c.empty()) comps.push_back(c);
    std::vector<std::string> cur = {abs ? "/" : ""};
    int flags = s_nocaseglob ? util::FNM_CASEFOLD_ : 0;
    for (size_t k = 0; k < comps.size(); k++) {
        const std::string &c = comps[k];
        bool last = k + 1 == comps.size();
        std::vector<std::string> next;
        if (!util::has_glob(c)) {
            // remove backslashes
            std::string lit;
            for (size_t j = 0; j < c.size(); j++) {
                if (c[j] == '\\' && j + 1 < c.size()) j++;
                lit += c[j];
            }
            for (auto &b : cur) {
                std::string p = b.empty() ? lit : (b == "/" ? "/" + lit : b + "/" + lit);
                vfs::Stat st;
                if (vfs::lstat(p, &st) == 0 && (last || st.isdir() || st.islnk())) next.push_back(p);
            }
        } else {
            for (auto &b : cur) {
                std::vector<std::string> names;
                if (vfs::list(b.empty() ? "." : b, names)) continue;
                for (auto &n : names) {
                    if (n[0] == '.' && c[0] != '.' && !s_dotglob) continue;
                    if (!util::fnmatch(c.c_str(), n.c_str(), flags | util::FNM_PERIOD_ * 0)) continue;
                    std::string p = b.empty() ? n : (b == "/" ? "/" + n : b + "/" + n);
                    if (!last && !vfs::isdir(p)) continue;
                    next.push_back(p);
                }
            }
        }
        cur.swap(next);
        if (cur.empty()) break;
    }
    if (pattern.size() > 1 && pattern.back() == '/')
        for (auto &r : cur) r += "/";
    results = cur;
    std::sort(results.begin(), results.end());
    return results;
}

// ---------------------------------------------------------------- public entry points
std::vector<std::string> Shell::expand_word(const std::string &word, bool split, bool do_glob)
{
    std::vector<std::string> out;
    std::vector<std::string> words = split ? brace_expand(word) : std::vector<std::string>{word};
    for (auto &w : words) {
        Expander ex(*this);
        Exp e;
        ex.scan(e, w, false, true);
        if (ex.error) { expand_error = true; return {}; }
        // field splitting
        std::vector<Exp> fields;
        Exp cur;
        bool have = false;
        std::string ifs = isset("IFS") ? get("IFS") : " \t\n";
        auto is_ifs = [&](char ch) { return ifs.find(ch) != std::string::npos; };
        auto is_ws = [&](char ch) { return (ch == ' ' || ch == '\t' || ch == '\n') && is_ifs(ch); };
        for (size_t k = 0; k < e.v.size(); k++) {
            char ch = e.v[k], ct = e.c[k];
            if (ct == C_B) {
                fields.push_back(cur);
                cur = Exp();
                have = false;
                continue;
            }
            if (split && ct == C_E && is_ifs(ch)) {
                if (is_ws(ch)) {
                    if (have) { fields.push_back(cur); cur = Exp(); have = false; }
                    // a following non-whitespace IFS char belongs to this same delimiter
                    while (k + 1 < e.v.size() && e.c[k + 1] == C_E && is_ws(e.v[k + 1])) k++;
                    if (k + 1 < e.v.size() && e.c[k + 1] == C_E && is_ifs(e.v[k + 1]) && !is_ws(e.v[k + 1])) {
                        k++;
                        if (!have && !fields.empty()) {}
                        while (k + 1 < e.v.size() && e.c[k + 1] == C_E && is_ws(e.v[k + 1])) k++;
                    }
                } else {
                    fields.push_back(cur);
                    cur = Exp();
                    have = false;
                    while (k + 1 < e.v.size() && e.c[k + 1] == C_E && is_ws(e.v[k + 1])) k++;
                }
                continue;
            }
            cur.v += ch;
            cur.c += ct;
            have = true;
        }
        if (have) fields.push_back(cur);
        for (auto &f : fields) {
            // keep empty fields only when they had quotes
            std::string val;
            bool quoted = false, globby = false;
            std::string pat;
            for (size_t k = 0; k < f.v.size(); k++) {
                if (f.c[k] == C_MARK) { quoted = true; continue; }
                char ch = f.v[k];
                val += ch;
                if (f.c[k] == C_Q) {
                    if (strchr("*?[]\\", ch)) pat += '\\';
                    pat += ch;
                } else {
                    if (ch == '*' || ch == '?' || ch == '[') globby = true;
                    pat += ch;
                }
            }
            if (val.empty() && !quoted) continue;
            if (do_glob && globby && !o_noglob && util::has_glob(pat)) {
                auto g = glob(pat);
                if (!g.empty()) {
                    out.insert(out.end(), g.begin(), g.end());
                    continue;
                }
                if (s_failglob) { os::eprintf("%s: no match: %s\n", arg0.c_str(), val.c_str()); expand_error = true; return {}; }
                if (s_nullglob) continue;
            }
            out.push_back(val);
        }
    }
    return out;
}

std::vector<std::string> Shell::expand_words(const std::vector<std::string> &words, bool g)
{
    std::vector<std::string> out;
    for (auto &w : words) {
        auto v = expand_word(w, true, g);
        if (expand_error) return out;
        out.insert(out.end(), v.begin(), v.end());
    }
    return out;
}

std::string Shell::expand_str(const std::string &w)
{
    Expander ex(*this);
    Exp e;
    ex.scan(e, w, false, true);
    if (ex.error) expand_error = true;
    std::string r;
    for (size_t k = 0; k < e.v.size(); k++) {
        if (e.c[k] == C_MARK) continue;
        if (e.c[k] == C_B) { r += ' '; continue; }
        r += e.v[k];
    }
    return r;
}

std::string Shell::expand_pattern(const std::string &w)
{
    Expander ex(*this);
    Exp e;
    ex.scan(e, w, false, true);
    std::string r;
    for (size_t k = 0; k < e.v.size(); k++) {
        if (e.c[k] == C_MARK) continue;
        if (e.c[k] == C_B) { r += ' '; continue; }
        if (e.c[k] == C_Q && strchr("*?[]\\", e.v[k])) r += '\\';
        r += e.v[k];
    }
    return r;
}

std::string Shell::expand_regex(const std::string &w)
{
    Expander ex(*this);
    Exp e;
    ex.scan(e, w, false, true);
    std::string r;
    for (size_t k = 0; k < e.v.size(); k++) {
        if (e.c[k] == C_MARK) continue;
        if (e.c[k] == C_B) { r += ' '; continue; }
        if (e.c[k] == C_Q && strchr("\\.[]()*+?{}|^$", e.v[k])) r += '\\';
        r += e.v[k];
    }
    return r;
}

std::string Shell::expand_heredoc(const std::string &body)
{
    // like double quotes, but " is ordinary
    Expander ex(*this);
    Exp e;
    std::string esc;
    for (size_t k = 0; k < body.size(); k++) {
        if (body[k] == '"') esc += "\\\"";
        else if (body[k] == '\\' && k + 1 < body.size() && body[k + 1] == '"') { esc += "\\\\\\\""; k++; }
        else esc += body[k];
    }
    ex.scan(e, esc, true, false);
    std::string r;
    for (size_t k = 0; k < e.v.size(); k++)
        if (e.c[k] != C_MARK && e.c[k] != C_B) r += e.v[k];
        else if (e.c[k] == C_B) r += ' ';
    return r;
}

std::string Shell::tilde(const std::string &w)
{
    if (w.empty() || w[0] != '~') return w;
    Expander ex(*this);
    Exp e;
    size_t i = ex.tilde_at(e, w, 0);
    return e.v + w.substr(i);
}

// in exec.cpp
std::string proc_subst(Shell &sh, const std::string &cmd, bool input);
std::string Expander::sh_proc_subst(const std::string &cmd, bool input) { return proc_subst(sh, cmd, input); }

// ---------------------------------------------------------------- prompts
std::string Shell::prompt(const std::string &ps)
{
    std::string o;
    os::Proc *p = os::self();
    for (size_t i = 0; i < ps.size(); i++) {
        if (ps[i] != '\\' || i + 1 >= ps.size()) { o += ps[i]; continue; }
        char c = ps[++i];
        switch (c) {
            case 'u': { std::string u = get("USER"); o += u.empty() ? users::uname(p->euid) : u; break; }
            case 'h': { std::string h = procfs::hostname(); o += h.substr(0, h.find('.')); break; }
            case 'H': o += procfs::hostname(); break;
            case 'w': case 'W': {
                std::string pwd = get("PWD"), home = get("HOME");
                if (pwd.empty()) pwd = p->cwd;
                if (c == 'W') {
                    if (pwd == home) o += "~";
                    else o += vfs::basename(pwd);
                } else {
                    if (!home.empty() && home != "/" && (pwd == home || util::starts_with(pwd, home + "/"))) o += "~" + pwd.substr(home.size());
                    else o += pwd;
                }
                break;
            }
            case '$': o += p->euid == 0 ? '#' : '$'; break;
            case 'n': o += '\n'; break;
            case 'r': o += '\r'; break;
            case 'a': o += '\a'; break;
            case 'e': o += '\033'; break;
            case 's': o += "bash"; break;
            case 'v': o += "5.2"; break;
            case 'V': o += "5.2.21"; break;
            case 'j': {
                int n = 0;
                for (auto &j : jobs) if (j->state != Job::DONE) n++;
                o += num(n);
                break;
            }
            case 'l': o += os::ctty()->name; break;
            case '!': o += num((long long)history.size() + hist_base); break;
            case '#': o += num((long long)history.size() + 1); break;
            case '[': o += '\x01'; break;   // non-printing start (line editor ignores these for width)
            case ']': o += '\x02'; break;
            case '\\': o += '\\'; break;
            case 't': case 'T': case '@': case 'A': case 'd': {
                time_t t = time(nullptr);
                struct tm tm;
                localtime_r(&t, &tm);
                char b[64];
                const char *f = c == 't' ? "%H:%M:%S" : c == 'T' ? "%I:%M:%S" : c == '@' ? "%I:%M %p" : c == 'A' ? "%H:%M" : "%a %b %d";
                strftime(b, sizeof b, f, &tm);
                o += b;
                break;
            }
            case 'D': {
                if (i + 1 < ps.size() && ps[i + 1] == '{') {
                    size_t e = ps.find('}', i);
                    std::string f = ps.substr(i + 2, e - i - 2);
                    if (f.empty()) f = "%X";
                    time_t t = time(nullptr);
                    struct tm tm;
                    localtime_r(&t, &tm);
                    char b[128];
                    strftime(b, sizeof b, f.c_str(), &tm);
                    o += b;
                    i = e;
                }
                break;
            }
            default:
                if (c >= '0' && c <= '7') {
                    int v = c - '0', k = 0;
                    while (k < 2 && i + 1 < ps.size() && ps[i + 1] >= '0' && ps[i + 1] <= '7') { v = v * 8 + (ps[++i] - '0'); k++; }
                    o += (char)v;
                } else {
                    o += '\\';
                    o += c;
                }
        }
    }
    // then parameter expansion etc. (promptvars)
    std::string esc;
    for (char c : o) {
        if (c == '"') esc += "\\\"";
        else esc += c;
    }
    Expander ex(*this);
    Exp e;
    ex.scan(e, esc, true, false);
    std::string r;
    for (size_t k = 0; k < e.v.size(); k++)
        if (e.c[k] != C_MARK && e.c[k] != C_B) r += e.v[k];
    return r;
}

}  // namespace sh
