// The document: paragraphs of Windows-1252 text with runs of character formatting, a paragraph
// style and direct paragraph formatting each, Writer's default styles, tables (a table is a block
// of consecutive paragraphs, one per cell, row by row), the page, and undo.
// Units: twips (1/20 pt) for lengths, half-points for font sizes.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>
#include <functional>

// ---------------------------------------------------------------- character formatting
enum : uint16_t {
    CA_FAM = 1, CA_SIZE = 2, CA_BOLD = 4, CA_ITALIC = 8, CA_UNDER = 16, CA_STRIKE = 32,
    CA_POS = 64, CA_COLOR = 128, CA_HILITE = 256, CA_CAPS = 512,
};
enum : uint8_t { POS_NORMAL = 0, POS_SUPER = 1, POS_SUB = 2 };
struct CharAttr {
    uint16_t mask = 0;          // which of these are set directly
    uint8_t fam = 0, pos = 0, under = 0, caps = 0;   // under: 0 none 1 single 2 double; caps: 1 upper
    bool bold = false, italic = false, strike = false;
    uint16_t size = 24;         // half-points
    uint32_t color = 0, hilite = 0;   // RGB
    bool operator==(const CharAttr &o) const;
};
// resolved: everything set
struct CharFmt { uint8_t fam, pos, under, caps; bool bold, italic, strike; uint16_t size; uint32_t color; int32_t hilite; };   // hilite -1: none

// every distinct direct formatting, numbered (0 is none); shared by all documents and the clipboard
namespace attrs {
uint16_t intern(const CharAttr &a);
const CharAttr &get(uint16_t id);
}

// ---------------------------------------------------------------- paragraph formatting
enum : uint16_t {
    PA_ALIGN = 1, PA_INDL = 2, PA_INDR = 4, PA_INDF = 8, PA_BEFORE = 16, PA_AFTER = 32, PA_LINE = 64,
    PA_LIST = 128, PA_BREAK = 256, PA_KEEP = 512,
};
enum : uint8_t { AL_LEFT = 0, AL_CENTER = 1, AL_RIGHT = 2, AL_JUSTIFY = 3 };
enum : uint8_t { LS_NONE = 0, LS_BULLET = 1, LS_NUMBER = 2 };
struct ParaAttr {
    uint16_t mask = 0;
    uint8_t align = 0, list = 0, level = 0;
    bool brk = false, keep = false;     // page break before; keep with the next paragraph
    int16_t ind_l = 0, ind_r = 0, ind_f = 0;
    int16_t before = 0, after = 0;
    uint16_t line = 100;                // line spacing, percent
    bool operator==(const ParaAttr &o) const;
};
struct ParaFmt { uint8_t align, list, level; bool brk, keep; int ind_l, ind_r, ind_f, before, after, line; };

// ---------------------------------------------------------------- styles (Writer's defaults)
enum : uint8_t {
    S_DEFAULT, S_BODY, S_TITLE, S_SUBTITLE, S_H1, S_H2, S_H3, S_H4, S_QUOTE, S_PRE, S_CAPTION, S_HEADER, S_FOOTER, S_TABLE, S_COUNT
};
struct Style {
    const char *name;       // what Writer calls it
    const char *odt;        // its name in an .odt
    const char *docx;       // its id in a .docx
    uint8_t fam; uint16_t size; bool bold, italic; uint32_t color;
    uint8_t align; int16_t before, after; uint16_t line; int16_t ind_l, ind_r;
    bool keep; uint8_t outline; uint8_t next;
};
extern const Style STYLES[S_COUNT];
int style_by_name(const char *s);      // any of the three names, -1 if none

// ---------------------------------------------------------------- the paragraph
struct Run { uint16_t len, attr; };
struct Line {                           // laid out (layout.cpp)
    int start, end;                     // bytes of the paragraph
    int x;                              // where it starts, twips from the paragraph's left edge
    int width;                          // its content's width
    int asc, desc, h;                   // twips; h includes the line spacing
    int y;                              // top, from the paragraph's top
    float extra;                        // added to every space (justified)
    int pg, py;                         // placed: the page, and the top within the page's body (web: from the top)
};
// a picture in the text (Academy: figures, formulas, words in other scripts): the character OBJ_CHAR
// stands for it; its size is in screen pixels (lay::obj_z turns them into twips)
const uint8_t OBJ_CHAR = 0x1A;
struct Obj { int off; uint32_t img; uint16_t w, h; int16_t depth; uint8_t mask; };   // depth: pixels below the baseline
struct Para {
    std::string t;                      // '\t' tab, '\n' line break, 0x01 page number, 0x02 page count, OBJ_CHAR a picture
    std::vector<Obj> objs;              // the pictures, by offset
    std::vector<Run> runs;              // cover t exactly
    uint8_t style = S_DEFAULT;
    ParaAttr pa;
    uint16_t tbl = 0;                   // a cell of table tbl (1..), 0 none
    // layout (not part of the content)
    mutable std::vector<Line> L;
    mutable int lw = -1;                // the width it was laid out for, -1: not yet
    mutable int h = 0;                  // height with the spacing
    mutable int top_sp = 0;             // the space before it that was used
    mutable int left = 0, box_w = 0;    // its box: from the text area's left edge, and its width
    mutable int num = 0;                // its number in a numbered list
    mutable int start_pg = 0, start_y = 0;   // where the flow stood before it
    mutable int row_h = 0;              // a table row's height (on the row's first cell)
    void drop_layout() const { L.clear(); lw = -1; }
    const Obj *obj_at(int off) const    // the picture at offset off
    {
        int lo = 0, hi = (int)objs.size() - 1;
        while (lo <= hi) { int m = (lo + hi) / 2; if (objs[m].off == off) return &objs[m]; if (objs[m].off < off) lo = m + 1; else hi = m - 1; }
        return nullptr;
    }
    uint16_t attr_at(int off) const;    // the formatting of the character at off (or before it at the end)
    uint16_t attr_before(int off) const;   // what typing at off takes
    void normalize();                   // merge equal runs, drop empty ones
};

struct Table { uint16_t id; uint8_t cols; std::vector<int> w; };   // w: column widths, twips

struct Page {
    int w = 11906, h = 16838;           // A4
    int ml = 1134, mr = 1134, mt = 1134, mb = 1134;   // 2 cm
    bool header = false, footer = false;
    std::string header_t, footer_t;     // one line each; 0x01 / 0x02 fields
    uint8_t header_al = AL_CENTER, footer_al = AL_CENTER;
};

struct Pos {
    int p = 0, o = 0;
    bool operator==(const Pos &b) const { return p == b.p && o == b.o; }
    bool operator!=(const Pos &b) const { return !(*this == b); }
    bool operator<(const Pos &b) const { return p < b.p || (p == b.p && o < b.o); }
    bool operator<=(const Pos &b) const { return !(b < *this); }
    bool operator>=(const Pos &b) const { return !(*this < b); }
    bool operator>(const Pos &b) const { return b < *this; }
};

struct Clip { std::vector<Para> paras; bool whole_last = false; };   // whole_last: ends with a paragraph break

struct Flow {                           // the layout's result (layout.cpp)
    bool web = false;
    int wrap = 0;                       // web: the width text wraps at
    int pages = 1;
    int body_top = 0, body_h = 0;       // the body area on a page
    int header_y = 0, footer_y = 0;     // their baselines' tops
    int web_h = 0;                      // web: the whole height
    uint32_t version = ~0u;
};

struct Meta { std::string title, subject, author, keywords; };

// ---------------------------------------------------------------- the document
struct Doc {
    std::vector<Para> P;
    std::vector<Table> tables;
    Page page;
    Meta meta;
    Flow F;
    Pos cur, anchor;                    // the cursor and the other end of the selection
    uint16_t typing = 0;                // the formatting for the next typed character
    bool typing_set = false;            // ... chosen on purpose (Ctrl+B with nothing selected)
    bool dirty = false;
    uint32_t version = 0;               // bumped by every change
    int changed_from = 0;               // the first paragraph that changed since the last layout

    Doc();
    void clear();
    bool has_sel() const { return cur != anchor; }
    Pos sel_a() const { return cur < anchor ? cur : anchor; }
    Pos sel_b() const { return cur < anchor ? anchor : cur; }
    void touch(int p);                  // paragraph p changed

    // resolving formatting
    CharFmt char_fmt(const Para &q, uint16_t attr) const;
    ParaFmt para_fmt(const Para &q) const;
    CharFmt char_at(Pos p) const;
    const Table *table_of(const Para &q) const;
    int table_start(int p) const;       // the first paragraph of the table p is in
    void cell_of(int p, int *row, int *col) const;

    // editing (each one undoable)
    void type(const std::string &s);    // at the cursor, replacing the selection, with autocorrect off
    void insert_text(Pos at, const std::string &s, uint16_t attr);
    void enter();                       // a new paragraph
    void line_break();
    void page_break();
    void backspace();
    void del();
    void erase(Pos a, Pos b);
    void erase_sel();
    void set_char(Pos a, Pos b, const std::function<void(CharAttr &)> &f);
    void set_char_sel(const std::function<void(CharAttr &)> &f);   // the selection, the word, or what comes next
    void clear_direct();                // Format > Clear Direct Formatting
    void set_para(const std::function<void(ParaAttr &)> &f);       // the paragraphs the selection touches
    void set_style(int s);
    void change_case(int how);          // 0 lower 1 upper 2 sentence 3 Title
    void insert_table(int rows, int cols);
    void table_insert_row(bool below);
    void table_insert_col(bool after);
    void table_delete_row();
    void table_delete_col();
    void table_delete();
    void set_page(const Page &pg);
    int replace_all(const std::string &find, const std::string &with, bool mcase, bool words);

    Clip copy(Pos a, Pos b) const;
    void paste(const Clip &c, bool plain);
    std::string text(Pos a, Pos b) const;   // plain, paragraphs joined by '\n'

    // the undo history
    void undo();
    void redo();
    bool can_undo() const { return !U.empty(); }
    bool can_redo() const { return !R.empty(); }
    void end_typing() { group_open = false; }

    // counting
    void count(Pos a, Pos b, int *words, int *chars, int *chars_nospace) const;

  private:
    struct Step {
        int first, n_after;             // paragraphs [first, first + n_after) replace...
        std::vector<Para> before;       // ...these
        std::vector<Table> tables;
        Page page;
        Pos cur, anchor;
        size_t bytes;
    };
    std::vector<Step> U, R;
    bool group_open = false;            // typing goes into the last step
    int group_p = -1;
    size_t undo_bytes = 0;
    int pending_first = -1, pending_n = 0;
    void begin(int first, int n, bool typing = false);
    void commit();
    void apply(Step &s, std::vector<Step> &other);
    bool in_table(int p) const { return p >= 0 && p < (int)P.size() && P[p].tbl; }
    void insert_runs(Para &q, int off, int n, uint16_t attr);
    void erase_in(Para &q, int a, int b);
    int fix_pos(Pos &p) const;
};

bool is_word_char(uint8_t c);
uint8_t cp_lower(uint8_t c);
uint8_t cp_upper(uint8_t c);
