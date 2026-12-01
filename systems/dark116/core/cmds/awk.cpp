// awk: the pattern scanning and processing language (POSIX awk with the common gawk/mawk additions:
// length(arr), delete arr, ** and **=, fflush, tolower/toupper, ENVIRON, printf %c/%i).
#include "common.h"
#include "../shell/shell.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <map>
#include <unordered_map>
#include <memory>

using namespace cmd;

namespace {

// ---------------------------------------------------------------- values
struct Val {
    enum { NUM = 1, STR = 2, STRNUM = 4 };
    int f = NUM | STR;   // uninitialised: both "" and 0
    double n = 0;
    std::string s;
    static Val num(double d) { Val v; v.f = NUM; v.n = d; return v; }
    static Val str(const std::string &x) { Val v; v.f = STR; v.s = x; return v; }
    static Val strnum(const std::string &x)   // input data: numeric if it looks like a number
    {
        Val v;
        v.s = x;
        v.f = STR;
        const char *p = x.c_str();
        while (isspace((unsigned char)*p)) p++;
        if (*p) {
            char *e;
            double d = strtod(p, &e);
            if (e != p) {
                while (isspace((unsigned char)*e)) e++;
                if (!*e && !(p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) && strncasecmp(p, "nan", 3) && strncasecmp(p, "inf", 3) &&
                    strncasecmp(p, "+inf", 4) && strncasecmp(p, "-inf", 4) && strncasecmp(p, "+nan", 4) && strncasecmp(p, "-nan", 4)) {
                    v.f = STR | STRNUM;
                    v.n = d;
                }
            }
        }
        return v;
    }
};

struct Arr { std::map<std::string, Val> m; };

struct Node;
using NP = std::shared_ptr<Node>;

enum NT {
    N_NUM, N_STR, N_REGEX, N_VAR, N_FIELD, N_INDEX, N_ASSIGN, N_COND, N_OR, N_AND, N_IN, N_MATCH, N_NOMATCH, N_CMP, N_CAT, N_BIN,
    N_NEG, N_PLUS, N_NOT, N_PREINC, N_PREDEC, N_POSTINC, N_POSTDEC, N_CALL, N_BUILTIN, N_GETLINE, N_GROUP,
    // statements
    S_PRINT, S_PRINTF, S_EXPR, S_IF, S_WHILE, S_DO, S_FOR, S_FORIN, S_BREAK, S_CONTINUE, S_NEXT, S_NEXTFILE, S_EXIT, S_RETURN,
    S_DELETE, S_BLOCK, S_GETLINE
};

struct Node {
    NT t;
    double num = 0;
    std::string s;               // name / string / op
    std::vector<NP> k;
    std::shared_ptr<util::Regex> re;
    int redir = 0;               // print: 0 none, 1 >, 2 >>, 3 |
    int gl = 0;                  // getline: 0 plain, 1 < file, 2 cmd |
    int var = -1;                // resolved global slot / local index (>= 1000 local)
    Node(NT tt) : t(tt) {}
};

struct Func { std::string name; std::vector<std::string> params; NP body; };

// ---------------------------------------------------------------- lexer
enum TK { T_EOF, T_NL, T_NUM, T_STR, T_ERE, T_NAME, T_FUNCNAME, T_BUILTIN, T_KW, T_OP };

struct Tok { TK t; std::string s; double n = 0; };

static const char *const KEYWORDS[] = {"BEGIN", "END", "function", "func", "if", "else", "while", "for", "do", "break", "continue", "next", "nextfile",
                                       "exit", "return", "delete", "in", "getline", "print", "printf", nullptr};
static const char *const BUILTINS[] = {"length", "substr", "index", "split", "sub", "gsub", "match", "sprintf", "sin", "cos", "atan2", "exp",
                                       "log", "sqrt", "int", "rand", "srand", "tolower", "toupper", "system", "close", "fflush", nullptr};

struct Lexer {
    const std::string &s;
    size_t i = 0;
    int line = 1;
    bool regex_ok = true;   // a '/' here starts a regex
    std::string err;
    explicit Lexer(const std::string &src) : s(src) {}

    Tok next()
    {
        for (;;) {
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) i++;
            if (i + 1 < s.size() && s[i] == '\\' && s[i + 1] == '\n') { i += 2; line++; continue; }
            if (i < s.size() && s[i] == '#') { while (i < s.size() && s[i] != '\n') i++; continue; }
            break;
        }
        Tok t;
        if (i >= s.size()) { t.t = T_EOF; return t; }
        char c = s[i];
        if (c == '\n') { i++; line++; t.t = T_NL; regex_ok = true; return t; }
        if (isdigit((unsigned char)c) || (c == '.' && i + 1 < s.size() && isdigit((unsigned char)s[i + 1]))) {
            char *e;
            double d;
            if (c == '0' && i + 1 < s.size() && (s[i + 1] == 'x' || s[i + 1] == 'X')) d = (double)strtoll(s.c_str() + i, &e, 16);
            else d = strtod(s.c_str() + i, &e);
            i = e - s.c_str();
            t.t = T_NUM;
            t.n = d;
            regex_ok = false;
            return t;
        }
        if (isalpha((unsigned char)c) || c == '_') {
            size_t j = i;
            while (j < s.size() && (isalnum((unsigned char)s[j]) || s[j] == '_')) j++;
            t.s = s.substr(i, j - i);
            i = j;
            for (int k = 0; KEYWORDS[k]; k++)
                if (t.s == KEYWORDS[k]) {
                    t.t = T_KW;
                    if (t.s == "func") t.s = "function";
                    regex_ok = t.s != "getline";
                    return t;
                }
            for (int k = 0; BUILTINS[k]; k++)
                if (t.s == BUILTINS[k]) { t.t = T_BUILTIN; regex_ok = false; return t; }
            t.t = (i < s.size() && s[i] == '(') ? T_FUNCNAME : T_NAME;
            regex_ok = false;
            return t;
        }
        if (c == '"') {
            std::string v;
            i++;
            while (i < s.size() && s[i] != '"') {
                if (s[i] == '\\' && i + 1 < s.size()) {
                    char e = s[++i];
                    switch (e) {
                        case 'n': v += '\n'; break;
                        case 't': v += '\t'; break;
                        case 'r': v += '\r'; break;
                        case '\\': v += '\\'; break;
                        case '"': v += '"'; break;
                        case '/': v += '/'; break;
                        case 'a': v += '\a'; break;
                        case 'b': v += '\b'; break;
                        case 'f': v += '\f'; break;
                        case 'v': v += '\v'; break;
                        case '\n': line++; break;
                        default:
                            if (e >= '0' && e <= '7') {
                                int o = 0, k = 0;
                                while (k < 3 && i < s.size() && s[i] >= '0' && s[i] <= '7') { o = o * 8 + (s[i++] - '0'); k++; }
                                i--;
                                v += (char)o;
                            } else { v += '\\'; v += e; }
                    }
                    i++;
                    continue;
                }
                if (s[i] == '\n') { err = "newline in string"; break; }
                v += s[i++];
            }
            i++;
            t.t = T_STR;
            t.s = v;
            regex_ok = false;
            return t;
        }
        if (c == '/' && regex_ok) {
            std::string v;
            i++;
            bool br = false;
            while (i < s.size() && (s[i] != '/' || br)) {
                if (s[i] == '\\' && i + 1 < s.size()) {
                    if (s[i + 1] == '/') { v += '/'; i += 2; continue; }
                    v += s[i];
                    v += s[i + 1];
                    i += 2;
                    continue;
                }
                if (s[i] == '[') br = true;
                else if (s[i] == ']' && br) br = false;
                if (s[i] == '\n') { err = "newline in regex"; break; }
                v += s[i++];
            }
            i++;
            t.t = T_ERE;
            t.s = v;
            regex_ok = false;
            return t;
        }
        static const char *const OPS[] = {"**=", "+=", "-=", "*=", "/=", "%=", "^=", "==", "<=", ">=", "!=", "++", "--", "&&", "||", ">>", "**", "!~",
                                          "{", "}", "(", ")", "[", "]", ";", ",", "+", "-", "*", "/", "%", "^", "!", ">", "<", "|", "?", ":", "~", "$", "=", nullptr};
        for (int k = 0; OPS[k]; k++) {
            size_t n = strlen(OPS[k]);
            if (!s.compare(i, n, OPS[k])) {
                i += n;
                t.t = T_OP;
                t.s = OPS[k];
                if (t.s == "**") t.s = "^";
                if (t.s == "**=") t.s = "^=";
                regex_ok = !(t.s == ")" || t.s == "]" || t.s == "$" || t.s == "++" || t.s == "--");
                return t;
            }
        }
        err = std::string("syntax error at source line ") + std::to_string(line) + ": unexpected character '" + c + "'";
        t.t = T_EOF;
        return t;
    }
};

// ---------------------------------------------------------------- parser
struct Parser {
    Lexer lx;
    Tok tok;
    std::string err;
    std::vector<NP> begins, ends;
    struct Rule { NP pat, pat2, action; bool range = false; bool in_range = false; };
    std::vector<Rule> rules;
    std::map<std::string, Func> funcs;
    std::vector<std::string> *locals = nullptr;
    bool in_print = false;   // '>' is a redirection, not a comparison
    int in_paren = 0;

    explicit Parser(const std::string &src) : lx(src) { advance(); }
    void advance()
    {
        tok = lx.next();
        if (!lx.err.empty() && err.empty()) err = lx.err;
    }
    bool is(TK t, const char *s = nullptr) const { return tok.t == t && (!s || tok.s == s); }
    bool isop(const char *s) const { return tok.t == T_OP && tok.s == s; }
    bool fail(const std::string &m)
    {
        if (err.empty()) err = "syntax error at source line " + std::to_string(lx.line) + ": " + m;
        return false;
    }
    void nls() { while (is(T_NL) || isop(";")) advance(); }
    void opt_nl() { while (is(T_NL)) advance(); }
    bool expect(const char *op)
    {
        if (!isop(op)) return fail(std::string("expected '") + op + "' near '" + tok.s + "'");
        advance();
        return true;
    }

    bool program()
    {
        nls();
        while (!is(T_EOF) && err.empty()) {
            if (is(T_KW, "BEGIN")) { advance(); opt_nl(); NP a = block(); if (!a) return false; begins.push_back(a); }
            else if (is(T_KW, "END")) { advance(); opt_nl(); NP a = block(); if (!a) return false; ends.push_back(a); }
            else if (is(T_KW, "function")) { if (!function()) return false; }
            else {
                Rule r;
                if (!isop("{")) {
                    r.pat = expr();
                    if (!r.pat) return false;
                    if (isop(",")) { advance(); opt_nl(); r.pat2 = expr(); if (!r.pat2) return false; r.range = true; }
                }
                if (isop("{")) { r.action = block(); if (!r.action) return false; }
                rules.push_back(r);
            }
            nls();
        }
        return err.empty();
    }

    bool function()
    {
        advance();
        if (!is(T_NAME) && !is(T_FUNCNAME)) return fail("function name expected");
        Func f;
        f.name = tok.s;
        advance();
        if (!expect("(")) return false;
        while (is(T_NAME)) {
            f.params.push_back(tok.s);
            advance();
            if (isop(",")) { advance(); opt_nl(); }
        }
        if (!expect(")")) return false;
        opt_nl();
        locals = &f.params;
        f.body = block();
        locals = nullptr;
        if (!f.body) return false;
        funcs[f.name] = f;
        return true;
    }

    NP block()
    {
        if (!expect("{")) return nullptr;
        auto b = std::make_shared<Node>(S_BLOCK);
        nls();
        while (!isop("}")) {
            if (is(T_EOF)) { fail("unexpected end of program, missing '}'"); return nullptr; }
            NP st = statement();
            if (!st) return nullptr;
            b->k.push_back(st);
            nls();
        }
        advance();
        return b;
    }

    bool end_stmt()
    {
        if (isop(";") || is(T_NL)) { advance(); return true; }
        if (isop("}") || is(T_EOF)) return true;
        return fail("unexpected '" + tok.s + "'");
    }

    NP simple_or_block()
    {
        opt_nl();
        if (isop(";")) { advance(); return std::make_shared<Node>(S_BLOCK); }
        return statement();
    }

    NP statement()
    {
        if (isop("{")) return block();
        if (is(T_KW, "if")) {
            advance();
            if (!expect("(")) return nullptr;
            auto n = std::make_shared<Node>(S_IF);
            NP c = expr();
            if (!c || !expect(")")) return nullptr;
            NP th = simple_or_block();
            if (!th) return nullptr;
            n->k = {c, th};
            // else may follow newlines / a semicolon
            size_t save_i = lx.i;
            int save_line = lx.line;
            Tok save = tok;
            while (is(T_NL) || isop(";")) advance();
            if (is(T_KW, "else")) {
                advance();
                NP el = simple_or_block();
                if (!el) return nullptr;
                n->k.push_back(el);
            } else { lx.i = save_i; lx.line = save_line; tok = save; }
            return n;
        }
        if (is(T_KW, "while")) {
            advance();
            if (!expect("(")) return nullptr;
            NP c = expr();
            if (!c || !expect(")")) return nullptr;
            if (isop(";")) { advance(); auto n = std::make_shared<Node>(S_WHILE); n->k = {c, std::make_shared<Node>(S_BLOCK)}; return n; }
            NP body = simple_or_block();
            if (!body) return nullptr;
            auto n = std::make_shared<Node>(S_WHILE);
            n->k = {c, body};
            return n;
        }
        if (is(T_KW, "do")) {
            advance();
            NP body = simple_or_block();
            if (!body) return nullptr;
            nls();
            if (!is(T_KW, "while")) { fail("expected 'while'"); return nullptr; }
            advance();
            if (!expect("(")) return nullptr;
            NP c = expr();
            if (!c || !expect(")")) return nullptr;
            auto n = std::make_shared<Node>(S_DO);
            n->k = {body, c};
            end_stmt();
            return n;
        }
        if (is(T_KW, "for")) {
            advance();
            if (!expect("(")) return nullptr;
            // for (k in arr)
            if (is(T_NAME)) {
                size_t save_i = lx.i;
                int save_line = lx.line;
                Tok save = tok;
                std::string var = tok.s;
                advance();
                if (is(T_KW, "in")) {
                    advance();
                    if (!is(T_NAME)) { fail("array name expected"); return nullptr; }
                    std::string arr = tok.s;
                    advance();
                    if (isop(")")) {
                        advance();
                        NP body = simple_or_block();
                        if (!body) return nullptr;
                        auto n = std::make_shared<Node>(S_FORIN);
                        auto v = std::make_shared<Node>(N_VAR);
                        v->s = var;
                        auto a = std::make_shared<Node>(N_VAR);
                        a->s = arr;
                        n->k = {v, a, body};
                        return n;
                    }
                }
                lx.i = save_i;
                lx.line = save_line;
                tok = save;
                lx.regex_ok = false;
            }
            NP init, cond, step;
            if (!isop(";")) { init = simple_stmt(); if (!init) return nullptr; }
            if (!expect(";")) return nullptr;
            opt_nl();
            if (!isop(";")) { cond = expr(); if (!cond) return nullptr; }
            if (!expect(";")) return nullptr;
            opt_nl();
            if (!isop(")")) { step = simple_stmt(); if (!step) return nullptr; }
            if (!expect(")")) return nullptr;
            if (isop(";")) { advance(); auto n = std::make_shared<Node>(S_FOR); n->k = {init, cond, step, std::make_shared<Node>(S_BLOCK)}; return n; }
            NP body = simple_or_block();
            if (!body) return nullptr;
            auto n = std::make_shared<Node>(S_FOR);
            n->k = {init, cond, step, body};
            return n;
        }
        if (isop(";")) { advance(); return std::make_shared<Node>(S_BLOCK); }
        NP st = simple_stmt();
        if (!st) return nullptr;
        if (!end_stmt()) return nullptr;
        return st;
    }

    NP simple_stmt()
    {
        if (is(T_KW, "print") || is(T_KW, "printf")) {
            bool pf = tok.s == "printf";
            advance();
            auto n = std::make_shared<Node>(pf ? S_PRINTF : S_PRINT);
            in_print = true;
            bool paren = false;
            if (isop("(")) {
                // print (a, b) > "file"  vs  print (a)(b)
                size_t save_i = lx.i;
                int save_line = lx.line;
                Tok save = tok;
                advance();
                std::vector<NP> list;
                bool ok = true;
                in_print = false;
                in_paren++;
                if (!isop(")")) {
                    for (;;) {
                        NP e = expr();
                        if (!e) { ok = false; break; }
                        list.push_back(e);
                        if (isop(",")) { advance(); opt_nl(); continue; }
                        break;
                    }
                }
                in_paren--;
                in_print = true;
                if (ok && isop(")")) {
                    advance();
                    if (isop(">") || isop(">>") || isop("|") || isop(";") || isop("}") || is(T_NL) || is(T_EOF)) { n->k = list; paren = true; }
                }
                if (!paren) { lx.i = save_i; lx.line = save_line; tok = save; err.clear(); }
            }
            if (!paren && !(isop(";") || isop("}") || is(T_NL) || is(T_EOF) || isop(">") || isop(">>") || isop("|"))) {
                for (;;) {
                    NP e = expr();
                    if (!e) return nullptr;
                    n->k.push_back(e);
                    if (isop(",")) { advance(); opt_nl(); continue; }
                    break;
                }
            }
            in_print = false;
            if (isop(">") || isop(">>") || isop("|")) {
                n->redir = isop(">") ? 1 : isop(">>") ? 2 : 3;
                advance();
                NP dst = concat_expr();
                if (!dst) return nullptr;
                n->k.insert(n->k.begin(), dst);
            } else n->k.insert(n->k.begin(), nullptr);
            if (pf && n->k.size() < 2) { fail("printf: no format"); return nullptr; }
            return n;
        }
        if (is(T_KW, "break")) { advance(); return std::make_shared<Node>(S_BREAK); }
        if (is(T_KW, "continue")) { advance(); return std::make_shared<Node>(S_CONTINUE); }
        if (is(T_KW, "next")) { advance(); return std::make_shared<Node>(S_NEXT); }
        if (is(T_KW, "nextfile")) { advance(); return std::make_shared<Node>(S_NEXTFILE); }
        if (is(T_KW, "exit") || is(T_KW, "return")) {
            auto n = std::make_shared<Node>(tok.s == "exit" ? S_EXIT : S_RETURN);
            advance();
            if (!(isop(";") || isop("}") || is(T_NL) || is(T_EOF))) {
                NP e = expr();
                if (!e) return nullptr;
                n->k.push_back(e);
            }
            return n;
        }
        if (is(T_KW, "delete")) {
            advance();
            if (!is(T_NAME)) { fail("array name expected after delete"); return nullptr; }
            auto n = std::make_shared<Node>(S_DELETE);
            n->s = tok.s;
            advance();
            if (isop("[")) {
                advance();
                for (;;) {
                    NP e = expr();
                    if (!e) return nullptr;
                    n->k.push_back(e);
                    if (isop(",")) { advance(); continue; }
                    break;
                }
                if (!expect("]")) return nullptr;
            }
            return n;
        }
        NP e = expr();
        if (!e) return nullptr;
        auto n = std::make_shared<Node>(S_EXPR);
        n->k.push_back(e);
        return n;
    }

    // ---- expressions (precedence climbing, lowest first)
    NP expr() { return ternary(); }

    static bool lvalue(const NP &n) { return n && (n->t == N_VAR || n->t == N_FIELD || n->t == N_INDEX); }

    NP ternary()
    {
        NP c = or_expr();
        if (!c) return nullptr;
        if (isop("?")) {
            advance();
            opt_nl();
            NP a = ternary();
            if (!a) return nullptr;
            opt_nl();
            if (!expect(":")) return nullptr;
            opt_nl();
            NP b = ternary();
            if (!b) return nullptr;
            auto n = std::make_shared<Node>(N_COND);
            n->k = {c, a, b};
            return n;
        }
        // assignment (right associative)
        if (lvalue(c) && (isop("=") || isop("+=") || isop("-=") || isop("*=") || isop("/=") || isop("%=") || isop("^="))) {
            std::string op = tok.s;
            advance();
            opt_nl();
            NP r = ternary();
            if (!r) return nullptr;
            auto n = std::make_shared<Node>(N_ASSIGN);
            n->s = op;
            n->k = {c, r};
            return n;
        }
        return c;
    }
    NP or_expr()
    {
        NP l = and_expr();
        while (l && isop("||")) {
            advance();
            opt_nl();
            NP r = and_expr();
            if (!r) return nullptr;
            auto n = std::make_shared<Node>(N_OR);
            n->k = {l, r};
            l = n;
        }
        return l;
    }
    NP and_expr()
    {
        NP l = in_expr();
        while (l && isop("&&")) {
            advance();
            opt_nl();
            NP r = in_expr();
            if (!r) return nullptr;
            auto n = std::make_shared<Node>(N_AND);
            n->k = {l, r};
            l = n;
        }
        return l;
    }
    NP in_expr()
    {
        NP l = match_expr();
        while (l && is(T_KW, "in")) {
            advance();
            if (!is(T_NAME)) { fail("array name expected after 'in'"); return nullptr; }
            auto n = std::make_shared<Node>(N_IN);
            auto a = std::make_shared<Node>(N_VAR);
            a->s = tok.s;
            advance();
            n->k = {l, a};
            l = n;
        }
        return l;
    }
    NP match_expr()
    {
        NP l = cmp_expr();
        while (l && (isop("~") || isop("!~"))) {
            bool neg = tok.s == "!~";
            advance();
            NP r = cmp_expr();
            if (!r) return nullptr;
            auto n = std::make_shared<Node>(neg ? N_NOMATCH : N_MATCH);
            n->k = {l, r};
            l = n;
        }
        return l;
    }
    NP cmp_expr()
    {
        NP l = concat_expr();
        if (!l) return nullptr;
        for (;;) {
            bool redirect_ctx = in_print && !in_paren;
            if (isop("<") || isop("<=") || isop("==") || isop("!=") || isop(">=") || (isop(">") && !redirect_ctx)) {
                std::string op = tok.s;
                advance();
                NP r = concat_expr();
                if (!r) return nullptr;
                auto n = std::make_shared<Node>(N_CMP);
                n->s = op;
                n->k = {l, r};
                l = n;
            } else break;
        }
        return l;
    }
    bool starts_primary() const
    {
        if (tok.t == T_NUM || tok.t == T_STR || tok.t == T_ERE || tok.t == T_NAME || tok.t == T_FUNCNAME || tok.t == T_BUILTIN) return true;
        if (tok.t == T_KW && tok.s == "getline") return false;
        if (tok.t == T_OP && (tok.s == "$" || tok.s == "!" || tok.s == "(" || tok.s == "-" || tok.s == "+" || tok.s == "++" || tok.s == "--")) return true;
        return false;
    }
    NP concat_expr()
    {
        NP l = additive();
        if (!l) return nullptr;
        while (starts_primary() && !(in_print && !in_paren && (isop(">")))) {
            // "a -1" is subtraction, handled in additive; here only things that cannot continue an expression
            if (isop("-") || isop("+")) break;
            NP r = additive();
            if (!r) return nullptr;
            auto n = std::make_shared<Node>(N_CAT);
            n->k = {l, r};
            l = n;
        }
        // cmd | getline
        while (isop("|")) {
            size_t save_i = lx.i;
            int save_line = lx.line;
            Tok save = tok;
            advance();
            if (is(T_KW, "getline")) {
                advance();
                auto n = std::make_shared<Node>(N_GETLINE);
                n->gl = 2;
                NP var;
                if (is(T_NAME) || isop("$")) { var = primary_lvalue(); if (!var) return nullptr; }
                n->k = {l, var};
                l = n;
                continue;
            }
            lx.i = save_i;
            lx.line = save_line;
            tok = save;
            break;
        }
        return l;
    }
    NP additive()
    {
        NP l = multiplicative();
        while (l && (isop("+") || isop("-"))) {
            std::string op = tok.s;
            advance();
            NP r = multiplicative();
            if (!r) return nullptr;
            auto n = std::make_shared<Node>(N_BIN);
            n->s = op;
            n->k = {l, r};
            l = n;
        }
        return l;
    }
    NP multiplicative()
    {
        NP l = unary();
        while (l && (isop("*") || isop("/") || isop("%"))) {
            std::string op = tok.s;
            advance();
            NP r = unary();
            if (!r) return nullptr;
            auto n = std::make_shared<Node>(N_BIN);
            n->s = op;
            n->k = {l, r};
            l = n;
        }
        return l;
    }
    NP unary()
    {
        if (isop("!")) { advance(); NP e = unary(); if (!e) return nullptr; auto n = std::make_shared<Node>(N_NOT); n->k = {e}; return n; }
        if (isop("-")) { advance(); NP e = unary(); if (!e) return nullptr; auto n = std::make_shared<Node>(N_NEG); n->k = {e}; return n; }
        if (isop("+")) { advance(); NP e = unary(); if (!e) return nullptr; auto n = std::make_shared<Node>(N_PLUS); n->k = {e}; return n; }
        return power();
    }
    NP power()
    {
        NP b = postfix();
        if (b && isop("^")) {
            advance();
            NP e = unary();   // right associative, binds tighter than unary minus on the left
            if (!e) return nullptr;
            auto n = std::make_shared<Node>(N_BIN);
            n->s = "^";
            n->k = {b, e};
            return n;
        }
        return b;
    }
    NP postfix()
    {
        if (isop("++") || isop("--")) {
            bool inc = tok.s == "++";
            advance();
            NP e = primary_lvalue();
            if (!e) return nullptr;
            auto n = std::make_shared<Node>(inc ? N_PREINC : N_PREDEC);
            n->k = {e};
            return n;
        }
        NP p = primary();
        if (!p) return nullptr;
        if (lvalue(p) && (isop("++") || isop("--"))) {
            auto n = std::make_shared<Node>(tok.s == "++" ? N_POSTINC : N_POSTDEC);
            advance();
            n->k = {p};
            return n;
        }
        return p;
    }
    NP primary_lvalue()
    {
        if (isop("$")) {
            advance();
            NP e;
            if (isop("++") || isop("--")) e = postfix();
            else e = primary();
            if (!e) return nullptr;
            auto n = std::make_shared<Node>(N_FIELD);
            n->k = {e};
            return n;
        }
        if (is(T_NAME)) {
            std::string name = tok.s;
            advance();
            if (isop("[")) {
                advance();
                auto n = std::make_shared<Node>(N_INDEX);
                n->s = name;
                in_paren++;
                for (;;) {
                    NP e = expr();
                    if (!e) return nullptr;
                    n->k.push_back(e);
                    if (isop(",")) { advance(); continue; }
                    break;
                }
                in_paren--;
                if (!expect("]")) return nullptr;
                return n;
            }
            auto n = std::make_shared<Node>(N_VAR);
            n->s = name;
            return n;
        }
        fail("unexpected '" + tok.s + "'");
        return nullptr;
    }
    NP primary()
    {
        if (is(T_NUM)) { auto n = std::make_shared<Node>(N_NUM); n->num = tok.n; advance(); return n; }
        if (is(T_STR)) { auto n = std::make_shared<Node>(N_STR); n->s = tok.s; advance(); return n; }
        if (is(T_ERE)) {
            auto n = std::make_shared<Node>(N_REGEX);
            n->s = tok.s;
            n->re = std::make_shared<util::Regex>();
            std::string e;
            if (!n->re->compile(tok.s, util::RE_EXTENDED, &e)) { fail("regular expression /" + tok.s + "/: " + e); return nullptr; }
            advance();
            return n;
        }
        if (isop("(")) {
            advance();
            in_paren++;
            NP e = expr();
            if (!e) return nullptr;
            // (a, b) in arr
            if (isop(",")) {
                auto g = std::make_shared<Node>(N_GROUP);
                g->k.push_back(e);
                while (isop(",")) { advance(); NP x = expr(); if (!x) return nullptr; g->k.push_back(x); }
                in_paren--;
                if (!expect(")")) return nullptr;
                if (!is(T_KW, "in")) { fail("expected 'in' after (list)"); return nullptr; }
                advance();
                auto n = std::make_shared<Node>(N_IN);
                auto a = std::make_shared<Node>(N_VAR);
                a->s = tok.s;
                advance();
                n->k = {g, a};
                return n;
            }
            in_paren--;
            if (!expect(")")) return nullptr;
            auto g = std::make_shared<Node>(N_GROUP);
            g->k.push_back(e);
            return g;
        }
        if (isop("$") || is(T_NAME)) return primary_lvalue();
        if (is(T_KW, "getline")) {
            advance();
            auto n = std::make_shared<Node>(N_GETLINE);
            NP var;
            if (is(T_NAME) || isop("$")) { var = primary_lvalue(); if (!var) return nullptr; }
            NP file;
            if (isop("<")) { advance(); file = primary(); if (!file) return nullptr; n->gl = 1; }
            n->k = {file, var};
            return n;
        }
        if (is(T_FUNCNAME)) {
            auto n = std::make_shared<Node>(N_CALL);
            n->s = tok.s;
            advance();
            if (!expect("(")) return nullptr;
            in_paren++;
            opt_nl();
            while (!isop(")")) {
                NP e = expr();
                if (!e) return nullptr;
                n->k.push_back(e);
                opt_nl();
                if (isop(",")) { advance(); opt_nl(); continue; }
                if (!isop(")")) { fail("expected ',' or ')' in call"); return nullptr; }
            }
            in_paren--;
            advance();
            return n;
        }
        if (is(T_BUILTIN)) {
            auto n = std::make_shared<Node>(N_BUILTIN);
            n->s = tok.s;
            advance();
            if (isop("(")) {
                advance();
                in_paren++;
                opt_nl();
                while (!isop(")")) {
                    NP e = expr();
                    if (!e) return nullptr;
                    n->k.push_back(e);
                    opt_nl();
                    if (isop(",")) { advance(); opt_nl(); continue; }
                    if (!isop(")")) { fail("expected ',' or ')'"); return nullptr; }
                }
                in_paren--;
                advance();
            } else if (n->s != "length") { fail(n->s + " requires arguments"); return nullptr; }
            return n;
        }
        fail(is(T_EOF) ? "unexpected end of program" : "unexpected '" + tok.s + "'");
        return nullptr;
    }
};

// ---------------------------------------------------------------- interpreter
struct Exit { int code; };
enum Flow { F_NONE, F_BREAK, F_CONTINUE, F_NEXT, F_NEXTFILE, F_EXIT, F_RETURN };

struct Frame {
    std::vector<Val> vals;
    std::vector<std::shared_ptr<Arr>> arrs;
    std::vector<std::string> names;
};

struct Awk {
    Parser *P;
    std::unordered_map<std::string, Val> globals;
    std::unordered_map<std::string, std::shared_ptr<Arr>> arrays;
    std::vector<Frame> frames;
    std::string record;
    std::vector<std::string> fields;   // 1-based in effect (fields[0] unused)
    bool fields_valid = false, record_valid = true;
    double nf = 0;
    Flow flow = F_NONE;
    Val retval;
    int exit_code = 0;
    std::map<std::string, os::FileP> outputs;   // files and pipes
    struct Input { std::shared_ptr<os::Reader> rd; int pid = 0; };
    std::map<std::string, Input> inputs;
    std::map<std::string, std::shared_ptr<util::Regex>> recache;
    std::string obuf;
    unsigned rand_seed = 0;
    double prev_seed = 0;
    // main input
    std::vector<std::string> argv_files;
    size_t argi = 1;
    std::shared_ptr<os::Reader> cur;
    std::string pending_assign;

    // ---- variables
    Frame *frame() { return frames.empty() ? nullptr : &frames.back(); }
    int local_index(const std::string &n)
    {
        Frame *f = frame();
        if (!f) return -1;
        for (size_t i = 0; i < f->names.size(); i++)
            if (f->names[i] == n) return (int)i;
        return -1;
    }
    Val &var(const std::string &n)
    {
        int li = local_index(n);
        if (li >= 0) return frame()->vals[li];
        if (n == "NF") { split_fields(); globals["NF"] = Val::num(nf); }
        return globals[n];
    }
    std::shared_ptr<Arr> &arr(const std::string &n)
    {
        int li = local_index(n);
        if (li >= 0) {
            auto &a = frame()->arrs[li];
            if (!a) a = std::make_shared<Arr>();
            return a;
        }
        auto &a = arrays[n];
        if (!a) a = std::make_shared<Arr>();
        return a;
    }
    std::string gs(const char *n) { return tostr(globals[n]); }

    // ---- conversions
    double tonum(const Val &v)
    {
        if (v.f & Val::NUM) return v.n;
        if (v.f & Val::STRNUM) return v.n;
        return strtod(v.s.c_str(), nullptr);
    }
    std::string numstr(double d, bool output)
    {
        if (d == (double)(long long)d && fabs(d) < 1e16) return std::to_string((long long)d);
        if (isnan(d)) return d < 0 ? "-nan" : "nan";
        if (isinf(d)) return d < 0 ? "-inf" : "inf";
        char b[64];
        snprintf(b, sizeof b, (output ? gs("OFMT") : gs("CONVFMT")).c_str(), d);
        return b;
    }
    std::string tostr(const Val &v)
    {
        if (v.f & Val::STR) return v.s;
        return numstr(v.n, false);
    }
    std::string tostr_out(const Val &v)
    {
        if (v.f & Val::STR) return v.s;
        return numstr(v.n, true);
    }
    bool truth(const Val &v)
    {
        if (v.f & Val::STRNUM) return v.n != 0;
        if (v.f == (Val::NUM | Val::STR)) return false;
        if (v.f & Val::NUM && !(v.f & Val::STR)) return v.n != 0;
        return !v.s.empty();
    }
    static bool numeric(const Val &v) { return (v.f & Val::NUM && !(v.f & Val::STR)) || (v.f & Val::STRNUM) || v.f == (Val::NUM | Val::STR); }

    // ---- regex
    util::Regex *regex(const std::string &s)
    {
        auto it = recache.find(s);
        if (it != recache.end()) return it->second.get();
        auto r = std::make_shared<util::Regex>();
        std::string e;
        if (!r->compile(s, util::RE_EXTENDED, &e)) {
            eprintf("awk: regular expression \"%s\": %s\n", s.c_str(), e.c_str());
            r->compile("$^x", util::RE_EXTENDED);
        }
        if (recache.size() > 64) recache.clear();
        recache[s] = r;
        return r.get();
    }
    util::Regex *regex_of(const NP &n)
    {
        if (n->t == N_REGEX) return n->re.get();
        return regex(tostr(eval(n)));
    }

    // ---- records and fields
    void set_record(const std::string &r)
    {
        record = r;
        fields_valid = false;
        record_valid = true;
    }
    void split_fields()
    {
        if (fields_valid) return;
        fields.assign(1, "");
        std::string fs = gs("FS");
        const std::string &r = record;
        if (fs == " ") {
            size_t i = 0;
            while (i < r.size()) {
                while (i < r.size() && (r[i] == ' ' || r[i] == '\t' || r[i] == '\n')) i++;
                if (i >= r.size()) break;
                size_t j = i;
                while (j < r.size() && !(r[j] == ' ' || r[j] == '\t' || r[j] == '\n')) j++;
                fields.push_back(r.substr(i, j - i));
                i = j;
            }
        } else if (!r.empty()) {
            if (fs.size() == 1 && fs != "\\") {
                size_t i = 0;
                for (;;) {
                    size_t j = fs == "\t" || !strchr(".[]()*+?^$|\\{}", fs[0]) ? r.find(fs[0], i) : r.find(fs[0], i);
                    fields.push_back(r.substr(i, j == std::string::npos ? std::string::npos : j - i));
                    if (j == std::string::npos) break;
                    i = j + 1;
                }
            } else if (fs.empty()) {
                for (char c : r) fields.push_back(std::string(1, c));
            } else {
                util::Regex *re = regex(fs);
                size_t i = 0;
                util::Match m;
                while (i <= r.size() && re->search(r.data(), r.size(), i, &m, i > 0) && m.eo[0] > m.so[0]) {
                    fields.push_back(r.substr(i, m.so[0] - i));
                    i = m.eo[0];
                }
                fields.push_back(r.substr(i));
            }
        }
        nf = (double)fields.size() - 1;
        fields_valid = true;
    }
    void rebuild()
    {
        std::string ofs = gs("OFS"), r;
        for (size_t i = 1; i < fields.size(); i++) {
            if (i > 1) r += ofs;
            r += fields[i];
        }
        record = r;
    }
    Val get_field(long i)
    {
        if (i < 0) { eprintf("awk: trying to access out of range field %ld\n", i); return Val(); }
        if (i == 0) return Val::strnum(record);
        split_fields();
        if (i > (long)nf) return Val();
        return Val::strnum(fields[i]);
    }
    void set_field(long i, const std::string &v)
    {
        if (i < 0) return;
        if (i == 0) { set_record(v); return; }
        split_fields();
        if (i > (long)nf) { fields.resize(i + 1); nf = (double)i; }
        fields[i] = v;
        rebuild();
    }
    void set_nf(long n)
    {
        split_fields();
        if (n < 0) n = 0;
        fields.resize(n + 1);
        nf = (double)n;
        rebuild();
    }

    // ---- lvalues
    Val get_lv(const NP &n)
    {
        if (n->t == N_VAR) return var(n->s);
        if (n->t == N_FIELD) return get_field((long)tonum(eval(n->k[0])));
        auto a = arr(n->s);
        std::string key = subscript(n);
        return a->m[key];
    }
    void set_lv(const NP &n, const Val &v)
    {
        if (n->t == N_VAR) {
            if (n->s == "NF") { set_nf((long)tonum(v)); globals["NF"] = Val::num(nf); return; }
            var(n->s) = v;
            if (n->s == "FS" || n->s == "RS") {}
            return;
        }
        if (n->t == N_FIELD) { set_field((long)tonum(eval(n->k[0])), tostr(v)); return; }
        auto a = arr(n->s);
        a->m[subscript(n)] = v;
    }
    std::string subscript(const NP &n)
    {
        if (n->k.size() == 1) return tostr(eval(n->k[0]));
        std::string sep = gs("SUBSEP"), k;
        for (size_t i = 0; i < n->k.size(); i++) {
            if (i) k += sep;
            k += tostr(eval(n->k[i]));
        }
        return k;
    }

    // ---- output
    os::FileP output(int kind, const std::string &dst)
    {
        auto it = outputs.find(dst);
        if (it != outputs.end()) return it->second;
        os::FileP f;
        if (kind == 3) {
            os::FileP rd, wr;
            os::make_pipe(&rd, &wr, 2048);
            std::string c = dst;
            int pid = os::spawn("sh", c, 20 * 1024, -1, [c]() { return sh::run_shell_command(c); }, [&](os::Proc *p) { p->fd[0] = rd; });
            if (pid > 0) pipes_pid[dst] = pid;
            f = wr;
        } else if (dst == "/dev/stdout" || dst == "-") f = os::get(1);
        else if (dst == "/dev/stderr") f = os::get(2);
        else {
            int e = vfs::open(dst, os::WR | os::CREAT | (kind == 2 ? os::APPEND : os::TRUNC), &f);
            if (e) { eprintf("awk: can't redirect to %s (%s)\n", dst.c_str(), os::errstr(e)); return nullptr; }
        }
        outputs[dst] = f;
        return f;
    }
    std::map<std::string, int> pipes_pid;

    void emit(const NP &dstn, int kind, const std::string &s)
    {
        if (!dstn) {
            obuf += s;
            if (obuf.size() > 1024 || os::isatty(1)) flush_out();
            return;
        }
        flush_out();
        os::FileP f = output(kind, tostr(eval(dstn)));
        if (f) f->write(s.data(), s.size());
    }
    void flush_out()
    {
        if (!obuf.empty()) { os::outn(obuf.data(), obuf.size()); obuf.clear(); }
        os::flush();
    }
    int close_stream(const std::string &n)
    {
        int r = -1;
        auto it = outputs.find(n);
        if (it != outputs.end()) {
            outputs.erase(it);
            r = 0;
            auto p = pipes_pid.find(n);
            if (p != pipes_pid.end()) {
                os::WaitResult w;
                os::wait(p->second, &w, false, false);
                r = w.status;
                pipes_pid.erase(p);
            }
        }
        auto in = inputs.find(n);
        if (in != inputs.end()) {
            if (in->second.pid) {
                in->second.rd.reset();
                os::WaitResult w;
                os::wait(in->second.pid, &w, false, false);
                r = w.status;
            } else r = 0;
            inputs.erase(in);
        }
        return r;
    }

    // ---- printf
    std::string format(const std::vector<Val> &args)
    {
        if (args.empty()) return "";
        std::string fmt = tostr(args[0]), o;
        size_t ai = 1;
        for (size_t i = 0; i < fmt.size(); i++) {
            if (fmt[i] != '%') { o += fmt[i]; continue; }
            if (i + 1 < fmt.size() && fmt[i + 1] == '%') { o += '%'; i++; continue; }
            std::string spec = "%";
            size_t j = i + 1;
            while (j < fmt.size() && strchr("-+ #0", fmt[j])) spec += fmt[j++];
            if (j < fmt.size() && fmt[j] == '*') { spec += std::to_string((int)(ai < args.size() ? tonum(args[ai++]) : 0)); j++; }
            else while (j < fmt.size() && isdigit((unsigned char)fmt[j])) spec += fmt[j++];
            if (j < fmt.size() && fmt[j] == '.') {
                spec += fmt[j++];
                if (j < fmt.size() && fmt[j] == '*') { spec += std::to_string((int)(ai < args.size() ? tonum(args[ai++]) : 0)); j++; }
                else while (j < fmt.size() && isdigit((unsigned char)fmt[j])) spec += fmt[j++];
            }
            while (j < fmt.size() && strchr("hlLqjzt", fmt[j])) j++;
            if (j >= fmt.size()) { o += spec; break; }
            char c = fmt[j];
            i = j;
            Val a = ai < args.size() ? args[ai++] : Val();
            char b[512];
            switch (c) {
                case 'd': case 'i': snprintf(b, sizeof b, (spec + "lld").c_str(), (long long)tonum(a)); o += b; break;
                case 'o': case 'x': case 'X': case 'u': snprintf(b, sizeof b, (spec + "ll" + c).c_str(), (unsigned long long)(long long)tonum(a)); o += b; break;
                case 'e': case 'E': case 'f': case 'F': case 'g': case 'G': case 'a': case 'A': snprintf(b, sizeof b, (spec + c).c_str(), tonum(a)); o += b; break;
                case 'c': {
                    std::string ch;
                    if (numeric(a) && !(a.f & Val::STR && !(a.f & Val::STRNUM))) {
                        unsigned cp = (unsigned)tonum(a);
                        if (cp < 128) ch = std::string(1, (char)cp);
                        else ch = util::unescape(os::format("\\U%08x", cp));
                    } else { std::string s = tostr(a); ch = s.empty() ? "" : s.substr(0, 1); }
                    snprintf(b, sizeof b, (spec + "s").c_str(), ch.c_str());
                    o += b;
                    break;
                }
                case 's': {
                    std::string s = tostr(a);
                    if (s.size() > 400) { o += s; break; }
                    snprintf(b, sizeof b, (spec + "s").c_str(), s.c_str());
                    o += b;
                    break;
                }
                default: o += spec + c;
            }
        }
        return o;
    }

    // ---- getline
    // reads the next record from a reader with the current RS
    bool read_record(os::Reader &rd, std::string *out)
    {
        std::string rs = gs("RS");
        out->clear();
        if (rs == "\n") return rd.getline(*out);
        if (rs.empty()) {
            // paragraph mode: blank lines separate records; newline is also a field separator
            std::string l;
            bool got = false;
            while (rd.getline(l)) {
                if (l.empty()) { if (got) return true; continue; }
                if (got) *out += "\n";
                *out += l;
                got = true;
            }
            return got;
        }
        if (rs.size() == 1) {
            int c;
            bool got = false;
            while ((c = rd.getc()) >= 0) {
                got = true;
                if ((char)c == rs[0]) return true;
                *out += (char)c;
            }
            if (got && !out->empty() && out->back() == '\n') out->pop_back();
            return got && !(out->empty() && c < 0 && false);
        }
        // regex RS (gawk): read everything up to a match
        util::Regex *re = regex(rs);
        std::string buf;
        int c;
        bool got = false;
        while ((c = rd.getc()) >= 0) {
            got = true;
            buf += (char)c;
            util::Match m;
            if (re->search(buf.data(), buf.size(), 0, &m) && m.eo[0] == (int)buf.size() && m.eo[0] > m.so[0]) {
                *out = buf.substr(0, m.so[0]);
                return true;
            }
        }
        if (!got) return false;
        if (!buf.empty() && buf.back() == '\n') buf.pop_back();
        *out = buf;
        return true;
    }

    bool open_next_file()
    {
        for (;;) {
            long long argc = (long long)tonum(globals["ARGC"]);
            if ((long long)argi >= argc) {
                if (!used_file) { used_file = true; cur = std::make_shared<os::Reader>(0); globals["FILENAME"] = Val::str(""); return true; }
                return false;
            }
            auto a = arr("ARGV");
            std::string f = tostr(a->m[std::to_string(argi++)]);
            if (f.empty()) continue;
            size_t eq = f.find('=');
            if (eq != std::string::npos && eq > 0 && sh::valid_name(f.substr(0, eq))) {
                globals[f.substr(0, eq)] = Val::strnum(util::unescape(f.substr(eq + 1)));
                continue;
            }
            used_file = true;
            os::FileP fp;
            if (!open_in("awk", f, &fp)) { exit_code = 2; continue; }
            cur = std::make_shared<os::Reader>(fp);
            globals["FILENAME"] = Val::str(f);
            globals["FNR"] = Val::num(0);
            return true;
        }
    }
    bool used_file = false;

    bool next_main(std::string *rec)
    {
        for (;;) {
            if (!cur && !open_next_file()) return false;
            if (read_record(*cur, rec)) return true;
            cur.reset();
        }
    }

    Val do_getline(const NP &n)
    {
        std::string rec;
        bool ok;
        if (n->gl == 0) {
            ok = next_main(&rec);
            if (ok) {
                globals["NR"] = Val::num(tonum(globals["NR"]) + 1);
                globals["FNR"] = Val::num(tonum(globals["FNR"]) + 1);
            }
        } else {
            std::string src = tostr(eval(n->k[0]));
            auto it = inputs.find(src);
            if (it == inputs.end()) {
                Input in;
                if (n->gl == 1) {
                    os::FileP fp;
                    if (src == "-" || src == "/dev/stdin") fp = os::get(0);
                    else if (vfs::open(src, os::RD, &fp)) return Val::num(-1);
                    in.rd = std::make_shared<os::Reader>(fp);
                } else {
                    flush_out();
                    os::FileP rd, wr;
                    os::make_pipe(&rd, &wr, 2048);
                    std::string c = src;
                    in.pid = os::spawn("sh", c, 20 * 1024, -1, [c]() { return sh::run_shell_command(c); }, [&](os::Proc *p) { p->fd[1] = wr; });
                    in.rd = std::make_shared<os::Reader>(rd);
                }
                it = inputs.emplace(src, in).first;
            }
            ok = read_record(*it->second.rd, &rec);
            if (ok && n->gl == 2) globals["NR"] = Val::num(tonum(globals["NR"]) + 1);
        }
        if (!ok) return Val::num(0);
        if (n->k.size() > 1 && n->k[1]) set_lv(n->k[1], Val::strnum(rec));
        else {
            set_record(rec);
            if (n->gl != 1) {}
        }
        return Val::num(1);
    }

    // ---- builtins
    Val builtin(const NP &n)
    {
        const std::string &f = n->s;
        auto arg = [&](size_t i) { return i < n->k.size() ? eval(n->k[i]) : Val(); };
        if (f == "length") {
            if (n->k.empty()) return Val::num((double)util::utf8_len(record));
            const NP &a = n->k[0];
            if (a->t == N_VAR && (arrays.count(a->s) || (local_index(a->s) >= 0 && frame()->arrs[local_index(a->s)]))) return Val::num((double)arr(a->s)->m.size());
            return Val::num((double)util::utf8_len(tostr(eval(a))));
        }
        if (f == "substr") {
            std::string s = tostr(arg(0));
            double m = n->k.size() > 1 ? tonum(arg(1)) : 1;
            double l = n->k.size() > 2 ? tonum(arg(2)) : 1e18;
            // POSIX rounding rules on character positions
            double start = floor(m + 0.5), end = n->k.size() > 2 ? floor(m + l + 0.5) : 1e18;
            if (start < 1) start = 1;
            if (end > (double)s.size() + 1) end = (double)s.size() + 1;
            if (end <= start) return Val::str("");
            return Val::str(s.substr((size_t)start - 1, (size_t)(end - start)));
        }
        if (f == "index") {
            std::string s = tostr(arg(0)), t = tostr(arg(1));
            size_t p = s.find(t);
            return Val::num(p == std::string::npos ? 0 : (double)p + 1);
        }
        if (f == "split") {
            std::string s = tostr(arg(0));
            if (n->k.size() < 2 || n->k[1]->t != N_VAR) { eprintf("awk: split: second argument must be an array\n"); return Val::num(0); }
            auto a = arr(n->k[1]->s);
            a->m.clear();
            std::vector<std::string> parts;
            std::string fs = n->k.size() > 2 ? (n->k[2]->t == N_REGEX ? n->k[2]->s : tostr(eval(n->k[2]))) : gs("FS");
            if (fs == " ") parts = util::split_ws(s);
            else if (s.empty()) {}
            else if (fs.size() == 1 && fs != "\\") parts = util::split(s, fs[0]);
            else if (fs.empty()) for (char c : s) parts.push_back(std::string(1, c));
            else {
                util::Regex *re = regex(fs);
                size_t i = 0;
                util::Match m;
                while (i <= s.size() && re->search(s.data(), s.size(), i, &m, i > 0) && m.eo[0] > m.so[0]) {
                    parts.push_back(s.substr(i, m.so[0] - i));
                    i = m.eo[0];
                }
                parts.push_back(s.substr(i));
            }
            for (size_t i = 0; i < parts.size(); i++) a->m[std::to_string(i + 1)] = Val::strnum(parts[i]);
            return Val::num((double)parts.size());
        }
        if (f == "sub" || f == "gsub") {
            if (n->k.size() < 2) { eprintf("awk: %s requires at least 2 arguments\n", f.c_str()); return Val::num(0); }
            util::Regex *re = regex_of(n->k[0]);
            std::string rep = tostr(eval(n->k[1]));
            NP target = n->k.size() > 2 ? n->k[2] : nullptr;
            std::string s = target ? tostr(get_lv(target)) : record;
            std::string o;
            size_t from = 0;
            int count = 0;
            util::Match m;
            while (from <= s.size() && re->search(s.data(), s.size(), from, &m, from > 0)) {
                o += s.substr(from, m.so[0] - from);
                for (size_t k = 0; k < rep.size(); k++) {
                    if (rep[k] == '\\' && k + 1 < rep.size() && (rep[k + 1] == '&' || rep[k + 1] == '\\')) { o += rep[++k]; continue; }
                    if (rep[k] == '&') o += s.substr(m.so[0], m.eo[0] - m.so[0]);
                    else o += rep[k];
                }
                count++;
                if (m.eo[0] == m.so[0]) {
                    if ((size_t)m.so[0] < s.size()) o += s[m.so[0]];
                    from = m.eo[0] + 1;
                } else from = m.eo[0];
                if (f == "sub") break;
            }
            if (!count) return Val::num(0);
            if (from < s.size()) o += s.substr(from);
            if (target) set_lv(target, Val::str(o));
            else set_record(o);
            return Val::num(count);
        }
        if (f == "match") {
            std::string s = tostr(arg(0));
            util::Regex *re = regex_of(n->k[1]);
            util::Match m;
            bool hit = re->search(s, &m);
            globals["RSTART"] = Val::num(hit ? m.so[0] + 1 : 0);
            globals["RLENGTH"] = Val::num(hit ? m.eo[0] - m.so[0] : -1);
            if (n->k.size() > 2 && n->k[2]->t == N_VAR) {
                auto a = arr(n->k[2]->s);
                a->m.clear();
                if (hit)
                    for (int g = 0; g <= re->groups() && g < 10; g++)
                        if (m.so[g] >= 0) a->m[std::to_string(g)] = Val::str(s.substr(m.so[g], m.eo[g] - m.so[g]));
            }
            return Val::num(hit ? m.so[0] + 1 : 0);
        }
        if (f == "sprintf") {
            std::vector<Val> a;
            for (auto &k : n->k) a.push_back(eval(k));
            return Val::str(format(a));
        }
        if (f == "sin") return Val::num(sin(tonum(arg(0))));
        if (f == "cos") return Val::num(cos(tonum(arg(0))));
        if (f == "atan2") return Val::num(atan2(tonum(arg(0)), tonum(arg(1))));
        if (f == "exp") return Val::num(exp(tonum(arg(0))));
        if (f == "log") return Val::num(log(tonum(arg(0))));
        if (f == "sqrt") return Val::num(sqrt(tonum(arg(0))));
        if (f == "int") { double d = tonum(arg(0)); return Val::num(d < 0 ? ceil(d) : floor(d)); }
        if (f == "rand") { rand_seed = rand_seed * 1103515245u + 12345u; return Val::num((rand_seed >> 1 & 0x3fffffff) / 1073741824.0); }
        if (f == "srand") {
            double old = prev_seed;
            prev_seed = n->k.empty() ? (double)time(nullptr) : tonum(arg(0));
            rand_seed = (unsigned)prev_seed;
            return Val::num(old);
        }
        if (f == "tolower") return Val::str(util::lower(tostr(arg(0))));
        if (f == "toupper") return Val::str(util::upper(tostr(arg(0))));
        if (f == "system") {
            flush_out();
            for (auto &o : outputs) o.second->sync();
            return Val::num(sh::run_shell_command(tostr(arg(0))));
        }
        if (f == "close") return Val::num(close_stream(tostr(arg(0))));
        if (f == "fflush") { flush_out(); return Val::num(0); }
        return Val();
    }

    Val call(const NP &n)
    {
        auto it = P->funcs.find(n->s);
        if (it == P->funcs.end()) { eprintf("awk: calling undefined function %s\n", n->s.c_str()); exit_code = 2; flow = F_EXIT; return Val(); }
        Func &fn = it->second;
        if (frames.size() > 400) { eprintf("awk: function call nesting too deep\n"); flow = F_EXIT; exit_code = 2; return Val(); }
        Frame fr;
        fr.names = fn.params;
        fr.vals.resize(fn.params.size());
        fr.arrs.resize(fn.params.size());
        for (size_t i = 0; i < fn.params.size() && i < n->k.size(); i++) {
            const NP &a = n->k[i];
            // arrays are passed by reference
            if (a->t == N_VAR) {
                int li = local_index(a->s);
                bool is_arr = li >= 0 ? (bool)frame()->arrs[li] : arrays.count(a->s) > 0;
                if (is_arr) { fr.arrs[i] = arr(a->s); continue; }
                // an unused name may become an array inside the function
                if (li < 0 && !globals.count(a->s)) { fr.arrs[i] = arr(a->s); }
            }
            fr.vals[i] = eval(a);
        }
        frames.push_back(fr);
        Flow saved = flow;
        retval = Val();
        exec(fn.body);
        Val r = retval;
        if (flow == F_RETURN) flow = saved;
        frames.pop_back();
        return r;
    }

    int compare(const Val &a, const Val &b)
    {
        if (numeric(a) && numeric(b)) {
            double x = tonum(a), y = tonum(b);
            return x < y ? -1 : x > y ? 1 : 0;
        }
        std::string x = tostr(a), y = tostr(b);
        return x < y ? -1 : x > y ? 1 : 0;
    }

    Val eval(const NP &n)
    {
        switch (n->t) {
            case N_NUM: return Val::num(n->num);
            case N_STR: return Val::str(n->s);
            case N_REGEX: return Val::num(n->re->search(record) ? 1 : 0);
            case N_GROUP: return eval(n->k[0]);
            case N_VAR: {
                if (n->s == "NF") { split_fields(); return Val::num(nf); }
                return var(n->s);
            }
            case N_FIELD: return get_field((long)tonum(eval(n->k[0])));
            case N_INDEX: {
                auto a = arr(n->s);
                return a->m[subscript(n)];
            }
            case N_ASSIGN: {
                Val r = eval(n->k[1]);
                if (n->s == "=") {
                    if (r.f & Val::STRNUM) {}
                    set_lv(n->k[0], r);
                    return r;
                }
                double l = tonum(get_lv(n->k[0])), x = tonum(r), v;
                char op = n->s[0];
                if (op == '+') v = l + x;
                else if (op == '-') v = l - x;
                else if (op == '*') v = l * x;
                else if (op == '/') { if (x == 0) { eprintf("awk: division by zero in /=\n"); exit_code = 2; flow = F_EXIT; return Val(); } v = l / x; }
                else if (op == '%') { if (x == 0) { eprintf("awk: division by zero in %%=\n"); exit_code = 2; flow = F_EXIT; return Val(); } v = fmod(l, x); }
                else v = pow(l, x);
                Val nv = Val::num(v);
                set_lv(n->k[0], nv);
                return nv;
            }
            case N_COND: return truth(eval(n->k[0])) ? eval(n->k[1]) : eval(n->k[2]);
            case N_OR: return Val::num(truth(eval(n->k[0])) || truth(eval(n->k[1])));
            case N_AND: return Val::num(truth(eval(n->k[0])) && truth(eval(n->k[1])));
            case N_IN: {
                std::string key;
                if (n->k[0]->t == N_GROUP && n->k[0]->k.size() > 1) {
                    std::string sep = gs("SUBSEP");
                    for (size_t i = 0; i < n->k[0]->k.size(); i++) key += (i ? sep : "") + tostr(eval(n->k[0]->k[i]));
                } else key = tostr(eval(n->k[0]));
                auto a = arr(n->k[1]->s);
                return Val::num(a->m.count(key) ? 1 : 0);
            }
            case N_MATCH: case N_NOMATCH: {
                std::string s = tostr(eval(n->k[0]));
                bool m = regex_of(n->k[1])->search(s);
                return Val::num(n->t == N_MATCH ? m : !m);
            }
            case N_CMP: {
                int c = compare(eval(n->k[0]), eval(n->k[1]));
                const std::string &op = n->s;
                bool r = op == "<" ? c < 0 : op == "<=" ? c <= 0 : op == ">" ? c > 0 : op == ">=" ? c >= 0 : op == "==" ? c == 0 : c != 0;
                return Val::num(r);
            }
            case N_CAT: return Val::str(tostr(eval(n->k[0])) + tostr(eval(n->k[1])));
            case N_BIN: {
                double a = tonum(eval(n->k[0])), b = tonum(eval(n->k[1]));
                switch (n->s[0]) {
                    case '+': return Val::num(a + b);
                    case '-': return Val::num(a - b);
                    case '*': return Val::num(a * b);
                    case '/': if (b == 0) { eprintf("awk: division by zero\n"); exit_code = 2; flow = F_EXIT; return Val::num(0); } return Val::num(a / b);
                    case '%': if (b == 0) { eprintf("awk: division by zero in %%\n"); exit_code = 2; flow = F_EXIT; return Val::num(0); } return Val::num(fmod(a, b));
                    case '^': return Val::num(pow(a, b));
                }
                return Val();
            }
            case N_NEG: return Val::num(-tonum(eval(n->k[0])));
            case N_PLUS: return Val::num(tonum(eval(n->k[0])));
            case N_NOT: return Val::num(!truth(eval(n->k[0])));
            case N_PREINC: case N_PREDEC: {
                double v = tonum(get_lv(n->k[0])) + (n->t == N_PREINC ? 1 : -1);
                set_lv(n->k[0], Val::num(v));
                return Val::num(v);
            }
            case N_POSTINC: case N_POSTDEC: {
                double v = tonum(get_lv(n->k[0]));
                set_lv(n->k[0], Val::num(v + (n->t == N_POSTINC ? 1 : -1)));
                return Val::num(v);
            }
            case N_CALL: return call(n);
            case N_BUILTIN: return builtin(n);
            case N_GETLINE: return do_getline(n);
            default: return Val();
        }
    }

    void exec(const NP &n)
    {
        if (!n || flow != F_NONE) return;
        switch (n->t) {
            case S_BLOCK:
                for (auto &k : n->k) {
                    exec(k);
                    if (flow != F_NONE) return;
                }
                return;
            case S_EXPR: eval(n->k[0]); return;
            case S_PRINT: {
                std::string o;
                if (n->k.size() == 1) o = record;
                else {
                    std::string ofs = gs("OFS");
                    for (size_t i = 1; i < n->k.size(); i++) {
                        if (i > 1) o += ofs;
                        o += tostr_out(eval(n->k[i]));
                    }
                }
                o += gs("ORS");
                emit(n->k[0], n->redir, o);
                return;
            }
            case S_PRINTF: {
                std::vector<Val> a;
                for (size_t i = 1; i < n->k.size(); i++) a.push_back(eval(n->k[i]));
                emit(n->k[0], n->redir, format(a));
                return;
            }
            case S_IF:
                if (truth(eval(n->k[0]))) exec(n->k[1]);
                else if (n->k.size() > 2) exec(n->k[2]);
                return;
            case S_WHILE:
                while (truth(eval(n->k[0]))) {
                    exec(n->k[1]);
                    if (flow == F_BREAK) { flow = F_NONE; break; }
                    if (flow == F_CONTINUE) flow = F_NONE;
                    if (flow != F_NONE) return;
                    if (stop()) { flow = F_EXIT; exit_code = 130; return; }
                }
                return;
            case S_DO:
                do {
                    exec(n->k[0]);
                    if (flow == F_BREAK) { flow = F_NONE; break; }
                    if (flow == F_CONTINUE) flow = F_NONE;
                    if (flow != F_NONE) return;
                    if (stop()) { flow = F_EXIT; exit_code = 130; return; }
                } while (truth(eval(n->k[1])));
                return;
            case S_FOR:
                if (n->k[0]) exec(n->k[0]);
                for (;;) {
                    if (n->k[1] && !truth(eval(n->k[1]))) break;
                    exec(n->k[3]);
                    if (flow == F_BREAK) { flow = F_NONE; break; }
                    if (flow == F_CONTINUE) flow = F_NONE;
                    if (flow != F_NONE) return;
                    if (n->k[2]) exec(n->k[2]);
                    if (stop()) { flow = F_EXIT; exit_code = 130; return; }
                }
                return;
            case S_FORIN: {
                auto a = arr(n->k[1]->s);
                std::vector<std::string> keys;
                for (auto &kv : a->m) keys.push_back(kv.first);
                // numeric keys in numeric order, like most awks appear to do
                std::sort(keys.begin(), keys.end(), [](const std::string &x, const std::string &y) {
                    char *ex, *ey;
                    double dx = strtod(x.c_str(), &ex), dy = strtod(y.c_str(), &ey);
                    bool nx = !*ex && !x.empty(), ny = !*ey && !y.empty();
                    if (nx && ny) return dx < dy;
                    if (nx != ny) return nx;
                    return x < y;
                });
                for (auto &k : keys) {
                    if (!a->m.count(k)) continue;
                    set_lv(n->k[0], Val::strnum(k));
                    exec(n->k[2]);
                    if (flow == F_BREAK) { flow = F_NONE; break; }
                    if (flow == F_CONTINUE) flow = F_NONE;
                    if (flow != F_NONE) return;
                }
                return;
            }
            case S_BREAK: flow = F_BREAK; return;
            case S_CONTINUE: flow = F_CONTINUE; return;
            case S_NEXT: flow = F_NEXT; return;
            case S_NEXTFILE: flow = F_NEXTFILE; return;
            case S_EXIT:
                if (!n->k.empty()) exit_code = (int)tonum(eval(n->k[0]));
                flow = F_EXIT;
                return;
            case S_RETURN:
                retval = n->k.empty() ? Val() : eval(n->k[0]);
                flow = F_RETURN;
                return;
            case S_DELETE: {
                auto a = arr(n->s);
                if (n->k.empty()) { a->m.clear(); return; }
                std::string key;
                std::string sep = gs("SUBSEP");
                for (size_t i = 0; i < n->k.size(); i++) key += (i ? sep : "") + tostr(eval(n->k[i]));
                a->m.erase(key);
                return;
            }
            default: return;
        }
    }

    bool rule_match(Parser::Rule &r)
    {
        if (!r.pat) return true;
        if (!r.range) return truth(eval(r.pat));
        if (!r.in_range) {
            if (!truth(eval(r.pat))) return false;
            r.in_range = !truth(eval(r.pat2));
            return true;
        }
        if (truth(eval(r.pat2))) r.in_range = false;
        return true;
    }

    int run()
    {
        for (auto &b : P->begins) {
            exec(b);
            if (flow == F_EXIT) goto end;
            flow = F_NONE;
        }
        if (!P->rules.empty() || !P->ends.empty()) {
            std::string rec;
            while (next_main(&rec)) {
                globals["NR"] = Val::num(tonum(globals["NR"]) + 1);
                globals["FNR"] = Val::num(tonum(globals["FNR"]) + 1);
                set_record(rec);
                for (auto &r : P->rules) {
                    if (!rule_match(r)) { if (flow != F_NONE) break; continue; }
                    if (flow != F_NONE) break;
                    if (r.action) exec(r.action);
                    else emit(nullptr, 0, record + gs("ORS"));
                    if (flow != F_NONE) break;
                }
                if (flow == F_NEXT) flow = F_NONE;
                if (flow == F_NEXTFILE) { flow = F_NONE; cur.reset(); }
                if (flow == F_EXIT) break;
                if (stop()) { exit_code = 130; break; }
            }
        }
    end:
        if (flow == F_EXIT && exit_code == 130) { flush_out(); return exit_code; }
        flow = F_NONE;
        for (auto &e : P->ends) {
            exec(e);
            if (flow == F_EXIT) break;
            flow = F_NONE;
        }
        flush_out();
        std::vector<std::string> open;
        for (auto &o : outputs) open.push_back(o.first);
        for (auto &o : open) close_stream(o);
        std::vector<std::string> ins;
        for (auto &o : inputs) ins.push_back(o.first);
        for (auto &o : ins) close_stream(o);
        return exit_code;
    }
};

}  // namespace

DCMD(awk, 24, "pattern scanning and processing language")
{
    std::string fs = " ", prog;
    std::vector<std::pair<std::string, std::string>> assigns;
    bool have_prog = false;
    int i = 1;
    for (; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--") { i++; break; }
        if (a == "-F" && i + 1 < argc) { fs = argv[++i]; continue; }
        if (!a.compare(0, 2, "-F") && a.size() > 2) { fs = a.substr(2); continue; }
        if (a == "-v" && i + 1 < argc) {
            std::string v = argv[++i];
            size_t eq = v.find('=');
            if (eq == std::string::npos) { eprintf("awk: invalid -v argument: %s\n", v.c_str()); return 2; }
            assigns.push_back({v.substr(0, eq), util::unescape(v.substr(eq + 1))});
            continue;
        }
        if (!a.compare(0, 2, "-v") && a.size() > 2) { std::string v = a.substr(2); size_t eq = v.find('='); if (eq != std::string::npos) assigns.push_back({v.substr(0, eq), util::unescape(v.substr(eq + 1))}); continue; }
        if (a == "-f" && i + 1 < argc) {
            std::string d;
            if (!slurp("awk", argv[++i], &d)) return 2;
            prog += d + "\n";
            have_prog = true;
            continue;
        }
        if (a == "--version" || a == "-V") { os::printf("awk (dark116) 1.0 - POSIX awk\n"); return 0; }
        if (a.size() > 1 && a[0] == '-' && a != "-") { eprintf("awk: unknown option %s ignored\n", a.c_str()); continue; }
        break;
    }
    if (!have_prog) {
        if (i >= argc) { eprintf("usage: awk [-F fs][-v var=value][prog | -f progfile][file ...]\n"); return 2; }
        prog = argv[i++];
    }
    Parser p(prog);
    if (!p.program()) { eprintf("awk: %s\n", p.err.c_str()); return 2; }
    Awk a;
    a.P = &p;
    auto &g = a.globals;
    if (fs == "t") fs = "\t";
    g["FS"] = Val::str(util::unescape(fs));
    g["OFS"] = Val::str(" ");
    g["ORS"] = Val::str("\n");
    g["RS"] = Val::str("\n");
    g["NR"] = Val::num(0);
    g["FNR"] = Val::num(0);
    g["SUBSEP"] = Val::str("\x1c");
    g["CONVFMT"] = Val::str("%.6g");
    g["OFMT"] = Val::str("%.6g");
    g["RSTART"] = Val::num(0);
    g["RLENGTH"] = Val::num(-1);
    g["FILENAME"] = Val::str("");
    auto env = a.arr("ENVIRON");
    for (auto &e : os::self()->env) {
        size_t eq = e.find('=');
        if (eq != std::string::npos) env->m[e.substr(0, eq)] = Val::strnum(e.substr(eq + 1));
    }
    auto av = a.arr("ARGV");
    av->m["0"] = Val::str("awk");
    int n = 1;
    for (; i < argc; i++) av->m[std::to_string(n++)] = Val::strnum(argv[i]);
    g["ARGC"] = Val::num(n);
    for (auto &kv : assigns) g[kv.first] = Val::strnum(kv.second);
    a.rand_seed = 0;
    return a.run();
}
DCMD_ALIAS(gawk_, "gawk", cmd_awk, 24, "pattern scanning and processing language")
DCMD_ALIAS(mawk_, "mawk", cmd_awk, 24, "pattern scanning and processing language")
