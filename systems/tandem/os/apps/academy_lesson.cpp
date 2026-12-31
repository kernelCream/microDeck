// Setting a lesson (academy/lesson.h): lines into blocks, blocks into pieces of text and pictures with their places.
#include "academy/lesson.h"
#include "port.h"
#include <algorithm>
#include <new>
#include <string.h>

namespace academy {
using namespace book;
const Style STYLES[3] = {
    {&R11, &B11, &I11, &M10, &B15, &B13, &B19, &R11, &B11, &I11, &TINY, 6, 13},
    {&R13, &B13, &I13, &M10, &B15, &B13, &B19, &R11, &B11, &I11, &TINY, 7, 15},
    {&R15, &B15, &I15, &M12, &B19, &B15, &B19, &R13, &B13, &I13, &R11, 9, 17},
};
static inline uint32_t id_at(const char *s) { const uint8_t *p = (const uint8_t *)s; return (uint32_t)(p[0] & 127) << 21 | (uint32_t)(p[1] & 127) << 14 | (uint32_t)(p[2] & 127) << 7 | (p[3] & 127); }

Lesson::~Lesson() { port::big_free(text), port::big_free(b); }
const Picture *Lesson::pic(uint32_t id) const
{
    auto it = std::lower_bound(pics.begin(), pics.end(), id, [](const Picture &p, uint32_t i) { return p.id < i; });
    return it != pics.end() && it->id == id ? &*it : nullptr;
}

// ---------------------------------------------------------------- one paragraph: words onto lines
struct Lesson::Flow {
    const Lesson &L;
    std::vector<Frag> *out;
    int x0, w, y;                                  // the column, and the top of the next line
    const Style &st;
    const Face *base, *bold, *italic;
    Align align = LEFT;
    bool dim = false;
    int link;                                      // the number of the next link

    size_t line = 0;                               // the first piece of this line
    int x = 0, up = 0, down = 0, gap = 0, lines = 0;   // where the line has got to; the room its pictures and raised letters need
    Frag word[12];                                 // a word not yet on a line: pieces of different looks
    int nw = 0, ww = 0;

    Flow(const Lesson &l, std::vector<Frag> *o, int x0_, int w_, int y_, const Style &s, const Face *t, const Face *b_, const Face *i, int lk) :
        L(l), out(o), x0(x0_), w(w_ < 24 ? 24 : w_), y(y_), st(s), base(t), bold(b_), italic(i), link(lk) { line = out->size(); }

    int up_of(const Frag &f) const
    {
        if (f.face) return f.face->asc - f.y;
        const Picture &p = L.pics[(size_t)f.pic];
        return p.h - p.depth + 1;
    }
    int down_of(const Frag &f) const { return f.face ? (f.face->h - f.face->asc) / 3 + f.y : std::max<int>(0, L.pics[(size_t)f.pic].depth) + 1; }
    void end_line(bool even_empty)
    {
        if (out->size() == line && !even_empty) { x = gap = 0; return; }
        // the line stands where the text's own font puts it, lower if something tall is on it
        const int d = base->h / 5, a = base->asc, lead = (base->h - a - d + 1) / 2, above = std::max(0, up - a - lead), below = std::max(0, down - (base->h - lead - a));
        const int stand = y + above + lead + a, shift = align == LEFT ? 0 : (w - x) / (align == CENTER ? 2 : 1);
        for (size_t i = line; i < out->size(); i++) (*out)[i].y += stand, (*out)[i].x = (int16_t)((*out)[i].x + x0 + shift);
        y += above + base->h + below, lines++;
        line = out->size(), x = up = down = gap = 0;
    }
    void place(const Frag &f)
    {
        up = std::max(up, up_of(f)), down = std::max(down, down_of(f));
        if (out->size() > line) {                  // it goes on where the last one ended: one piece
            Frag &q = out->back();
            if (f.face && q.face == f.face && q.flags == f.flags && q.link == f.link && q.y == f.y && q.pic < 0 && f.off >= q.off + q.n && f.off - q.off - q.n <= 1 && f.off + f.n - q.off < 60000 &&
                (f.off == q.off + q.n ? x == q.x + q.w : gap == q.face->at(' ').adv)) {
                x += gap;
                q.n = (uint16_t)(f.off + f.n - q.off), x += f.w, q.w = (int16_t)(x - q.x), gap = 0;
                return;
            }
        }
        x += gap, gap = 0;
        out->push_back(f);
        out->back().x = (int16_t)x;
        x += f.w;
    }
    void end_word()
    {
        if (!nw) return;
        if (x && x + gap + ww > w) end_line(false);
        if (x + gap + ww <= w) { for (int i = 0; i < nw; i++) place(word[i]); nw = ww = 0; return; }
        for (int i = 0; i < nw; i++) {             // longer than a line: broken where it must
            Frag f = word[i];
            if (!f.face) { if (x && x + f.w > w) end_line(false); place(f); continue; }
            while (f.n) {
                int k = 0, fw = 0;
                while (k < f.n) { const int a = f.face->at((uint8_t)L.text[f.off + (uint32_t)k]).adv; if (x + fw + a > w && (k || x)) break; fw += a, k++; }
                if (!k) { end_line(false); continue; }
                Frag p = f;
                p.n = (uint16_t)k, p.w = (int16_t)fw;
                place(p);
                f.off += (uint32_t)k, f.n = (uint16_t)(f.n - k);
                if (f.n) end_line(false);
            }
        }
        nw = ww = 0;
    }
    void add(const Frag &f)
    {
        if (nw && f.face) {
            Frag &q = word[nw - 1];
            if (q.face == f.face && q.flags == f.flags && q.link == f.link && q.y == f.y && q.off + q.n == f.off) { q.n++, q.w = (int16_t)(q.w + f.w), ww += f.w; return; }
        }
        if (nw == 12) end_word();
        word[nw++] = f, ww += f.w;
    }
    // from off, n bytes; code: every space counts and lines break anywhere
    void run(uint32_t off, uint32_t n, bool strong = false, bool code = false, bool links = true)
    {
        const char *s = L.text;
        bool bo = strong, it = false, mo = code;
        int pos = 0, in = -1;
        for (uint32_t i = off, e = off + n; i < e; i++) {
            const uint8_t c = (uint8_t)s[i];
            switch (c) {
                case 0x02: bo = !bo; continue;
                case 0x03: it = !it; continue;
                case 0x0E: mo = !mo; continue;
                case 0x0B: pos = pos == 1 ? 0 : 1; continue;
                case 0x0C: pos = pos == -1 ? 0 : -1; continue;
                case 0x1F: end_word(); end_line(true); continue;
                case 0x04: if (i + 4 < e) { i += 4; if (links) in = link++; } continue;
                case 0x05: in = -1; continue;
                case 0x06: {
                    if (i + 4 >= e) continue;
                    const uint32_t id = id_at(s + i + 1);
                    i += 4;
                    const Picture *p = L.pic(id);
                    if (!p) continue;
                    Frag f = {0, (int16_t)p->w, 0, 0, 0, 0, nullptr, in, (int32_t)(p - L.pics.data())};
                    if (nw == 12) end_word();
                    word[nw++] = f, ww += f.w;
                    continue;
                }
            }
            if (c == '\t') { end_word(); gap += 4 * base->at(' ').adv; continue; }
            if (c < 0x20) continue;
            const Face *f = pos ? st.tiny : mo ? st.mono : bo ? bold : it ? italic : base;
            if (c == ' ' && !code) { end_word(); if (x) gap = std::max<int>(gap, f->at(c).adv); continue; }
            add({0, f->at(c).adv, pos > 0 ? -(base->asc * 2 / 5) : pos < 0 ? base->asc / 4 : 0, i, 1, (uint8_t)((dim ? Frag::DIM : 0) | (mo && !code ? Frag::CODE_BG : 0)), f, in, -1});
            if (c == '-' || c == '/' || c == 0x96 || c == 0x97) if (nw && word[nw - 1].n > 2) end_word();
        }
        end_word();
    }
    int end() { end_line(!lines); return y; }
};

static int before(const Block &b, const Style &st) { return b.kind == HEAD ? (b.level <= 2 ? st.gap * 2 : st.gap + 2) : b.kind == ROW ? 0 : b.kind == CODE ? (b.level & 1 ? 6 : 0) : 0; }

// how wide each of a row's cells is, at least and at best
static void cell_width(const Lesson &L, const Style &st, uint32_t off, uint32_t n, bool strong, int *least, int *best)
{
    int word = 0, line = 0, lo = 0, hi = 0;
    bool bo = strong, tiny = false;
    const auto space = [&] { lo = std::max(lo, word), word = 0; };
    for (uint32_t i = off; i < off + n; i++) {
        const uint8_t c = (uint8_t)L.text[i];
        if (c == 2) bo = !bo;
        else if (c == 0x0B || c == 0x0C) tiny = !tiny;
        else if (c == 0x1F) space(), hi = std::max(hi, line), line = 0;
        else if (c == 4) i += 4;
        else if (c == 6) { if (i + 4 < off + n) if (const Picture *p = L.pic(id_at(L.text + i + 1))) word += p->w, line += p->w; i += 4; }
        else if (c >= 0x20) {
            const int a = (tiny ? st.tiny : bo ? st.small_bold : st.small)->at(c).adv;
            line += a;
            if (c == ' ') space(); else word += a;
        }
    }
    space();
    *least = std::max(*least, lo), *best = std::max(*best, std::max(hi, line) + 1);
}
template <class F> static int cells(const char *text, const Block &b, F f)   // f(column, off, n)
{
    int c = 0;
    uint32_t a = b.off;
    const uint32_t e = b.off + b.len;
    for (uint32_t i = a; i <= e; i++) {
        if (i < e && (uint8_t)text[i] == 6) { i += 4; if (i >= e) i = e - 1; continue; }   // (its number's bytes are never tabs)
        if (i == e || text[i] == '\t') { if (c < 8) f(c, a, i - a); c++, a = i + 1; }
    }
    return std::min(c, 8);
}
static constexpr int PAD = 6;
void Lesson::columns(Table &t, const std::function<bool()> &stop) const
{
    const Style &st = STYLES[size];
    int least[8] = {}, best[8] = {};
    t.cols = 1;
    for (int i = 0; i < t.rows; i++) {
        const Block &r = b[t.first + i];
        t.cols = std::max<uint8_t>(t.cols, (uint8_t)cells(text, r, [&](int c, uint32_t o, uint32_t n) { cell_width(*this, st, o, n, r.level, &least[c], &best[c]); }));
        if ((i & 255) == 255 && stop()) break;
    }
    const int room = width - 2 * MARGIN - t.cols * 2 * PAD;
    int lo = 0, hi = 0;
    for (int c = 0; c < t.cols; c++) lo += least[c], hi += best[c];
    t.cards = lo > room;
    t.width = 0;
    int left = room - lo;
    for (int c = 0, x = 0; c < t.cols; c++) {
        int w = hi <= room ? best[c] : least[c] + (hi > lo ? (int)((int64_t)left * (best[c] - least[c]) / (hi - lo)) : 0);
        t.x[c] = (uint16_t)x, t.w[c] = (uint16_t)std::max(1, std::min(w, room));
        x += t.w[c] + 2 * PAD, t.width = x;
    }
}

int Lesson::lay(int i, std::vector<Frag> *out) const
{
    const Block &k = b[i];
    const Style &st = STYLES[size];
    const int W = width - 2 * MARGIN, top = i && (b[i - 1].kind != HEAD || k.kind == CODE) ? before(k, st) : k.kind == HEAD ? 4 : 0;
    const auto flow = [&](int x, int w, int y, const Face *t, const Face *bo, const Face *it) { return Flow(*this, out, MARGIN + x, w, y, st, t, bo, it, k.link0); };
    switch (k.kind) {
        case NOTHING: return 0;
        case TITLE: { Flow f = flow(0, W, 0, st.title, st.title, st.title); f.run(k.off, k.len); return f.end() + st.gap; }
        case KICKER: { Flow f = flow(0, W, 10, st.small, st.small_bold, st.small_italic); f.dim = true; f.run(k.off, k.len); return f.end() + 2; }
        case HEAD: {
            const Face *t = k.level <= 2 ? st.h2 : k.level == 3 ? st.h3 : st.small_bold;
            Flow f = flow(0, W, top, t, t, t);
            f.run(k.off, k.len);
            return f.end() + (k.level <= 2 ? 5 : 3);
        }
        case BULLET: case NUMBER: { const int in = st.step + 3 + k.level * st.step; Flow f = flow(in, W - in, 0, st.text, st.bold, st.italic); f.run(k.off, k.len); return f.end() + 3; }
        case QUOTE: { Flow f = flow(12, W - 12, 0, st.text, st.bold, st.italic); f.run(k.off, k.len); return f.end() + st.gap; }
        case CODE: { Flow f = flow(7, W - 14, top + (k.level & 1 ? 4 : 0), st.mono, st.mono, st.mono); f.run(k.off, k.len, false, true); return f.end() + (k.level & 2 ? 6 + st.gap : 0); }
        case FIGURE: case FORMULA: {
            int y = top + 2;
            if (const Picture *p = pic(id_at(text + k.off))) {
                out->push_back({(int16_t)(MARGIN + (W - p->w) / 2), (int16_t)p->w, y + p->h - p->depth, k.off, 0, 0, nullptr, -1, (int32_t)(p - pics.data())});
                y += p->h + (k.kind == FIGURE ? 5 : 0);
            }
            if (k.kind == FORMULA) return y + st.gap;
            if (k.len > 4) { Flow f = flow(8, W - 16, y, st.small, st.small_bold, st.small_italic); f.align = CENTER, f.dim = true; f.run(k.off + 4, k.len - 4); y = f.end(); }
            return y + st.gap + 3;
        }
        case ROW: {
            const Table &t = tables[k.num];
            const bool last = i == t.first + t.rows - 1;
            int y = 0, link = k.link0;
            if (t.cards) {
                if (k.level && t.rows > 1 && i == t.head) return 0;      // its words are in front of every cell
                y = 5;
                cells(text, k, [&](int c, uint32_t o, uint32_t n) {
                    if (!n) return;
                    Flow f(*this, out, MARGIN + 8, W - 16, y, st, st.small, st.small_bold, st.small_italic, link);
                    if (t.head >= 0 && c) {
                        uint32_t ho = 0, hn = 0;
                        cells(text, b[t.head], [&](int hc, uint32_t a, uint32_t m) { if (hc == c) ho = a, hn = m; });
                        if (hn) { f.dim = true; f.run(ho, hn, true, false, false); f.run(colon, 2, true); f.gap = f.x ? 4 : 0, f.dim = false; }
                    }
                    f.run(o, n, !c || k.level);
                    link = f.link, y = f.end() + 1;
                });
                return y + 5 + (last ? st.gap + 2 : 0);
            }
            int h = st.small->h;
            cells(text, k, [&](int c, uint32_t o, uint32_t n) {
                Flow f(*this, out, MARGIN + t.x[c] + PAD, t.w[c], 4, st, st.small, st.small_bold, st.small_italic, link);
                f.run(o, n, k.level);
                link = f.link, h = std::max(h, f.end() - 4);
            });
            return h + 8 + (last ? st.gap + 4 : 0);
        }
        case PARA: break;
    }
    Flow f = flow(0, W, 0, st.text, st.bold, st.italic);
    f.run(k.off, k.len);
    return f.end() + st.gap;
}

// ---------------------------------------------------------------- the whole of it
Lesson::Result Lesson::load(Pack &p, int page_, int width_, int size_, const std::string &kicker, const std::function<bool()> &stop)
{
    page = page_, width = width_, size = size_;
    if (!p.page(page, &ref)) return GONE;
    bytes = ref.size;
    text = (char *)port::big_alloc(bytes + kicker.size() + 2);
    if (!text) return TOO_BIG;
    if (!p.text(ref, text)) return GONE;
    if (stop()) return STOPPED;
    memcpy(text + bytes, ": ", 2), memcpy(text + bytes + 2, kicker.data(), kicker.size());
    colon = bytes;
    size_t lines = 2;
    for (uint32_t i = 0; i < bytes; i++) lines += text[i] == '\n';
    b = (Block *)port::big_alloc(lines * sizeof(Block));
    if (!b || port::mem_free() < 300 * 1024) return TOO_BIG;
    const auto put = [&](Kind k, uint32_t off, uint32_t len, int level = 0, int num = 0) { b[n++] = {off, len, 0, 0, 0, (uint16_t)num, k, (uint8_t)level}; };
    if (!kicker.empty()) put(KICKER, bytes + 2, (uint32_t)kicker.size());
    int count[8] = {};
    bool first = true, table = false;
    for (uint32_t i = 0; i < bytes;) {
        const char *nl = (const char *)memchr(text + i, '\n', bytes - i);
        const uint32_t e = nl ? (uint32_t)(nl - text) : bytes, at = i;
        i = e + 1;
        if (first) { first = false; put(TITLE, at, e - at); continue; }
        if (e == at) continue;
        const uint8_t c = (uint8_t)text[at];
        const uint32_t len = e - at;
        if (c == 0x17) { table = false; continue; }
        if (c == 0x14 || c == 0x16) {
            if (!table && tables.size() >= 65000) continue;
            if (!table) tables.push_back({n, 0, -1, 1, false, {}, {}, 0});
            table = true;
            Table &t = tables.back();
            if (c == 0x16 && !t.rows) t.head = n;
            t.rows++;
            put(ROW, at + 1, len - 1, c == 0x16, (int)tables.size() - 1);
            continue;
        }
        table = false;
        if (c == 0x12 && len > 1) {
            const int d = std::max(0, std::min(4, text[at + 1] - '1'));
            for (int k = d + 1; k < 8; k++) count[k] = 0;
            put(NUMBER, at + 2, len - 2, d, ++count[d]);
            continue;
        }
        if (c == 0x11 && len > 1) { const int d = std::max(0, std::min(4, text[at + 1] - '1')); for (int k = d; k < 8; k++) count[k] = 0; put(BULLET, at + 2, len - 2, d); continue; }
        if (c != 0x1B && c != 0x1C) memset(count, 0, sizeof count);     // a formula or code belongs to the step above it
        if (c == 0x10 && len > 1) { heads.push_back(n); put(HEAD, at + 2, len - 2, std::max(2, std::min(6, text[at + 1] - '0'))); }
        else if (c == 0x18) put(QUOTE, at + 1, len - 1);
        else if (c == 0x1C) { if (n && b[n - 1].kind == CODE) b[n - 1].level &= 1; put(CODE, at + 1, len - 1, 2 | (n && b[n - 1].kind == CODE ? 0 : 1)); }
        else if (c == 0x1A && len > 4) put(FIGURE, at + 1, len - 1);
        else if (c == 0x1B && len > 4) put(FORMULA, at + 1, 4);
        else put(PARA, at, len);
    }
    return set(&p, stop);
}
Lesson::Result Lesson::again(const Lesson &o, int width_, int size_, const std::function<bool()> &stop)
{
    page = o.page, ref = o.ref, width = width_, size = size_, bytes = o.bytes, colon = o.colon, n = o.n;
    uint32_t all = bytes + 2;
    if (n && o.b[0].kind == KICKER) all += o.b[0].len;
    text = (char *)port::big_alloc(all), b = (Block *)port::big_alloc((size_t)n * sizeof(Block));
    if (!text || !b) return TOO_BIG;
    memcpy(text, o.text, all), memcpy(b, o.b, (size_t)n * sizeof(Block));
    tables = o.tables, heads = o.heads, pics = o.pics;
    return set(nullptr, stop);
}
// the pictures it has, and how big each is shown: it fits the narrowest column it's in
void Lesson::sizes(Pack *p, const std::function<bool()> &stop)
{
    std::vector<std::pair<uint32_t, int>> at;
    const Style &st = STYLES[size];
    const int W = width - 2 * MARGIN;
    for (int i = 0; i < n; i++) {
        const Block &k = b[i];
        if (k.kind == CODE || k.kind == KICKER) continue;
        const bool alone = k.kind == FIGURE || k.kind == FORMULA;
        const int room = k.kind == BULLET || k.kind == NUMBER ? W - st.step - 3 - k.level * st.step : k.kind == QUOTE ? W - 12 : k.kind == ROW || k.kind == FIGURE ? W - 16 : W;
        if (alone) at.push_back({id_at(text + k.off), W});
        for (uint32_t j = k.off + (alone ? 4 : 0), e = k.off + k.len; j + 4 < e; j++) {
            if (text[j] == 6) at.push_back({id_at(text + j + 1), room}), j += 4;
            else if (text[j] == 4) j += 4;
        }
    }
    std::sort(at.begin(), at.end());
    at.erase(std::unique(at.begin(), at.end(), [](auto &a, auto &c) { return a.first == c.first; }), at.end());
    const std::vector<Picture> old = std::move(pics);
    pics.clear(), pics.reserve(at.size());
    size_t o = 0;
    for (auto &a : at) {
        Picture q = {};
        q.id = a.first;
        if (p) {
            if ((pics.size() & 63) == 63 && stop()) return;
            if (!p->pic((int)q.id, &q.ref)) continue;
        } else {
            while (o < old.size() && old[o].id < q.id) o++;
            if (o == old.size() || old[o].id != q.id) continue;
            q.ref = old[o].ref;
        }
        const int w = q.ref.w, to = std::min(w, std::max(16, a.second));
        q.mask = q.ref.kind == PIC_MASK, q.small = to < w;
        q.w = (uint16_t)to, q.h = (uint16_t)std::max(1, q.ref.h * to / w), q.depth = (int16_t)(q.ref.depth * to / w);
        pics.push_back(q);
    }
}
Lesson::Result Lesson::set(Pack *p, const std::function<bool()> &stop)
{
    sizes(p, stop);
    if (stop()) return STOPPED;
    // the links, in order
    for (int i = 0; i < n; i++) {
        Block &k = b[i];
        k.link0 = (int32_t)links.size();
        if (k.kind == CODE || k.kind == FORMULA || k.kind == KICKER) continue;
        for (uint32_t j = k.off + (k.kind == FIGURE ? 4 : 0), e = k.off + k.len; j + 4 < e; j++) {
            if (text[j] == 4) links.push_back({id_at(text + j + 1), i}), j += 4;
            else if (text[j] == 6) j += 4;
        }
    }
    for (auto &t : tables) { columns(t, stop); if (stop()) return STOPPED; }
    std::vector<Frag> f;
    int y = 0;
    for (int i = 0; i < n; i++) {
        f.clear();
        b[i].y = y, b[i].h = lay(i, &f), y += b[i].h;
        if ((i & 63) == 63 && stop()) return STOPPED;
    }
    height = y;
    return OK;
}
int Lesson::at_y(int y) const
{
    int lo = 0, hi = n - 1;
    while (lo < hi) { const int m = (lo + hi + 1) / 2; if (b[m].y <= y) lo = m; else hi = m - 1; }
    return lo;
}
int Lesson::at_byte(uint32_t off) const
{
    int lo = n > 1 && b[0].kind == KICKER ? 1 : 0, hi = n - 1;
    while (lo < hi) { const int m = (lo + hi + 1) / 2; if (b[m].off <= off) lo = m; else hi = m - 1; }
    return lo;
}
std::string Lesson::plain(int i) const
{
    std::string o;
    const Block &k = b[i];
    for (uint32_t j = k.off; j < k.off + k.len; j++) {
        const uint8_t c = (uint8_t)text[j];
        if (c == 4 || c == 6) j += 4;
        else if (c >= 0x20 || c == 0x1F) o += c == 0x1F ? ' ' : (char)c;
    }
    return utf8(o);
}
}  // namespace academy
