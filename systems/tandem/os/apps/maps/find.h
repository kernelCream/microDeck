// Maps: looking things up in a pack. words.idx has every word of every name, sorted: the longest word typed is looked up as
// the start of one, what's found is ranked (how important, how near, typed in full or not) and checked against the other words.
#pragma once
#include "pack.h"
#include "gfx.h"
#include <ctype.h>
#include <functional>

namespace maps {

struct Place {
    std::string name, detail;
    uint8_t kind = 0, zoom = 16;
    uint32_t x = 0, y = 0;
    float metres = 0;          // from where it was looked for
};

namespace look_up {
inline char fold(uint8_t c)   // Latin-1 to its plain small letter, 0: not in a word
{
    if (c >= 'A' && c <= 'Z') return (char)(c + 32);
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) return (char)c;
    if (c < 0xC0) return 0;
    static const char HI[] = "aaaaaaaceeeeiiiidnooooo\0ouuuuyts" "aaaaaaaceeeeiiiidnooooo\0ouuuuyty";
    return HI[c - 0xC0];
}
inline std::vector<std::string> words(const std::string &s)   // of Latin-1 text; apostrophes join
{
    std::vector<std::string> v;
    std::string w;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i < s.size() && s[i] == '\'') continue;
        const char f = i < s.size() ? fold((uint8_t)s[i]) : 0;
        if (f) w += f; else if (!w.empty()) v.push_back(w), w.clear();
    }
    return v;
}
inline std::string to_latin(const std::string &s)
{
    std::string o;
    for (const char *p = s.c_str(); *p;) { const uint32_t c = utf8_next(p); o += c == 0x2019 ? '\'' : c < 256 ? (char)c : ' '; }
    return o;
}
inline bool small(const std::string &w) { for (auto *s : {"the", "of", "and", "at", "a", "de", "la", "el", "du", "des", "le", "los", "las", "del"}) if (w == s) return true; return false; }
}

// Places called something like `typed`, best first. stop: asked now and then, true gives up (more was typed).
inline std::vector<Place> find_places(const std::string &dir, const std::string &typed, double cx, double cy, size_t most, const std::function<bool()> &stop)
{
    using namespace look_up;
    std::vector<Place> out;
    std::vector<std::string> q = words(to_latin(typed)), big;
    for (auto &w : q) if (!small(w)) big.push_back(w);
    if (!big.empty()) q = big;
    if (q.empty()) return out;
    size_t key = 0;
    for (size_t i = 1; i < q.size(); i++) if (q[i].size() > q[key].size()) key = i;
    const std::string pre = q[key].substr(0, 10);
    const bool whole = q[key].size() <= 10;
    In idx, names;
    if (!idx.open(dir + "/words.idx") || !names.open(dir + "/names.dat")) return out;
    uint32_t lo = 0, hi = idx.size / sizeof(Word);
    Word w;
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (stop() || idx.at(mid * (uint32_t)sizeof w, &w, sizeof w) != sizeof w) return out;
        if (strncmp(w.key, pre.c_str(), pre.size()) < 0) lo = mid + 1; else hi = mid;
    }
    struct Cand { uint32_t rec; float score; };
    std::vector<Cand> c;
    std::vector<Word> buf(128);
    if (!idx.f || idx.f->seek((long)(lo * sizeof w), 0) < 0) return out;
    const float qx = (float)(cx / 65536 - 0.5), qy = (float)(cy / 65536 - 0.5);   // thousands of these: no doubles
    for (int seen = 0; seen < 4000;) {
        const size_t got = idx.more(buf.data(), buf.size() * sizeof w) / sizeof w;
        bool end = !got;
        for (size_t i = 0; i < got && !end; i++, seen++) {
            const Word &e = buf[i];
            if (strncmp(e.key, pre.c_str(), pre.size())) { end = true; break; }
            const size_t kl = strnlen(e.key, 10);
            float s = (float)e.importance + (kl == pre.size() && whole ? 22 : -0.8f * (float)(kl - pre.size()));
            s -= 9 * log2f(1 + (float)hypotf((float)e.cx - qx, (float)e.cy - qy) * (65536 / 400000.0f));
            auto same = std::find_if(c.begin(), c.end(), [&](const Cand &x) { return x.rec == e.rec; });
            if (same != c.end()) { same->score = std::max(same->score, s); continue; }
            if (c.size() < 60) { c.push_back({e.rec, s}); continue; }
            auto worst = std::min_element(c.begin(), c.end(), [](const Cand &a, const Cand &b) { return a.score < b.score; });
            if (s > worst->score) *worst = {e.rec, s};
        }
        if (end || stop()) break;
    }
    std::sort(c.begin(), c.end(), [](const Cand &a, const Cand &b) { return a.score > b.score; });
    for (auto &k : c) {
        if (out.size() >= most || stop()) break;
        uint8_t h[13];
        char b[512];
        if (names.at(k.rec, h, 13) != 13 || names.more(b, (size_t)h[3] + h[12]) != (size_t)h[3] + h[12]) continue;
        const std::string nm(b, h[3]), dt(b + h[3], h[12]);
        auto has = words(nm);
        for (auto &x : words(dt)) has.push_back(x);
        bool all = true;
        for (auto &x : q) { bool any = false; for (auto &y : has) any = any || !y.compare(0, x.size(), x); all = all && any; }
        if (!all) continue;
        Place p;
        p.name = latin(nm.data(), nm.size()), p.detail = latin(dt.data(), dt.size()), p.kind = h[0], p.zoom = h[2];
        memcpy(&p.x, h + 4, 4), memcpy(&p.y, h + 8, 4);
        p.metres = (float)(hypot(p.x - cx, p.y - cy) * metres(cy));
        bool twice = false;   // a street in pieces: once is enough
        for (auto &o : out) twice = twice || (o.name == p.name && o.detail == p.detail);
        if (!twice) out.push_back(p);
    }
    return out;
}

// ---------------------------------------------------------------- trails and camps: trails.dat
//   "TDTR", u16 version (1), u16 0, u32 count, u32 where the index is, 16 bytes more; then count x TrailHead; then a record each:
//   u8 + name, u8 + detail, u16 + description, u8 surface (1 paved, 2 dirt), u8 dogs (1 yes, 2 no), u16 what a camp has,
//   u16 n, u32 x >> 5, u32 y >> 5, then n - 1 steps (zigzag varints, in 32 units)
enum : uint8_t { TK_TRAIL, TK_ROUTE, TK_CAMP };
enum : uint8_t { TF_LOOP = 1, TF_PAVED = 2, TF_UNPAVED = 4 };
struct TrailHead {
    uint32_t sx, sy, ex, ey, off, len_m;
    uint16_t est_min;
    uint8_t kind, flags, diff, pad[3];
    bool camp() const { return kind == TK_CAMP; }
};
static_assert(sizeof(TrailHead) == 32, "trail");
constexpr uint32_t NO_TRAIL = 0xFFFFFFFFu;
struct Trail {
    uint32_t id = NO_TRAIL;
    TrailHead e = {};
    std::string name, detail, about;
    uint8_t surface = 0, dogs = 0;
    uint16_t has = 0;
    float metres = 0;          // to it
    std::vector<uint32_t> pt;  // x, y, x, y...
    std::vector<float> cum;    // metres from the start, a point each
    float total() const { return cum.empty() ? 0 : cum.back(); }
};
inline const char *how_hard(uint8_t d) { static const char *const D[] = {"Easy", "Moderate", "Hard", "Expert"}; return d < 4 ? D[d] : ""; }
inline std::string camp_has(uint16_t f)
{
    static const char *const N[] = {"tents", "RVs", "toilets", "water", "showers", "a fee", "free", "power", "fires", "dogs welcome", "book ahead"};
    std::string s;
    for (int i = 0; i < 11; i++) if (f >> i & 1) s += (s.empty() ? "" : ", ") + std::string(N[i]);
    if (!s.empty()) s[0] = (char)toupper(s[0]);
    return s;
}

struct Trails {
    In f;
    uint32_t count = 0, index = 32;
    bool open(const std::string &dir)
    {
        uint8_t h[16];
        count = 0;
        if (!f.open(dir + "/trails.dat") || f.at(0, h, 16) != 16 || memcmp(h, "TDTR\1\0", 6)) return false;
        memcpy(&count, h + 8, 4), memcpy(&index, h + 12, 4);
        if (index > f.size || count > (f.size - index) / 32) count = 0;
        return count;
    }
    bool read(uint32_t id, Trail &t, bool line)
    {
        t = Trail();
        if (id >= count || f.at(index + 32 * id, &t.e, 32) != 32 || t.e.off >= f.size) return false;
        if (f.f->seek((long)t.e.off, 0) < 0) return false;
        t.id = id;
        uint8_t b[14];
        if (!text(t.name, 1) || !text(t.detail, 1) || !text(t.about, 2) || f.more(b, 14) != 14) return false;
        t.surface = b[0], t.dogs = b[1], t.has = (uint16_t)(b[2] | b[3] << 8);
        if (!line) return true;
        const int n = std::min(b[4] | b[5] << 8, 1000);
        uint32_t x, y;
        memcpy(&x, b + 6, 4), memcpy(&y, b + 10, 4);
        std::vector<uint8_t> s((size_t)n * 10);
        s.resize(f.more(s.data(), s.size()));
        const uint8_t *p = s.data(), *end = p + s.size();
        const double m = metres(t.e.sy);
        for (int i = 0; i < n; i++) {
            if (i) { if (p >= end) break; x += (uint32_t)zigzag(varint(p, end)), y += (uint32_t)zigzag(varint(p, end)); }
            t.pt.push_back(x << 5 | 16), t.pt.push_back(y << 5 | 16);
            const size_t k = t.pt.size();
            t.cum.push_back(!i ? 0 : t.cum.back() + (float)(hypot((double)t.pt[k - 2] - t.pt[k - 4], (double)t.pt[k - 1] - t.pt[k - 3]) * m));
        }
        return true;
    }
    // the nearest to (x, y), nearest first (a trail that isn't a loop from either end)
    std::vector<Trail> near(double x, double y, bool camps, size_t most, const std::function<bool()> &stop)
    {
        struct C { float m; uint32_t id; };
        std::vector<C> c;
        std::vector<TrailHead> b(64);
        const double m = metres(y);
        for (uint32_t i = 0; i < count && !stop(); i += 64) {
            const size_t n = std::min<size_t>(64, count - i);
            if (f.at(index + 32 * i, b.data(), n * 32) != n * 32) break;
            for (size_t j = 0; j < n; j++) {
                const TrailHead &e = b[j];
                if (e.camp() != camps) continue;
                double d = hypot(e.sx - x, e.sy - y);
                if (!camps && !(e.flags & TF_LOOP)) d = std::min(d, hypot(e.ex - x, e.ey - y));
                c.push_back({(float)(d * m), i + (uint32_t)j});
            }
            if (c.size() > 400) { std::sort(c.begin(), c.end(), [](const C &p, const C &q) { return p.m < q.m; }); c.resize(most); }
        }
        std::sort(c.begin(), c.end(), [](const C &p, const C &q) { return p.m < q.m; });
        if (c.size() > most) c.resize(most);
        std::vector<Trail> out;
        for (auto &k : c) { Trail t; if (stop()) break; if (read(k.id, t, false)) t.metres = k.m, out.push_back(t); }
        return out;
    }

private:
    bool text(std::string &s, int lb)
    {
        uint8_t l[2] = {};
        if (f.more(l, (size_t)lb) != (size_t)lb) return false;
        std::string b((size_t)(l[0] | l[1] << 8), '\0');
        if (b.size() > 4000 || f.more(&b[0], b.size()) != b.size()) return false;
        s = latin(b.data(), b.size());
        return true;
    }
};
}  // namespace maps
