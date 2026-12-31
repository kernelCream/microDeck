// MicroAI's way to Google's Gemini: the request, the answer as it streams in, and which model to turn to when one is busy.
// Each question is asked by a process of its own ("microai-ask"); killing it is how it's stopped.
#pragma once
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ai {

// The models with a free tier (aistudio.google.com/docs/pricing, looked up 2026-12-27), in the order they're tried. Cartwright uses the same.
struct Model { const char *id, *name; };
constexpr int MODELS = 3;
extern const Model MODEL[MODELS];

struct Turn { bool you; std::string text; };
struct Setup { int model = 0, think = 0; std::string key, mind; };   // think: 0 quick, 1 longer, 2 long; mind: what it should always know

struct Answer {                          // between the process that asks and the window
    enum State : uint8_t { ASKING, WRITING, DONE, FAILED };
    enum Why : uint8_t { NONE, KEY, NETWORK, CLOCK, BUSY, REFUSED, OTHER };
    std::mutex mx;                       // for all of it
    std::function<void()> poke;          // something is new; empty once the window has lost interest
    State state = ASKING;
    Why why = NONE;                      // FAILED: what it was, for the button beside it
    std::string text, trouble;           // trouble: FAILED, or DONE and it broke off: in words
    std::string swapped;                 // why it isn't the model that was asked for
    int model = 0;                       // who is asked, or writes
};
using AnswerP = std::shared_ptr<Answer>;
int ask(AnswerP a, std::vector<Turn> turns, Setup s);   // that process: the questions and answers so far, the last one a question
void forget_busy();                      // try every model again

// ---- the parts of it, for the checks
extern const char *g_base;               // where the API is; the PC's checks have one of their own
extern int g_patience;                   // percent of the usual waits
std::string body(const std::vector<Turn> &turns, const Setup &s, int model, long now);
struct Stream {                          // server-sent events, in whatever pieces they come
    std::string text, finish, error;
    bool done = false;
    void feed(const char *p, size_t n);
private:
    std::string line;
    void event(const std::string &d);
};
std::string error_of(const std::string &json);

// ---- chats, kept as Markdown (the older MicroAI's files are the same, so both can be opened)
struct Said { bool you; std::string text, by; };        // by: the model's name
struct Chat { std::string title; std::vector<Said> said; };
std::string write(const Chat &c);
Chat read(const std::string &file);
std::string title_of(const std::string &question);      // a line short enough for a list
std::string key_in(const std::string &config);          // "gemini_key = ..." in a settings file on the card
}  // namespace ai
