// The Academy's courses as they lie on the card, in /academy: Wikibooks, made into a pack on the PC (tinydeck-academy's
// tools/mkacademy.py; the format is in its shared/adata.h). Little-endian; the text is Windows-1252.
//   subjects.idx/.bin  the tree of subjects     books.idx/.bin   the courses and their lessons
//   pages.idx/.bin     the lessons, deflated    images.idx, images0.bin...  the pictures   search.idx/.bin  sorted keys
// One thread uses a Pack (the app's reader); what it hands out is copies.
#pragma once
#include "../cardfile.h"
#include <functional>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

namespace academy {

std::string utf8(const char *s, size_t n);        // Windows-1252 -> UTF-8
inline std::string utf8(const std::string &s) { return utf8(s.data(), s.size()); }
std::string cp1252(const std::string &utf8);      // and back; what it has no letter for is left out
// Raw deflate. Returns the bytes made (it stops when out is full), or -1: damaged. *whole: the end was reached.
long inflate(const uint8_t *in, size_t n, uint8_t *out, size_t cap, bool *whole = nullptr);

enum Status : uint8_t { ST_STARTED, ST_PARTLY, ST_HALF, ST_NEARLY, ST_COMPLETE, ST_FEATURED, ST_UNKNOWN = 255 };
const char *status_name(int st);

struct Brief { int id = -1; uint8_t status = ST_UNKNOWN; bool junior = false; int lessons = 0, field = -1; std::string title; };   // field: the subject at the top it belongs to
struct Chapter { uint32_t page, at; uint8_t len, level; };
struct Book {
    Brief b;
    std::string about;
    std::vector<int> subjects;
    std::vector<Chapter> ch;
    std::string names;                             // all the lessons' titles, end to end
    std::string lesson(int i) const { return i >= 0 && i < (int)ch.size() ? utf8(names.data() + ch[(size_t)i].at, ch[(size_t)i].len) : ""; }
};
struct Subject { int id = -1, parent = -1, total = 0; std::string name; std::vector<int> subs, books; };
struct PageRef { uint64_t off; uint32_t packed, size; int book, chapter; };   // chapter: -1 not one of the course's lessons
struct PicRef { uint8_t file, kind; uint16_t w, h; int16_t depth; uint32_t off, size; };   // depth: how far below the line of text it goes
enum : uint8_t { PIC_COLOURS = 0, PIC_MASK = 1 };
struct Hit { int id; bool course; std::string title, in; int rank; };

struct Pack {
    std::string dir, built;
    int books = 0, pages = 0, subjects = 0, pics = 0;
    bool open(const std::string &d);
    bool ok() const { return books > 0; }

    bool subject(int id, Subject *s) const;        // 0: the root. From memory
    int field(int subject) const;                  // the one just under the root it's in, -1
    bool brief(int id, Brief *b);
    bool book(int id, Book *b);
    bool page(int id, PageRef *r);
    // A lesson's text into `out` (r.size bytes); false: it can't be read, or it's damaged.
    bool text(const PageRef &r, char *out);
    std::string page_title(int id);
    bool pic(int id, PicRef *r);
    // The picture as bytes: 565 colours (PIC_COLOURS) or 4-bit alpha, two to a byte with no gaps (PIC_MASK), made w x h. big_free it.
    uint8_t *picture(const PicRef &r, int w, int h);
    // Courses and lessons with a word starting with it, best first. stop() is asked now and then.
    std::vector<Hit> search(const std::string &q, int most, const std::function<bool()> &stop);

private:
    CardFile pidx, pbin, bbin, iidx, ibin[4];
    int ibin_open[4] = {};
    std::vector<uint32_t> boff, soff;
    std::vector<uint8_t> sbin;
    std::vector<int> top;                          // for each subject, the one under the root
    std::unordered_map<int, Brief> seen;
    struct { uint32_t at = 0xFFFFFFFF; std::vector<uint8_t> b; } ipage;   // 2 KB of images.idx: a lesson's pictures are neighbours
    bool read_book(int id, size_t most, std::vector<uint8_t> *v);
    bool parse_brief(int id, const std::vector<uint8_t> &v, Brief *b, size_t *desc) const;
};
std::string search_key(const std::string &cp);     // lower case, no accents, single spaces

// ---- how far you are, on the card too: the old Academy's file, with a line of ours for the place in a lesson
struct Prog {
    int chapter = 0;
    uint32_t place = 0;                            // the byte of the lesson at the top of the screen
    uint32_t seen = 0;                             // a count: the last one opened has the highest
    std::vector<uint8_t> done;                     // a bit a lesson
    bool is_done(int c) const { return c >= 0 && c / 8 < (int)done.size() && (done[(size_t)c / 8] >> (c % 8) & 1); }
    void set(int c, bool on);
    int count() const { int n = 0; for (uint8_t b : done) n += __builtin_popcount(b); return n; }
};
struct Progress {
    std::map<int, Prog> of;
    int last = -1;
    uint32_t clock = 0;
    std::string rest;                              // lines that aren't ours to change
    void read(const std::string &text);
    std::string text() const;
};
}  // namespace academy
