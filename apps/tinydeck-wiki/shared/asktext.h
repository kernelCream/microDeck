// Text for Ask: the same words on the PC (tools/mkask.cpp builds the index) and on the Cardputer
// (shared/ask.cpp asks it), so a word found in a question is the word the index was made from.
//   fold:      Windows-1252 -> lower-case a-z 0-9 (accents dropped, as wd::search_key)
//   tokens:    the words of a text, numbers kept whole (1,234,567 -> 1234567)
//   stop:      the little words that say nothing about what a passage is about
//   stem:      Porter's stemmer (1980): invented, invention, inventor -> invent
//   sentences: where the sentences of a plain text start and end
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>
#include <functional>

namespace at {
// one character of Windows-1252 -> what it folds to ("" for a separator)
const char *fold(uint8_t c);
// the words, folded, with where each starts and ends in s
struct Tok { std::string w; int a, b; };
void tokens(const char *s, size_t n, const std::function<void(const std::string &w, int a, int b)> &cb);
std::vector<Tok> tokens(const std::string &s);
bool stop(const std::string &w);
std::string stem(const std::string &w);
// a word as the index keeps it ("" if it is not kept)
std::string term(const std::string &w);
// an article's raw line (bold, italic, link codes) -> plain text
std::string plain(const char *s, size_t n);
// the sentences of a plain text: [a, b) each
std::vector<std::pair<int, int>> sentences(const std::string &s);
}
