// The courses on the SD card (made on the PC by tools/mkacademy.py from Wikibooks): subjects, books
// with their chapters, the pages, the pictures and the search keys, read a little at a time.
//
// /academy on the card (all little-endian):
//   info.txt                   name, date, counts
//   subjects.idx / .bin        u32 offset per subject; a subject: u16 parent (0xFFFF: none), u16 books under it,
//                              u8 n, name, u16 n, child subjects, u16 n, books
//   books.idx / .bin           u32 offset per book; a book: u8 status (0..5, 255 unknown), u8 flags (1 Wikijunior),
//                              u32 first page, u32 text bytes, u16 chapters, u8 n, title, u16 n, description,
//                              u8 n, subjects (u16 each), then per chapter: u32 page, u8 level, u8 n, title
//   pages.idx                  per page 20 bytes: u64 offset, u32 packed size, u32 size, u16 book, u16 chapter
//   pages.bin                  every page, raw deflate: line 1 its title, then the lines (tools/wbhtml.py)
//   images.idx                 per picture 16 bytes: u8 file, u8 kind, u16 w, u16 h, i16 depth, u32 offset, u32 size
//   images0.bin, images1.bin   the pictures (wr.h), at most 1 GB a file
//   search.idx / .bin          sorted keys (as TinyDeck Wiki's); flags 1 first word, 4 the whole key, 8 a book
#pragma once
#include <stdint.h>
#include <string>
#include <vector>
#include <functional>

namespace ad {
struct Info { std::string name, built; int books = 0, pages = 0, subjects = 0, images = 0; };
bool open(const std::string &dir);       // e.g. /sd/academy
bool is_open();
const Info &info();
int n_books();
int n_pages();
int n_subjects();

// ---- subjects (0: the top)
struct Subject { int id = -1, parent = -1, total = 0; std::string name; std::vector<int> children, books; };
bool subject(int id, Subject &s);
std::string subject_name(int id);

// ---- books
enum { ST_UNKNOWN = 255 };
extern const char *const STATUS_NAME[6];  // Just started .. Featured
struct Chapter { int page, level; std::string title; };
struct Book {
    int id = -1, status = ST_UNKNOWN, root = -1;
    bool junior = false;
    uint32_t bytes = 0;
    std::string title, desc;
    std::vector<int> subjects;
    std::vector<Chapter> chapters;
};
bool book(int id, Book &b, bool with_chapters = true);
std::string book_title(int id);
int book_status(int id);
int book_lessons(int id);              // how many chapters (from the header only)

// ---- pages
int page_book(int page);                 // -1: none
int page_chapter(int page);              // its place in the book's chapters (-1: not listed)
uint32_t page_len(int page);
bool page_stream(int page, const std::function<bool(const char *p, size_t n)> &cb);   // cb: false stops
bool page_range(int page, uint32_t from, uint32_t to, std::string &out);
std::string page_title(int page);        // its first line

// ---- pictures
struct Pic { int kind = 0, w = 0, h = 0, depth = 0; };
bool pic(int id, Pic &p);
// the picture's bytes, a piece at a time (cb gets offset, bytes, total)
bool pic_read(int id, const std::function<bool(uint32_t off, const uint8_t *p, size_t n, uint32_t total)> &cb);

// ---- search
struct Hit { int id; bool is_book; std::string title, book; int rank; };
std::vector<Hit> search(const std::string &query, int max);
std::string search_key(const std::string &s);

inline uint32_t dec_id(const uint8_t *p) { return (uint32_t)(p[0] & 127) << 21 | (uint32_t)(p[1] & 127) << 14 | (uint32_t)(p[2] & 127) << 7 | (p[3] & 127); }
}
