#include "adata.h"
#include "mz.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <algorithm>

namespace ad {
const char *const STATUS_NAME[6] = {"Just started", "Partly written", "Half finished", "Nearly complete", "Complete", "Featured"};

static FILE *f_pbin, *f_pidx, *f_bbin, *f_bidx, *f_sbbin, *f_sbidx, *f_ibin[4], *f_iidx, *f_sbin, *f_sidx;
static Info s_info;
static int s_books, s_pages, s_subjects, s_images;
static long s_sblocks;
static std::string s_dir;

static bool rd(FILE *f, uint64_t off, void *buf, size_t n)
{
    if (!f || off > 0x7FFFFFFFu) return false;
    if (fseek(f, (long)off, SEEK_SET) != 0) return false;
    return fread(buf, 1, n, f) == n;
}
static size_t rd_some(FILE *f, uint64_t off, void *buf, size_t n)
{
    if (!f || off > 0x7FFFFFFFu || fseek(f, (long)off, SEEK_SET) != 0) return 0;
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
    s_dir = dir;
    auto op = [&](const char *n) { return fopen((dir + "/" + n).c_str(), "rb"); };
    f_pbin = op("pages.bin"); f_pidx = op("pages.idx");
    f_bbin = op("books.bin"); f_bidx = op("books.idx");
    f_sbbin = op("subjects.bin"); f_sbidx = op("subjects.idx");
    f_iidx = op("images.idx");
    for (int i = 0; i < 4; i++) { char n[16]; snprintf(n, sizeof n, "images%d.bin", i); f_ibin[i] = op(n); }
    f_sbin = op("search.bin"); f_sidx = op("search.idx");
    if (!f_pbin || !f_pidx || !f_bbin || !f_bidx || !f_sbbin || !f_sbidx) return false;
    // bigger buffers make the many small reads cheap
    static char b1[4096], b2[2048], b3[2048];
    if (f_sbin) setvbuf(f_sbin, b1, _IOFBF, sizeof b1);
    setvbuf(f_bbin, b2, _IOFBF, sizeof b2);
    setvbuf(f_sbbin, b3, _IOFBF, sizeof b3);
    s_pages = (int)(fsize(f_pidx) / 20);
    s_books = (int)(fsize(f_bidx) / 4);
    s_subjects = (int)(fsize(f_sbidx) / 4);
    s_images = f_iidx ? (int)(fsize(f_iidx) / 16) : 0;
    s_sblocks = f_sidx ? fsize(f_sidx) / 40 : 0;
    s_info = Info();
    s_info.books = s_books;
    s_info.pages = s_pages;
    s_info.subjects = s_subjects;
    s_info.images = s_images;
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
    if (s_info.name.empty()) s_info.name = "Wikibooks";
    return s_books > 0 && s_pages > 0;
}
bool is_open() { return s_books > 0; }
const Info &info() { return s_info; }
int n_books() { return s_books; }
int n_pages() { return s_pages; }
int n_subjects() { return s_subjects; }

// ---------------------------------------------------------------- subjects
bool subject(int id, Subject &s)
{
    s = Subject();
    if (id < 0 || id >= s_subjects) return false;
    uint8_t b[4];
    if (!rd(f_sbidx, (uint64_t)id * 4, b, 4)) return false;
    uint64_t off = u32(b);
    uint8_t h[5];
    if (!rd(f_sbbin, off, h, 5)) return false;
    s.id = id;
    s.parent = u16(h) == 0xFFFF ? -1 : u16(h);
    s.total = u16(h + 2);
    int nl = h[4];
    s.name.resize(nl);
    if (nl && !rd(f_sbbin, off + 5, &s.name[0], nl)) return false;
    uint64_t p = off + 5 + nl;
    uint8_t c[2];
    for (int pass = 0; pass < 2; pass++) {
        if (!rd(f_sbbin, p, c, 2)) return false;
        int n = u16(c);
        std::vector<uint8_t> v(n * 2);
        if (n && !rd(f_sbbin, p + 2, v.data(), v.size())) return false;
        std::vector<int> &dst = pass ? s.books : s.children;
        dst.reserve(n);
        for (int i = 0; i < n; i++) dst.push_back(u16(&v[i * 2]));
        p += 2 + n * 2;
    }
    return true;
}
std::string subject_name(int id)
{
    uint8_t b[4], h[5];
    if (id < 0 || id >= s_subjects || !rd(f_sbidx, (uint64_t)id * 4, b, 4) || !rd(f_sbbin, u32(b), h, 5)) return "";
    std::string n(h[4], '\0');
    if (!n.empty()) rd(f_sbbin, u32(b) + 5, &n[0], n.size());
    return n;
}

// ---------------------------------------------------------------- books
static bool book_off(int id, uint64_t *off)
{
    uint8_t b[4];
    if (id < 0 || id >= s_books || !rd(f_bidx, (uint64_t)id * 4, b, 4)) return false;
    *off = u32(b);
    return true;
}
bool book(int id, Book &bk, bool with_chapters)
{
    bk = Book();
    uint64_t off;
    if (!book_off(id, &off)) return false;
    uint8_t h[13];
    if (!rd(f_bbin, off, h, 13)) return false;
    bk.id = id;
    bk.status = h[0];
    bk.junior = h[1] & 1;
    bk.root = (int)u32(h + 2);
    bk.bytes = u32(h + 6);
    int nch = u16(h + 10);
    int tl = h[12];
    uint64_t p = off + 13;
    bk.title.resize(tl);
    if (tl && !rd(f_bbin, p, &bk.title[0], tl)) return false;
    p += tl;
    uint8_t c[2];
    if (!rd(f_bbin, p, c, 2)) return false;
    int dl = u16(c);
    bk.desc.resize(dl);
    if (dl && !rd(f_bbin, p + 2, &bk.desc[0], dl)) return false;
    p += 2 + dl;
    uint8_t ns;
    if (!rd(f_bbin, p, &ns, 1)) return false;
    for (int i = 0; i < ns; i++) {
        if (!rd(f_bbin, p + 1 + i * 2, c, 2)) return false;
        bk.subjects.push_back(u16(c));
    }
    p += 1 + ns * 2;
    if (!with_chapters) return true;
    bk.chapters.reserve(nch);
    for (int i = 0; i < nch; i++) {
        uint8_t e[6];
        if (!rd(f_bbin, p, e, 6)) return false;
        Chapter ch;
        ch.page = (int)u32(e);
        ch.level = e[4];
        int l = e[5];
        ch.title.resize(l);
        if (l && !rd(f_bbin, p + 6, &ch.title[0], l)) return false;
        p += 6 + l;
        bk.chapters.push_back(ch);
    }
    return true;
}
std::string book_title(int id)
{
    uint64_t off;
    uint8_t h[13];
    if (!book_off(id, &off) || !rd(f_bbin, off, h, 13)) return "";
    std::string t(h[12], '\0');
    if (!t.empty()) rd(f_bbin, off + 13, &t[0], t.size());
    return t;
}
int book_lessons(int id)
{
    uint64_t off;
    uint8_t h[13];
    if (!book_off(id, &off) || !rd(f_bbin, off, h, 13)) return 0;
    return u16(h + 10);
}
int book_status(int id)
{
    uint64_t off;
    uint8_t s;
    if (!book_off(id, &off) || !rd(f_bbin, off, &s, 1)) return ST_UNKNOWN;
    return s;
}

// ---------------------------------------------------------------- pages
static bool page_ent(int id, uint8_t e[20]) { return id >= 0 && id < s_pages && rd(f_pidx, (uint64_t)id * 20, e, 20); }
int page_book(int id) { uint8_t e[20]; return page_ent(id, e) ? u16(e + 16) : -1; }
int page_chapter(int id) { uint8_t e[20]; return page_ent(id, e) ? (u16(e + 18) == 0xFFFF ? -1 : u16(e + 18)) : -1; }
uint32_t page_len(int id) { uint8_t e[20]; return page_ent(id, e) ? u32(e + 12) : 0; }

// the page unpacked a piece at a time through a 32 KB window: any length, little memory
bool page_stream(int id, const std::function<bool(const char *p, size_t n)> &cb)
{
    uint8_t e[20];
    if (!page_ent(id, e)) return false;
    uint64_t off = u64(e);
    uint32_t clen = u32(e + 8);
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
            if (!rd(f_pbin, off + in_done, in, want)) { ok = false; break; }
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
bool page_range(int id, uint32_t from, uint32_t to, std::string &out)
{
    out.clear();
    if (to > from) out.reserve(to - from);
    uint32_t pos = 0;
    bool ok = page_stream(id, [&](const char *p, size_t n) {
        uint32_t a = std::max(pos, from), e = std::min<uint32_t>(pos + (uint32_t)n, to);
        if (e > a) out.append(p + (a - pos), e - a);
        pos += (uint32_t)n;
        return pos < to;
    });
    return ok || out.size() == to - from;
}
std::string page_title(int id)
{
    std::string t;
    page_stream(id, [&](const char *p, size_t n) {
        const char *nl = (const char *)memchr(p, '\n', n);
        t.append(p, nl ? nl - p : n);
        return !nl && t.size() < 300;
    });
    return t;
}

// ---------------------------------------------------------------- pictures
static bool pic_ent(int id, uint8_t e[16]) { return id >= 0 && id < s_images && rd(f_iidx, (uint64_t)id * 16, e, 16); }
bool pic(int id, Pic &p)
{
    uint8_t e[16];
    if (!pic_ent(id, e)) return false;
    p.kind = e[1];
    p.w = u16(e + 2);
    p.h = u16(e + 4);
    p.depth = (int16_t)u16(e + 6);
    return true;
}
bool pic_read(int id, const std::function<bool(uint32_t off, const uint8_t *p, size_t n, uint32_t total)> &cb)
{
    uint8_t e[16];
    if (!pic_ent(id, e) || e[0] >= 4 || !f_ibin[e[0]]) return false;
    FILE *f = f_ibin[e[0]];
    uint32_t off = u32(e + 8), size = u32(e + 12);
    if (size > 256 * 1024) return false;
    static uint8_t buf[1024];
    for (uint32_t done = 0; done < size;) {
        size_t n = std::min<uint32_t>(sizeof buf, size - done);
        if (!rd(f, (uint64_t)off + done, buf, n)) return false;
        if (!cb(done, buf, n, size)) return false;
        done += (uint32_t)n;
    }
    return true;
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
struct Rec { std::string key; int score, flags, id; size_t len; };
static bool parse_rec(const uint8_t *p, size_t avail, Rec &r)
{
    if (avail < 1) return false;
    size_t kl = p[0];
    if (avail < 1 + kl + 6) return false;
    r.key.assign((const char *)p + 1, kl);
    r.score = p[1 + kl];
    r.flags = p[2 + kl];
    r.id = (int)u32(p + 3 + kl);
    r.len = 7 + kl;
    return true;
}
std::vector<Hit> search(const std::string &query, int max)
{
    std::vector<Hit> out;
    std::string q = search_key(query);
    if (q.empty() || !f_sbin || !s_sblocks) return out;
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
            have += rd_some(f_sbin, off + have, buf + have, sizeof buf - have);
            if (have == 0) break;
        }
        Rec r;
        if (!parse_rec(buf + pos, have - pos, r)) break;
        pos += r.len;
        int c = r.key.compare(0, q.size(), q);
        if (c < 0) continue;
        if (c > 0) break;
        if (++scanned > 3000) break;
        bool is_book = r.flags & 8;
        int rank = r.score + (is_book ? 400 : 0);
        if (r.flags & 4 && r.key == q) rank += 2000;
        else if (r.flags & 1) rank += r.key.size() == q.size() ? 1500 : 600;
        if (r.key.size() == q.size() || r.key[q.size()] == ' ') rank += 300;
        int same = -1, low = -1;
        for (int i = 0; i < (int)out.size(); i++) {
            if (out[i].id == r.id && out[i].is_book == is_book) { same = i; break; }
            if (low < 0 || out[i].rank < out[low].rank) low = i;
        }
        if (same >= 0) { out[same].rank = std::max(out[same].rank, rank); continue; }
        Hit h{r.id, is_book, "", "", rank};
        if ((int)out.size() < CAP) out.push_back(h);
        else if (low >= 0 && out[low].rank < rank) out[low] = h;
    }
    std::sort(out.begin(), out.end(), [](const Hit &a, const Hit &b) { return a.rank > b.rank || (a.rank == b.rank && a.id < b.id); });
    if ((int)out.size() > max) out.resize(max);
    for (auto &h : out) {
        if (h.is_book) h.title = book_title(h.id);
        else { h.title = page_title(h.id); h.book = book_title(page_book(h.id)); }
    }
    return out;
}
}  // namespace ad
