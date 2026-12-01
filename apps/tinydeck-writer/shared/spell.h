// Spelling: English words in a Bloom filter (tools/mkdict.py), the user's own words, suggestions by
// one change (a letter left out, added, swapped or wrong) or a missing space.
#pragma once
#include <string>
#include <vector>
#include <stdint.h>
#include <stddef.h>

namespace spell {
void init(const uint8_t *bloom, size_t n);
bool ready();
bool ok(const char *w, int n);              // Windows-1252, as it stands in the text
std::vector<std::string> suggest(const std::string &w, int max = 6);
void add_word(const std::string &w);        // the user's dictionary (also: ignore all)
const std::vector<std::string> &user_words();
void clear_cache();
}
