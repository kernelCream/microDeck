// A lesson, set for a page of some width. The text stays as it is in the pack: lines, each with a byte in front that says what
// it is (tinydeck-academy's tools/wbhtml.py makes them):
//   10 L heading   11 D bullet   12 D numbered   18 quote   1C code   1A ID figure and caption   1B ID formula
//   17 a table starts   14 row   16 header row (cells split by tabs)   anything else: a paragraph
// and inside: 02 bold, 03 italic, 0E code, 0B raised, 0C lowered (each on and off), 04 ID ... 05 link, 06 ID picture, 1F new line.
// Every line is a Block. Only their heights are kept (a lesson can have thirty thousand); what's on the screen is laid out
// again when it's drawn. Once made a lesson doesn't change, so any thread may read it.
#pragma once
#include "fonts.h"
#include "gfx.h"
#include "pack.h"
#include <memory>

namespace academy {
enum Kind : uint8_t { TITLE, KICKER, PARA, HEAD, BULLET, NUMBER, QUOTE, CODE, FIGURE, FORMULA, ROW, NOTHING };
struct Block {
    uint32_t off, len;           // the text, without its marks in front
    int32_t y, h;
    int32_t link0;               // the number of its first link
    uint16_t num;                // NUMBER: which; ROW: its table
    Kind kind;
    uint8_t level;               // HEAD 2-6, items 0-4; CODE: 1 the first of its lines, 2 the last; ROW: 1 a header
};
struct Picture { uint32_t id; uint16_t w, h; int16_t depth; bool mask, small; PicRef ref; };   // the size it's shown at; small: less than it has
struct Link { uint32_t page; int32_t block; };
struct Table { int32_t first, rows; int32_t head; uint8_t cols; bool cards; uint16_t x[8], w[8]; int width; };   // cards: too wide, so each row's cells lie one below the other
struct Frag {                    // a piece of a line
    enum F : uint8_t { DIM = 1, CODE_BG = 2 };
    int16_t x, w;
    int32_t y;                   // of the line it stands on, from the block's top (a picture's bottom is its depth below that)
    uint32_t off;
    uint16_t n;
    uint8_t flags;
    const book::Face *face;      // nullptr: a picture
    int32_t link, pic;           // -1: none
};
struct Style { const book::Face *text, *bold, *italic, *mono, *h2, *h3, *title, *small, *small_bold, *small_italic, *tiny; int gap, step; };
extern const Style STYLES[3];
constexpr int MARGIN = 14;

struct Lesson {
    int page = -1;
    PageRef ref = {};
    int width = 0, size = 1;     // what it was set for
    char *text = nullptr;        // as it lies in the pack, and our own words after it
    uint32_t bytes = 0;          // the pack's part
    Block *b = nullptr;
    int n = 0, height = 0;
    std::vector<Picture> pics;   // by number
    std::vector<Link> links;
    std::vector<Table> tables;
    std::vector<int> heads;      // the sections
    Lesson() = default;
    Lesson(const Lesson &) = delete;
    ~Lesson();

    // From the card. kicker: the small line over the title. stop() is asked now and then.
    enum Result { OK, GONE, TOO_BIG, STOPPED };
    Result load(Pack &p, int page, int width, int size, const std::string &kicker, const std::function<bool()> &stop);
    // The same text for another width or size.
    Result again(const Lesson &o, int width, int size, const std::function<bool()> &stop);

    int lay(int i, std::vector<Frag> *out) const;       // block i's pieces; returns its height
    int at_y(int y) const;                              // the block there
    int at_byte(uint32_t off) const;
    std::string plain(int i) const;                     // a block's words, UTF-8
    std::string title() const { return n ? plain(0 + (n > 1 && b[0].kind == KICKER)) : ""; }
    const Picture *pic(uint32_t id) const;

private:
    struct Flow;
    uint32_t colon = 0;                                 // ": ", in the text after the pack's
    Result set(Pack *p, const std::function<bool()> &stop);
    void columns(Table &t, const std::function<bool()> &stop) const;
    void sizes(Pack *p, const std::function<bool()> &stop);
};
}  // namespace academy
