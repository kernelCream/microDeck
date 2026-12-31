// Asking Gemini (microai/ask.h).
#include "microai/ask.h"
#include "cJSON.h"
#include "fetch.h"
#include "os.h"
#include "util.h"
#include <algorithm>
#include <atomic>
#include <string.h>
#include <time.h>

namespace ai {
const Model MODEL[MODELS] = {{"gemini-3.8-flash", "Gemini 3.8 Flash"}, {"gemini-3.6-flash", "Gemini 3.6 Flash"}, {"gemini-3.5-flash-lite", "Gemini 3.5 Flash-Lite"}};
const char *g_base = "https://generativelanguage.googleapis.com/v1beta/openai";
int g_patience = 100;

// ---------------------------------------------------------------- the request
static void quoted(std::string &o, const std::string &s)   // JSON, and only whole letters of UTF-8: one bad byte and Google refuses it all
{
    o += '"';
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = (uint8_t)s[i];
        const int n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        bool ok = n && i + (size_t)n <= s.size();
        for (int k = 1; ok && k < n; k++) ok = ((uint8_t)s[i + (size_t)k] & 0xC0) == 0x80;
        if (ok && n == 3) { const int v = (c & 15) << 6 | ((uint8_t)s[i + 1] & 63); ok = v >= 0x20 && !(v >= 0x360 && v < 0x380); }   // too long a form, or half a pair
        if (ok && n == 4) { const int v = (c & 7) << 6 | ((uint8_t)s[i + 1] & 63); ok = v >= 0x10 && v < 0x110; }
        if (!ok) { o += '?', i++; continue; }
        if (c == '"' || c == '\\') o += '\\', o += (char)c;
        else if (c == '\n') o += "\\n";
        else if (c == '\t') o += "\\t";
        else if (c < 0x20) o += os::format("\\u%04x", c);
        else o.append(s, i, (size_t)n);
        i += (size_t)n;
    }
    o += '"';
}

static std::string about(const std::string &mind, long now)
{
    std::string s =
        "You are MicroAI, the assistant on a microDeck: a computer that fits in two hands, with a small keyboard and a screen of about 45 characters by 11 lines. "
        "Give the answer first, then only what helps; a few sentences are often enough, but go into depth when you're asked to. "
        "Write Markdown: short paragraphs, lists, **bold** for what matters, headings only in long answers, code in ``` blocks with short lines. "
        "Tables have at most three narrow columns. Never use LaTeX or $ signs for formulas: write them in plain characters, like x\xC2\xB2, \xE2\x88\x9A(a/b), \xE2\x89\xA4, \xCF\x80. No emoji. "
        "Answer in the language of the question. You can't look things up on the web, so say it when an answer depends on something recent. "
        "The computer runs Tandem, a small Linux-like system with bash, about 200 of the usual commands, and MicroPython.";
    if (now > 1750000000) {   // a clock that was never set says 1970
        const time_t t = (time_t)now;
        struct tm tm;
        localtime_r(&t, &tm);
        char b[64];
        strftime(b, sizeof b, "%A, %d %B %Y, %H:%M", &tm);
        s += std::string(" It's ") + b + " here.";
    }
    if (!mind.empty()) s += "\n\nThe person you're talking to wants you to keep this in mind: " + mind;
    return s;
}

std::string body(const std::vector<Turn> &turns, const Setup &s, int model, long now)
{
    static const char *const THINK[] = {"low", "medium", "high"};
    // what was said long ago is left out: about 30,000 tokens go along at most
    size_t from = turns.size(), all = 0;
    while (from > 0 && (from == turns.size() || all + turns[from - 1].text.size() < 120000)) all += turns[--from].text.size();
    while (from + 1 < turns.size() && !turns[from].you) from++;
    std::string o;
    o.reserve(all + all / 8 + 2048);
    o = std::string("{\"model\":\"") + MODEL[model].id + "\",\"reasoning_effort\":\"" + THINK[std::max(0, std::min(2, s.think))] + "\",\"max_completion_tokens\":32000,\"stream\":true,\"messages\":[{\"role\":\"system\",\"content\":";
    quoted(o, about(s.mind, now));
    o += '}';
    for (size_t i = from; i < turns.size(); i++) {
        o += turns[i].you ? ",{\"role\":\"user\",\"content\":" : ",{\"role\":\"assistant\",\"content\":";
        quoted(o, turns[i].text);
        o += '}';
    }
    return o + "]}";
}

// ---------------------------------------------------------------- the answer
static const char *str(const cJSON *o, const char *k) { const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr; return cJSON_IsString(v) ? v->valuestring : nullptr; }
std::string error_of(const std::string &json)   // {"error":{"message":...}}, or that in a list
{
    cJSON *j = cJSON_ParseWithLength(json.data(), json.size());
    const char *m = str(cJSON_GetObjectItemCaseSensitive(cJSON_IsArray(j) ? cJSON_GetArrayItem(j, 0) : j, "error"), "message");
    const std::string s = m ? m : "";
    cJSON_Delete(j);
    return s;
}
void Stream::event(const std::string &d)
{
    if (d == "[DONE]") { done = true; return; }
    cJSON *j = cJSON_ParseWithLength(d.data(), d.size());
    if (!j) return;
    if (cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(j, "error"))) { error = error_of(d); if (error.empty()) error = "It stopped with an error"; }
    const cJSON *c = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(j, "choices"), 0);
    if (const char *t = str(cJSON_GetObjectItemCaseSensitive(c, "delta"), "content")) text += t;
    if (const char *f = str(c, "finish_reason")) finish = f;
    cJSON_Delete(j);
}
void Stream::feed(const char *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (p[i] != '\n') { if (p[i] != '\r' && line.size() < 1024 * 1024) line += p[i]; continue; }
        if (!done && line.compare(0, 5, "data:") == 0) event(line.substr(line.size() > 5 && line[5] == ' ' ? 6 : 5));
        line.clear();
    }
}

// ---------------------------------------------------------------- one question
// A model that was busy a moment ago isn't asked first: finding out again can take twenty seconds.
static std::atomic<uint32_t> s_busy[MODELS];   // until when, ms; 0: it isn't
static bool is_busy(int m) { const uint32_t t = s_busy[m]; if (t && (int32_t)(t - os::millis()) <= 0) s_busy[m] = 0; return s_busy[m] != 0; }
static void set_busy(int m, uint32_t ms) { s_busy[m] = (os::millis() + ms) | 1; }
void forget_busy() { for (auto &b : s_busy) b = 0; }

namespace {
struct Asker {
    AnswerP a;
    std::vector<Turn> turns;
    Setup s;
    uint32_t told = 0;
    enum Go { FINISHED, ANOTHER, STOPPED };

    void tell(const std::function<void()> &f) { std::lock_guard<std::mutex> lk(a->mx); f(); told = os::millis(); if (a->poke) a->poke(); }
    Go fail(Answer::Why w, const std::string &t) { tell([&] { a->state = Answer::FAILED, a->why = w, a->trouble = t; }); return FINISHED; }
    Go another(int m, const char *what, uint32_t ms) { set_busy(m, ms); tell([&] { a->swapped = std::string(MODEL[m].name) + " " + what; }); return ANOTHER; }

    Go once(int m)
    {
        static const int QUIET[] = {20000, 45000, 90000};   // how long it may think before the first word
        tell([&] { a->model = m; });
        net::Request q;
        q.url = std::string(g_base) + "/chat/completions", q.method = "POST";
        q.body = body(turns, s, m, (long)time(nullptr));
        q.headers = {"Content-Type: application/json", "Accept: text/event-stream", "Authorization: Bearer " + s.key};
        q.quiet_ms = QUIET[std::max(0, std::min(2, s.think))] * g_patience / 100;
        net::Reply r;
        Stream st;
        std::string other;                                  // what an error says
        size_t shown = 0;
        const int e = net::fetch(q, &r, [&](const char *p, size_t n) {
            if (r.code != 200) { if (other.size() < 16384) other.append(p, n); return true; }
            st.feed(p, n);
            // a few times a second is as often as anybody can read
            if (st.text.size() > shown && (!shown || os::millis() - told > 90)) tell([&] { a->state = Answer::WRITING, a->text = st.text, shown = st.text.size(); });
            return !st.done && st.error.empty();
        });
        if (e == 130 || os::fatal_pending()) return STOPPED;
        if (!st.text.empty()) {                             // however it ended, this much is an answer
            const std::string t = st.finish == "length" ? "It was cut off here: the longest an answer can be" : st.finish.compare(0, 14, "content_filter") == 0 ? "It stopped here by itself" : !st.error.empty() ? st.error : st.done || !st.finish.empty() ? "" : "The connection broke off here";
            s_busy[m] = 0;
            tell([&] { a->text = st.text, a->state = Answer::DONE, a->trouble = t; });
            return FINISHED;
        }
        switch (e) {
            case 0: case 18: break;
            case 6: case 7: case 28: return fail(Answer::NETWORK, "Google can't be reached. Is the Wi-Fi all right?");
            case 60: return fail(Answer::CLOCK, "The connection isn't safe: Google's certificate doesn't fit. Is the date right?");
            case 52: return another(m, "doesn't answer", 300000);
            default: return fail(Answer::NETWORK, "The connection to Google failed. Try again.");
        }
        if (r.code != 200) {
            const std::string says = error_of(other);
            if (r.code == 401 || r.code == 403 || (r.code == 400 && says.find("API key") != std::string::npos)) return fail(Answer::KEY, "Google doesn't accept the key. Look at it in the settings.");
            if (r.code == 429) return other.find("PerDay") != std::string::npos ? another(m, "is used up for today", 1800000) : another(m, "is busy", 60000);
            if (r.code == 404) return another(m, "isn't there any more", 3600000);
            if (r.code >= 500) return another(m, "is busy", 300000);
            return fail(Answer::OTHER, says.empty() ? "Google answered with error " + std::to_string(r.code) : says);
        }
        if (st.finish.compare(0, 14, "content_filter") == 0) return fail(Answer::REFUSED, "Gemini doesn't want to answer this. Try to ask it another way.");
        if (st.finish == "length") return fail(Answer::OTHER, "It thought for too long and had no room left to answer. Try again, or let it think less.");
        return another(m, "had nothing to say", 60000);
    }
    int run()
    {
        std::vector<int> order = {s.model};
        for (int i = 0; i < MODELS; i++) if (i != s.model) order.push_back(i);
        for (int round = 0; round < 2; round++) {
            if (round) os::sleep_ms(2500u * (uint32_t)g_patience / 100);
            const bool all = round || std::all_of(order.begin(), order.end(), is_busy);
            for (int m : order) {
                if (!all && is_busy(m)) { tell([&] { a->swapped = std::string(MODEL[m].name) + " was busy a moment ago"; }); continue; }
                const Go g = once(m);
                if (g != ANOTHER) return g == STOPPED;
                if (os::check()) return 1;
            }
        }
        fail(Answer::BUSY, "All of Google's free models are busy now. Try again in a minute.");
        return 1;
    }
};
}  // namespace
int ask(AnswerP a, std::vector<Turn> turns, Setup s) { return Asker{std::move(a), std::move(turns), std::move(s)}.run(); }

// ---------------------------------------------------------------- chats
// "# title", then "### You" and "### the model's name" over what each said. A line inside that would be taken for one of those gets a space.
static std::string kept(const std::string &t, bool you)
{
    std::string o;
    for (auto &l : util::split(t, '\n')) o += ((you && l.compare(0, 4, "### ") == 0) || l == "### You" || l == "### You\r" ? " " : "") + l + "\n";
    while (!o.empty() && isspace((uint8_t)o.back())) o.pop_back();
    return o;
}
std::string write(const Chat &c)
{
    std::string o = "# " + c.title + "\n";
    for (auto &s : c.said) o += "\n### " + (s.you ? std::string("You") : s.by.empty() ? "Gemini" : s.by) + "\n\n" + kept(s.text, s.you) + "\n";
    return o;
}
Chat read(const std::string &file)
{
    Chat c;
    bool first = true;
    for (auto &raw : util::split(file, '\n')) {
        const std::string l = !raw.empty() && raw.back() == '\r' ? raw.substr(0, raw.size() - 1) : raw;
        if (first && l.compare(0, 2, "# ") == 0) { c.title = l.substr(2); first = false; continue; }
        if (l == "### You") { c.said.push_back({true, "", ""}); continue; }
        if (!c.said.empty() && c.said.back().you && l.compare(0, 4, "### ") == 0) { c.said.push_back({false, "", l.substr(4)}); continue; }
        if (!c.said.empty()) c.said.back().text += l + "\n";
    }
    for (auto &s : c.said) {
        while (!s.text.empty() && isspace((uint8_t)s.text.back())) s.text.pop_back();
        const size_t a = s.text.find_first_not_of('\n');
        s.text.erase(0, a == std::string::npos ? s.text.size() : a);
    }
    c.said.erase(std::remove_if(c.said.begin(), c.said.end(), [](const Said &s) { return s.text.empty(); }), c.said.end());
    if ((c.title.empty() || c.title == "MicroAI chat") && !c.said.empty()) c.title = title_of(c.said[0].text);
    return c;
}
std::string title_of(const std::string &q)
{
    std::string t;
    for (char c : q) { if ((uint8_t)c <= ' ') { if (!t.empty() && t.back() != ' ') t += ' '; } else t += c; if (t.size() > 80) break; }
    t = util::trim(t);
    if (t.size() > 60) {   // at a word
        const size_t sp = t.rfind(' ', 57);
        size_t n = sp != std::string::npos && sp > 20 ? sp : 57;
        while (n > 0 && ((uint8_t)t[n] & 0xC0) == 0x80) n--;
        t = t.substr(0, n) + "\xE2\x80\xA6";
    }
    return t.empty() ? "A chat" : t;
}
std::string key_in(const std::string &config)
{
    for (auto &l : util::split(config, '\n')) {
        const size_t e = l.find('=');
        if (e != std::string::npos && util::lower(util::trim(l.substr(0, e))) == "gemini_key") return util::trim(l.substr(e + 1));
    }
    return "";
}
}  // namespace ai
