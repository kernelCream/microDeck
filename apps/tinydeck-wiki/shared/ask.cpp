#include "ask.h"
#include "asktext.h"
#include "wdata.h"
#include "skills.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <ctype.h>
#include <algorithm>
#include <functional>

namespace plat { uint32_t ms(); }

namespace ask {
static FILE *f_terms, *f_tidx, *f_post, *f_psg, *f_art, *f_fbin, *f_fidx;
static long s_nfacts;
static long s_tblocks;
static uint32_t s_npsg, s_nart;
static float s_avg = 27;
static const float K1 = 1.2f;

static bool rd(FILE *f, uint64_t off, void *buf, size_t n)
{
    if (!f || fseek(f, (long)off, SEEK_SET) != 0) return false;
    return fread(buf, 1, n, f) == n;
}
static size_t rd_some(FILE *f, uint64_t off, void *buf, size_t n)
{
    if (!f || fseek(f, (long)off, SEEK_SET) != 0) return 0;
    return fread(buf, 1, n, f);
}
static long fsize(FILE *f)
{
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    return ftell(f);
}
static inline uint32_t u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

bool open(const std::string &wikidir)
{
    std::string d = wikidir + "/ask/";
    auto op = [&](const char *n) { return fopen((d + n).c_str(), "rb"); };
    f_terms = op("terms.bin"); f_tidx = op("terms.idx"); f_post = op("post.bin"); f_psg = op("psg.bin"); f_art = op("art.bin");
    if (!f_terms || !f_tidx || !f_post || !f_psg || !f_art) { s_npsg = 0; return false; }
    static char b1[1024], b2[512];
    setvbuf(f_terms, b1, _IOFBF, sizeof b1);
    setvbuf(f_psg, b2, _IOFBF, sizeof b2);
    setvbuf(f_post, nullptr, _IONBF, 0);
    f_fbin = op("facts.bin"); f_fidx = op("facts.idx");
    s_nfacts = f_fidx ? fsize(f_fidx) / 12 : 0;
    s_tblocks = fsize(f_tidx) / 32;
    s_npsg = (uint32_t)(fsize(f_psg) / 12);
    s_nart = (uint32_t)(fsize(f_art) / 4);
    FILE *fi = op("info.txt");
    if (fi) {
        char l[80];
        while (fgets(l, sizeof l, fi)) if (!strncmp(l, "avgdl=", 6)) s_avg = (float)atof(l + 6);
        fclose(fi);
    }
    return s_npsg > 0;
}
bool is_open() { return s_npsg > 0; }
int passages() { return (int)s_npsg; }

// ---------------------------------------------------------------- the index
struct Term { std::string t; float w = 1, idf = 0; uint32_t df = 0, off = 0, n = 0; bool title = false; };
static bool lookup(Term &T)
{
    if (!s_tblocks || T.t.empty()) return false;
    std::string q27 = T.t.substr(0, 27);
    long lo = 0, hi = s_tblocks - 1;
    while (lo < hi) {
        long mid = (lo + hi + 1) / 2;
        uint8_t b[32];
        if (!rd(f_tidx, (uint64_t)mid * 32, b, 32)) return false;
        std::string k((const char *)b + 5, std::min<int>(b[4], 27));
        if (k < q27) lo = mid;
        else hi = mid - 1;
    }
    uint8_t b[32];
    if (!rd(f_tidx, (uint64_t)lo * 32, b, 32)) return false;
    uint32_t off = u32(b);
    uint8_t buf[600];
    for (int n = 0; n < 200; n++) {
        size_t got = rd_some(f_terms, off, buf, sizeof buf);
        if (got < 13) return false;
        int l = buf[0];
        if ((size_t)(1 + l + 12) > got) return false;
        std::string k((const char *)buf + 1, l);
        if (k == T.t) {
            T.df = u32(buf + 1 + l);
            T.off = u32(buf + 5 + l);
            T.n = u32(buf + 9 + l);
            T.idf = logf(1.0f + (s_npsg - T.df + 0.5f) / (T.df + 0.5f));
            return true;
        }
        if (k > T.t) return false;
        off += 1 + l + 12;
    }
    return false;
}
struct Psg { uint32_t art, off; uint16_t len; uint8_t kind, pop; };
static bool psg(uint32_t pid, Psg &p)
{
    uint8_t b[12];
    if (pid >= s_npsg || !rd(f_psg, (uint64_t)pid * 12, b, 12)) return false;
    p.art = u32(b); p.off = u32(b + 4); p.len = (uint16_t)(b[8] | b[9] << 8); p.kind = b[10]; p.pop = b[11];
    return true;
}
static bool art_range(int art, uint32_t &a, uint32_t &b)
{
    uint8_t x[8];
    if (art < 0 || (uint32_t)art + 1 >= s_nart || !rd(f_art, (uint64_t)art * 4, x, 8)) return false;
    a = u32(x); b = u32(x + 4);
    return true;
}
struct Cand { uint32_t pid; float score; int matched; };
// every passage with any of the words, scored as BM25 does; the best n kept
static void retrieve(const std::vector<Term> &terms, const std::vector<std::pair<uint32_t, uint32_t>> &boost, std::vector<Cand> &top, int n)
{
    struct Rd { const Term *t; uint32_t i = 0; uint8_t buf[2048]; int bn = 0, bi = 0; uint32_t pid = 0; uint8_t imp = 0; bool done = false; };
    std::vector<Rd *> rs;
    for (auto &t : terms) if (t.n) { Rd *r = new Rd(); r->t = &t; rs.push_back(r); }
    auto next = [](Rd *r) {
        if (r->bi >= r->bn) {
            if (r->i >= r->t->n) { r->done = true; return; }
            uint32_t k = std::min<uint32_t>(512, r->t->n - r->i);
            if (!rd(f_post, (uint64_t)r->t->off + (uint64_t)r->i * 4, r->buf, k * 4)) { r->done = true; return; }
            r->i += k;
            r->bn = (int)k;
            r->bi = 0;
        }
        const uint8_t *e = r->buf + r->bi * 4;
        r->pid = e[0] | e[1] << 8 | e[2] << 16;
        r->imp = e[3];
        r->bi++;
    };
    for (Rd *r : rs) next(r);
    top.clear();
    int low = -1;
    for (;;) {
        uint32_t m = 0xFFFFFFFF;
        for (Rd *r : rs) if (!r->done && r->pid < m) m = r->pid;
        if (m == 0xFFFFFFFF) break;
        float s = 0;
        int matched = 0;
        for (Rd *r : rs) {
            if (r->done || r->pid != m) continue;
            s += r->t->idf * r->t->w * r->imp / 255.0f * (K1 + 1);
            if (r->t->w >= 0.9f) matched++;
            next(r);
        }
        for (auto &b : boost) if (m >= b.first && m < b.second) { s *= 1.5f; break; }
        if ((int)top.size() < n) {
            top.push_back({m, s, matched});
            if (low < 0 || s < top[low].score) low = (int)top.size() - 1;
        } else if (s > top[low].score) {
            top[low] = {m, s, matched};
            low = 0;
            for (int i = 1; i < (int)top.size(); i++) if (top[i].score < top[low].score) low = i;
        }
    }
    for (Rd *r : rs) delete r;
    std::sort(top.begin(), top.end(), [](const Cand &a, const Cand &b) { return a.score > b.score; });
}

// ---------------------------------------------------------------- reading the question
enum AType { T_ANY, T_DATE, T_NUM, T_PERSON, T_PLACE, T_REASON };
struct Rel {
    const char *cues;      // words of the question that ask for it (as typed, folded)
    const char *keys;      // infobox keys that hold it (words, '|' between keys)
    int type;              // what the answer is
    const char *more;      // words to look for as well
};
static const Rel RELS[] = {
    {"capital", "capital", T_PLACE, "capital"},
    {"population populated inhabitants", "population|population total|population estimate|population census|pop", T_NUM, "population people"},
    {"born birth birthday", "born|birth date|date of birth|birth place|place of birth", T_DATE, "born"},
    {"die died death dead", "died|death date|date of death|death place|place of death", T_DATE, "died death"},
    {"old age", "born|birth date|age", T_DATE, "born age"},
    {"currency money", "currency", T_ANY, "currency"},
    {"language languages speak spoken", "official languages|languages|language|official language|national language", T_ANY, "language spoken"},
    {"area big large size", "area|area total|area km2|total area|size", T_NUM, "area square kilometres"},
    {"tall height high", "height|elevation|highest elevation|elevation m|height m", T_NUM, "height tall metres feet"},
    {"long length", "length|length km|total length", T_NUM, "length long kilometres"},
    {"deep depth", "depth|max depth|maximum depth", T_NUM, "depth deep"},
    {"founded found established start started formed formation", "founded|established|formation|foundation|formed|established date|founded date|founder|founders|founded by", T_DATE, "founded established"},
    {"founder", "founder|founders|founded by", T_PERSON, "founded"},
    {"wrote written author write writer", "author|writer|written by|writers", T_PERSON, "wrote written"},
    {"directed director", "director|directed by", T_PERSON, "directed"},
    {"painted painter artist", "artist|painter", T_PERSON, "painted"},
    {"invented inventor invent", "inventor|invented by", T_PERSON, "invented"},
    {"released release", "released|release date|release|first aired", T_DATE, "released"},
    {"president leader ruler head king queen monarch minister chancellor mayor governor emperor", "leader name|incumbent|leader|president|monarch|mayor|governor|head of state|head", T_PERSON, ""},
    {"headquarters headquartered based", "headquarters|hq location|location", T_PLACE, "headquarters"},
    {"wife husband spouse married", "spouse|spouses|partner", T_PERSON, "married"},
    {"children kids sons daughters", "children|issue", T_ANY, "children"},
    {"parents father mother", "parents|father|mother", T_PERSON, ""},
    {"job occupation profession work", "occupation|profession|occupations|known for", T_ANY, ""},
    {"genre genres", "genre|genres", T_ANY, "genre"},
    {"religion", "religion|religions", T_ANY, "religion"},
    {"anthem", "anthem|national anthem", T_ANY, "anthem"},
    {"motto", "motto", T_ANY, "motto"},
    {"timezone zone", "time zone|timezone|utc offset", T_ANY, "time zone"},
    {"gdp economy", "gdp|gdp nominal|gdp ppp", T_NUM, "gdp"},
    {"continent", "continent", T_PLACE, "continent"},
    {"country nation", "country|nation|nationality", T_PLACE, ""},
    {"located location where", "location|country|region|state|continent", T_PLACE, "located"},
    {"members member", "members|current members|past members", T_PERSON, "members"},
    {"nickname nicknames", "nickname|nicknames", T_ANY, "nickname"},
    {"team club play plays played", "club|current team|team|clubs", T_ANY, "plays"},
    {"party", "party|political party", T_ANY, "party"},
    {"symbol", "symbol", T_ANY, "symbol"},
    {"boiling boil", "boiling point", T_NUM, "boiling"},
    {"melting melt", "melting point", T_NUM, "melting"},
    {"mass weight heavy weigh weighs", "mass|weight", T_NUM, "weigh mass kilograms"},
    {"speed fast", "speed|top speed|maximum speed", T_NUM, "speed fast"},
    {"distance far", "distance|semi major axis|semimajor|mean distance|aphelion|perihelion", T_NUM, "distance away kilometres"},
    {"diameter radius wide width", "diameter|radius|mean radius|equatorial radius|width", T_NUM, "diameter wide"},
    {"temperature hot cold", "temperature|mean temperature|surface temp", T_NUM, "temperature degrees"},
    {"moons satellites", "satellites|moons", T_NUM, "moons"},
    {"lifespan live lives living", "lifespan|life span", T_NUM, "live"},
    {"eat eats food diet", "diet|food", T_ANY, "eat food"},
    {"orbit orbits", "orbit|orbits", T_ANY, "orbit"},
    {"discovered discovery discoverer", "discovered by|discoverer|discovered|discovery date", T_PERSON, "discovered"},
    {"named name", "named after|etymology|name", T_ANY, "named"},
    {"owner owns owned", "owner|owners|parent|owned by", T_ANY, "owned"},
    {"employees workers", "employees|num employees", T_NUM, "employees"},
    {"atomic", "atomic number", T_NUM, "atomic number"},
    {"sink sank sunk sinking", "fate|sunk|sank", T_DATE, "sank"},
    {"year", "", T_DATE, ""},
};
static bool has_word(const char *list, const std::string &w)
{
    size_t n = w.size();
    for (const char *p = list; *p;) {
        while (*p == ' ') p++;
        const char *e = p;
        while (*e && *e != ' ') e++;
        if ((size_t)(e - p) == n && !memcmp(p, w.data(), n)) return true;
        p = e;
    }
    return false;
}
static const char *const QWORDS = "who whom whose what when where why how which";
// question words and what is said around them: not things to look up
static const char *const GENERIC = "name year years people person country city place number first last largest biggest smallest best most kind type "
                                   "mean means meaning called call happened happen do does did make made use used thing things good bad famous "
                                   "many much long old tall big high far deep fast define explain describe tell know about please hey hi end ended ending start "
                                   "started begin began finish finished over man men woman women part side top bottom way ways time times";
struct Q {
    std::string raw;
    std::vector<at::Tok> w;          // the cleaned question's words
    int type = T_ANY;
    std::vector<const Rel *> rels;
    bool define = false;             // "what is X", "who was X", "tell me about X"
    int def_from = 0;                // where X starts
    bool pronoun = false;
    std::string superl;              // "largest", "first": the answer is not the thing named
    bool want_time = false;          // how long do they live, how long does it take: years, days...
    std::vector<Term> terms;
};
static const char *const PREFIXES[] = {"can you tell me", "could you tell me", "do you know", "i want to know", "i would like to know",
                                       "tell me about", "what do you know about", "tell me", "please", "hey", "ok", "okay", "so",
                                       "give me", "show me", "explain", "describe", "define", "what is meant by", "who or what is"};
static bool starts_with(const std::vector<at::Tok> &w, const char *phrase, size_t *n)
{
    std::vector<std::string> p;
    const char *s = phrase;
    while (*s) {
        while (*s == ' ') s++;
        const char *e = s;
        while (*e && *e != ' ') e++;
        if (e > s) p.push_back(std::string(s, e - s));
        s = e;
    }
    if (p.size() > w.size()) return false;
    for (size_t i = 0; i < p.size(); i++) if (w[i].w != p[i]) return false;
    *n = p.size();
    return true;
}
static void read_question(const std::string &text, Q &q)
{
    q.raw = text;
    q.w = at::tokens(text);
    // what is said before the question itself
    bool explain = false;
    for (int again = 0; again < 3; again++) {
        for (const char *p : PREFIXES) {
            size_t n;
            if (starts_with(q.w, p, &n) && n < q.w.size()) {
                if (!strcmp(p, "tell me about") || !strcmp(p, "what do you know about") || !strcmp(p, "define") || !strcmp(p, "explain") ||
                    !strcmp(p, "describe") || !strcmp(p, "what is meant by") || !strcmp(p, "who or what is")) explain = true;
                q.w.erase(q.w.begin(), q.w.begin() + n);
                break;
            }
        }
    }
    auto W = [&](size_t i) { return i < q.w.size() ? q.w[i].w : std::string(); };
    std::string w0 = W(0), w1 = W(1), w2 = W(2);
    if (w0 == "when" || ((w0 == "what" || w0 == "which" || w0 == "in") && (w1 == "year" || w1 == "date" || w1 == "century" || w1 == "decade" || w2 == "year")))
        q.type = T_DATE;
    else if (w0 == "where") q.type = T_PLACE;
    else if (w0 == "who" || w0 == "whom" || w0 == "whose") q.type = T_PERSON;
    else if (w0 == "why") q.type = T_REASON;
    else if (w0 == "how" && (w1 == "many" || w1 == "much")) q.type = T_NUM;
    else if (w0 == "how" && w1 == "old") q.type = T_DATE;
    else if (w0 == "how" && has_word("tall high long big large far deep heavy fast wide hot cold small", w1)) q.type = T_NUM;
    // the relations it names
    for (size_t i = 0; i < q.w.size(); i++) {
        for (const Rel &r : RELS) {
            if (!has_word(r.cues, q.w[i].w)) continue;
            if (!strcmp(r.cues, "year")) continue;
            // "the smallest country": not a question about a country's country
            if (!strcmp(r.cues, "country nation") && !(i > 0 && has_word("which what", q.w[i - 1].w))) continue;
            // "big"/"old"/"high"... only ask for something after "how"
            if (has_word("big large high old long far fast deep wide hot cold age size live lives living work play plays name named where", q.w[i].w) &&
                !(i > 0 && q.w[i - 1].w == "how") && !(i == 0 && q.w[i].w == "where") && q.w[i].w != "size" && q.w[i].w != "named") continue;
            if (std::find(q.rels.begin(), q.rels.end(), &r) == q.rels.end()) q.rels.push_back(&r);
        }
    }
    if (w0 == "where" && q.rels.empty()) for (const Rel &r : RELS) if (!strcmp(r.cues, "located location where")) q.rels.push_back(&r);
    if (q.type == T_ANY && !q.rels.empty() && q.rels[0]->type != T_ANY && (w0 == "what" || w0 == "which" || w0 == "how")) q.type = q.rels[0]->type;
    // how long do X live: their lifespan, not their length
    bool how_long = false, lives = false;
    for (size_t i = 0; i + 1 < q.w.size(); i++) if (q.w[i].w == "how" && q.w[i + 1].w == "long") how_long = true;
    for (auto &t : q.w) if (has_word("live lives living", t.w)) lives = true;
    for (auto &t : q.w) if (how_long && has_word("live lives living last lasts lasted take takes took stay survive", t.w)) q.want_time = true;
    if (how_long && lives) {
        q.rels.clear();
        for (const Rel &r : RELS) if (!strncmp(r.keys, "lifespan", 8)) q.rels.push_back(&r);
        q.type = T_NUM;
    }
    // how many people live in X: its population
    bool people = false, live = false;
    for (auto &t : q.w) { if (t.w == "people" || t.w == "inhabitants" || t.w == "residents") people = true; if (t.w == "live" || t.w == "lives" || t.w == "living") live = true; }
    if (people && (live || q.type == T_NUM)) {
        for (const Rel &r : RELS) if (!strncmp(r.keys, "population", 10) && std::find(q.rels.begin(), q.rels.end(), &r) == q.rels.end()) q.rels.insert(q.rels.begin(), &r);
        q.rels.erase(std::remove_if(q.rels.begin(), q.rels.end(), [](const Rel *r) { return !strncmp(r->keys, "lifespan", 8); }), q.rels.end());
        q.type = T_NUM;
    }
    // "what is X", "who was X", "X"
    size_t n = 0;
    if ((w0 == "what" || w0 == "who") && has_word("is are was were s", w1)) {
        n = 2;
        if (has_word("a an the", W(2))) n = 3;
        q.define = true;
    } else if (w0 == "what" && w1 == "does" && q.w.size() >= 4 && q.w.back().w == "mean") {
        n = 2;
        q.define = true;
    } else if (explain || !has_word(QWORDS, w0)) {
        q.define = true;
        n = has_word("a an the", w0) ? 1 : 0;
    }
    q.def_from = (int)n;
    for (auto &t : q.w) if (has_word("he she it they him her his its their them hers", t.w)) q.pronoun = true;
    for (auto &t : q.w)
        if (has_word("largest biggest smallest tallest highest longest shortest oldest youngest fastest slowest deepest heaviest hottest coldest "
                     "first last most least best worst richest closest nearest farthest", t.w)) { q.superl = t.w; break; }
}
// words that mean much the same, looked for as well (at half the weight)
static const char *const SYN[][2] = {
    {"man", "person"}, {"men", "people"}, {"woman", "person"}, {"women", "people"}, {"film", "movie"}, {"films", "movies"}, {"movie", "film"},
    {"kill", "murder"}, {"killed", "murdered"}, {"car", "automobile"}, {"cars", "vehicles"}, {"begin", "start"}, {"start", "begin"},
    {"end", "finish"}, {"ended", "finished"}, {"country", "nation"}, {"city", "town"}, {"kids", "children"}, {"buy", "purchase"},
    {"big", "large"}, {"large", "big"}, {"small", "little"}, {"fast", "quick"}, {"invent", "create"}, {"invented", "created"},
    {"made", "created"}, {"make", "create"}, {"job", "work"}, {"sick", "ill"}, {"illness", "disease"}, {"disease", "illness"},
    {"doctor", "physician"}, {"ship", "boat"}, {"boat", "ship"}, {"world", "earth"}, {"planet", "world"}, {"song", "single"},
    {"singer", "musician"}, {"band", "group"}, {"king", "monarch"}, {"queen", "monarch"}, {"leader", "president"}, {"start", "founded"},
    {"began", "started"}, {"happy", "joy"}, {"house", "home"}, {"live", "inhabit"}, {"discover", "find"}, {"discovered", "found"},
};

// ---------------------------------------------------------------- the things a question names
struct Ent { int id; int from, len; int score; bool redirect; };
static std::string join(const std::vector<at::Tok> &w, int a, int n)
{
    std::string s;
    for (int i = a; i < a + n; i++) { if (i > a) s += ' '; s += w[i].w; }
    return s;
}
static bool is_cue(const std::string &w)
{
    for (const Rel &r : RELS) if (has_word(r.cues, w)) return true;
    return false;
}
static std::vector<Ent> find_things(const Q &q)
{
    std::vector<Ent> found;
    int n = (int)q.w.size();
    std::vector<bool> used(n, false);
    for (int len = std::min(n, 6); len >= 1; len--) {
        for (int a = 0; a + len <= n; a++) {
            bool clash = false;
            for (int i = a; i < a + len; i++) if (used[i]) clash = true;
            if (clash) continue;
            const std::string &first = q.w[a].w, &last = q.w[a + len - 1].w;
            if (at::stop(last) || (at::stop(first) && first != "the")) continue;
            if (len == 1 && (has_word(GENERIC, first) || has_word(QWORDS, first))) continue;
            bool all_generic = true;
            for (int i = a; i < a + len; i++) if (!has_word(GENERIC, q.w[i].w) && !is_cue(q.w[i].w) && !at::stop(q.w[i].w)) all_generic = false;
            if (all_generic) continue;
            std::string key = join(q.w, a, len);
            std::vector<wd::Exact> ex = wd::exact(key, 3);
            if (ex.empty() && len == 1 && key.size() > 3 && key.back() == 's') {
                // pandas -> panda, countries -> country
                std::string one = key.substr(0, key.size() - 1);
                ex = wd::exact(one, 3);
                if (ex.empty() && key.size() > 4 && !key.compare(key.size() - 3, 3, "ies")) ex = wd::exact(key.substr(0, key.size() - 3) + "y", 3);
                if (ex.empty() && key.size() > 4 && !key.compare(key.size() - 2, 2, "es")) ex = wd::exact(key.substr(0, key.size() - 2), 3);
            }
            if (ex.empty()) continue;
            // the longer the better, then the first named; a single word that is only a cue ("capital") counts last
            int sc = len * 1000 - a * 40 + ex[0].score / 4;
            if (len == 1 && is_cue(first)) sc -= 900;
            found.push_back({ex[0].id, a, len, sc, ex[0].redirect});
            for (int i = a; i < a + len; i++) used[i] = true;
        }
    }
    // "president of france": the office, and France too
    size_t n_found = found.size();
    for (size_t k = 0; k < n_found; k++) {
        Ent e = found[k];
        if (e.len < 2) continue;
        bool cue = false;
        for (int i = e.from; i < e.from + e.len; i++) if (is_cue(q.w[i].w)) cue = true;
        if (!cue) continue;
        for (int len = e.len - 1; len >= 1; len--)
            for (int a = e.from; a + len <= e.from + e.len; a++) {
                bool has_cue = false;
                for (int i = a; i < a + len; i++) if (is_cue(q.w[i].w) || at::stop(q.w[i].w)) has_cue = true;
                if (has_cue) continue;
                std::vector<wd::Exact> ex = wd::exact(join(q.w, a, len), 2);
                if (ex.empty()) continue;
                bool dup = false;
                for (auto &f : found) if (f.id == ex[0].id) dup = true;
                if (!dup) found.push_back({ex[0].id, a, len, len * 1000 - 500 + ex[0].score / 4, ex[0].redirect});
                len = 0;
                break;
            }
    }
    std::sort(found.begin(), found.end(), [](const Ent &x, const Ent &y) { return x.score > y.score; });
    return found;
}

// ---------------------------------------------------------------- an article's start: description, infobox, lead
struct Unit {             // a sentence (or list item) that may hold the answer
    std::string s;
    int art;
    float psg_score;      // its passage's score
    bool lead, first, ent;
    int order;
    float score = 0;
};
struct Head {
    int id = -1;
    std::string title, desc;
    std::vector<std::pair<std::string, std::string>> facts;
    bool disambig = false;
    std::vector<int> links;            // a disambiguation page's meanings
    std::vector<std::string> paras;    // the first paragraphs (plain)
};
static std::string clean_value(const std::string &v)
{
    std::string s = at::plain(v.data(), v.size());
    while (!s.empty() && (s.back() == ' ' || s.back() == ',')) s.pop_back();
    size_t a = 0;
    while (a < s.size() && s[a] == ' ') a++;
    return s.substr(a);
}
// what is left of wiki markup the converter missed: not text to answer from
static bool junk(const std::string &p)
{
    if (p.size() < 3) return true;
    uint8_t c = (uint8_t)p[0];
    if (c == '|' || c == '}' || c == '{' || c == '!' || (c >= 'a' && c <= 'z')) return true;
    return p.find("|-") != std::string::npos || p.find("{|") != std::string::npos || p.find("|}") != std::string::npos ||
           p.find("]]") != std::string::npos || p.find("[[") != std::string::npos || p.find("style=") != std::string::npos ||
           !p.compare(0, 21, "This article is about") || !p.compare(0, 14, "For other uses") || !p.compare(0, 8, "For the ") ||
           !p.compare(0, 9, "See also:") || !p.compare(0, 13, "Main article:");
}
// the whole infobox, for the articles that had more rows than they keep (tools/mkfacts.py)
static bool all_facts(int id, std::vector<std::pair<std::string, std::string>> &out)
{
    if (!s_nfacts || !f_fbin) return false;
    long lo = 0, hi = s_nfacts - 1;
    uint8_t e[12];
    while (lo <= hi) {
        long mid = (lo + hi) / 2;
        if (!rd(f_fidx, (uint64_t)mid * 12, e, 12)) return false;
        int a = (int)u32(e);
        if (a == id) break;
        if (a < id) lo = mid + 1; else hi = mid - 1;
    }
    if (lo > hi || (int)u32(e) != id) return false;
    uint32_t off = u32(e + 4), len = std::min<uint32_t>(u32(e + 8), 12000);
    std::string b(len, '\0');
    if (!rd(f_fbin, off, &b[0], len)) return false;
    out.clear();
    size_t pos = 0;
    while (pos < b.size()) {
        size_t n = b.find('\n', pos);
        if (n == std::string::npos) n = b.size();
        std::string row = b.substr(pos, n - pos);
        pos = n + 1;
        size_t t = row.find('\t');
        if (t != std::string::npos) out.push_back({row.substr(0, t), clean_value(row.substr(t + 1))});
    }
    return true;
}
static void read_head(int id, Head &h, size_t want = 9000)
{
    h = Head();
    h.id = id;
    std::string raw;
    wd::article_stream(id, [&](const char *p, size_t n) { raw.append(p, std::min(n, want - raw.size())); return raw.size() < want; });
    size_t pos = 0;
    int line = 0, paras = 0;
    bool in_lead = true;
    while (pos < raw.size()) {
        size_t e = raw.find('\n', pos);
        if (e == std::string::npos) { if (raw.size() >= want) break; e = raw.size(); }
        const char *l = raw.data() + pos;
        size_t n = e - pos;
        pos = e + 1;
        int ln = line++;
        if (ln == 0) { h.title.assign(l, n); continue; }
        if (ln == 1) { h.desc = at::plain(l, n); continue; }
        if (!n) continue;
        uint8_t c = (uint8_t)l[0];
        if (c == 0x13) {
            std::string row(l + 1, n - 1);
            size_t t = row.find('\t');
            if (t != std::string::npos) h.facts.push_back({row.substr(0, t), clean_value(row.substr(t + 1))});
            continue;
        }
        if (c == 0x10) { in_lead = false; continue; }
        if (c == 0x11 || c == 0x12) {
            // a meaning: the link the item starts with
            if (h.disambig && h.links.size() < 12) {
                size_t i = 2;
                while (i < n && ((uint8_t)l[i] == 2 || (uint8_t)l[i] == 3 || l[i] == ' ' || l[i] == '"')) i++;
                if (i + 4 < n && (uint8_t)l[i] == 4) h.links.push_back((int)wd::dec_id((const uint8_t *)l + i + 1));
            }
            if (paras < 14) { h.paras.push_back("\x11" + at::plain(l + 2, n - 2)); }
            continue;
        }
        if (c == 0x14) {
            // a table row of two cells, "Key:" and its value: a fact too
            std::string row = at::plain(l + 1, n - 1);
            size_t t = std::string(l + 1, n - 1).find('\t');
            std::string r2(l + 1, n - 1);
            if (t != std::string::npos && r2.find('\t', t + 1) == std::string::npos) {
                std::string k = at::plain(r2.data(), t), v = clean_value(r2.substr(t + 1));
                while (!k.empty() && (k.back() == ':' || k.back() == ' ')) k.pop_back();
                if (!k.empty() && k.size() < 40 && !v.empty()) h.facts.push_back({k, v});
            }
            continue;
        }
        if (c >= 0x15 && c <= 0x19 && c != 0x18) continue;
        std::string p = at::plain(l + (c == 0x18 ? 1 : 0), n - (c == 0x18 ? 1 : 0));
        if (p.size() > 3 && p[0] == '|' && p[1] == '}') { size_t k = p.find_first_not_of("|} "); p = k == std::string::npos ? std::string() : p.substr(k); }
        if (junk(p)) continue;
        if (paras == 0 && in_lead) {
            std::string low;
            for (char ch : p) low += (char)tolower((unsigned char)ch);
            if (low.find("may mean") != std::string::npos || low.find("may refer to") != std::string::npos || low.find("can mean") != std::string::npos ||
                low.find("might mean") != std::string::npos || low.find("could mean") != std::string::npos || low.find("may be") == low.size() - 7)
                h.disambig = true;
        }
        if (paras < 14) h.paras.push_back(p);
        paras++;
    }
    {
        // the rows that did not fit in the article: the table's own, plus what came from it
        std::vector<std::pair<std::string, std::string>> all;
        if (all_facts(id, all)) {
            for (auto &f : h.facts) {
                bool dup = false;
                for (auto &g : all) if (g.first == f.first) dup = true;
                if (!dup) all.push_back(f);
            }
            h.facts.swap(all);
        }
    }
    if (junk(h.desc)) h.desc.clear();
    std::string dl;
    for (char ch : h.desc) dl += (char)tolower((unsigned char)ch);
    if (dl.find("disambiguation") != std::string::npos) h.disambig = true;
}

static bool in(const std::vector<std::string> &v, const std::string &x) { return std::find(v.begin(), v.end(), x) != v.end(); }
static std::vector<std::string> stems_of(const std::string &s)
{
    std::vector<std::string> v;
    at::tokens(s.data(), s.size(), [&](const std::string &w, int, int) { std::string t = at::term(w); if (!t.empty()) v.push_back(t); });
    return v;
}

// ---------------------------------------------------------------- what an answer looks like
struct Span { int a, b; float bonus; };
static bool is_month(const std::string &w)
{
    static const char *const M = "january february march april may june july august september october november december jan feb mar apr jun jul aug sep sept oct nov dec";
    return has_word(M, w);
}
static bool is_num(const std::string &w) { if (w.empty()) return false; for (char c : w) if (!isdigit((unsigned char)c)) return false; return true; }
static bool is_year(const std::string &w)
{
    if (w.size() == 5 && w.back() == 's' && is_num(w.substr(0, 4))) return true;   // 1990s
    if (!is_num(w) || w.size() < 3 || w.size() > 4) return false;
    int y = atoi(w.c_str());
    return y >= 100 && y <= 2100;
}
static std::vector<Span> date_spans(const std::string &s, const std::vector<at::Tok> &t)
{
    std::vector<Span> v;
    for (size_t i = 0; i < t.size(); i++) {
        if (is_month(t[i].w) && (t[i].w != "may" || (i + 1 < t.size() && is_num(t[i + 1].w)) || (i > 0 && is_num(t[i - 1].w)))) {
            int a = t[i].a, b = t[i].b;
            float bonus = 1;
            if (i > 0 && is_num(t[i - 1].w) && t[i - 1].w.size() <= 2) a = t[i - 1].a;
            size_t j = i + 1;
            if (j < t.size() && is_num(t[j].w) && t[j].w.size() <= 2) { b = t[j].b; j++; }
            if (j < t.size() && is_year(t[j].w)) { b = t[j].b; bonus = 1.6f; j++; }
            v.push_back({a, b, bonus});
            i = j - 1;
            continue;
        }
        if (is_year(t[i].w)) {
            int b = t[i].b;
            if (i + 1 < t.size() && has_word("bc bce ad ce", t[i + 1].w)) b = t[i + 1].b;
            v.push_back({t[i].a, b, 1.2f});
            continue;
        }
        if (i + 1 < t.size() && t[i + 1].w == "century" && t[i].w.size() >= 3 && isdigit((unsigned char)t[i].w[0])) v.push_back({t[i].a, t[i + 1].b, 1.0f});
    }
    (void)s;
    return v;
}
static const char *const UNITS = "km kilometres kilometers kilometre kilometer metres meters metre meter m cm mm miles mile feet foot ft inches inch in "
                                 "kg kilograms kilogram grams gram g tonnes tons tonne ton pounds pound lb lbs percent people inhabitants residents years year "
                                 "days hours minutes seconds degrees celsius fahrenheit kelvin c f k mph kmh km2 mi2 square sq light au litres liters "
                                 "dollars euros pounds species members times moons islands states countries languages";
static const char *const SCALE = "thousand million billion trillion hundred";
static const char *const NUMWORDS = "one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen "
                                    "eighteen nineteen twenty thirty forty fifty sixty seventy eighty ninety hundred thousand dozen dozens hundreds thousands millions";
static std::vector<Span> num_spans(const std::string &s, const std::vector<at::Tok> &t, const std::vector<std::string> &asked)
{
    std::vector<Span> v;
    auto counts = [&](size_t j) { return j < t.size() && in(asked, at::term(t[j].w)); };   // "eight legs"
    for (size_t i = 0; i < t.size(); i++) {
        if (has_word(NUMWORDS, t[i].w)) {
            int a = t[i].a, b = t[i].b;
            size_t j = i + 1;
            while (j < t.size() && (has_word(NUMWORDS, t[j].w) || has_word(SCALE, t[j].w)) && t[j].a - b <= 2) { b = t[j].b; j++; }
            v.push_back({a, b, (counts(j) ? 2.4f : 0.7f) * (t[i].w == "one" ? 0.4f : 1.0f)});
            i = j - 1;
            continue;
        }
        if (!isdigit((unsigned char)t[i].w[0])) continue;
        if (!is_num(t[i].w) && !is_year(t[i].w)) {
            // 8848m, 5km: a number and its unit in one; 9th, 1st: no
            size_t k = 0;
            while (k < t[i].w.size() && isdigit((unsigned char)t[i].w[k])) k++;
            if (has_word(UNITS, t[i].w.substr(k)) && t[i].w.substr(k) != "th") v.push_back({t[i].a, t[i].b, 1.8f});
            continue;
        }
        int a = t[i].a, b = t[i].b;
        size_t j = i + 1;
        // 3.14
        if (j < t.size() && b < (int)s.size() && s[b] == '.' && t[j].a == b + 1 && is_num(t[j].w)) { b = t[j].b; j++; }
        float bonus = 1;
        // 13 to 20, 10-15: one span
        if (j + 1 < t.size() && (t[j].w == "to" || t[j].w == "and") && is_num(t[j + 1].w) && t[j + 1].a - b <= 5) { b = t[j + 1].b; j += 2; }
        else if (j < t.size() && is_num(t[j].w) && t[j].a - b == 1 && (s[b] == '-' || (uint8_t)s[b] == 0x96)) { b = t[j].b; j++; }
        if (b < (int)s.size() && s[b] == '%') { b++; bonus = 1.5f; }
        if (j < t.size() && has_word(SCALE, t[j].w)) { b = t[j].b; j++; bonus = 1.5f; }
        if (j < t.size() && has_word(UNITS, t[j].w) && t[j].a - b <= 2) {
            b = t[j].b; j++; bonus = 1.8f;
            if (j < t.size() && (t[j - 1].w == "square" || t[j - 1].w == "sq" || t[j - 1].w == "light") && has_word(UNITS, t[j].w)) { b = t[j].b; j++; }
        }
        if (is_year(t[i].w) && bonus == 1) bonus = 0.5f;   // a year, likely: not a count
        if (counts(j) || (j > i + 1 && counts(j - 1) && bonus >= 1.8f)) bonus = std::max(bonus, 2.4f);
        v.push_back({a, b, bonus});
        i = j - 1;
    }
    return v;
}
static const char *const NOT_NAMES = "the a an it he she they in on at this that these those his her its there however after before during when while "
                                     "also as from by for with some many most if but and or because since although today later then one two first "
                                     "january february march april may june july august september october november december monday tuesday wednesday "
                                     "thursday friday saturday sunday i we you our";
static std::vector<Span> name_spans(const std::string &s, const std::vector<at::Tok> &t, bool person)
{
    std::vector<Span> v;
    for (size_t i = 0; i < t.size(); i++) {
        uint8_t c0 = (uint8_t)s[t[i].a];
        if (!(isupper(c0) || (c0 >= 0xC0 && c0 <= 0xDE))) continue;
        if (has_word(NOT_NAMES, t[i].w)) continue;
        size_t j = i + 1;
        int b = t[i].b, words = 1;
        while (j < t.size()) {
            uint8_t c = (uint8_t)s[t[j].a];
            bool cap = isupper(c) || (c >= 0xC0 && c <= 0xDE);
            bool gap_ok = t[j].a - b <= 2 && s.compare(b, 1, ",") != 0;   // a space, or ". " after an initial; not a list
            if (cap && gap_ok && !has_word("the it he she they in", t[j].w)) { b = t[j].b; words++; j++; continue; }
            if (has_word("of de da van von der del di la le bin al", t[j].w) && j + 1 < t.size() && isupper((uint8_t)s[t[j + 1].a]) && gap_ok &&
                t[j + 1].a - t[j].b <= 2) {
                b = t[j + 1].b; words += 2; j += 2; continue;
            }
            break;
        }
        float bonus = person ? (words >= 2 ? 1.6f : 0.8f) : 1.0f;
        v.push_back({t[i].a, b, bonus});
        i = j - 1;
    }
    return v;
}

// ---------------------------------------------------------------- the answer
struct Scored { Unit u; int sp_a = -1, sp_b = -1; };
static std::string trim_text(const std::string &s, size_t max)
{
    if (s.size() <= max) return s;
    size_t cut = s.rfind(' ', max);
    if (cut == std::string::npos || cut < max / 2) cut = max;
    return s.substr(0, cut) + "...";
}
static std::string short_value(const std::string &v)
{
    // the first part of a long value: up to a comma or a bracket, at most ~70 letters
    if (v.size() <= 70) return v;
    size_t c = v.find_first_of(";(", 20);
    if (c != std::string::npos && c < 70) return v.substr(0, c);
    return trim_text(v, 70);
}

Answer answer(const std::string &question, Context &ctx, void (*step)(const char *))
{
    uint32_t t0 = plat::ms();
    Answer A;
    auto done = [&]() -> Answer & { A.ms = plat::ms() - t0; ctx.last_q = question; if (A.article >= 0) ctx.last_article = A.article; return A; };
    if (skills::answer(question, A)) return done();
    if (!s_npsg) {
        A.kind = K_CHAT;
        A.text = "The answers come from the encyclopedia on the SD card, and its Ask index is missing: copy wiki/simple/ask to the card.";
        return done();
    }
    Q q;
    read_question(question, q);
    if (q.w.empty()) { A.kind = K_CHAT; A.text = "Ask me anything: who, what, when, where, how many..."; return done(); }
    if (step) step("Reading the question");
    std::vector<Ent> ents = find_things(q);
    char dbg[256];
    // nothing named, but "he", "it": the last answer's subject
    if (ents.empty() && q.pronoun && ctx.last_article >= 0) ents.push_back({ctx.last_article, -1, 0, 500, false});
    // ---- the words to look for, and how much each counts
    std::vector<std::string> ent_terms;
    for (auto &e : ents) for (int i = e.from; i >= 0 && i < e.from + e.len; i++) { std::string t = at::term(q.w[i].w); if (!t.empty()) ent_terms.push_back(t); }
    for (size_t i = 0; i < q.w.size(); i++) {
        std::string s = at::term(q.w[i].w);
        if (s.empty()) continue;
        bool dup = false;
        for (auto &x : q.terms) if (x.t == s) dup = true;
        if (dup) continue;
        Term T; T.t = s; T.w = 1;
        // "how long", "how tall": what kind of answer, hardly what it is about
        if (i > 0 && q.w[i - 1].w == "how" && has_word("long tall high big large far old deep fast heavy wide hot cold", q.w[i].w)) T.w = 0.4f;
        q.terms.push_back(T);
    }
    for (auto &t : q.w)
        for (auto &sy : SYN)
            if (t.w == sy[0]) {
                std::string m = at::term(sy[1]);
                bool dup = m.empty();
                for (auto &x : q.terms) if (x.t == m) dup = true;
                if (!dup) { Term T; T.t = m; T.w = 0.5f; q.terms.push_back(T); }
            }
    for (auto *r : q.rels) for (auto &m : stems_of(r->more)) {
        bool dup = false;
        for (auto &x : q.terms) if (x.t == m) dup = true;
        if (!dup) { Term T; T.t = m; T.w = 0.45f; q.terms.push_back(T); }
    }
    if (q.terms.size() > 10) q.terms.resize(10);
    if (step) step("Looking up the words");
    for (auto &t : q.terms) lookup(t);
    // ---- the subjects: their start, their facts
    if (step) step("Reading the articles");
    Head H, H2, H3;
    int primary = ents.empty() ? -1 : ents[0].id;
    if (primary >= 0) {
        read_head(primary, H);
        if (H.disambig && !H.links.empty()) {
            // the meaning the other words point at, else the first one listed
            std::vector<std::string> others;
            for (auto &t : q.terms) if (!in(ent_terms, t.t)) others.push_back(t.t);
            int best = H.links[0];
            float best_s = -1e9f;
            for (size_t i = 0; i < H.links.size() && i < 10; i++) {
                std::vector<std::string> d = stems_of(wd::title(H.links[i]) + " " + wd::desc(H.links[i]));
                float s = 0;
                for (auto &o : others) if (in(d, o)) s += 10;
                // else the best known meaning (the most linked-to), the earlier listed
                uint32_t a, b;
                Psg p;
                if (art_range(H.links[i], a, b) && a < b && psg(a, p)) s += p.pop / 60.0f;
                s -= i * 0.6f;
                // Project Mercury -> NASA: a meaning should carry the word
                std::string tk = " " + wd::search_key(wd::title(H.links[i])) + " ", ek = " " + wd::search_key(H.title) + " ";
                if (tk.find(ek.substr(0, ek.size() - 1)) == std::string::npos) s -= 4;
                if (s > best_s) { best_s = s; best = H.links[i]; }
            }
            int dis = primary;
            primary = best;
            ents[0].id = best;
            read_head(primary, H);
            A.also.push_back(dis);
        }
    }
    if (ents.size() > 1 && ents[1].id != primary) read_head(ents[1].id, H2, 5000);
    // ---- "what is X": the start of X's article
    // how much of the question the subject's name is: all of it for "what is X"
    float ent_cov = 0;
    bool def_q = false, def_cue = false;
    if (!ents.empty() && ents[0].from >= 0) {
        auto inside = [&](int i) { return i >= ents[0].from && i < ents[0].from + ents[0].len; };
        int content = 0, covered = 0;
        bool cue_out = false, cue_in = false;
        for (int i = 0; i < (int)q.w.size(); i++) {
            const std::string &w = q.w[i].w;
            if (at::stop(w) || has_word(QWORDS, w)) continue;
            if (i >= q.def_from) { content++; if (inside(i)) covered++; }
            if (is_cue(w)) { if (inside(i)) cue_in = true; else cue_out = true; }
        }
        ent_cov = content ? (float)covered / content : 0;
        // "what is the speed of light" asks what it is; "who is the president of France" asks for a person
        def_q = q.define && content > 0 && covered == content && !cue_out && !(cue_in && q.type == T_PERSON && !q.rels.empty());
        def_cue = def_q && cue_in;
        if (def_cue && ents[0].redirect) def_q = false;
    } else if (!ents.empty()) ent_cov = 0.6f;
    // ---- a fact from the infobox
    struct FactHit { float s; int i; const Head *h; };
    FactHit fbest = {0, -1, nullptr};
    std::vector<std::string> q_stems, q_all;
    for (auto &t : q.terms) if (t.w >= 0.9f) { q_all.push_back(t.t); if (!in(ent_terms, t.t)) q_stems.push_back(t.t); }
    auto has_digit = [](const std::string &v) { for (char c : v) if (isdigit((unsigned char)c)) return true; return false; };
    auto score_facts = [&](const Head &h) {
        for (size_t i = 0; i < h.facts.size(); i++) {
            std::string key;
            for (char c : h.facts[i].first) key += (char)tolower((unsigned char)c);
            while (!key.empty() && isdigit((unsigned char)key.back())) key.pop_back();   // leader name1 -> leader name
            // notes about other rows, not answers
            auto ends = [&](const char *x) { size_t n = strlen(x); return key.size() >= n && !key.compare(key.size() - n, n, x); };
            if (ends(" ref") || ends(" note") || ends(" notes") || ends("footnote") || ends(" type") || ends(" label") || ends(" rank") ||
                key == "label" || key == "photo" || key.find("position") != std::string::npos) continue;
            const std::string &val = h.facts[i].second;
            if (val == "n/a" || val == "N/A" || val.size() < 1) continue;
            // "the first president": not today's ("Largest city" is fine for "the largest city")
            if (!q.superl.empty() && key.find(q.superl) == std::string::npos) continue;
            float s = 0;
            for (auto *r : q.rels) {
                // the relation's keys, '|' between them
                const char *p = r->keys;
                int rank = 0;
                while (*p) {
                    const char *e = strchr(p, '|');
                    std::string k = e ? std::string(p, e - p) : std::string(p);
                    if (!k.empty() && key == k) { s = std::max(s, 6.0f - rank * 0.15f); }
                    else if (!k.empty() && key.compare(0, k.size(), k) == 0) s = std::max(s, 4.5f - rank * 0.15f);
                    rank++;
                    if (!e) break;
                    p = e + 1;
                }
                // "born" / "died" asked with where: the place keys first
                if (q.type == T_PLACE && key.find("place") != std::string::npos && s > 0) s += 1;
                if (q.type == T_DATE && key.find("date") != std::string::npos && s > 0) s += 0.5f;
            }
            // the words of the key in the question
            std::vector<std::string> ks = stems_of(key);
            int hit = 0;
            for (auto &k : ks) if (in(q_stems, k)) hit++;
            if (hit && ks.size()) s = std::max(s, 2.5f + 2.0f * hit / ks.size());
            // leader nameN: is its title what was asked? (President, Prime Minister...)
            if (s > 0 && !key.compare(0, 11, "leader name")) {
                std::string tk = "Leader title" + h.facts[i].first.substr(11);
                for (auto &f : h.facts) if (f.first == tk) {
                    std::vector<std::string> ts = stems_of(f.second);
                    int m = 0;
                    for (auto &x : ts) if (in(q_all, x)) m++;
                    s += m && m * 2 >= (int)ts.size() ? 2.0f + m * 0.2f - ts.size() * 0.1f : m ? 0.5f : -1.0f;
                }
            }
            // the kind of answer asked for
            if (s > 0) {
                bool dig = has_digit(val);
                if ((q.type == T_DATE || q.type == T_NUM) && !dig) s -= 2.5f;
                if (q.type == T_PERSON && (dig && isdigit((unsigned char)val[0]))) s -= 2.5f;
                if (q.type == T_PERSON && (key.find("date") != std::string::npos || key == "founded" || key == "established")) s -= 2.0f;
                if (q.type == T_PERSON && (key.find("founder") != std::string::npos || key.find(" by") != std::string::npos)) s += 1.0f;
                if (q.type == T_DATE && key.find("founder") != std::string::npos) s -= 2.0f;
            }
            if (h.facts[i].second.empty()) s = 0;
            if (s > fbest.s) fbest = {s, (int)i, &h};
#ifdef ASK_DEBUG
            if (getenv("ASKDBG") && s > 0) printf("    fact %.2f %s: %s\n", s, h.facts[i].first.c_str(), val.c_str());
#endif
        }
    };
    if (!q.rels.empty() || !q_stems.empty()) { if (H.id >= 0) score_facts(H); if (H2.id >= 0) score_facts(H2); }
    // a relation its article has no row for: another thing of that name may ("who founded Apple": Apple Inc., not the fruit)
    if (fbest.s < 4.0f && !q.rels.empty() && H.id >= 0 && !ents.empty() && ents[0].from >= 0 && !def_q) {
        std::string key = join(q.w, ents[0].from, ents[0].len);
        std::vector<wd::Hit> hits = wd::search(key, 8);
        int tried = 0;
        for (auto &h : hits) {
            if (h.id == H.id || h.id == H2.id || tried >= 3) continue;
            std::string tk = wd::search_key(h.title);
            if (tk.compare(0, key.size() + 1, key + " ") != 0) continue;   // "apple inc", "apple (company)"
            tried++;
            if (step) step("Trying another meaning");
            read_head(h.id, H3, 5000);
            FactHit before = fbest;
            score_facts(H3);
            if (fbest.i >= 0 && fbest.h == &H3 && fbest.s >= 4.0f) break;
            fbest = before;
            H3 = Head();
        }
    }
    // (unless its name holds what was asked, and a fact answers it: "population of China")
    if (def_q && !(def_cue && fbest.s >= 4.0f)) {
        std::string t;
        for (auto &p : H.paras) {
            if (p.empty() || (uint8_t)p[0] == 0x11) { if (!t.empty()) break; continue; }
            auto ss = at::sentences(p);
            for (auto &s : ss) {
                if (t.size() > 160) break;
                if (!t.empty()) t += ' ';
                t += p.substr(s.first, s.second - s.first);
            }
            if (!t.empty()) break;
        }
        if (t.empty()) t = H.desc;
        if (!t.empty()) {
            A.kind = K_DEFINE;
            A.headline = H.title;
            A.label = H.desc;
            A.text = trim_text(t, 420);
            A.article = primary;
            A.conf = 85;
            for (size_t i = 1; i < ents.size() && A.also.size() < 4; i++) A.also.push_back(ents[i].id);
            snprintf(dbg, sizeof dbg, "define: %s", H.title.c_str());
            A.debug = dbg;
            return done();
        }
    }
    // ---- the passages the words point at
    if (step) step("Searching passages");
    std::vector<std::pair<uint32_t, uint32_t>> boost;
    for (size_t i = 0; i < ents.size() && i < 3; i++) {
        if (!q.superl.empty() && ent_cov < 0.99f) continue;   // "the largest planet" is not Planet
        uint32_t a, b;
        if (art_range(ents[i].id, a, b)) boost.push_back({a, b});
    }
    std::vector<Cand> cands;
    retrieve(q.terms, boost, cands, 40);
    // ---- the sentences that may answer
    std::vector<Unit> units;
    int order = 0;
    auto add_units = [&](const std::string &p, int art, float ps, bool lead, bool ent, bool first_para) {
        if (p.empty()) return;
        if (junk((uint8_t)p[0] == 0x11 ? p.substr(1) : p) && !((uint8_t)p[0] == 0x11 && p.size() > 4 && islower((uint8_t)p[1]))) return;
        if ((uint8_t)p[0] == 0x11) { units.push_back({p.substr(1), art, ps, lead, false, ent, order++}); return; }
        auto ss = at::sentences(p);
        for (size_t k = 0; k < ss.size(); k++) units.push_back({p.substr(ss[k].first, ss[k].second - ss[k].first), art, ps, lead, first_para && k == 0, ent, order++});
    };
    float top_score = cands.empty() ? 1 : cands[0].score;
    if (H.id >= 0) { bool first = true; for (auto &p : H.paras) { add_units(p, H.id, -1, true, true, first); if ((uint8_t)p[0] != 0x11) first = false; } }
    if (H2.id >= 0) { bool first = true; for (size_t i = 0; i < H2.paras.size() && i < 6; i++) { add_units(H2.paras[i], H2.id, -1, true, true, first); first = false; } }
    // the best passages' text, an article at a time
    if (step) step("Reading passages");
    struct Want { Psg p; float s; };
    std::vector<Want> wants;
    for (auto &c : cands) {
        Psg p;
        if (!psg(c.pid, p)) continue;
        float s = c.score * (1 + p.pop / 255.0f * 0.35f) * ((p.kind & 4) ? 1.12f : 1.0f);
        wants.push_back({p, s});
    }
    std::sort(wants.begin(), wants.end(), [](const Want &a, const Want &b) { return a.s > b.s; });
#ifdef ASK_DEBUG
    if (getenv("ASKDBG")) for (auto &w : wants) printf("  cand %.2f pop %d kind %d [%s]\n", w.s, w.p.pop, w.p.kind, wd::title(w.p.art).c_str());
    if (getenv("ASKDBG")) for (auto &t : q.terms) printf("  term %s w %.2f df %u n %u idf %.2f\n", t.t.c_str(), t.w, t.df, t.n, t.idf);
#endif
    if (wants.size() > 20) wants.resize(20);
    std::vector<int> arts;
    for (auto &w : wants) if (std::find(arts.begin(), arts.end(), (int)w.p.art) == arts.end()) arts.push_back((int)w.p.art);
    if (arts.size() > 10) arts.resize(10);
    for (int art : arts) {
        bool is_ent = art == H.id || art == H2.id;
        std::vector<const Want *> ws;
        uint32_t end = 0;
        for (auto &w : wants) if ((int)w.p.art == art) { ws.push_back(&w); end = std::max(end, w.p.off + w.p.len); }
        if (is_ent && end < 9000) continue;   // already read
        if (end > 400000) continue;
        std::vector<std::string> got(ws.size());
        uint32_t pos = 0;
        wd::article_stream(art, [&](const char *p, size_t n) {
            for (size_t k = 0; k < ws.size(); k++) {
                uint32_t a = std::max(pos, ws[k]->p.off), e = std::min<uint32_t>(pos + (uint32_t)n, ws[k]->p.off + ws[k]->p.len);
                if (e > a) got[k].append(p + (a - pos), e - a);
            }
            pos += (uint32_t)n;
            return pos < end;
        });
        for (size_t k = 0; k < ws.size(); k++) {
            const std::string &r = got[k];
            size_t ps = 0;
            while (ps < r.size()) {
                size_t e = r.find('\n', ps);
                if (e == std::string::npos) e = r.size();
                const char *l = r.data() + ps;
                size_t n = e - ps;
                ps = e + 1;
                if (!n) continue;
                uint8_t c = (uint8_t)l[0];
                std::string pl;
                if (c == 0x11 || c == 0x12) pl = "\x11" + at::plain(l + 2, n - 2);
                else pl = at::plain(l + (c == 0x18 ? 1 : 0), n - (c == 0x18 ? 1 : 0));
                add_units(pl, art, ws[k]->s, (ws[k]->p.kind & 4) != 0, is_ent, (ws[k]->p.kind >> 3) == 0 && (ws[k]->p.kind & 3) == 0);
            }
        }
    }
    if (step) step("Choosing the answer");
    // ---- each sentence scored: the question's words in it, what kind of answer it holds, where it is
    float q_total = 0;
    for (auto &t : q.terms) if (t.idf > 0) q_total += t.idf * t.w;
    // a word the encyclopedia doesn't have at all: nothing found can be sure ("qwzx", or a typo)
    for (auto &t : q.terms) if (t.idf <= 0 && t.w >= 0.9f) q_total += logf(1.0f + s_npsg / 0.5f) * 0.6f;
    if (q_total <= 0) q_total = 1;
    std::vector<std::vector<std::string>> title_stems;
    std::vector<int> title_ids;
    auto title_of = [&](int art) -> const std::vector<std::string> & {
        for (size_t i = 0; i < title_ids.size(); i++) if (title_ids[i] == art) return title_stems[i];
        title_ids.push_back(art);
        title_stems.push_back(stems_of(art == H.id ? H.title : art == H2.id ? H2.title : wd::title(art)));
        return title_stems.back();
    };
    Scored best;
    float best_s = -1, best_cov = 0;
    float max_ps = 0.001f;
    for (auto &u : units) max_ps = std::max(max_ps, u.psg_score);
    (void)top_score;
    for (auto &u : units) {
        if (u.s.size() < 12) continue;
        std::vector<at::Tok> toks = at::tokens(u.s);
        std::vector<std::string> st;
        for (auto &t : toks) st.push_back(at::term(t.w));
        const std::vector<std::string> &ts = title_of(u.art);
        float m = 0;
        std::vector<int> hit_pos;
        for (auto &t : q.terms) {
            if (t.idf <= 0) continue;
            bool found = false;
            for (size_t i = 0; i < st.size(); i++) if (st[i] == t.t) { found = true; hit_pos.push_back(toks[i].a); }
            if (found) m += t.idf * t.w;
            else if (in(ts, t.t)) m += t.idf * t.w * (u.ent ? 1.0f : 0.75f);   // the article is about it
        }
        float cov = m / q_total;
        // the subject's own sentences were not found by the index: their words are their score
        float ps = u.psg_score < 0 ? cov : u.psg_score / max_ps;
        float s = cov * 10 + ps * 2.5f;
        float eb = std::max(0.3f, ent_cov) * (q.superl.empty() ? 1.0f : 0.3f);
        if (u.ent) s += 1.5f * eb;
        if (u.first && u.ent) s += 1.0f * eb;
        // "the largest ...": the sentence that says largest
        if (!q.superl.empty())
            for (size_t k = 0; k < toks.size(); k++)
                if (toks[k].w == q.superl) {
                    // "the second-longest" is not the longest
                    bool second = k > 0 && has_word("second third fourth fifth sixth seventh eighth ninth tenth 2nd 3rd 4th 5th", toks[k - 1].w);
                    s += second ? -1.5f : 1.5f;
                    break;
                }
        if (u.lead) s += 0.4f;
        // the kind of answer asked for, and where it is
        std::vector<Span> sp;
        if (q.type == T_DATE) sp = date_spans(u.s, toks);
        else if (q.type == T_NUM) {
            sp = num_spans(u.s, toks, q_all);
            if (q.want_time)
                for (auto &x : sp) {
                    std::string t;
                    for (int k = x.a; k < x.b; k++) t += (char)tolower((unsigned char)u.s[k]);
                    bool time_unit = false;
                    for (const char *w : {"year", "day", "hour", "minute", "week", "month", "second", "centur", "decade"}) if (t.find(w) != std::string::npos) time_unit = true;
                    x.bonus = time_unit ? std::max(x.bonus, 2.4f) : x.bonus * 0.3f;
                }
        }
        // from ... to ...: the end, if the end is asked for
        if (q.type == T_DATE && sp.size() >= 2) {
            bool want_end = false, want_start = false;
            for (auto &w : q.w) {
                if (has_word("end ended ending finish finished over stop stopped die died close closed", w.w)) want_end = true;
                if (has_word("start started begin began founded open opened born", w.w)) want_start = true;
            }
            for (size_t k = 0; k + 1 < sp.size(); k++) {
                std::string mid = u.s.substr(sp[k].b, std::max(0, sp[k + 1].a - sp[k].b));
                bool range = mid.size() <= 8 && (mid.find('-') != std::string::npos || mid.find('\x96') != std::string::npos ||
                                                 mid.find(" to ") != std::string::npos || mid.find("until") != std::string::npos);
                if (!range) continue;
                if (want_end) { sp[k + 1].bonus += 1.5f; sp[k].bonus *= 0.3f; }
                else if (want_start) { sp[k].bonus += 1.5f; sp[k + 1].bonus *= 0.3f; }
            }
        }
        else if (q.type == T_PERSON || q.type == T_PLACE) sp = name_spans(u.s, toks, q.type == T_PERSON);
        int sa = -1, sb = -1;
        float sbest = 0;
        for (auto &x : sp) {
            // not the question's own words
            int words = 0, asked_n = 0;
            for (size_t i = 0; i < toks.size(); i++)
                if (toks[i].a >= x.a && toks[i].b <= x.b && !st[i].empty()) {
                    words++;
                    if (in(q_all, st[i]) || in(ts, st[i])) asked_n++;
                }
            if (words && asked_n * 2 >= words + (words > 1 ? 1 : 0)) continue;   // what was asked about, not the answer
            if (asked_n && (q.type == T_PERSON || q.type == T_PLACE)) x.bonus *= 0.3f;
            // a person is not a city or a river
            if (q.type == T_PERSON && words) {
                std::string lastw;
                for (size_t i = 0; i < toks.size(); i++) if (toks[i].a >= x.a && toks[i].b <= x.b) lastw = toks[i].w;
                if (has_word("city cities river state states university college company kingdom republic ocean sea mountain mountains island "
                             "islands county province street school church war party museum park award prize cup league house system empire union "
                             "bank airport station records theatre theater hall bay lake district region club team band group association "
                             "institute society council army navy corporation inc ltd day night studios studio entertainment pictures productions games", lastw)) x.bonus *= 0.3f;
            }
            if (x.a > 0 && u.s[x.a - 1] == '(') x.bonus *= 0.6f;
            // a place: "in Australia", "of France"
            if (q.type == T_PLACE) {
                size_t k = 0;
                while (k < toks.size() && toks[k].a < x.a) k++;
                if (k > 0 && has_word("in at from of near on across throughout to", toks[k - 1].w)) x.bonus *= 1.6f;
                else if (k == 0) x.bonus *= 0.6f;
            }                 // 100 \xb0C (212 \xb0F): the first
            int dist = 400;
            for (int h : hit_pos) dist = std::min(dist, abs(h - x.a));
            float v = x.bonus * (1.5f - std::min(dist, 200) / 200.0f);
            if (v > sbest) { sbest = v; sa = x.a; sb = x.b; }
        }
        if (q.type != T_ANY && q.type != T_REASON) s += sa >= 0 ? 1.2f + sbest * 1.2f : -1.5f;
        if (q.type == T_REASON) {
            std::string low;
            for (char c : u.s) low += (char)tolower((unsigned char)c);
            if (low.find("because") != std::string::npos || low.find("due to") != std::string::npos || low.find("caused by") != std::string::npos ||
                low.find("so that") != std::string::npos || low.find("reason") != std::string::npos || low.find("result of") != std::string::npos ||
                low.find("this is why") != std::string::npos || low.find("that is why") != std::string::npos || low.find("since ") != std::string::npos) s += 2.5f;
            else s -= 1.5f;
        }
        if (u.s.size() > 320) s -= 1;
        if (u.s.size() < 30) s -= 1;
        if (s > best_s) { best_s = s; best.u = u; best.sp_a = sa; best.sp_b = sb; best_cov = cov; }
#ifdef ASK_DEBUG
        if (getenv("ASKDBG") && s > 9) printf("    %.2f cov %.2f ps %.2f ent %d [%s] %.90s\n", s, cov, u.psg_score / max_ps, u.ent, wd::title(u.art).c_str(), u.s.c_str());
#endif
    }
    // ---- which one: the fact, or the sentence
    if (fbest.i >= 0 && fbest.s >= 4.0f) {
        const Head &h = *fbest.h;
        const auto &f = h.facts[fbest.i];
        A.kind = K_FACT;
        A.label = f.first;
        // Leader name1 -> Leader name; Area km2 -> Area, and km\xb2 after the number
        std::string unit;
        size_t sp = A.label.rfind(' ');
        std::string last = sp == std::string::npos ? std::string() : A.label.substr(sp + 1);
        if (last == "km2" || last == "mi2" || last == "m2" || last == "km" || last == "m" || last == "ft" || last == "kg" || last == "sq mi") {
            unit = last == "km2" ? "km\xb2" : last == "mi2" ? "sq mi" : last == "m2" ? "m\xb2" : last;
            A.label.resize(sp);
        }
        while (!A.label.empty() && isdigit((unsigned char)A.label.back())) A.label.pop_back();
        if (!A.label.compare(0, 11, "Leader name")) {
            std::string tk = "Leader title" + f.first.substr(11);
            for (auto &g : h.facts) if (g.first == tk) A.label = g.second;
        }
        A.headline = short_value(f.second);
        if (!unit.empty() && A.headline.find(unit) == std::string::npos && !A.headline.empty() && isdigit((unsigned char)A.headline.back())) A.headline += " " + unit;
        // a long value: the date or number in it nearest the words asked ("Hit iceberg... Sank on 15 April 1912")
        if ((q.type == T_DATE || q.type == T_NUM) && f.second.size() > 28) {
            std::vector<at::Tok> vt = at::tokens(f.second);
            std::vector<Span> sp = q.type == T_DATE ? date_spans(f.second, vt) : num_spans(f.second, vt, q_all);
            std::vector<int> hits;
            for (auto &t : vt) if (in(q_all, at::term(t.w))) hits.push_back(t.a);
            float bv = -1;
            for (auto &x : sp) {
                int d = 300;
                for (int hp : hits) d = std::min(d, abs(hp - x.a));
                float v = x.bonus - d / 100.0f;
                if (v > bv) { bv = v; A.headline = f.second.substr(x.a, x.b - x.a); }
            }
        }
        // how old: from the birth (and death) years
        bool age_q = false;
        for (auto &t : q.w) if (t.w == "old" || t.w == "age") age_q = true;
        std::string lk;
        for (char c : f.first) lk += (char)tolower((unsigned char)c);
        if (age_q && (lk.find("born") != std::string::npos || lk.find("birth") != std::string::npos)) {
            auto year_of = [](const std::string &v) {
                for (auto &t : at::tokens(v)) if (t.w.size() == 4 && is_num(t.w)) return atoi(t.w.c_str());
                return 0;
            };
            int by = year_of(f.second), dy = 0;
            for (auto &g : h.facts) {
                std::string gk;
                for (char c : g.first) gk += (char)tolower((unsigned char)c);
                if (gk == "died" || gk == "death date" || gk == "date of death") dy = year_of(g.second);
            }
            int now = atoi(wd::info().built.c_str());
            if (by && dy > by) { A.label = "Age at death"; A.headline = "about " + std::to_string(dy - by) + " (" + std::to_string(by) + "\x96" + std::to_string(dy) + ")"; }
            else if (by && now > by && now - by < 120) { A.label = "Age"; A.headline = "about " + std::to_string(now - by) + " (born " + std::to_string(by) + ")"; }
        }
        A.article = h.id;
        A.conf = std::min(95, (int)(60 + fbest.s * 5));
        // a sentence from its article that says it, if there is one
        std::vector<std::string> vs = stems_of(A.headline);
        float bs = 0;
        for (auto &u : units) {
            if (u.art != h.id || u.s.size() < 20 || u.s.size() > 360) continue;
            std::vector<std::string> us = stems_of(u.s);
            int hit = 0;
            for (auto &v : vs) if (in(us, v)) hit++;
            float s = vs.empty() ? 0 : (float)hit / vs.size();
            for (auto &qs : q_stems) if (in(us, qs)) s += 0.3f;
            if (s > bs && hit) { bs = s; A.text = u.s; }
        }
        if (bs < 0.6f) A.text = h.title + ": " + A.label + " " + f.second + ".";
        size_t at_ = A.text.find(A.headline);
        if (at_ != std::string::npos) { A.hl_a = (int)at_; A.hl_b = (int)(at_ + A.headline.size()); }
        snprintf(dbg, sizeof dbg, "fact %.1f: %s / %s", fbest.s, h.title.c_str(), f.first.c_str());
        A.debug = dbg;
    } else if (best_s > -1 && !best.u.s.empty()) {
        A.kind = K_SENTENCE;
        A.text = best.u.s;
        A.article = best.u.art;
        if (best.sp_a >= 0) {
            A.headline = A.text.substr(best.sp_a, best.sp_b - best.sp_a);
            A.hl_a = best.sp_a;
            A.hl_b = best.sp_b;
        }
        // "the largest planet": the answer is the thing the sentence is about
        if (A.headline.empty() && !q.superl.empty()) {
            std::string t = wd::title(A.article);
            size_t br = t.find(" (");
            if (br != std::string::npos) t.resize(br);
            size_t at_ = A.text.find(t);
            if (at_ != std::string::npos && (at_ == 0 || (at_ == 4 && !A.text.compare(0, 4, "The ")))) { A.headline = t; A.hl_a = (int)at_; A.hl_b = (int)(at_ + t.size()); best.sp_a = 0; }
        }
        A.conf = (int)std::max(5.0f, std::min(90.0f, 10 + best_cov * best_cov * 75 + (best.sp_a >= 0 ? 8 : 0) + (best.u.ent ? 12 : 0)));
        if (A.text.size() > 420) { A.text = trim_text(A.text, 420); if (A.hl_b > (int)A.text.size()) { A.hl_a = A.hl_b = -1; A.headline.clear(); } }
        snprintf(dbg, sizeof dbg, "sentence %.2f cov %.2f type %d", best_s, best_cov, q.type);
        A.debug = dbg;
    } else {
        A.kind = K_NONE;
        A.text = "I couldn't find that in the encyclopedia. Try other words, or name the thing you mean.";
    }
    // ---- where else to read
    for (auto &e : ents) if (e.id != A.article && A.also.size() < 4 && std::find(A.also.begin(), A.also.end(), e.id) == A.also.end()) A.also.push_back(e.id);
    for (auto &w : wants) {
        int a = (int)w.p.art;
        if (a != A.article && A.also.size() < 4 && std::find(A.also.begin(), A.also.end(), a) == A.also.end()) A.also.push_back(a);
    }
    std::string ed;
    for (auto &e : ents) { ed += " ["; ed += wd::title(e.id); ed += "]"; }
    A.debug += " | things:" + ed;
    return done();
}
}  // namespace ask
