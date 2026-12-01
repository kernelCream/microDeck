// The editor's text: lines, cursor and selection, undo, and the commands VS Code has (auto-indent,
// closing brackets, comment toggling, moving lines, word selection, find). Plain C++: the PC tests
// run the same code as the Cardputer.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

enum Lang : uint8_t { LANG_TEXT, LANG_LUA, LANG_MD };

struct Pos {
    int line = 0, col = 0;
    Pos() {}
    Pos(int l, int c) : line(l), col(c) {}
};
inline bool operator==(Pos a, Pos b) { return a.line == b.line && a.col == b.col; }
inline bool operator!=(Pos a, Pos b) { return !(a == b); }
inline bool operator<(Pos a, Pos b) { return a.line < b.line || (a.line == b.line && a.col < b.col); }
inline bool operator<=(Pos a, Pos b) { return !(b < a); }

struct Edit {
    Pos at;                      // where the change starts
    std::string removed, inserted;
    Pos cur0, anc0;              // the cursor and anchor before
    bool sel0;
    Pos cur1;                    // the cursor after
    uint32_t group;              // edits of one group undo together
};

struct Outline { int line; std::string name; uint8_t kind; };   // kind: 0 function, 1 local function, 2 method

class Buffer {
public:
    std::vector<std::string> L{std::string()};
    std::string path, name;      // path empty: not saved anywhere yet
    Lang lang = LANG_TEXT;
    bool dirty = false, readonly = false;
    Pos cur, anc;                // the cursor, and where the selection started
    bool sel = false;
    int want = -1;               // the column up/down tries to keep
    int top = 0, hs = 0;         // scrolled to
    uint32_t version = 0;        // every change bumps it
    int indent = 2;              // spaces per level
    // what Lua thinks of it (filled by the checker or a run)
    int err_line = -1, err_c0 = 0, err_c1 = 0;
    std::string err_msg;
    bool err_runtime = false;

    // ---- contents
    void set_text(const std::string &s);
    std::string text() const;
    std::string get(Pos a, Pos b) const;
    int lines() const { return (int)L.size(); }
    const std::string &line(int i) const { return L[i]; }
    void clamp(Pos &p) const;

    // ---- changes (undoable)
    void replace(Pos a, Pos b, const std::string &s, bool coalesce = false);
    bool undo();
    bool redo();
    void break_group() { coalescing = false; }
    int hold = 0;                // >0: every change joins the group open now (one undo step)
    uint32_t group = 0;
    bool coalescing = false;
    void mark_saved() { dirty = false; saved_depth = (int)U.size(); }

    // ---- selection
    bool has_sel() const { return sel && cur != anc; }
    void range(Pos &a, Pos &b) const;   // the selection in order (or the cursor twice)
    void move_to(Pos p, bool extend);
    void select_all();
    std::string selected() const;

    // ---- the editing commands
    void type(const std::string &s);            // typed text: closes brackets and quotes, steps over closers, de-indents "end"
    void newline();                             // with the indent it should have
    void backspace();
    void del();
    void tab(bool shift);                       // indent (a selection: each line), or out
    void toggle_comment();
    void move_lines(int dir);                   // Alt+Up/Down
    void copy_lines(int dir);                   // Shift+Alt+Up/Down
    void delete_line();
    int format();                               // re-indent a Lua file by its blocks (Shift+Alt+F); returns lines changed
    std::string cut_or_copy(bool cut, bool *whole_line);   // no selection: the whole line, like VS Code
    void paste(const std::string &s, bool whole_line);
    void word_left(bool extend);
    void word_right(bool extend);
    void home(bool extend);                     // first non-blank, then column 0
    void end(bool extend);
    void up(int n, bool extend);
    void down(int n, bool extend);
    void left(bool extend);
    void right(bool extend);
    bool select_word_or_next();                 // Ctrl+D
    std::string word_at(Pos p, int *c0 = nullptr, int *c1 = nullptr) const;
    // find: the next match from (and including/excluding) p, wrapping. Returns false if none.
    bool find(const std::string &q, Pos from, bool forward, bool match_case, Pos *a, Pos *b) const;
    int count(const std::string &q, bool match_case) const;
    int replace_all(const std::string &q, const std::string &with, bool match_case);

    // ---- what the view needs
    void lex_styles(int line, uint8_t *styles);  // one style per character of the line
    bool bracket_pair(Pos *a, Pos *b);           // the bracket at the cursor and its partner
    int indent_of(int line) const;               // leading spaces
    int guide_indent(int line) const;            // the indent guides to draw on a line (blank lines: the block's)
    void outline(std::vector<Outline> &out) const;
    void scroll_to_cursor(int rows, int cols);
    void words(std::vector<std::string> &out, const std::string &skip) const;   // identifiers, for completion

private:
    std::vector<Edit> U, R;
    int saved_depth = 0;
    std::vector<uint8_t> lstate;    // the lexer's state at the start of each line
    int lstate_ok = 0;              // valid up to this line
    Pos raw_insert(Pos at, const std::string &s);
    void raw_erase(Pos a, Pos b);
    void touched(int line);
    uint8_t state_at(int line);
    int find_in(const std::string &hay, const std::string &q, int from, bool fwd, bool mc) const;
};

// the Lua (and Markdown) colouring of one line; returns the state the next line starts in
uint8_t lex_line(Lang lang, const char *s, int n, uint8_t state, uint8_t *styles);
bool is_ident_char(char c);
