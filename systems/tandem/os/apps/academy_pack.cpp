// The Academy's pack on the card (academy/pack.h): reading it, unpacking it, finding things in it.
#include "academy/pack.h"
#include "gfx.h"
#include "port.h"
#include <algorithm>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

namespace academy {
static inline uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static inline uint32_t u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

// ---------------------------------------------------------------- text
static const uint16_t HI[32] = {0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
                                0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178};
std::string utf8(const char *s, size_t n)
{
    std::string o;
    o.reserve(n + 8);
    for (size_t i = 0; i < n; i++) {
        const uint8_t c = (uint8_t)s[i];
        if (c < 0x80) { if (c >= 0x20) o += (char)c; continue; }
        const uint32_t u = c < 0xA0 ? HI[c - 0x80] : c;
        if (!u) continue;
        if (u < 0x800) o += (char)(0xC0 | u >> 6), o += (char)(0x80 | (u & 63));
        else o += (char)(0xE0 | u >> 12), o += (char)(0x80 | (u >> 6 & 63)), o += (char)(0x80 | (u & 63));
    }
    return o;
}
std::string cp1252(const std::string &s)
{
    std::string o;
    for (const char *p = s.c_str(); const uint32_t u = utf8_next(p);) {
        if (u < 0x80 || (u >= 0xA0 && u < 0x100)) o += (char)u;
        else for (int i = 0; i < 32; i++) if (HI[i] == u) o += (char)(0x80 + i);
    }
    return o;
}
const char *status_name(int st)
{
    static const char *const N[] = {"Just started", "Partly written", "Half finished", "Nearly complete", "Complete", "Featured"};
    return st >= 0 && st < 6 ? N[st] : "";
}

// ---------------------------------------------------------------- inflate: a table for codes up to 10 bits, a walk for the few longer
namespace {
struct Huff {
    uint16_t fast[1024];            // symbol << 4 | length, 0: longer than 10 bits
    uint16_t count[16], sym[288];
    bool make(const uint8_t *len, int n)
    {
        memset(count, 0, sizeof count);
        for (int i = 0; i < n; i++) count[len[i]]++;
        count[0] = 0;
        int left = 1;
        for (int l = 1; l < 16; l++) { left = left * 2 - count[l]; if (left < 0) return false; }   // too many codes; too few is allowed (a single distance)
        uint16_t off[16], code[16];
        off[1] = 0, code[0] = code[1] = 0;
        for (int l = 1; l < 15; l++) off[l + 1] = (uint16_t)(off[l] + count[l]), code[l + 1] = (uint16_t)((code[l] + count[l]) << 1);
        memset(fast, 0, sizeof fast);
        for (int i = 0; i < n; i++) {
            const int l = len[i];
            if (!l) continue;
            sym[off[l]++] = (uint16_t)i;
            const unsigned c = code[l]++;
            if (l > 10) continue;
            unsigned r = 0;
            for (int b = 0; b < l; b++) r |= (c >> b & 1) << (l - 1 - b);
            for (; r < 1024; r += 1u << l) fast[r] = (uint16_t)(i << 4 | l);
        }
        return true;
    }
};
struct Bits {
    const uint8_t *p, *e;
    uint32_t b = 0;
    int n = 0, past = 0;            // past: bytes read beyond the end
    void need(int k) { while (n < k) { if (p < e) b |= (uint32_t)*p++ << n; else past++; n += 8; } }
    uint32_t get(int k) { if (!k) return 0; need(k); const uint32_t v = b & ((1u << k) - 1); b >>= k, n -= k; return v; }
    int sym(const Huff &h)
    {
        need(15);
        const uint16_t f = h.fast[b & 1023];
        if (f) { b >>= f & 15, n -= f & 15; return f >> 4; }
        int code = 0, first = 0, at = 0;
        for (int l = 1; l < 16; l++) {
            code |= (int)(b >> (l - 1) & 1);
            const int c = h.count[l];
            if (code - c < first) { b >>= l, n -= l; return h.sym[at + code - first]; }
            at += c, first = (first + c) << 1, code <<= 1;
        }
        return -1;
    }
};
const uint16_t LBASE[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const uint8_t LEXT[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const uint16_t DBASE[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
struct Tables { Huff l, d; };
}  // namespace
long inflate(const uint8_t *in, size_t len, uint8_t *out, size_t cap, bool *whole)
{
    if (whole) *whole = false;
    Tables *t = (Tables *)port::fast_alloc(sizeof(Tables));
    if (!t) return -1;
    Bits b = {in, in + len};
    size_t o = 0;
    bool last = false, bad = false, full = false;
    while (!last && !bad && !full) {
        last = b.get(1);
        const int type = (int)b.get(2);
        uint8_t ln[320];
        if (type == 0) {
            b.get(b.n & 7);
            const uint32_t n = b.get(16), inv = b.get(16);
            if ((n ^ 0xFFFF) != inv) { bad = true; break; }
            for (uint32_t i = 0; i < n; i++) {
                if (o == cap) { full = true; break; }
                out[o++] = (uint8_t)b.get(8);
                if (b.past > 4) { bad = true; break; }
            }
            continue;
        }
        if (type == 1) {
            for (int i = 0; i < 288; i++) ln[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            t->l.make(ln, 288);
            memset(ln, 5, 30), t->d.make(ln, 30);
        } else if (type == 2) {
            static const uint8_t ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            const int nl = (int)b.get(5) + 257, nd = (int)b.get(5) + 1, nc = (int)b.get(4) + 4;
            memset(ln, 0, 19);
            for (int i = 0; i < nc; i++) ln[ORDER[i]] = (uint8_t)b.get(3);
            if (nl > 286 || nd > 30 || !t->l.make(ln, 19)) { bad = true; break; }
            for (int i = 0; i < nl + nd && !bad;) {
                const int s = b.sym(t->l);
                if (s < 0 || b.past > 4) bad = true;
                else if (s < 16) ln[i++] = (uint8_t)s;
                else {
                    const int v = s == 16 ? (i ? ln[i - 1] : -1) : 0;
                    int k = s == 16 ? 3 + (int)b.get(2) : s == 17 ? 3 + (int)b.get(3) : 11 + (int)b.get(7);
                    if (v < 0 || i + k > nl + nd) bad = true;
                    else while (k--) ln[i++] = (uint8_t)v;
                }
            }
            if (bad || !ln[256] || !t->d.make(ln + nl, nd) || !t->l.make(ln, nl)) { bad = true; break; }
        } else { bad = true; break; }
        for (;;) {
            int s = b.sym(t->l);
            if (s < 0 || b.past > 4) { bad = true; break; }
            if (s < 256) { if (o == cap) { full = true; break; } out[o++] = (uint8_t)s; continue; }
            if (s == 256) break;
            if ((s -= 257) > 28) { bad = true; break; }
            size_t n = LBASE[s] + b.get(LEXT[s]);
            const int d = b.sym(t->d);
            if (d < 0 || d > 29) { bad = true; break; }
            const size_t back = DBASE[d] + b.get(d < 4 ? 0 : d / 2 - 1);
            if (back > o) { bad = true; break; }
            if (n > cap - o) n = cap - o, full = true;
            for (const uint8_t *q = out + o - back; n--;) out[o++] = *q++;
            if (full) break;
        }
    }
    port::big_free(t);
    if (bad) return -1;
    if (whole) *whole = !full;
    return (long)o;
}

// ---------------------------------------------------------------- opening it
static bool whole_file(const std::string &p, std::vector<uint8_t> *v, size_t most)
{
    CardFile f;
    if (!f.open(p) || !f.size || f.size > most) return false;
    v->resize(f.size);
    return f.at(0, v->data(), v->size()) == v->size();
}
static bool offsets(const std::string &p, std::vector<uint32_t> *o)
{
    std::vector<uint8_t> v;
    if (!whole_file(p, &v, 256 * 1024)) return false;
    o->resize(v.size() / 4);
    for (size_t i = 0; i < o->size(); i++) (*o)[i] = u32(&v[i * 4]);
    return true;
}
bool Pack::open(const std::string &d)
{
    dir = d, books = pages = subjects = pics = 0;
    if (!vfs::isdir(d) || !offsets(d + "/books.idx", &boff) || !offsets(d + "/subjects.idx", &soff) || !whole_file(d + "/subjects.bin", &sbin, 512 * 1024)) return false;
    if (!pidx.open(d + "/pages.idx") || !pbin.open(d + "/pages.bin") || !bbin.open(d + "/books.bin")) return false;
    pics = iidx.open(d + "/images.idx") ? (int)(iidx.size / 16) : 0;
    std::string info;
    if (!vfs::read_file(d + "/info.txt", &info, 4096)) { const size_t p = info.find("built="); if (p != std::string::npos) built = info.substr(p + 6, info.find_first_of("\r\n", p) - p - 6); }
    pages = (int)(pidx.size / 20), subjects = (int)soff.size();
    // which part of the root each subject is under (a subject may be under several: the first)
    top.assign((size_t)subjects, -1);
    Subject s;
    for (int i = 1; i < subjects; i++) {
        int k = i;
        for (int go = 0; go < 12 && subject(k, &s) && s.parent > 0; go++) k = s.parent;
        if (subject(k, &s) && s.parent == 0) top[(size_t)i] = k;
    }
    books = pages ? (int)boff.size() : 0;
    return books > 0;
}

// ---------------------------------------------------------------- subjects
bool Pack::subject(int id, Subject *s) const
{
    *s = Subject();
    if (id < 0 || id >= (int)soff.size()) return false;
    size_t p = soff[(size_t)id];
    const auto have = [&](size_t n) { return p <= sbin.size() && n <= sbin.size() - p; };
    if (!have(5)) return false;
    s->id = id, s->parent = u16(&sbin[p]) == 0xFFFF ? -1 : u16(&sbin[p]), s->total = u16(&sbin[p + 2]);
    const size_t nl = sbin[p + 4];
    p += 5;
    if (!have(nl)) return false;
    s->name = utf8((const char *)&sbin[p], nl), p += nl;
    for (std::vector<int> *v : {&s->subs, &s->books}) {
        if (!have(2)) return false;
        const size_t n = u16(&sbin[p]);
        p += 2;
        if (!have(n * 2)) return false;
        v->reserve(n);
        for (size_t i = 0; i < n; i++, p += 2) v->push_back(u16(&sbin[p]));
    }
    return true;
}
int Pack::field(int s) const { return s >= 0 && s < (int)top.size() ? top[(size_t)s] : -1; }

// ---------------------------------------------------------------- courses
bool Pack::read_book(int id, size_t most, std::vector<uint8_t> *v)
{
    if (id < 0 || id >= books) return false;
    const uint32_t a = boff[(size_t)id], e = id + 1 < books ? boff[(size_t)id + 1] : bbin.size;
    if (a >= e || e > bbin.size || e - a > 1 << 20) return false;
    v->resize(std::min<size_t>(most, e - a));
    return bbin.at(a, v->data(), v->size()) == v->size() && v->size() >= 13;
}
bool Pack::parse_brief(int id, const std::vector<uint8_t> &v, Brief *b, size_t *desc) const
{
    const size_t tl = v[12];
    if (v.size() < 13 + tl + 2) return false;
    *b = Brief();
    b->id = id, b->status = v[0], b->junior = v[1] & 1, b->lessons = u16(&v[10]), b->title = utf8((const char *)&v[13], tl);
    *desc = 13 + tl;
    const size_t p = *desc + 2 + u16(&v[*desc]);     // the subjects
    if (p + 3 <= v.size() && v[p]) b->field = field(u16(&v[p + 1]));
    return true;
}
bool Pack::brief(int id, Brief *b)
{
    auto it = seen.find(id);
    if (it != seen.end()) { *b = it->second; return true; }
    std::vector<uint8_t> v;
    size_t d;
    if (!read_book(id, 512, &v) || !parse_brief(id, v, b, &d)) return false;
    if (seen.size() > 600) seen.clear();
    seen[id] = *b;
    return true;
}
bool Pack::book(int id, Book *k)
{
    std::vector<uint8_t> v;
    size_t p;
    *k = Book();
    if (!read_book(id, SIZE_MAX, &v) || !parse_brief(id, v, &k->b, &p)) return false;
    const size_t dl = u16(&v[p]);
    p += 2;
    if (p + dl + 1 > v.size()) return false;
    k->about = utf8((const char *)&v[p], dl), p += dl;
    const size_t ns = v[p++];
    if (p + ns * 2 > v.size()) return false;
    for (size_t i = 0; i < ns; i++, p += 2) k->subjects.push_back(u16(&v[p]));
    k->ch.reserve((size_t)k->b.lessons), k->names.reserve(v.size() - p);
    for (int i = 0; i < k->b.lessons; i++) {
        if (p + 6 > v.size() || p + 6 + v[p + 5] > v.size()) return false;
        const uint8_t n = v[p + 5];
        k->ch.push_back({u32(&v[p]), (uint32_t)k->names.size(), n, v[p + 4]});
        k->names.append((const char *)&v[p + 6], n), p += 6 + (size_t)n;
    }
    return true;
}

// ---------------------------------------------------------------- lessons
bool Pack::page(int id, PageRef *r)
{
    uint8_t e[20];
    if (id < 0 || id >= pages || pidx.at((uint32_t)id * 20, e, 20) != 20) return false;
    *r = {u32(e) | (uint64_t)u32(e + 4) << 32, u32(e + 8), u32(e + 12), u16(e + 16), u16(e + 18) == 0xFFFF ? -1 : u16(e + 18)};
    return r->off < pbin.size && r->packed <= pbin.size - r->off && r->packed < 4u << 20 && r->size < 8u << 20;
}
bool Pack::text(const PageRef &r, char *out)
{
    uint8_t *in = (uint8_t *)port::big_alloc(r.packed);
    if (!in) return false;
    const bool ok = pbin.at((uint32_t)r.off, in, r.packed) == r.packed && inflate(in, r.packed, (uint8_t *)out, r.size) == (long)r.size;
    port::big_free(in);
    return ok;
}
std::string Pack::page_title(int id)
{
    PageRef r;
    if (!page(id, &r)) return "";
    // the first line is in the first few hundred bytes, after the tables to unpack it with
    std::vector<uint8_t> in(std::min<uint32_t>(r.packed, 1024)), out(300);
    if (pbin.at((uint32_t)r.off, in.data(), in.size()) != in.size()) return "";
    in.resize(in.size() + 16);      // cut off: a few zero bits more, so that what's before them comes out
    const long n = inflate(in.data(), in.size(), out.data(), std::min<size_t>(out.size(), r.size));
    if (n <= 0) return "";
    const void *nl = memchr(out.data(), '\n', (size_t)n);
    return utf8((const char *)out.data(), nl ? (size_t)((const uint8_t *)nl - out.data()) : (size_t)n);
}

// ---------------------------------------------------------------- pictures
bool Pack::pic(int id, PicRef *r)
{
    if (id < 0 || id >= pics) return false;
    const uint32_t at = (uint32_t)id * 16 / 2048 * 2048, in = (uint32_t)id * 16 - at;
    if (ipage.at != at) {
        ipage.b.resize(2048);
        ipage.b.resize(iidx.at(at, ipage.b.data(), 2048));
        ipage.at = at;
    }
    if (in + 16 > ipage.b.size()) { ipage.at = 0xFFFFFFFF; return false; }
    const uint8_t *e = &ipage.b[in];
    *r = {e[0], e[1], u16(e + 2), u16(e + 4), (int16_t)u16(e + 6), u32(e + 8), u32(e + 12)};
    return r->w && r->h && r->w <= 1024 && r->h <= 1024 && r->file < 4 && r->size > 6 && r->size < 512 * 1024;
}
uint8_t *Pack::picture(const PicRef &r, int w, int h)
{
    if (w < 1 || h < 1 || w > r.w || h > r.h) return nullptr;
    if (!ibin_open[r.file]) ibin_open[r.file] = ibin[r.file].open(dir + os::format("/images%d.bin", r.file)) ? 1 : -1;
    if (ibin_open[r.file] < 0) return nullptr;
    uint8_t *in = (uint8_t *)port::big_alloc(r.size), *raw = nullptr, *out = nullptr;
    if (!in) return nullptr;
    const bool mask = r.kind == PIC_MASK;
    const size_t row = mask ? (size_t)(r.w + 1) / 2 : r.w, n = row * r.h;
    size_t head = 6;
    if (ibin[r.file].at(r.off, in, r.size) == r.size && u16(in) == r.w && u16(in + 2) == r.h && in[4] == r.kind) {
        if (!mask) head += ((size_t)in[5] + 1) * 2;
        if (head < r.size && (raw = (uint8_t *)port::big_alloc(n))) {
            if (inflate(in + head, r.size - head, raw, n) != (long)n) port::big_free(raw), raw = nullptr;
        }
    }
    if (raw) out = (uint8_t *)port::big_alloc(mask ? ((size_t)w * h + 1) / 2 : (size_t)w * h * 2);
    if (out && mask) {
        // (a mask made smaller: the average of what each point covers)
        for (int y = 0, k = 0; y < h; y++) {
            const int y0 = y * r.h / h, y1 = std::max(y0 + 1, (y + 1) * r.h / h);
            for (int x = 0; x < w; x++, k++) {
                const int x0 = x * r.w / w, x1 = std::max(x0 + 1, (x + 1) * r.w / w);
                int s = 0;
                for (int v = y0; v < y1; v++) for (int u = x0; u < x1; u++) s += raw[(size_t)v * row + (size_t)u / 2] >> (u & 1 ? 0 : 4) & 15;
                const int c = (x1 - x0) * (y1 - y0);
                int a = (s + c / 2) / c;
                if (c > 1) a = std::min(15, a + a * (15 - a) / 20);   // thin strokes fade when they shrink
                out[k / 2] |= (uint8_t)(k & 1 ? a : a << 4);
            }
        }
    } else if (out) {
        const int colours = in[5] + 1;
        uint16_t *o = (uint16_t *)out;
        const auto col = [&](int i) { return i < colours ? u16(in + 6 + 2 * i) : (uint16_t)0; };
        for (int y = 0; y < h; y++) {
            const int y0 = y * r.h / h, y1 = std::max(y0 + 1, (y + 1) * r.h / h);
            for (int x = 0; x < w; x++) {
                const int x0 = x * r.w / w, x1 = std::max(x0 + 1, (x + 1) * r.w / w);
                if (w == r.w && h == r.h) { *o++ = col(raw[(size_t)y * row + (size_t)x]); continue; }
                int R = 0, G = 0, B = 0, c = 0;
                for (int v = y0; v < y1; v++) for (int u = x0; u < x1; u++, c++) { const uint16_t p = col(raw[(size_t)v * row + (size_t)u]); R += p >> 11, G += p >> 5 & 63, B += p & 31; }
                *o++ = (uint16_t)(R / c << 11 | G / c << 5 | B / c);
            }
        }
    }
    port::big_free(raw), port::big_free(in);
    return out;
}

// ---------------------------------------------------------------- finding
std::string search_key(const std::string &s)
{
    static const char *const FOLD = "aaaaaa\1ceeeeiiiidnooooo ouuuuy\2\3aaaaaa\1ceeeeiiiidnooooo ouuuuy\2y";   // 0xC0 and on
    static const char *const TWO[] = {"", "ae", "th", "ss"};
    std::string o;
    for (uint8_t c : s) {
        const char *r = nullptr;
        char one[2] = {' ', 0};
        if (isupper(c)) one[0] = (char)(c + 32);
        else if (c < 0x80 && isalnum(c)) one[0] = (char)c;
        else if (c >= 0xC0) { one[0] = FOLD[c - 0xC0]; if (one[0] < 4) r = TWO[(int)one[0]]; }
        else if (c == 0x8A || c == 0x9A) one[0] = 's';
        else if (c == 0x8E || c == 0x9E) one[0] = 'z';
        else if (c == 0x8C || c == 0x9C) r = "oe";
        else if (c == 0x9F) one[0] = 'y';
        for (r = r ? r : one; *r; r++) if (*r != ' ' || (!o.empty() && o.back() != ' ')) o += *r;
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}
std::vector<Hit> Pack::search(const std::string &query, int most, const std::function<bool()> &stop)
{
    std::vector<Hit> out;
    const std::string q = search_key(query), q31 = q.substr(0, 31);
    CardFile si, sb;   // open only while it looks: Core 1 has a dozen files for everybody
    if (q.empty() || !si.open(dir + "/search.idx") || !sb.open(dir + "/search.bin") || si.size < 40) return out;
    long lo = 0, hi = (long)(si.size / 40) - 1;
    uint8_t e[40];
    while (lo < hi) {
        const long mid = (lo + hi + 1) / 2;
        if (stop() || si.at((uint32_t)mid * 40, e, 40) != 40) return out;
        if (std::string((const char *)e + 9, std::min<size_t>(e[8], 31)) < q31) lo = mid; else hi = mid - 1;
    }
    if (si.at((uint32_t)lo * 40, e, 40) != 40) return out;
    std::vector<uint8_t> buf(4096);
    uint32_t off = u32(e);
    size_t have = 0, pos = 0;
    const size_t cap = (size_t)std::max(most * 3, 60);
    for (int n = 0; n < 3000;) {
        if (have - pos < 600) {
            memmove(buf.data(), &buf[pos], have - pos), have -= pos, pos = 0;
            const size_t k = sb.at(off, &buf[have], buf.size() - have);
            off += (uint32_t)k, have += k;
            if (stop()) return {};
        }
        if (have - pos < 1) break;
        const uint8_t *p = &buf[pos];
        const size_t kl = p[0];
        if (have - pos < 7 + kl) break;
        const std::string key((const char *)p + 1, kl);
        const int score = p[1 + kl], flags = p[2 + kl], id = (int)u32(p + 3 + kl);
        pos += 7 + kl;
        const int c = key.compare(0, q.size(), q);
        if (c < 0) continue;
        if (c > 0) break;
        n++;
        // whole titles before words in them, courses before lessons, whole words before beginnings
        const bool course = flags & 8, all = key.size() == q.size();
        int rank = score + (course ? 400 : 0) + (flags & 4 && all ? 2000 : flags & 1 ? all ? 1500 : 600 : 0) + (all || key[q.size()] == ' ' ? 300 : 0);
        Hit *same = nullptr, *low = nullptr;
        for (auto &h : out) { if (h.id == id && h.course == course) { same = &h; break; } if (!low || h.rank < low->rank) low = &h; }
        if (same) same->rank = std::max(same->rank, rank);
        else if (out.size() < cap) out.push_back({id, course, "", "", rank});
        else if (low->rank < rank) *low = {id, course, "", "", rank};
    }
    std::sort(out.begin(), out.end(), [](const Hit &a, const Hit &b) { return a.rank != b.rank ? a.rank > b.rank : a.id < b.id; });
    if ((int)out.size() > most) out.resize((size_t)most);
    return out;
}

// ---------------------------------------------------------------- how far you are
void Prog::set(int c, bool on)
{
    if (c < 0) return;
    if (c / 8 >= (int)done.size()) { if (!on) return; done.resize((size_t)c / 8 + 1); }
    if (on) done[(size_t)c / 8] |= (uint8_t)(1 << (c % 8)); else done[(size_t)c / 8] &= (uint8_t)~(1 << (c % 8));
}
void Progress::read(const std::string &t)
{
    *this = Progress();
    for (size_t p = 0; p < t.size();) {
        size_t e = t.find('\n', p);
        if (e == std::string::npos) e = t.size();
        std::string l = t.substr(p, e - p);
        p = e + 1;
        while (!l.empty() && l.back() == '\r') l.pop_back();
        int id, ch, part, sy, used = 0, book;
        unsigned at;
        if (sscanf(l.c_str(), "last=%d", &id) == 1) last = id;
        else if (sscanf(l.c_str(), "b=%d %d %d %d %u%n", &id, &ch, &part, &sy, &at, &used) >= 5 && id >= 0 && ch >= 0) {
            Prog &g = of[id];
            g.chapter = ch, g.seen = at, clock = std::max(clock, g.seen);
            const char *h = l.c_str() + used;
            while (*h == ' ') h++;
            for (; isxdigit((uint8_t)h[0]) && isxdigit((uint8_t)h[1]); h += 2) { const char x[3] = {h[0], h[1], 0}; g.done.push_back((uint8_t)strtol(x, nullptr, 16)); }
        } else if (sscanf(l.c_str(), "at=%d %d %u", &book, &ch, &at) == 3) {   // after its b= line; the old one has no place to the byte, and may have gone on without us
            auto it = of.find(book);
            if (it != of.end() && it->second.chapter == ch) it->second.place = at;
        } else if (!l.empty()) rest += l + "\n";
    }
}
std::string Progress::text() const
{
    std::string o = rest + os::format("last=%d\n", last);
    for (auto &k : of) {
        o += os::format("b=%d %d 0 0 %u ", k.first, k.second.chapter, (unsigned)k.second.seen);
        for (uint8_t x : k.second.done) o += os::format("%02x", x);
        o += '\n';
        if (k.second.place) o += os::format("at=%d %d %u\n", k.first, k.second.chapter, (unsigned)k.second.place);
    }
    return o;
}
}  // namespace academy
