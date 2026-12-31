// The shell's lexer and recursive-descent parser (POSIX shell grammar + bash extensions).
#include "shell.h"
#include <string.h>
#include <ctype.h>

namespace sh {

namespace {

enum TT { T_WORD, T_OP, T_NL, T_EOF };

struct Tok {
    TT t = T_EOF;
    std::string s;     // raw text
    size_t start = 0, end = 0;
    int fd = -1;       // IO_NUMBER prefix for redirection operators
    bool quoted = false;
};

struct PendingDoc { Node *n; size_t idx; };

static const char *const OPS[] = {";;&", "&>>", "<<<", "<<-", "&&", "||", ";;", ";&", "|&", "&>", "<<", "<>", "<&", ">>", ">&", ">|",
                                  "|", "&", ";", "(", ")", "<", ">", nullptr};

struct Parser {
    Shell &sh;
    std::string &s;
    size_t i;
    int line;
    bool incomplete = false;
    std::string err;
    Tok tok;
    bool have = false;
    std::vector<PendingDoc> docs;
    bool cmd_pos = true;   // the next word may be a reserved word / alias
    int alias_depth = 0;
    std::string last_alias;
    bool alias_next = false;   // alias value ended in a space

    Parser(Shell &shell, std::string &src, size_t pos, int ln) : sh(shell), s(src), i(pos), line(ln) {}

    bool fail(const std::string &m)
    {
        if (err.empty() && !incomplete) err = m;
        return false;
    }

    // ---- scanning helpers: return the index just past the construct, or npos when the input ended
    size_t skip_squote(size_t k)   // k at the opening '
    {
        size_t e = s.find('\'', k + 1);
        return e == std::string::npos ? e : e + 1;
    }
    size_t skip_ansi(size_t k)   // k at $'
    {
        for (size_t j = k + 2; j < s.size(); j++) {
            if (s[j] == '\\') { j++; continue; }
            if (s[j] == '\'') return j + 1;
        }
        return std::string::npos;
    }
    size_t skip_dquote(size_t k)
    {
        for (size_t j = k + 1; j < s.size(); j++) {
            char c = s[j];
            if (c == '\\') { j++; continue; }
            if (c == '"') return j + 1;
            if (c == '`') { size_t e = skip_bq(j); if (e == std::string::npos) return e; j = e - 1; continue; }
            if (c == '$' && j + 1 < s.size() && (s[j + 1] == '(' || s[j + 1] == '{')) {
                size_t e = s[j + 1] == '(' ? skip_paren(j + 1) : skip_brace(j + 1);
                if (e == std::string::npos) return e;
                j = e - 1;
            }
        }
        return std::string::npos;
    }
    size_t skip_bq(size_t k)
    {
        for (size_t j = k + 1; j < s.size(); j++) {
            if (s[j] == '\\') { j++; continue; }
            if (s[j] == '`') return j + 1;
        }
        return std::string::npos;
    }
    // k at '(' ; finds the matching ')' (quotes, nested $(), case patterns approximated)
    size_t skip_paren(size_t k)
    {
        int depth = 0;
        for (size_t j = k; j < s.size(); j++) {
            char c = s[j];
            if (c == '\\') { j++; continue; }
            if (c == '\'') { size_t e = skip_squote(j); if (e == std::string::npos) return e; j = e - 1; continue; }
            if (c == '"') { size_t e = skip_dquote(j); if (e == std::string::npos) return e; j = e - 1; continue; }
            if (c == '`') { size_t e = skip_bq(j); if (e == std::string::npos) return e; j = e - 1; continue; }
            if (c == '#' && j > k && (isspace((unsigned char)s[j - 1]))) {
                size_t e = s.find('\n', j);
                if (e == std::string::npos) return e;
                j = e;
                continue;
            }
            if (c == '(') depth++;
            else if (c == ')') {
                if (--depth == 0) return j + 1;
            }
        }
        return std::string::npos;
    }
    size_t skip_brace(size_t k)   // k at '{' of ${
    {
        int depth = 0;
        for (size_t j = k; j < s.size(); j++) {
            char c = s[j];
            if (c == '\\') { j++; continue; }
            if (c == '\'') { size_t e = skip_squote(j); if (e == std::string::npos) return e; j = e - 1; continue; }
            if (c == '"') { size_t e = skip_dquote(j); if (e == std::string::npos) return e; j = e - 1; continue; }
            if (c == '$' && j + 1 < s.size() && s[j + 1] == '(') { size_t e = skip_paren(j + 1); if (e == std::string::npos) return e; j = e - 1; continue; }
            if (c == '{') depth++;
            else if (c == '}') {
                if (--depth == 0) return j + 1;
            }
        }
        return std::string::npos;
    }

    static bool meta(char c) { return c == ' ' || c == '\t' || c == '\n' || c == ';' || c == '&' || c == '|' || c == '<' || c == '>' || c == '(' || c == ')'; }

    // Read a word starting at i. Returns false on incomplete input.
    bool read_word(Tok &t)
    {
        size_t st = i;
        bool q = false;
        while (i < s.size()) {
            char c = s[i];
            if (c == '\\') {
                if (i + 1 >= s.size()) { incomplete = true; return false; }
                if (s[i + 1] == '\n') { s.erase(i, 2); line++; continue; }
                i += 2;
                q = true;
                continue;
            }
            if (c == '\'') {
                size_t e = skip_squote(i);
                if (e == std::string::npos) { incomplete = true; return false; }
                for (size_t k = i; k < e; k++) if (s[k] == '\n') line++;
                i = e;
                q = true;
                continue;
            }
            if (c == '"') {
                size_t e = skip_dquote(i);
                if (e == std::string::npos) { incomplete = true; return false; }
                for (size_t k = i; k < e; k++) if (s[k] == '\n') line++;
                i = e;
                q = true;
                continue;
            }
            if (c == '`') {
                size_t e = skip_bq(i);
                if (e == std::string::npos) { incomplete = true; return false; }
                i = e;
                continue;
            }
            if (c == '$' && i + 1 < s.size()) {
                char d = s[i + 1];
                size_t e = std::string::npos;
                bool handled = true;
                if (d == '(') e = skip_paren(i + 1);
                else if (d == '{') e = skip_brace(i + 1);
                else if (d == '\'') { e = skip_ansi(i); q = true; }
                else if (d == '"') { e = skip_dquote(i + 1); q = true; }
                else handled = false;
                if (handled) {
                    if (e == std::string::npos) { incomplete = true; return false; }
                    for (size_t k = i; k < e; k++) if (s[k] == '\n') line++;
                    i = e;
                    continue;
                }
            }
            if ((c == '<' || c == '>') && i == st && i + 1 < s.size() && s[i + 1] == '(') {
                size_t e = skip_paren(i + 1);
                if (e == std::string::npos) { incomplete = true; return false; }
                i = e;
                continue;
            }
            if (c == '(' && i > st && s[i - 1] == '=') {
                // NAME=( array ) assignment
                std::string pre = s.substr(st, i - st - 1);
                if (!pre.empty() && pre.back() == '+') pre.pop_back();
                if (valid_name(pre) || (pre.find('[') != std::string::npos && valid_name(pre.substr(0, pre.find('['))))) {
                    size_t e = skip_paren(i);
                    if (e == std::string::npos) { incomplete = true; return false; }
                    for (size_t k = i; k < e; k++) if (s[k] == '\n') line++;
                    i = e;
                    continue;
                }
            }
            if (c == '(' && i > st && (s[i - 1] == '@' || s[i - 1] == '!' || s[i - 1] == '+' || s[i - 1] == '*' || s[i - 1] == '?') && sh.s_extglob) {
                size_t e = skip_paren(i);
                if (e == std::string::npos) { incomplete = true; return false; }
                i = e;
                continue;
            }
            if (meta(c)) break;
            i++;
        }
        t.t = T_WORD;
        t.s = s.substr(st, i - st);
        t.start = st;
        t.end = i;
        t.quoted = q;
        return true;
    }

    void read_heredocs()
    {
        for (auto &pd : docs) {
            Redir &r = pd.n->redirs[pd.idx];
            std::string delim;
            bool quoted = false;
            for (size_t k = 0; k < r.word.size(); k++) {
                char c = r.word[k];
                if (c == '\'' || c == '"') { quoted = true; continue; }
                if (c == '\\' && k + 1 < r.word.size()) { quoted = true; delim += r.word[++k]; continue; }
                delim += c;
            }
            r.expand_body = !quoted;
            std::string body;
            bool found = false;
            while (i < s.size()) {
                size_t e = s.find('\n', i);
                bool last = e == std::string::npos;
                std::string ln = s.substr(i, last ? std::string::npos : e - i);
                i = last ? s.size() : e + 1;
                line++;
                std::string cmp = ln;
                if (r.strip_tabs) {
                    size_t k = 0;
                    while (k < cmp.size() && cmp[k] == '\t') k++;
                    cmp = cmp.substr(k);
                    ln = cmp;
                }
                if (cmp == delim) { found = true; break; }
                body += ln + "\n";
                if (last) break;
            }
            if (!found) incomplete = true;
            r.body = body;
        }
        docs.clear();
    }

    bool lex(Tok &t)
    {
        t = Tok();
        for (;;) {
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
            if (i + 1 < s.size() && s[i] == '\\' && s[i + 1] == '\n') { s.erase(i, 2); line++; continue; }
            if (i < s.size() && s[i] == '#') {
                while (i < s.size() && s[i] != '\n') i++;
                continue;
            }
            break;
        }
        t.start = i;
        if (i >= s.size()) { t.t = T_EOF; t.end = i; return true; }
        if (s[i] == '\n') {
            i++;
            t.t = T_NL;
            t.s = "\n";
            t.end = i;
            return true;
        }
        // IO_NUMBER: digits directly before < or >
        size_t k = i;
        while (k < s.size() && isdigit((unsigned char)s[k])) k++;
        if (k > i && k < s.size() && (s[k] == '<' || s[k] == '>')) {
            int fd = atoi(s.substr(i, k - i).c_str());
            i = k;
            if (!lex(t)) return false;
            t.fd = fd;
            return true;
        }
        for (int o = 0; OPS[o]; o++) {
            size_t n = strlen(OPS[o]);
            if (!s.compare(i, n, OPS[o])) {
                // <( and >( start a process substitution word
                if ((OPS[o][0] == '<' || OPS[o][0] == '>') && n == 1 && i + 1 < s.size() && s[i + 1] == '(') break;
                t.t = T_OP;
                t.s = OPS[o];
                i += n;
                t.end = i;
                return true;
            }
        }
        return read_word(t);
    }

    Tok &peek()
    {
        if (!have) {
            if (!lex(tok)) { tok.t = T_EOF; tok.s.clear(); }
            have = true;
        }
        return tok;
    }
    Tok next()
    {
        Tok t = peek();
        have = false;
        if (t.t == T_NL) {
            line++;
            if (!docs.empty()) read_heredocs();
        }
        return t;
    }
    // Re-lex from a position (after alias splicing).
    void rewind(size_t pos)
    {
        i = pos;
        have = false;
    }

    bool is_op(const char *o) { Tok &t = peek(); return t.t == T_OP && t.s == o; }
    bool is_word(const char *w) { Tok &t = peek(); return t.t == T_WORD && !t.quoted && t.s == w; }
    bool at_reserved()
    {
        Tok &t = peek();
        if (t.t != T_WORD || t.quoted) return false;
        static const char *const R[] = {"then", "else", "elif", "fi", "do", "done", "esac", "}", "in", nullptr};
        for (int k = 0; R[k]; k++)
            if (t.s == R[k]) return true;
        return false;
    }
    void linebreak()
    {
        while (peek().t == T_NL) next();
    }
    bool expect_word(const char *w)
    {
        linebreak();
        if (!is_word(w)) {
            if (peek().t == T_EOF) { incomplete = true; return false; }
            return fail(std::string("syntax error near unexpected token `") + (peek().t == T_NL ? "newline" : peek().s) + "'");
        }
        next();
        return true;
    }
    bool unexpected()
    {
        Tok &t = peek();
        if (t.t == T_EOF) { incomplete = true; return false; }
        return fail(std::string("syntax error near unexpected token `") + (t.t == T_NL ? "newline" : t.s) + "'");
    }

    // ---- grammar
    // list of and-ors until a reserved terminator / ')' / EOF
    NodeP parse_list(bool top = false)
    {
        auto n = std::make_shared<Node>(LIST);
        n->line = line;
        for (;;) {
            linebreak();
            Tok &t = peek();
            if (t.t == T_EOF) break;
            if (t.t == T_OP && (t.s == ")" || t.s == ";;" || t.s == ";&" || t.s == ";;&")) break;
            if (at_reserved()) break;
            NodeP a = parse_and_or();
            if (!a) return nullptr;
            Tok &sep = peek();
            if (sep.t == T_OP && sep.s == "&") {
                next();
                auto as = std::make_shared<Node>(ASYNC);
                as->kids.push_back(a);
                as->src = a->src;
                a = as;
            } else if (sep.t == T_OP && sep.s == ";") {
                next();
            } else if (sep.t == T_NL) {
                next();
            } else if (sep.t == T_EOF || (sep.t == T_OP && (sep.s == ")" || sep.s == ";;" || sep.s == ";&" || sep.s == ";;&")) || at_reserved()) {
            } else {
                n->kids.push_back(a);
                unexpected();
                return nullptr;
            }
            n->kids.push_back(a);
            (void)top;
        }
        return n;
    }

    NodeP parse_and_or()
    {
        size_t st = peek().start;
        NodeP left = parse_pipeline();
        if (!left) return nullptr;
        for (;;) {
            Tok &t = peek();
            if (t.t == T_OP && (t.s == "&&" || t.s == "||")) {
                bool isand = t.s == "&&";
                next();
                linebreak();
                NodeP right = parse_pipeline();
                if (!right) { if (!incomplete && err.empty()) unexpected(); return nullptr; }
                auto n = std::make_shared<Node>(isand ? AND : OR);
                n->kids = {left, right};
                left = n;
            } else break;
        }
        left->src = util_trim(s.substr(st, (have ? tok.start : i) - st));
        return left;
    }

    static std::string util_trim(const std::string &x)
    {
        size_t a = 0, b = x.size();
        while (a < b && isspace((unsigned char)x[a])) a++;
        while (b > a && (isspace((unsigned char)x[b - 1]) || x[b - 1] == ';' || x[b - 1] == '&')) b--;
        return x.substr(a, b - a);
    }

    NodeP parse_pipeline()
    {
        bool timed = false, neg = false;
        size_t st = peek().start;
        if (is_word("time")) { next(); timed = true; }
        while (is_word("!")) { next(); neg = !neg; }
        cmd_pos = true;
        NodeP first = parse_command();
        if (!first) return nullptr;
        NodeP p = first;
        if (is_op("|") || is_op("|&")) {
            p = std::make_shared<Node>(PIPE);
            p->kids.push_back(first);
            while (is_op("|") || is_op("|&")) {
                p->stage_err.push_back(peek().s == "|&");
                next();
                linebreak();
                cmd_pos = true;
                NodeP c = parse_command();
                if (!c) { if (!incomplete && err.empty()) unexpected(); return nullptr; }
                p->kids.push_back(c);
            }
        }
        p->src = util_trim(s.substr(st, (have ? tok.start : i) - st));
        if (neg) {
            auto n = std::make_shared<Node>(NOT);
            n->kids.push_back(p);
            n->src = p->src;
            p = n;
        }
        if (timed) {
            auto n = std::make_shared<Node>(TIMED);
            n->kids.push_back(p);
            n->src = p->src;
            p = n;
        }
        return p;
    }

    bool parse_redir(Node *n)
    {
        Tok t = next();
        Redir r;
        r.fd = t.fd;
        const std::string &o = t.s;
        if (o == "<") r.type = Redir::IN;
        else if (o == ">") r.type = Redir::OUT;
        else if (o == ">>") r.type = Redir::APPEND;
        else if (o == ">|") r.type = Redir::CLOBBER;
        else if (o == "<&") r.type = Redir::DUPIN;
        else if (o == ">&") r.type = Redir::DUPOUT;
        else if (o == "<>") r.type = Redir::RDWR;
        else if (o == "<<" || o == "<<-") { r.type = Redir::HEREDOC; r.strip_tabs = o == "<<-"; }
        else if (o == "<<<") r.type = Redir::HERESTR;
        else if (o == "&>") r.type = Redir::OUTERR;
        else if (o == "&>>") r.type = Redir::APPENDERR;
        else return fail("syntax error near unexpected token `" + o + "'");
        Tok &w = peek();
        if (w.t != T_WORD) return unexpected();
        r.word = next().s;
        n->redirs.push_back(r);
        if (r.type == Redir::HEREDOC) docs.push_back({n, n->redirs.size() - 1});
        return true;
    }

    static bool is_redir_op(const Tok &t)
    {
        if (t.t != T_OP) return false;
        static const char *const R[] = {"<", ">", ">>", ">|", "<&", ">&", "<>", "<<", "<<-", "<<<", "&>", "&>>", nullptr};
        for (int k = 0; R[k]; k++)
            if (t.s == R[k]) return true;
        return false;
    }

    bool redirs_after(Node *n)
    {
        while (is_redir_op(peek()))
            if (!parse_redir(n)) return false;
        return true;
    }

    // alias expansion of the word at the current token
    bool try_alias()
    {
        if (!sh.s_expand_aliases) return false;
        Tok &t = peek();
        if (t.t != T_WORD || t.quoted || alias_depth > 16) return false;
        auto it = sh.aliases.find(t.s);
        if (it == sh.aliases.end() || t.s == last_alias) return false;
        std::string val = it->second;
        last_alias = t.s;
        size_t st = t.start;
        s.replace(st, t.end - st, val);
        rewind(st);
        alias_depth++;
        alias_next = !val.empty() && (val.back() == ' ' || val.back() == '\t');
        return true;
    }

    NodeP parse_command()
    {
        last_alias.clear();
        alias_depth = 0;
        while (try_alias()) {}
        Tok &t = peek();
        if (t.t == T_EOF) { incomplete = true; return nullptr; }
        NodeP n;
        if (t.t == T_WORD && !t.quoted) {
            const std::string &w = t.s;
            if (w == "if") n = parse_if();
            else if (w == "while" || w == "until") n = parse_while(w == "until");
            else if (w == "for") n = parse_for();
            else if (w == "case") n = parse_case();
            else if (w == "{") n = parse_group();
            else if (w == "[[") n = parse_cond();
            else if (w == "function") n = parse_function(true);
            else if (w == "select") return fail("select: not supported"), nullptr;
            else if (at_reserved()) { unexpected(); return nullptr; }
            if (n) {
                if (!redirs_after(n.get())) return nullptr;
                return n;
            }
            if (!err.empty() || incomplete) return nullptr;
        }
        if (t.t == T_OP && t.s == "(") {
            // (( arithmetic )) or ( subshell )
            if (t.start + 1 < s.size() && s[t.start + 1] == '(') {
                size_t e = find_dparen(t.start);
                if (e == std::string::npos) { incomplete = true; return nullptr; }
                if (e != std::string::npos + 1) {
                    n = std::make_shared<Node>(ARITH);
                    n->text = s.substr(t.start + 2, e - t.start - 4);
                    n->line = line;
                    rewind(e);
                    if (!redirs_after(n.get())) return nullptr;
                    return n;
                }
            }
            next();
            NodeP body = parse_list();
            if (!body) return nullptr;
            if (!is_op(")")) { unexpected(); return nullptr; }
            next();
            n = std::make_shared<Node>(SUBSHELL);
            n->kids.push_back(body);
            if (!redirs_after(n.get())) return nullptr;
            return n;
        }
        return parse_simple();
    }

    // at "((": the index after the matching "))", npos+1 if it is really "( (" nesting
    size_t find_dparen(size_t k)
    {
        int depth = 0;
        for (size_t j = k; j < s.size(); j++) {
            char c = s[j];
            if (c == '\\') { j++; continue; }
            if (c == '\'' || c == '"') {
                size_t e = c == '\'' ? skip_squote(j) : skip_dquote(j);
                if (e == std::string::npos) return e;
                j = e - 1;
                continue;
            }
            if (c == '(') depth++;
            else if (c == ')') {
                depth--;
                if (depth == 1 && j + 1 < s.size() && s[j + 1] == ')') return j + 2;
                if (depth == 1) return std::string::npos + 1;   // "( (...) ...": nested subshells
                if (depth < 1) return std::string::npos + 1;
            } else if (c == '\n' && depth == 2) {
            }
        }
        return std::string::npos;
    }

    NodeP parse_simple()
    {
        auto n = std::make_shared<Node>(SIMPLE);
        n->line = line;
        size_t st = peek().start;
        for (;;) {
            Tok &t = peek();
            if (is_redir_op(t)) {
                if (!parse_redir(n.get())) return nullptr;
                continue;
            }
            if (t.t != T_WORD) break;
            if (n->words.empty()) {
                size_t eq = t.s.find('=');
                if (eq != std::string::npos && eq > 0 && !t.s.empty()) {
                    std::string nm = t.s.substr(0, eq);
                    if (nm.back() == '+') nm.pop_back();
                    size_t br = nm.find('[');
                    if (valid_name(br == std::string::npos ? nm : nm.substr(0, br))) {
                        n->assigns.push_back(next().s);
                        if (alias_next) { last_alias.clear(); while (try_alias()) {} }
                        continue;
                    }
                }
                if (!n->assigns.empty()) {
                    // an alias may follow assignments
                    last_alias.clear();
                    while (try_alias()) {}
                    if (peek().t != T_WORD) continue;
                }
            }
            Tok w = next();
            if (n->words.empty() && peek().t == T_OP && peek().s == "(" && n->assigns.empty() && valid_fname(w.s)) {
                // name () compound
                next();
                if (!is_op(")")) { unexpected(); return nullptr; }
                next();
                return parse_funcbody(w.s, st);
            }
            n->words.push_back(w.s);
            if (n->words.size() == 1 && alias_next) {
                alias_next = false;
                last_alias.clear();
                while (try_alias()) {}
            }
            if (n->words.size() == 1 && w.s == "[[") {}
        }
        if (n->words.empty() && n->assigns.empty() && n->redirs.empty()) {
            unexpected();
            return nullptr;
        }
        n->src = util_trim(s.substr(st, (have ? tok.start : i) - st));
        return n;
    }

    static bool valid_fname(const std::string &w)
    {
        if (w.empty()) return false;
        for (char c : w)
            if (c == '\'' || c == '"' || c == '$' || c == '`' || c == '=' || c == '\\' || c == '/') return false;
        return true;
    }

    NodeP parse_funcbody(const std::string &name, size_t st)
    {
        linebreak();
        cmd_pos = true;
        NodeP body = parse_command();
        if (!body) { if (!incomplete && err.empty()) unexpected(); return nullptr; }
        auto f = std::make_shared<Node>(FUNCDEF);
        f->name = name;
        f->kids.push_back(body);
        f->text = s.substr(st, (have ? tok.start : i) - st);
        f->src = f->text;
        return f;
    }

    NodeP parse_function(bool kw)
    {
        size_t st = peek().start;
        next();   // function
        Tok &t = peek();
        if (t.t != T_WORD) { unexpected(); return nullptr; }
        std::string name = next().s;
        if (is_op("(")) {
            next();
            if (!is_op(")")) { unexpected(); return nullptr; }
            next();
        }
        (void)kw;
        return parse_funcbody(name, st);
    }

    NodeP parse_group()
    {
        next();   // {
        NodeP body = parse_list();
        if (!body) return nullptr;
        if (!expect_word("}")) return nullptr;
        auto n = std::make_shared<Node>(GROUP);
        n->kids.push_back(body);
        return n;
    }

    NodeP parse_if()
    {
        next();   // if
        auto n = std::make_shared<Node>(IF);
        n->line = line;
        for (;;) {
            NodeP cond = parse_list();
            if (!cond) return nullptr;
            if (!expect_word("then")) return nullptr;
            NodeP body = parse_list();
            if (!body) return nullptr;
            n->kids.push_back(cond);
            n->kids.push_back(body);
            linebreak();
            if (is_word("elif")) { next(); continue; }
            if (is_word("else")) {
                next();
                NodeP e = parse_list();
                if (!e) return nullptr;
                n->kids.push_back(e);
            }
            if (!expect_word("fi")) return nullptr;
            return n;
        }
    }

    NodeP parse_while(bool until)
    {
        next();
        auto n = std::make_shared<Node>(until ? UNTIL : WHILE);
        n->line = line;
        NodeP cond = parse_list();
        if (!cond) return nullptr;
        if (!expect_word("do")) return nullptr;
        NodeP body = parse_list();
        if (!body) return nullptr;
        if (!expect_word("done")) return nullptr;
        n->kids = {cond, body};
        return n;
    }

    NodeP parse_for()
    {
        next();   // for
        auto n = std::make_shared<Node>(FOR);
        n->line = line;
        Tok &t = peek();
        if (t.t == T_OP && t.s == "(" && t.start + 1 < s.size() && s[t.start + 1] == '(') {
            size_t e = find_dparen(t.start);
            if (e == std::string::npos) { incomplete = true; return nullptr; }
            n->t = ARITHFOR;
            n->text = s.substr(t.start + 2, e - t.start - 4);
            rewind(e);
            if (is_op(";")) next();
            linebreak();
            NodeP body;
            if (is_word("{")) body = parse_group();
            else {
                if (!expect_word("do")) return nullptr;
                body = parse_list();
                if (!body) return nullptr;
                if (!expect_word("done")) return nullptr;
            }
            if (!body) return nullptr;
            n->kids.push_back(body);
            return n;
        }
        if (t.t != T_WORD) { unexpected(); return nullptr; }
        n->name = next().s;
        if (!valid_name(n->name)) return fail("`" + n->name + "': not a valid identifier"), nullptr;
        linebreak();
        if (is_word("in")) {
            next();
            n->has_list = true;
            while (peek().t == T_WORD) n->words.push_back(next().s);
            if (is_op(";")) next();
            else if (peek().t == T_NL) next();
            else if (peek().t == T_EOF) { incomplete = true; return nullptr; }
            else { unexpected(); return nullptr; }
        } else if (is_op(";")) next();
        linebreak();
        NodeP body;
        if (is_word("{")) body = parse_group();
        else {
            if (!expect_word("do")) return nullptr;
            body = parse_list();
            if (!body) return nullptr;
            if (!expect_word("done")) return nullptr;
        }
        if (!body) return nullptr;
        n->kids.push_back(body);
        return n;
    }

    NodeP parse_case()
    {
        next();   // case
        auto n = std::make_shared<Node>(CASE);
        n->line = line;
        if (peek().t != T_WORD) { unexpected(); return nullptr; }
        n->name = next().s;   // the subject word (raw)
        linebreak();
        if (!expect_word("in")) return nullptr;
        for (;;) {
            linebreak();
            if (is_word("esac")) { next(); return n; }
            if (peek().t == T_EOF) { incomplete = true; return nullptr; }
            CaseItem it;
            if (is_op("(")) next();
            for (;;) {
                Tok &p = peek();
                if (p.t != T_WORD) { unexpected(); return nullptr; }
                it.patterns.push_back(next().s);
                if (is_op("|")) { next(); continue; }
                break;
            }
            if (!is_op(")")) { unexpected(); return nullptr; }
            next();
            it.body = parse_list();
            if (!it.body) return nullptr;
            linebreak();
            if (is_op(";;")) { next(); it.term = 0; }
            else if (is_op(";&")) { next(); it.term = 1; }
            else if (is_op(";;&")) { next(); it.term = 2; }
            else if (!is_word("esac")) { unexpected(); n->items.push_back(it); return nullptr; }
            n->items.push_back(it);
        }
    }

    // [[ expression ]]: raw tokens; operators stay as words
    NodeP parse_cond()
    {
        next();   // [[
        auto n = std::make_shared<Node>(COND);
        n->line = line;
        for (;;) {
            // skip blanks, allow newlines inside
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n')) { if (s[i] == '\n') line++; i++; }
            have = false;
            if (i >= s.size()) { incomplete = true; return nullptr; }
            if (!s.compare(i, 2, "]]") && (i + 2 >= s.size() || meta(s[i + 2]))) { i += 2; break; }
            // the right side of =~ is a regex: ( ) | are ordinary there
            if (!n->words.empty() && n->words.back() == "=~") {
                size_t st = i;
                int depth = 0;
                while (i < s.size()) {
                    char c = s[i];
                    if (c == '\\') { i += 2; continue; }
                    if (c == '\'' || c == '"') {
                        size_t e = c == '\'' ? skip_squote(i) : skip_dquote(i);
                        if (e == std::string::npos) { incomplete = true; return nullptr; }
                        i = e;
                        continue;
                    }
                    if (c == '(') depth++;
                    if (c == ')') { if (depth == 0) break; depth--; }
                    if ((c == ' ' || c == '\t' || c == '\n') && depth == 0) break;
                    if (depth == 0 && !s.compare(i, 2, "]]")) break;
                    if (depth == 0 && (!s.compare(i, 2, "&&") || !s.compare(i, 2, "||"))) break;
                    i++;
                }
                n->words.push_back(s.substr(st, i - st));
                continue;
            }
            // operators && || ( ) ! < >
            if (!s.compare(i, 2, "&&") || !s.compare(i, 2, "||")) { n->words.push_back(s.substr(i, 2)); i += 2; continue; }
            if (s[i] == '(' || s[i] == ')' || s[i] == '<' || s[i] == '>') { n->words.push_back(std::string(1, s[i])); i++; continue; }
            Tok w;
            if (!read_word(w)) return nullptr;
            if (w.s.empty()) { i++; continue; }
            n->words.push_back(w.s);
        }
        have = false;
        return n;
    }
};

}  // namespace

ParseStatus Shell::parse_one(std::string &src, size_t &pos, NodeP *out, std::string *err, int *line)
{
    Parser p(*this, src, pos, *line);
    // skip blank lines and comments
    for (;;) {
        Tok &t = p.peek();
        if (t.t == T_NL) { p.next(); continue; }
        if (t.t == T_EOF) {
            pos = p.i;
            *line = p.line;
            return P_EOF;
        }
        break;
    }
    // one complete command: an and-or list up to a newline (with ; and & separators)
    auto n = std::make_shared<Node>(LIST);
    n->line = p.line;
    for (;;) {
        Tok &t = p.peek();
        if (t.t == T_EOF) break;
        if (t.t == T_NL) { p.next(); break; }
        NodeP a = p.parse_and_or();
        if (!a) break;
        Tok &sep = p.peek();
        if (sep.t == T_OP && sep.s == "&") {
            p.next();
            auto as = std::make_shared<Node>(ASYNC);
            as->kids.push_back(a);
            as->src = a->src;
            a = as;
        } else if (sep.t == T_OP && sep.s == ";") {
            p.next();
        } else if (sep.t == T_NL || sep.t == T_EOF) {
        } else {
            p.unexpected();
            break;
        }
        n->kids.push_back(a);
    }
    if (p.incomplete) return P_INCOMPLETE;
    if (!p.err.empty()) {
        *err = p.err;
        // resynchronise after the bad line
        size_t e = src.find('\n', p.i > 0 ? p.i - 1 : 0);
        pos = e == std::string::npos ? src.size() : e + 1;
        *line = p.line + 1;
        return P_ERROR;
    }
    if (!p.docs.empty()) {
        // a here-document still waiting for the newline that starts its body
        p.read_heredocs();
        if (p.incomplete) return P_INCOMPLETE;
    }
    pos = p.have ? p.tok.start : p.i;
    *line = p.line;
    *out = n;
    return P_OK;
}

}  // namespace sh
