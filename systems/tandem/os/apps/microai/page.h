// Markdown, laid out for a width and drawn: headings, lists, quotes, code, tables, **bold**, *italic*, `code`, links.
// An answer is laid out while it's still being written: only its last two blocks are done again when there's more of it.
#pragma once
#include "gfx.h"
#include <string>
#include <vector>

namespace md {
enum Kind : uint8_t { PARA, HEAD, ITEM, QUOTE, CODE, RULE, TABLE };
enum Face : uint8_t { TEXT, BOLD, ITALIC, MONO, BIG, LINE, DOT, RING, BOX, TICKED };   // from LINE on: not words
struct Frag { int16_t x, n; int32_t y; uint32_t off; Face face; bool dim; };            // n: bytes of `out`, or a LINE's width
struct Block { Kind kind; uint8_t level; int32_t y, h; uint32_t src, out, frag; };      // src: where it begins in the text; out, frag: its first ones
struct Run { uint32_t off, n; Face face; bool dim; };

struct Doc {
    std::string out;                       // the words as they're shown, without the marks
    std::vector<Frag> frags;
    std::vector<Block> blocks;
    int width = 0, height = 0;

    // more: `src` is what it was before and some more behind it. open: there will be more, so what isn't closed yet counts as if it were
    void set(const std::string &src, int width, bool more = false, bool open = false);
    void plain(const std::string &src, int width);       // no marks: what somebody typed
    void draw(Gfx &g, int x, int y, Color ink) const;    // its top at y; only what's inside g.clip
    int widest() const;                                  // of its lines
private:
    int deep = 0;                          // links in links
    void inlines(const std::string &s, size_t a, size_t b, Face base, bool open, std::vector<Run> *r);
    int flow(const std::vector<Run> &r, int x, int w, int y, int lh);   // the runs broken into lines; returns the y below them
    int table(const std::vector<std::string> &rows, int y, bool open);
    void put(uint32_t cp);
};
std::string code_in(const std::string &src);             // the last block of code in it, "" for none
constexpr int LH = 17, CODE_LH = 12;
}  // namespace md
