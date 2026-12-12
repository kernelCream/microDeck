#include "wdata.h"
#include "mz.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <algorithm>
#include <functional>

namespace wd {
static FILE *f_abin, *f_aidx, *f_mbin, *f_midx, *f_sbin, *f_sidx, *f_cbin, *f_cidx;
static Info s_info;
static int s_count, s_ncats;
static long s_sblocks;

static bool rd(FILE *f, uint64_t off, void *buf, size_t n)
{
    if (!f) return false;
    if (fseek(f, (long)off, SEEK_SET) != 0) return false;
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
static inline uint64_t u64(const uint8_t *p) { return u32(p) | (uint64_t)u32(p + 4) << 32; }
static inline uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

bool open(const std::string &dir)
{
    auto op = [&](const char *n) { return fopen((dir + "/" + n).c_str(), "rb"); };
    f_abin = op("articles.bin"); f_aidx = op("articles.idx");
    f_mbin = op("meta.bin"); f_midx = op("meta.idx");
    f_sbin = op("search.bin"); f_sidx = op("search.idx");
    f_cbin = op("cats.bin"); f_cidx = op("cats.idx");
    if (!f_abin || !f_aidx || !f_mbin || !f_midx || !f_sbin || !f_sidx || !f_cbin || !f_cidx) {
        FILE **all[8] = {&f_abin, &f_aidx, &f_mbin, &f_midx, &f_sbin, &f_sidx, &f_cbin, &f_cidx};
        for (FILE **f : all) if (*f) { fclose(*f); *f = nullptr; }
        return false;
    }
    // bigger buffers make the many small reads cheap
    static char b1[4096], b2[4096], b3[2048];
    setvbuf(f_sbin, b1, _IOFBF, sizeof b1);
    setvbuf(f_cbin, b2, _IOFBF, sizeof b2);
    setvbuf(f_mbin, b3, _IOFBF, sizeof b3);
    s_count = (int)(fsize(f_aidx) / 16);
    s_ncats = (int)(fsize(f_cidx) / 8);
    s_sblocks = fsize(f_sidx) / 40;
    s_info = Info();
    s_info.articles = s_count;
    s_info.categories = s_ncats;
    FILE *fi = op("info.txt");
    if (fi) {
        char line[200];
        while (fgets(line, sizeof line, fi)) {
            line[strcspn(line, "\r\n")] = 0;
            if (!strncmp(line, "name=", 5)) s_info.name = line + 5;
            else if (!strncmp(line, "built=", 6)) s_info.built = line + 6;
        }
        fclose(fi);
    }
    if (s_info.name.empty()) s_info.name = "Wikipedia";
    return s_count > 0;
}
bool is_open() { return s_count > 0; }
const Info &info() { return s_info; }
int count() { return s_count; }

static bool meta(int id, std::string *t, std::string *d)
{
    if (id < 0 || id >= s_count) return false;
    uint8_t b[4];
    if (!rd(f_midx, (uint64_t)id * 4, b, 4)) return false;
    char buf[400];
    size_t n = rd_some(f_mbin, u32(b), buf, sizeof buf - 1);
    buf[n] = 0;
    size_t tl = strnlen(buf, n);
    if (t) t->assign(buf, tl);
    if (d) { const char *ds = tl + 1 < n ? buf + tl + 1 : ""; d->assign(ds, strnlen(ds, n - tl - 1)); }
    return true;
}
std::string title(int id) { std::string t; meta(id, &t, nullptr); return t; }
std::string desc(int id) { std::string d; meta(id, nullptr, &d); return d; }

bool article(int id, std::string &raw)
{
    raw.clear();
    if (id < 0 || id >= s_count) return false;
    uint8_t b[16];
    if (!rd(f_aidx, (uint64_t)id * 16, b, 16)) return false;
    uint64_t off = u64(b);
    uint32_t clen = u32(b + 8), len = u32(b + 12);
    if (clen > 4u << 20 || len > 8u << 20) return false;
    const uint32_t MAXLEN = 40 * 1024;    // the longest the Cardputer lays out (its memory)
    std::string comp(clen, '\0');
    if (!rd(f_abin, off, &comp[0], clen)) return false;
    raw.resize(std::min(len, MAXLEN));
    // the start only when it is very long: inflate into a window and keep what fits
    if (len <= MAXLEN) {
        size_t got = tinfl_decompress_mem_to_mem(&raw[0], raw.size(), comp.data(), comp.size(), 0);
        if (got == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED) { raw.clear(); return false; }
        raw.resize(got);
        return true;
    }
    tinfl_decompressor *d = (tinfl_decompressor *)malloc(sizeof(tinfl_decompressor));
    if (!d) { raw.clear(); return false; }
    tinfl_init(d);
    size_t in_n = comp.size(), out_n = raw.size();
    tinfl_status st = tinfl_decompress(d, (const mz_uint8 *)comp.data(), &in_n, (mz_uint8 *)&raw[0], (mz_uint8 *)&raw[0], &out_n,
                                       TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    free(d);
    (void)st;
    raw.resize(out_n);
    size_t cut = raw.rfind('\n');
    if (cut != std::string::npos) raw.resize(cut);
    raw += "\n\x18(This article is long: the rest is not shown.)";
    return true;
}

uint32_t article_len(int id)
{
    uint8_t b[16];
    if (id < 0 || id >= s_count || !rd(f_aidx, (uint64_t)id * 16, b, 16)) return 0;
    return u32(b + 12);
}
// the article unpacked a piece at a time through a 32 KB window: any length, little memory
bool article_stream(int id, const std::function<bool(const char *p, size_t n)> &cb)
{
    if (id < 0 || id >= s_count) return false;
    uint8_t b[16];
    if (!rd(f_aidx, (uint64_t)id * 16, b, 16)) return false;
    uint64_t off = u64(b);
    uint32_t clen = u32(b + 8);
    tinfl_decompressor *d = (tinfl_decompressor *)malloc(sizeof(tinfl_decompressor));
    uint8_t *dict = (uint8_t *)malloc(TINFL_LZ_DICT_SIZE);
    uint8_t *in = (uint8_t *)malloc(4096);
    if (!d || !dict || !in) { free(d); free(dict); free(in); return false; }
    tinfl_init(d);
    uint32_t in_done = 0;
    size_t in_have = 0, in_pos = 0, dict_ofs = 0;
    bool ok = true, more = true;
    for (;;) {
        if (in_pos == in_have && in_done < clen) {
            size_t want = std::min<uint32_t>(4096, clen - in_done);
            if (!rd(f_abin, off + in_done, in, want)) { ok = false; break; }
            in_done += (uint32_t)want;
            in_have = want;
            in_pos = 0;
        }
        size_t in_n = in_have - in_pos, out_n = TINFL_LZ_DICT_SIZE - dict_ofs;
        tinfl_status st = tinfl_decompress(d, in + in_pos, &in_n, dict, dict + dict_ofs, &out_n,
                                           in_done < clen ? TINFL_FLAG_HAS_MORE_INPUT : 0);
        in_pos += in_n;
        if (out_n && more) more = cb((const char *)dict + dict_ofs, out_n);
        dict_ofs = (dict_ofs + out_n) & (TINFL_LZ_DICT_SIZE - 1);
        if (!more) break;
        if (st <= TINFL_STATUS_DONE) { ok = st == TINFL_STATUS_DONE; break; }
    }
    free(d); free(dict); free(in);
    return ok;
}
// a stretch of the unpacked article
bool article_range(int id, uint32_t from, uint32_t to, std::string &out)
{
    out.clear();
    if (to > from) out.reserve(to - from);
    uint32_t pos = 0;
    bool ok = article_stream(id, [&](const char *p, size_t n) {
        uint32_t a = std::max(pos, from), e = std::min<uint32_t>(pos + (uint32_t)n, to);
        if (e > a) out.append(p + (a - pos), e - a);
        pos += (uint32_t)n;
        return pos < to;
    });
    return ok || out.size() == to - from;
}

// ---------------------------------------------------------------- search
static const char *const FOLD[64] = {   // 0xC0..0xFF
    "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i", "d", "n", "o", "o", "o", "o", "o", " ", "o", "u", "u", "u", "u", "y", "th", "ss",
    "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i", "d", "n", "o", "o", "o", "o", "o", " ", "o", "u", "u", "u", "u", "y", "th", "y"};
std::string search_key(const std::string &s)
{
    std::string o;
    bool sp = true;
    for (uint8_t c : s) {
        const char *rep = nullptr;
        char one[2] = {0, 0};
        if (c >= 'A' && c <= 'Z') one[0] = (char)(c + 32);
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) one[0] = (char)c;
        else if (c >= 0xC0) rep = FOLD[c - 0xC0];
        else if (c == 0x8A || c == 0x9A) rep = "s";
        else if (c == 0x8E || c == 0x9E) rep = "z";
        else if (c == 0x8C || c == 0x9C) rep = "oe";
        else if (c == 0x9F) rep = "y";
        else one[0] = ' ';
        if (!rep) rep = one;
        for (const char *p = rep; *p; p++) {
            if (*p == ' ') { if (!sp) { o += ' '; sp = true; } }
            else { o += *p; sp = false; }
        }
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}
struct Rec { std::string key; int score, flags, id; std::string via; size_t len; };
static bool parse_rec(const uint8_t *p, size_t avail, Rec &r)
{
    if (avail < 1) return false;
    size_t kl = p[0];
    if (avail < 1 + kl + 6) return false;
    r.key.assign((const char *)p + 1, kl);
    r.score = p[1 + kl];
    r.flags = p[2 + kl];
    r.id = (int)u32(p + 3 + kl);
    size_t n = 7 + kl;
    r.via.clear();
    if (r.flags & 2) {
        if (avail < n + 1) return false;
        size_t vl = p[n];
        if (avail < n + 1 + vl) return false;
        r.via.assign((const char *)p + n + 1, vl);
        n += 1 + vl;
    }
    r.len = n;
    return true;
}
std::vector<Hit> search(const std::string &query, int max)
{
    std::vector<Hit> out;
    std::string q = search_key(query);
    if (q.empty() || !f_sbin || !s_sblocks) return out;
    // the last block whose first key comes before the query
    long lo = 0, hi = s_sblocks - 1;
    std::string q31 = q.substr(0, 31);
    while (lo < hi) {
        long mid = (lo + hi + 1) / 2;
        uint8_t b[40];
        if (!rd(f_sidx, (uint64_t)mid * 40, b, 40)) break;
        std::string k((const char *)b + 9, std::min<int>(b[8], 31));
        if (k < q31) lo = mid;
        else hi = mid - 1;
    }
    uint8_t b[40];
    if (!rd(f_sidx, (uint64_t)lo * 40, b, 40)) return out;
    uint64_t off = u64(b);
    // read on: past the keys before it, then all that start with it. Only the best few are kept
    // (one letter matches thousands: the Cardputer has no room for them all)
    const int CAP = std::max(max * 3, 60);
    out.reserve(CAP + 1);
    static uint8_t buf[4096];
    size_t have = 0, pos = 0;
    int scanned = 0;
    for (;;) {
        if (have - pos < 600) {
            memmove(buf, buf + pos, have - pos);
            have -= pos;
            off += pos;
            pos = 0;
            size_t got = rd_some(f_sbin, off + have, buf + have, sizeof buf - have);
            have += got;
            if (have == 0) break;
        }
        Rec r;
        if (!parse_rec(buf + pos, have - pos, r)) break;
        pos += r.len;
        int c = r.key.compare(0, q.size(), q);
        if (c < 0) continue;   // before it
        if (c > 0) break;      // past it
        if (++scanned > 2500) break;
        // the closer the match, the higher; then how often it is linked to
        int rank = r.score;
        if (r.flags & 4 && r.key == q) rank += 2000;
        else if (r.flags & 1) rank += r.key.size() == q.size() ? 1500 : 600;
        bool whole = r.key.size() == q.size() || r.key[q.size()] == ' ';
        if (whole) rank += 300;
        if (r.flags & 2) rank -= (r.flags & 4 && r.key == q) ? 40 : 250;   // another name for it: less, unless it is exactly that
        int same = -1, low = -1;
        for (int i = 0; i < (int)out.size(); i++) {
            if (out[i].id == r.id) { same = i; break; }
            if (low < 0 || out[i].rank < out[low].rank) low = i;
        }
        if (same >= 0) {
            if (out[same].rank < rank) { out[same].rank = rank; out[same].via = (r.flags & 2) ? r.via : std::string(); }
            continue;
        }
        Hit h{r.id, "", (r.flags & 2) ? r.via : std::string(), rank};
        if ((int)out.size() < CAP) out.push_back(h);
        else if (low >= 0 && out[low].rank < rank) out[low] = h;
    }
    std::sort(out.begin(), out.end(), [](const Hit &a, const Hit &b) { return a.rank > b.rank || (a.rank == b.rank && a.id < b.id); });
    if ((int)out.size() > max) out.resize(max);
    for (auto &h : out) {
        h.title = title(h.id);
        // found under its own name too: no need to say the other one
        std::string tk = " " + search_key(h.title);
        if (tk.find(" " + q) != std::string::npos) h.via.clear();
    }
    return out;
}

std::vector<Exact> exact(const std::string &key, int max)
{
    std::vector<Exact> out;
    if (key.empty() || !f_sbin || !s_sblocks) return out;
    long lo = 0, hi = s_sblocks - 1;
    std::string q31 = key.substr(0, 31);
    while (lo < hi) {
        long mid = (lo + hi + 1) / 2;
        uint8_t b[40];
        if (!rd(f_sidx, (uint64_t)mid * 40, b, 40)) break;
        std::string k((const char *)b + 9, std::min<int>(b[8], 31));
        if (k < q31) lo = mid;
        else hi = mid - 1;
    }
    uint8_t b[40];
    if (!rd(f_sidx, (uint64_t)lo * 40, b, 40)) return out;
    uint64_t off = u64(b);
    static uint8_t buf[2048];
    size_t have = 0, pos = 0;
    for (int n = 0; n < 400; n++) {
        if (have - pos < 600) {
            memmove(buf, buf + pos, have - pos);
            have -= pos;
            off += pos;
            pos = 0;
            have += rd_some(f_sbin, off + have, buf + have, sizeof buf - have);
            if (have == 0) break;
        }
        Rec r;
        if (!parse_rec(buf + pos, have - pos, r)) break;
        pos += r.len;
        if (r.key < key) continue;
        if (r.key != key) break;
        if (!(r.flags & 4)) continue;
        bool dup = false;
        for (auto &e : out) if (e.id == r.id) { dup = true; if (!(r.flags & 2)) e.redirect = false; }
        if (!dup && (int)out.size() < max) out.push_back({r.id, (r.flags & 2) != 0, r.score});
    }
    std::stable_sort(out.begin(), out.end(), [](const Exact &x, const Exact &y) { return (x.redirect ? 0 : 1) * 1000 + x.score > (y.redirect ? 0 : 1) * 1000 + y.score; });
    return out;
}

// ---------------------------------------------------------------- categories
bool cat(int id, Cat &c)
{
    c = Cat();
    if (id < 0 || id >= s_ncats) return false;
    uint8_t b[8];
    if (!rd(f_cidx, (uint64_t)id * 8, b, 8)) return false;
    uint64_t off = u64(b);
    uint8_t h[2];
    if (!rd(f_cbin, off, h, 2)) return false;
    int nl = u16(h);
    std::string name(nl, '\0');
    uint8_t cnt[8];
    if (nl && !rd(f_cbin, off + 2, &name[0], nl)) return false;
    if (!rd(f_cbin, off + 2 + nl, cnt, 8)) return false;
    c.id = id;
    c.name = name;
    uint32_t ns = u32(cnt);
    c.n_art = (int)u32(cnt + 4);
    uint64_t p = off + 2 + nl + 8;
    for (uint32_t i = 0; i < ns && i < 5000; i++) {
        uint8_t e[9];
        if (!rd(f_cbin, p, e, 9)) return false;
        Sub s;
        s.id = (int)u32(e);
        s.n_art = u16(e + 4);
        s.n_sub = u16(e + 6);
        int l = e[8];
        s.name.resize(l);
        if (l && !rd(f_cbin, p + 9, &s.name[0], l)) return false;
        p += 9 + l;
        c.subs.push_back(s);
    }
    c.art_off = p;
    return true;
}
std::string cat_name(int id)
{
    if (id < 0 || id >= s_ncats) return "";
    uint8_t b[8], h[2];
    if (!rd(f_cidx, (uint64_t)id * 8, b, 8) || !rd(f_cbin, u64(b), h, 2)) return "";
    std::string n(std::min<int>(u16(h), 255), '\0');
    if (!n.empty()) rd(f_cbin, u64(b) + 2, &n[0], n.size());
    return n;
}
// where the k-th article of a category starts, remembered every 32 (for the category last read)
static int s_mark_cat = -1;
static std::vector<uint64_t> s_marks;
bool cat_articles(const Cat &c, int from, int n, std::vector<std::pair<int, std::string>> &out)
{
    out.clear();
    if (c.id < 0) return false;
    if (s_mark_cat != c.id) { s_mark_cat = c.id; s_marks.assign(1, c.art_off); }
    int k = std::min(from / 32, (int)s_marks.size() - 1) * 32;
    uint64_t p = s_marks[k / 32];
    from = std::max(0, std::min(from, c.n_art));
    int end = std::min(c.n_art, from + n);
    while (k < end) {
        if (k % 32 == 0 && (int)s_marks.size() == k / 32) s_marks.push_back(p);
        uint8_t e[5];
        if (!rd(f_cbin, p, e, 5)) return false;
        int l = e[4];
        if (k >= from) {
            std::string t(l, '\0');
            if (l && !rd(f_cbin, p + 5, &t[0], l)) return false;
            out.push_back({(int)u32(e), t});
        }
        p += 5 + l;
        k++;
    }
    return true;
}
}  // namespace wd
