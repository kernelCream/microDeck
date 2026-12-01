// Ask: questions answered from the encyclopedia on the card, with no network and no model.
// A question is read for what it wants (a date, a number, a person, a place, a reason, what
// something is), the things it names are found among the article titles, and the answer is
// taken from those articles' infobox and sentences, or from the passages the index (tools/mkask.cpp)
// finds for its words. Portable: the Cardputer and the PC (tools/host/askq) run it alike.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

namespace ask {
bool open(const std::string &wikidir);   // e.g. /sd/wiki/simple (the index is in its ask/)
bool is_open();
int passages();

enum Kind : uint8_t { K_NONE, K_FACT, K_SENTENCE, K_DEFINE, K_SKILL, K_CHAT };
struct Answer {
    Kind kind = K_NONE;
    std::string headline;      // the answer in a few words ("Paris", "1945"), may be empty
    std::string text;          // the sentence(s) it comes from, Windows-1252
    int hl_a = -1, hl_b = -1;  // the headline inside text, to mark
    std::string label;         // what the headline is ("Capital", "Born", "Population")
    int article = -1;          // where it comes from
    std::vector<int> also;     // other articles that may say more
    int conf = 0;              // 0..100: how sure
    uint32_t ms = 0;           // how long the answer took
    std::string debug;         // (the PC prints it)
};
struct Context {
    int last_article = -1;     // "how old is he?" after "who is ..."
    std::string last_q;
};
// a question (any case, any punctuation) -> the answer; steps() is told how far it has got
Answer answer(const std::string &q, Context &ctx, void (*step)(const char *what) = nullptr);
}
