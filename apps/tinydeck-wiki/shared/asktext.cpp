#include "asktext.h"
#include <string.h>
#include <ctype.h>
#include <algorithm>

namespace at {
static const char *const FOLD[64] = {   // 0xC0..0xFF
    "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i", "d", "n", "o", "o", "o", "o", "o", "", "o", "u", "u", "u", "u", "y", "th", "ss",
    "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i", "d", "n", "o", "o", "o", "o", "o", "", "o", "u", "u", "u", "u", "y", "th", "y"};
static const char *const LOW[128] = {
    "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "",
    "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "",
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "", "", "", "", "", "",
    "", "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z", "", "", "", "", "",
    "", "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z", "", "", "", "", ""
};
const char *fold(uint8_t c)
{
    if (c < 128) return LOW[c];
    if (c >= 0xC0) return FOLD[c - 0xC0];
    if (c == 0x8A || c == 0x9A) return "s";
    if (c == 0x8E || c == 0x9E) return "z";
    if (c == 0x8C || c == 0x9C) return "oe";
    if (c == 0x9F) return "y";
    return "";
}
static inline bool dig(uint8_t c) { return c >= '0' && c <= '9'; }
void tokens(const char *s, size_t n, const std::function<void(const std::string &w, int a, int b)> &cb)
{
    std::string w;
    int a = -1;
    for (size_t i = 0; i <= n; i++) {
        uint8_t c = i < n ? (uint8_t)s[i] : 0;
        // a thousands comma inside a number: 1,234 stays one word
        if (c == ',' && !w.empty() && dig((uint8_t)w.back()) && i + 3 < n && dig((uint8_t)s[i + 1]) && dig((uint8_t)s[i + 2]) &&
            dig((uint8_t)s[i + 3]) && (i + 4 >= n || !dig((uint8_t)s[i + 4])))
            continue;
        const char *f = c ? fold(c) : "";
        if (*f) {
            if (a < 0) a = (int)i;
            w += f;
            if (w.size() > 40) w.resize(40);
        } else if (!w.empty()) {
            cb(w, a, (int)i);
            w.clear();
            a = -1;
        } else a = -1;
    }
}
std::vector<Tok> tokens(const std::string &s)
{
    std::vector<Tok> v;
    tokens(s.data(), s.size(), [&](const std::string &w, int a, int b) { v.push_back({w, a, b}); });
    return v;
}

// ---------------------------------------------------------------- the little words
static const char *const STOP[] = {
    "a", "about", "above", "after", "again", "against", "all", "also", "am", "an", "and", "any", "are", "as", "at", "be", "because", "been",
    "before", "being", "below", "between", "both", "but", "by", "can", "could", "did", "do", "does", "doing", "down", "during", "each",
    "few", "for", "from", "further", "had", "has", "have", "having", "he", "her", "here", "hers", "herself", "him", "himself", "his", "how",
    "i", "if", "in", "into", "is", "it", "its", "itself", "just", "me", "more", "most", "my", "myself", "no", "nor", "not", "now", "of",
    "off", "on", "once", "only", "or", "other", "our", "ours", "ourselves", "out", "over", "own", "same", "she", "should", "so", "some",
    "such", "than", "that", "the", "their", "theirs", "them", "themselves", "then", "there", "these", "they", "this", "those", "through",
    "to", "too", "under", "until", "up", "very", "was", "we", "were", "what", "when", "where", "which", "while", "who", "whom", "why",
    "will", "with", "would", "you", "your", "yours", "yourself", "yourselves", "s", "t", "d", "ll", "m", "re", "ve", "many", "much",
    "may", "might", "must", "shall", "us", "whose", "tell", "please", "know", "called", "thing", "things", "something", "anything",
};
bool stop(const std::string &w)
{
    static std::vector<std::string> v;
    if (v.empty()) { for (const char *s : STOP) v.push_back(s); std::sort(v.begin(), v.end()); }
    return std::binary_search(v.begin(), v.end(), w);
}

// ---------------------------------------------------------------- Porter's stemmer
namespace {
struct P {
    std::string b;
    int k, j;   // b[0..k] is the word; j a mark
    bool cons(int i) const
    {
        switch (b[i]) {
            case 'a': case 'e': case 'i': case 'o': case 'u': return false;
            case 'y': return i == 0 ? true : !cons(i - 1);
            default: return true;
        }
    }
    int m() const   // the number of consonant sequences in b[0..j]
    {
        int n = 0, i = 0;
        for (;;) { if (i > j) return n; if (!cons(i)) break; i++; }
        i++;
        for (;;) {
            for (;;) { if (i > j) return n; if (cons(i)) break; i++; }
            i++;
            n++;
            for (;;) { if (i > j) return n; if (!cons(i)) break; i++; }
            i++;
        }
    }
    bool vowel_in_stem() const { for (int i = 0; i <= j; i++) if (!cons(i)) return true; return false; }
    bool doublec(int i) const { return i >= 1 && b[i] == b[i - 1] && cons(i); }
    bool cvc(int i) const
    {
        if (i < 2 || !cons(i) || cons(i - 1) || !cons(i - 2)) return false;
        char c = b[i];
        return !(c == 'w' || c == 'x' || c == 'y');
    }
    bool ends(const char *s)
    {
        int l = (int)strlen(s);
        if (l > k + 1) return false;
        if (memcmp(b.data() + k - l + 1, s, l) != 0) return false;
        j = k - l;
        return true;
    }
    void setto(const char *s)
    {
        int l = (int)strlen(s);
        b.replace(j + 1, k - j, s);
        k = j + l;
    }
    void r(const char *s) { if (m() > 0) setto(s); }
    void step1ab()
    {
        if (b[k] == 's') {
            if (ends("sses")) k -= 2;
            else if (ends("ies")) setto("i");
            else if (k >= 1 && b[k - 1] != 's') k--;
        }
        if (ends("eed")) { if (m() > 0) k--; }
        else if ((ends("ed") || ends("ing")) && vowel_in_stem()) {
            k = j;
            if (ends("at")) setto("ate");
            else if (ends("bl")) setto("ble");
            else if (ends("iz")) setto("ize");
            else if (doublec(k)) { k--; char c = b[k]; if (c == 'l' || c == 's' || c == 'z') k++; }
            else if (m() == 1 && cvc(k)) { j = k; setto("e"); }
        }
    }
    void step1c() { if (ends("y") && vowel_in_stem()) b[k] = 'i'; }
    void step2()
    {
        if (k < 1) return;
        switch (b[k - 1]) {
            case 'a': if (ends("ational")) { r("ate"); break; } if (ends("tional")) { r("tion"); break; } break;
            case 'c': if (ends("enci")) { r("ence"); break; } if (ends("anci")) { r("ance"); break; } break;
            case 'e': if (ends("izer")) { r("ize"); break; } break;
            case 'l': if (ends("bli")) { r("ble"); break; } if (ends("alli")) { r("al"); break; } if (ends("entli")) { r("ent"); break; }
                      if (ends("eli")) { r("e"); break; } if (ends("ousli")) { r("ous"); break; } break;
            case 'o': if (ends("ization")) { r("ize"); break; } if (ends("ation")) { r("ate"); break; } if (ends("ator")) { r("ate"); break; } break;
            case 's': if (ends("alism")) { r("al"); break; } if (ends("iveness")) { r("ive"); break; } if (ends("fulness")) { r("ful"); break; }
                      if (ends("ousness")) { r("ous"); break; } break;
            case 't': if (ends("aliti")) { r("al"); break; } if (ends("iviti")) { r("ive"); break; } if (ends("biliti")) { r("ble"); break; } break;
            case 'g': if (ends("logi")) { r("log"); break; } break;
        }
    }
    void step3()
    {
        switch (b[k]) {
            case 'e': if (ends("icate")) { r("ic"); break; } if (ends("ative")) { r(""); break; } if (ends("alize")) { r("al"); break; } break;
            case 'i': if (ends("iciti")) { r("ic"); break; } break;
            case 'l': if (ends("ical")) { r("ic"); break; } if (ends("ful")) { r(""); break; } break;
            case 's': if (ends("ness")) { r(""); break; } break;
        }
    }
    void step4()
    {
        if (k < 1) return;
        switch (b[k - 1]) {
            case 'a': if (ends("al")) break; return;
            case 'c': if (ends("ance")) break; if (ends("ence")) break; return;
            case 'e': if (ends("er")) break; return;
            case 'i': if (ends("ic")) break; return;
            case 'l': if (ends("able")) break; if (ends("ible")) break; return;
            case 'n': if (ends("ant")) break; if (ends("ement")) break; if (ends("ment")) break; if (ends("ent")) break; return;
            case 'o': if (ends("ion") && j >= 0 && (b[j] == 's' || b[j] == 't')) break; if (ends("ou")) break; return;
            case 's': if (ends("ism")) break; return;
            case 't': if (ends("ate")) break; if (ends("iti")) break; return;
            case 'u': if (ends("ous")) break; return;
            case 'v': if (ends("ive")) break; return;
            case 'z': if (ends("ize")) break; return;
            default: return;
        }
        if (m() > 1) k = j;
    }
    void step5()
    {
        j = k;
        if (b[k] == 'e') { int a = m(); if (a > 1 || (a == 1 && !cvc(k - 1))) k--; }
        if (b[k] == 'l' && doublec(k) && m() > 1) k--;
    }
};
}
std::string stem(const std::string &w)
{
    if (w.size() <= 2) return w;
    for (char c : w) if (c < 'a' || c > 'z') return w;   // numbers and the like stay
    P p;
    p.b = w;
    p.k = (int)w.size() - 1;
    p.j = 0;
    p.step1ab();
    if (p.k > 0) { p.step1c(); p.step2(); p.step3(); p.step4(); p.step5(); }
    return p.b.substr(0, p.k + 1);
}
// words Porter can't see are the same: sank/sink, wrote/write, longest/long
static const char *const IRREG[][2] = {
    {"ate", "eat"}, {"eaten", "eat"}, {"became", "become"}, {"began", "begin"}, {"begun", "begin"}, {"bought", "buy"}, {"brought", "bring"},
    {"built", "build"}, {"came", "come"}, {"caught", "catch"}, {"chose", "choose"}, {"chosen", "choose"}, {"did", "do"}, {"died", "die"},
    {"dies", "die"}, {"dying", "die"}, {"drew", "draw"}, {"drawn", "draw"}, {"drove", "drive"}, {"driven", "drive"}, {"fell", "fall"},
    {"fallen", "fall"}, {"fought", "fight"}, {"flew", "fly"}, {"flown", "fly"}, {"flies", "fly"}, {"froze", "freeze"}, {"frozen", "freeze"},
    {"gave", "give"}, {"given", "give"}, {"went", "go"}, {"gone", "go"}, {"grew", "grow"}, {"grown", "grow"}, {"held", "hold"},
    {"hid", "hide"}, {"hidden", "hide"}, {"knew", "know"}, {"known", "know"}, {"led", "lead"}, {"lost", "lose"}, {"made", "make"},
    {"meant", "mean"}, {"paid", "pay"}, {"ran", "run"}, {"rode", "ride"}, {"ridden", "ride"}, {"rose", "rise"}, {"risen", "rise"},
    {"said", "say"}, {"sang", "sing"}, {"sung", "sing"}, {"sank", "sink"}, {"sunk", "sink"}, {"sunken", "sink"}, {"saw", "see"},
    {"seen", "see"}, {"sold", "sell"}, {"sent", "send"}, {"shot", "shoot"}, {"spoke", "speak"}, {"spoken", "speak"}, {"spent", "spend"},
    {"stood", "stand"}, {"stole", "steal"}, {"stolen", "steal"}, {"struck", "strike"}, {"swam", "swim"}, {"swum", "swim"}, {"taught", "teach"},
    {"thought", "think"}, {"threw", "throw"}, {"thrown", "throw"}, {"told", "tell"}, {"took", "take"}, {"taken", "take"}, {"won", "win"},
    {"wore", "wear"}, {"worn", "wear"}, {"wrote", "write"}, {"written", "write"}, {"writer", "write"}, {"writers", "write"}, {"author", "write"},
    {"mice", "mouse"}, {"men", "man"}, {"women", "woman"}, {"children", "child"}, {"feet", "foot"}, {"teeth", "tooth"}, {"geese", "goose"},
    {"longest", "long"}, {"longer", "long"}, {"length", "long"}, {"tallest", "tall"}, {"taller", "tall"}, {"highest", "high"}, {"higher", "high"},
    {"height", "high"}, {"biggest", "big"}, {"bigger", "big"}, {"largest", "large"}, {"larger", "large"}, {"smallest", "small"},
    {"smaller", "small"}, {"deepest", "deep"}, {"deeper", "deep"}, {"depth", "deep"}, {"oldest", "old"}, {"older", "old"}, {"fastest", "fast"},
    {"faster", "fast"}, {"heaviest", "heavy"}, {"heavier", "heavy"}, {"greatest", "great"}, {"greater", "great"}, {"widest", "wide"},
    {"wider", "wide"}, {"width", "wide"}, {"hottest", "hot"}, {"hotter", "hot"}, {"coldest", "cold"}, {"colder", "cold"}, {"farthest", "far"},
    {"furthest", "far"}, {"closest", "close"}, {"nearest", "near"}, {"best", "good"}, {"better", "good"}, {"worst", "bad"}, {"worse", "bad"},
    {"inventor", "invent"}, {"inventors", "invent"}, {"founder", "found"}, {"founders", "found"}, {"discoverer", "discover"},
    {"painter", "paint"}, {"director", "direct"}, {"killed", "kill"}, {"killer", "kill"}, {"birth", "born"}, {"births", "born"},
    {"death", "die"}, {"deaths", "die"}, {"dead", "die"},
};
std::string term(const std::string &w)
{
    if (w.empty() || stop(w)) return std::string();
    static std::vector<std::pair<std::string, std::string>> m;
    if (m.empty()) { for (auto &x : IRREG) m.push_back({x[0], x[1]}); std::sort(m.begin(), m.end()); }
    auto it = std::lower_bound(m.begin(), m.end(), std::make_pair(w, std::string()));
    if (it != m.end() && it->first == w) return stem(it->second);
    return stem(w);
}

std::string plain(const char *s, size_t n)
{
    std::string o;
    o.reserve(n);
    for (size_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)s[i];
        if (c == 4) { i += 4; continue; }
        if (c == '\t') { o += ' '; continue; }
        if (c < 0x20) continue;
        o += (char)c;
    }
    return o;
}

// ---------------------------------------------------------------- sentences
static bool abbrev(const std::string &s, int dot)
{
    // the word before the full stop
    int a = dot;
    while (a > 0 && (isalpha((uint8_t)s[a - 1]) || s[a - 1] == '.')) a--;
    std::string w = s.substr(a, dot - a);
    if (w.empty()) return false;
    if (w.size() == 1 && isupper((uint8_t)w[0])) return true;            // J. R. R. Tolkien
    if (w.find('.') != std::string::npos) return true;                    // U.S. e.g. i.e.
    static const char *const A[] = {"Mr", "Mrs", "Ms", "Dr", "St", "Jr", "Sr", "Prof", "Gen", "Col", "Lt", "Sgt", "Capt", "Gov", "Rev",
                                    "vs", "etc", "approx", "c", "ca", "No", "Mt", "Ft", "Jan", "Feb", "Mar", "Apr", "Jun", "Jul", "Aug",
                                    "Sep", "Sept", "Oct", "Nov", "Dec", "Inc", "Ltd", "Co", "Corp", "Bros", "al", "cf", "approx", "est", "pop"};
    for (const char *x : A) if (w == x) return true;
    return false;
}
std::vector<std::pair<int, int>> sentences(const std::string &s)
{
    std::vector<std::pair<int, int>> v;
    int n = (int)s.size(), a = 0;
    while (a < n && s[a] == ' ') a++;
    for (int i = a; i < n; i++) {
        char c = s[i];
        if (c != '.' && c != '!' && c != '?') continue;
        int e = i + 1;
        while (e < n && (s[e] == '"' || s[e] == ')' || s[e] == '\'' || (uint8_t)s[e] == 0x94 || (uint8_t)s[e] == 0x92)) e++;
        if (e < n && s[e] != ' ') continue;
        int nx = e;
        while (nx < n && s[nx] == ' ') nx++;
        if (nx < n) {
            uint8_t d = (uint8_t)s[nx];
            if (!(isupper(d) || isdigit(d) || d == '"' || d == '(' || d == 0x93 || d >= 0xC0)) continue;
        }
        if (c == '.' && abbrev(s, i)) continue;
        if (c == '.' && i > 0 && isdigit((uint8_t)s[i - 1]) && nx < n && isdigit((uint8_t)s[nx]) && nx == e) continue;
        if (e - a >= 2) v.push_back({a, e});
        a = nx;
        i = nx - 1;
    }
    if (n - a >= 2) v.push_back({a, n});
    return v;
}
}  // namespace at
