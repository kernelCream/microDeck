// Builds Ask's index from TinyDeck Wiki's files (tools/mkwiki.py), for the SD card next to them.
//
//   tools/host/build.sh && tools/host/mkask WIKIDIR        (WIKIDIR: .../wiki/simple; writes WIKIDIR/ask/)
//
// A passage is a paragraph (long ones cut at sentences), a run of list items, a quote or the short
// description. Its text stays in articles.bin: a passage is only where it is. All little-endian:
//   ask/psg.bin    12 bytes a passage: u32 article, u32 offset in the unpacked article, u16 length,
//                  u8 kind (bits 0-1: 0 paragraph 1 list 2 description 3 quote; bit 2: in the lead;
//                  bits 3-7: which paragraph, up to 31), u8 how linked-to the article is (0-255)
//   ask/terms.bin  the words, sorted: u8 length, the word, u32 passages with it, u32 where its
//                  postings start in post.bin, u32 how many are kept
//   ask/terms.idx  every 64th word: u32 offset in terms.bin, u8 length, 27 bytes of it
//   ask/post.bin   postings, by passage: 3 bytes passage, u8 weight (BM25's term part, 1..255).
//                  A common word keeps only its best KEEP passages.
//   ask/art.bin    u32 a article: its first passage (one more at the end: the count)
//   ask/info.txt   counts, the average passage length, when it was made
#include "asktext.h"
#include "mz.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <sys/stat.h>

static const int KEEP = 1 << 30;   // every posting: a common word ("first") still counts for the passage that has it
static const double K1 = 1.2, B = 0.75;

static std::vector<uint8_t> slurp(const std::string &p)
{
    std::vector<uint8_t> v;
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) { fprintf(stderr, "can't read %s\n", p.c_str()); exit(1); }
    fseek(f, 0, SEEK_END);
    v.resize(ftell(f));
    fseek(f, 0, SEEK_SET);
    if (fread(v.data(), 1, v.size(), f) != v.size()) exit(1);
    fclose(f);
    return v;
}
static inline uint32_t u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static inline uint64_t u64(const uint8_t *p) { return u32(p) | (uint64_t)u32(p + 4) << 32; }
static inline uint32_t dec_id(const uint8_t *p) { return (uint32_t)(p[0] & 127) << 21 | (uint32_t)(p[1] & 127) << 14 | (uint32_t)(p[2] & 127) << 7 | (p[3] & 127); }

struct Psg { uint32_t art, off; uint16_t len; uint8_t kind, pop; };
static std::vector<Psg> PS;
static std::vector<uint16_t> DL;                 // each passage's length in words
static std::unordered_map<std::string, uint32_t> VOC;
static std::vector<std::string> WORDS;
static std::vector<std::vector<uint64_t>> POST;  // per word: passage << 8 | tf
static std::unordered_map<std::string, std::string> STEMS;

static const std::string &stem_of(const std::string &w)
{
    auto it = STEMS.find(w);
    if (it != STEMS.end()) return it->second;
    return STEMS.emplace(w, at::term(w)).first->second;
}
// plain text of a raw stretch, and where each plain byte came from
static void plain_map(const char *s, size_t n, std::string &o, std::vector<uint32_t> &map)
{
    o.clear();
    map.clear();
    for (size_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)s[i];
        if (c == 4) { i += 4; continue; }
        if (c == '\t') { o += ' '; map.push_back((uint32_t)i); continue; }
        if (c < 0x20) continue;
        o += (char)c;
        map.push_back((uint32_t)i);
    }
    map.push_back((uint32_t)n);
}
static void add_passage(uint32_t art, uint32_t off, uint32_t len, int kind, const std::string &text, const std::vector<std::string> &extra)
{
    if (len == 0 || len > 65535) return;
    std::unordered_map<std::string, int> tf;
    int dl = 0;
    at::tokens(text.data(), text.size(), [&](const std::string &w, int, int) {
        const std::string &t = stem_of(w);
        if (t.empty()) return;
        tf[t]++;
        dl++;
    });
    if (dl < 3 && (kind & 3) != 2) return;
    for (auto &t : extra) { tf[t]++; dl++; }
    uint32_t pid = (uint32_t)PS.size();
    PS.push_back({art, off, (uint16_t)len, (uint8_t)kind, 0});
    DL.push_back((uint16_t)std::min(dl, 65535));
    for (auto &kv : tf) {
        auto it = VOC.find(kv.first);
        uint32_t id;
        if (it == VOC.end()) { id = (uint32_t)WORDS.size(); VOC.emplace(kv.first, id); WORDS.push_back(kv.first); POST.emplace_back(); }
        else id = it->second;
        POST[id].push_back((uint64_t)pid << 8 | (uint64_t)std::min(kv.second, 255));
    }
}
static std::vector<std::string> terms_of(const std::string &s)
{
    std::vector<std::string> v;
    at::tokens(s.data(), s.size(), [&](const std::string &w, int, int) { const std::string &t = stem_of(w); if (!t.empty()) v.push_back(t); });
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "mkask WIKIDIR\n"); return 1; }
    std::string dir = argv[1], out = dir + "/ask";
    mkdir(out.c_str(), 0755);
    std::vector<uint8_t> idx = slurp(dir + "/articles.idx");
    FILE *fa = fopen((dir + "/articles.bin").c_str(), "rb");
    if (!fa) return 1;
    uint32_t n_art = (uint32_t)(idx.size() / 16);
    std::vector<uint32_t> inlinks(n_art);
    std::vector<uint8_t> comp;
    std::string raw, pl;
    std::vector<uint32_t> map;
    time_t t0 = time(nullptr);
    for (uint32_t a = 0; a < n_art; a++) {
        uint64_t off = u64(&idx[a * 16]);
        uint32_t clen = u32(&idx[a * 16 + 8]), len = u32(&idx[a * 16 + 12]);
        comp.resize(clen);
        fseeko(fa, (off_t)off, SEEK_SET);
        if (fread(comp.data(), 1, clen, fa) != clen) return 1;
        raw.resize(len);
        size_t got = tinfl_decompress_mem_to_mem(&raw[0], len, comp.data(), clen, 0);
        if (got == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED) { fprintf(stderr, "article %u: bad\n", a); continue; }
        raw.resize(got);
        // ---- lines
        std::vector<std::string> title_t;
        std::vector<std::string> head_t;
        std::vector<uint32_t> linked;
        bool lead = true;
        int para_no = 0;
        uint32_t list_a = 0, list_e = 0;
        std::string list_text;
        auto kind_of = [&](int k) { return k | (lead ? 4 : 0) | std::min(para_no, 31) << 3; };
        // only a passage's own words: a title's words in every passage of its article made "Man on the Moon"
        // the answer to every question about the Moon (the Cardputer adds the title of an article it reads)
        auto extra = [&]() { return std::vector<std::string>(); };
        auto end_list = [&]() {
            if (list_e > list_a) { add_passage(a, list_a, list_e - list_a, kind_of(1), list_text, extra()); para_no++; }
            list_a = list_e = 0;
            list_text.clear();
        };
        size_t pos = 0;
        int line_no = 0;
        while (pos <= raw.size()) {
            size_t e = raw.find('\n', pos);
            if (e == std::string::npos) e = raw.size();
            const char *l = raw.data() + pos;
            size_t n = e - pos;
            uint32_t lo = (uint32_t)pos;
            pos = e + 1;
            for (size_t i = 0; i + 4 < n; i++) if ((uint8_t)l[i] == 4) { linked.push_back(dec_id((const uint8_t *)l + i + 1)); i += 4; }
            int ln = line_no++;
            if (ln == 0) { title_t = terms_of(std::string(l, n)); continue; }
            if (ln == 1) { if (n) add_passage(a, lo, (uint32_t)n, 2 | 4, std::string(l, n), {}); continue; }
            if (!n) continue;
            uint8_t c = (uint8_t)l[0];
            bool is_list = c == 0x11 || c == 0x12;
            if (!is_list) end_list();
            if (c == 0x10) { lead = false; head_t = terms_of(at::plain(l + 2, n - 2)); continue; }
            if (is_list) {
                if (!list_e) list_a = lo;
                list_e = lo + (uint32_t)n;
                list_text += at::plain(l + 2, n - 2);
                list_text += ". ";
                if (list_e - list_a >= 300) end_list();
                continue;
            }
            if (c >= 0x13 && c <= 0x19 && c != 0x18) continue;   // the infobox, tables, categories
            int skip = c == 0x18 ? 1 : 0;
            plain_map(l + skip, n - skip, pl, map);
            if (pl.size() <= 260) {
                add_passage(a, lo, (uint32_t)n, kind_of(skip ? 3 : 0), pl, extra());
            } else {
                // cut at sentences, a sentence or two a piece (the article's first sentence on its own)
                auto ss = at::sentences(pl);
                size_t i = 0;
                bool first = para_no == 0 && lead;
                while (i < ss.size()) {
                    int sa = ss[i].first, sb = ss[i].second;
                    size_t j = i + 1;
                    while (!first && j < ss.size() && ss[j].second - sa < 260) { sb = ss[j].second; j++; }
                    first = false;
                    uint32_t ra = map[sa] + skip, rb = map[std::min<size_t>(sb, map.size() - 1)] + skip;
                    if (sb >= (int)pl.size()) rb = (uint32_t)n;
                    add_passage(a, lo + ra, rb - ra, kind_of(skip ? 3 : 0), pl.substr(sa, sb - sa), extra());
                    i = j;
                }
            }
            para_no++;
        }
        end_list();
        std::sort(linked.begin(), linked.end());
        linked.erase(std::unique(linked.begin(), linked.end()), linked.end());
        for (uint32_t t : linked) if (t < n_art && t != a) inlinks[t]++;
        if (a % 20000 == 0) fprintf(stderr, "  %u articles, %zu passages, %zu words (%ld s)\n", a, PS.size(), WORDS.size(), (long)(time(nullptr) - t0));
    }
    fclose(fa);
    for (auto &p : PS) p.pop = (uint8_t)std::min(255.0, log2(1.0 + inlinks[p.art]) * 20);
    // ---- weights
    double avg = 0;
    for (uint16_t d : DL) avg += d;
    avg /= std::max<size_t>(1, DL.size());
    std::vector<uint32_t> order(WORDS.size());
    for (uint32_t i = 0; i < order.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(), [](uint32_t x, uint32_t y) { return WORDS[x] < WORDS[y]; });
    FILE *fp = fopen((out + "/post.bin").c_str(), "wb"), *ft = fopen((out + "/terms.bin").c_str(), "wb"), *fi = fopen((out + "/terms.idx").c_str(), "wb");
    uint32_t post_off = 0, terms_off = 0;
    uint64_t total = 0, kept = 0;
    std::vector<std::pair<uint32_t, uint8_t>> pl2;
    for (size_t k = 0; k < order.size(); k++) {
        uint32_t id = order[k];
        auto &v = POST[id];
        total += v.size();
        pl2.clear();
        pl2.reserve(v.size());
        for (uint64_t x : v) {
            uint32_t pid = (uint32_t)(x >> 8);
            double tf = (double)(x & 255), dl = DL[pid];
            double w = tf * (K1 + 1) / (tf + K1 * (1 - B + B * dl / avg)) / (K1 + 1);
            pl2.push_back({pid, (uint8_t)std::max(1.0, std::min(255.0, round(w * 255)))});
        }
        uint32_t df = (uint32_t)v.size();
        if ((int)pl2.size() > KEEP) {
            // the best: highest weight, then the more linked-to article, the earlier paragraph
            std::nth_element(pl2.begin(), pl2.begin() + KEEP, pl2.end(), [](const std::pair<uint32_t, uint8_t> &x, const std::pair<uint32_t, uint8_t> &y) {
                int sx = x.second * 4 + PS[x.first].pop / 8 + ((PS[x.first].kind & 4) ? 12 : 0);
                int sy = y.second * 4 + PS[y.first].pop / 8 + ((PS[y.first].kind & 4) ? 12 : 0);
                return sx > sy;
            });
            pl2.resize(KEEP);
            std::sort(pl2.begin(), pl2.end());
        }
        kept += pl2.size();
        const std::string &w = WORDS[id];
        if (k % 64 == 0) {
            uint8_t r[32] = {0};
            memcpy(r, &terms_off, 4);
            r[4] = (uint8_t)std::min<size_t>(w.size(), 27);
            memcpy(r + 5, w.data(), r[4]);
            fwrite(r, 1, 32, fi);
        }
        uint8_t h[13];
        uint32_t cnt = (uint32_t)pl2.size();
        uint8_t wl = (uint8_t)std::min<size_t>(w.size(), 255);
        fwrite(&wl, 1, 1, ft);
        fwrite(w.data(), 1, wl, ft);
        memcpy(h, &df, 4); memcpy(h + 4, &post_off, 4); memcpy(h + 8, &cnt, 4);
        fwrite(h, 1, 12, ft);
        terms_off += 1 + wl + 12;
        for (auto &p : pl2) {
            uint8_t e[4] = {(uint8_t)p.first, (uint8_t)(p.first >> 8), (uint8_t)(p.first >> 16), p.second};
            fwrite(e, 1, 4, fp);
        }
        post_off += cnt * 4;
        std::vector<uint64_t>().swap(v);
    }
    fclose(fp); fclose(ft); fclose(fi);
    FILE *fs = fopen((out + "/psg.bin").c_str(), "wb");
    for (auto &p : PS) {
        uint8_t r[12];
        memcpy(r, &p.art, 4); memcpy(r + 4, &p.off, 4); memcpy(r + 8, &p.len, 2);
        r[10] = p.kind; r[11] = p.pop;
        fwrite(r, 1, 12, fs);
    }
    fclose(fs);
    // where each article's passages start (they are in article order)
    FILE *fr = fopen((out + "/art.bin").c_str(), "wb");
    size_t k = 0;
    for (uint32_t a = 0; a <= n_art; a++) {
        while (k < PS.size() && PS[k].art < a) k++;
        uint32_t v = (uint32_t)k;
        fwrite(&v, 4, 1, fr);
    }
    fclose(fr);
    char date[16];
    time_t now = time(nullptr);
    strftime(date, sizeof date, "%Y-%m-%d", localtime(&now));
    FILE *fn = fopen((out + "/info.txt").c_str(), "w");
    fprintf(fn, "passages=%zu\nterms=%zu\navgdl=%.2f\nkeep=%d\npostings=%llu\nbuilt=%s\n", PS.size(), WORDS.size(), avg, KEEP, (unsigned long long)kept, date);
    fclose(fn);
    fprintf(stderr, "%zu passages, %zu words, %llu postings (%llu kept), avg %.1f words, %ld s\n", PS.size(), WORDS.size(),
            (unsigned long long)total, (unsigned long long)kept, avg, (long)(time(nullptr) - t0));
}
