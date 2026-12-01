#include "spell.h"
#include "doc.h"
#include <string.h>
#include <ctype.h>
#include <algorithm>

namespace spell {
static const uint8_t *s_bits;
static size_t s_n;
static std::vector<std::string> s_user;
// what the words on screen came out as (spelling runs on every redraw)
struct CacheE { uint32_t h; uint8_t ok; };
static CacheE s_cache[1024];

void init(const uint8_t *b, size_t n)
{
    s_bits = b;
    s_n = n;
    // words of this device and of writing about it
    static const char *EXTRA[] = {"tinydeck", "cardputer", "libreoffice", "docx", "odt", "txt", "pdf", "html", "ctrl", "alt", "opt", "fn",
                                  "esc", "cyd", "wifi", "usb", "sd", "app", "apps", "online", "email", "emails", "smartphone", "website", "websites"};
    for (auto w : EXTRA) s_user.push_back(w);
    clear_cache();
}
bool ready() { return s_bits && s_n == (1u << 18); }
void clear_cache() { memset(s_cache, 0, sizeof s_cache); }

static uint32_t fnv(const uint8_t *p, int n)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
static uint32_t mixh(uint32_t h)
{
    h ^= h >> 16; h *= 0x85EBCA6Bu;
    h ^= h >> 13; h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h;
}
static bool in_dict(const std::string &lw)
{
    if (!ready()) return true;
    uint32_t h1 = fnv((const uint8_t *)lw.data(), (int)lw.size());
    uint32_t h2 = mixh(h1 ^ 0x9E3779B9u) | 1;
    for (int i = 0; i < 7; i++) {
        uint32_t k = (h1 + (uint32_t)i * h2) & ((1u << 21) - 1);
        if (!((s_bits[k >> 3] >> (k & 7)) & 1)) return false;
    }
    return true;
}
static std::string lower(const char *w, int n)
{
    std::string s;
    for (int i = 0; i < n; i++) {
        uint8_t c = (uint8_t)w[i];
        if (c == 0x92 || c == 0x91) c = '\'';
        s += (char)cp_lower(c);
    }
    return s;
}
static bool user_has(const std::string &lw)
{
    for (auto &u : s_user) if (u == lw) return true;
    return false;
}
static bool check(const std::string &lw)
{
    if (in_dict(lw) || user_has(lw)) return true;
    // a possessive or a plural of a name
    if (lw.size() > 2 && lw[lw.size() - 2] == '\'' && lw.back() == 's') return check(lw.substr(0, lw.size() - 2));
    if (lw.size() > 1 && lw.back() == '\'') return check(lw.substr(0, lw.size() - 1));
    // hyphenated: every part
    size_t d = lw.find('-');
    if (d != std::string::npos && d > 0) {
        size_t s = 0;
        while (s <= lw.size()) {
            size_t e = lw.find('-', s);
            if (e == std::string::npos) e = lw.size();
            if (e > s && !check(lw.substr(s, e - s))) return false;
            s = e + 1;
        }
        return true;
    }
    return false;
}
bool ok(const char *w, int n)
{
    if (n <= 1 || n > 40) return true;
    bool upper = true, letters = false;
    for (int i = 0; i < n; i++) {
        uint8_t c = (uint8_t)w[i];
        if (isdigit(c)) return true;   // numbers, 2nd, A4...
        if (is_word_char(c) && c != '\'' && c != 0x92) { letters = true; if (cp_upper(c) != c) upper = false; }
    }
    if (!letters) return true;
    if (upper && n <= 6) return true;   // acronyms
    std::string lw = lower(w, n);
    uint32_t h = fnv((const uint8_t *)lw.data(), (int)lw.size()) | 1;
    CacheE &e = s_cache[h & 1023];
    if (e.h == h) return e.ok;
    bool r = check(lw);
    e.h = h;
    e.ok = r;
    return r;
}
static void add_cand(std::vector<std::string> &out, const std::string &c, int max)
{
    if ((int)out.size() >= max) return;
    if (std::find(out.begin(), out.end(), c) != out.end()) return;
    if (check(c)) out.push_back(c);
}
std::vector<std::string> suggest(const std::string &w, int max)
{
    std::vector<std::string> out;
    std::string lw = lower(w.data(), (int)w.size());
    int n = (int)lw.size();
    static const char *AB = "abcdefghijklmnopqrstuvwxyz'";
    for (int i = 0; i + 1 < n; i++) { std::string c = lw; std::swap(c[i], c[i + 1]); add_cand(out, c, max); }
    for (int i = 0; i < n; i++)
        for (const char *a = AB; *a; a++) { if (lw[i] == *a) continue; std::string c = lw; c[i] = *a; add_cand(out, c, max); }
    for (int i = 0; i < n; i++) { std::string c = lw; c.erase(i, 1); add_cand(out, c, max); }
    for (int i = 0; i <= n; i++)
        for (const char *a = AB; *a; a++) { std::string c = lw; c.insert(c.begin() + i, *a); add_cand(out, c, max); }
    for (int i = 1; i < n && (int)out.size() < max; i++) {
        std::string a = lw.substr(0, i), b = lw.substr(i);
        if ((a.size() > 1 || a == "a" || a == "i") && check(a) && check(b)) out.push_back(a + " " + b);
    }
    // the same capitals as the word
    bool cap = !w.empty() && cp_upper((uint8_t)w[0]) == (uint8_t)w[0] && cp_lower((uint8_t)w[0]) != (uint8_t)w[0];
    bool all = cap && w.size() > 1 && cp_upper((uint8_t)w[1]) == (uint8_t)w[1] && cp_lower((uint8_t)w[1]) != (uint8_t)w[1];
    for (auto &s : out) {
        if (all) for (auto &c : s) c = (char)cp_upper((uint8_t)c);
        else if (cap && !s.empty()) s[0] = (char)cp_upper((uint8_t)s[0]);
        if (s == "i") s = "I";
    }
    return out;
}
void add_word(const std::string &w)
{
    std::string lw = lower(w.data(), (int)w.size());
    if (!user_has(lw)) s_user.push_back(lw);
    clear_cache();
}
const std::vector<std::string> &user_words() { return s_user; }
}  // namespace spell
