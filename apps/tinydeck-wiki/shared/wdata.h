// The encyclopedia on the SD card (made on the PC by tools/mkwiki.py): articles, titles, the
// search keys and the categories, read a little at a time.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>
#include <functional>

namespace wd {
struct Info { std::string name, built; int articles = 0, categories = 0; };
bool open(const std::string &dir);       // e.g. /sd/wiki/simple
bool is_open();
const Info &info();
int count();
std::string title(int id);
std::string desc(int id);
bool article(int id, std::string &raw);  // unpacked (Windows-1252 lines, see mkwiki.py), the start of a long one
uint32_t article_len(int id);
bool article_stream(int id, const std::function<bool(const char *p, size_t n)> &cb);   // cb: false stops
bool article_range(int id, uint32_t from, uint32_t to, std::string &out);

struct Hit { int id; std::string title, via; int rank; };   // via: the other name it was found under
std::vector<Hit> search(const std::string &query, int max);
std::string search_key(const std::string &s);
// the articles whose title (or another name: redirect true) is exactly this key, the most linked-to first
struct Exact { int id; bool redirect; int score; };
std::vector<Exact> exact(const std::string &key, int max = 4);   // how keys are written: lower case a-z 0-9, single spaces

struct Sub { int id, n_art, n_sub; std::string name; };
struct Cat {
    int id = -1;
    std::string name;
    std::vector<Sub> subs;
    int n_art = 0;
    uint64_t art_off = 0;                // where its articles start in cats.bin
};
bool cat(int id, Cat &c);
std::string cat_name(int id);
// a category's articles [from, from + n): read on, remembering where they were
bool cat_articles(const Cat &c, int from, int n, std::vector<std::pair<int, std::string>> &out);
inline uint32_t dec_id(const uint8_t *p) { return (uint32_t)(p[0] & 127) << 21 | (uint32_t)(p[1] & 127) << 14 | (uint32_t)(p[2] & 127) << 7 | (p[3] & 127); }
}
