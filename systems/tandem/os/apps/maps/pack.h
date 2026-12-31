// Maps: a pack's files, read through the system (the card is Core 1's, so every read crosses the link: tiles are kept).
#pragma once
#include "format.h"
#include "../cardfile.h"
#include "os.h"
#include "port.h"
#include "vfs.h"
#include <algorithm>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

namespace maps {
using namespace mapfmt;

using In = CardFile;

struct Pack {
    std::string dir;
    Header hdr = {};
    Level lv[MAX_LEVELS] = {};
    int nlv = 0;
    In f;
    bool ok() const { return nlv > 0; }
    std::string name() const { std::string s; for (int i = 0; i < 28 && hdr.name[i]; i++) add_latin(s, (uint8_t)hdr.name[i]); return s; }
    bool open(const std::string &d)
    {
        dir = d, nlv = 0;
        if (!f.open(d + "/map.tdm") || f.at(0, &hdr, sizeof hdr) != sizeof hdr || hdr.magic != MAGIC || hdr.version != 1 || !hdr.nlevels || hdr.nlevels > MAX_LEVELS) return false;
        if (hdr.x1 <= hdr.x0 || hdr.y1 <= hdr.y0 || f.at(64, lv, sizeof(Level) * hdr.nlevels) != sizeof(Level) * hdr.nlevels) return false;
        for (int i = 0; i < hdr.nlevels; i++) if (lv[i].t > 20 || lv[i].t < 1) return false;
        nlv = hdr.nlevels;
        return true;
    }
    int level_for(double z) const { int b = 0; for (int i = 0; i < nlv; i++) if (lv[i].zmin <= z) b = i; return b; }
    bool has(int li, int tx, int ty) const { const Level &l = lv[li]; return tx >= l.tx0 && ty >= l.ty0 && tx < l.tx0 + l.nx && ty < l.ty0 + l.ny; }
    static void add_latin(std::string &s, uint8_t c) { if (c < 0x80) s += (char)c; else s += (char)(0xC0 | c >> 6), s += (char)(0x80 | (c & 63)); }
};
inline std::string latin(const char *s, size_t n) { std::string o; for (size_t i = 0; i < n; i++) Pack::add_latin(o, (uint8_t)s[i]); return o; }

// The tiles, as many as fit in `budget`; used by one thread. Each is one block of the big memory, bookkeeping and all.
class Tiles {
public:
    size_t budget = 1 << 20;
    void use(Pack *p) { clear(); pk = p; }
    Tiles() = default;
    Tiles(const Tiles &) = delete;
    ~Tiles() { clear(); port::big_free(buf); }
    // GONE: not read yet (load() does that); EMPTY: there's nothing in it
    enum State { GONE, EMPTY, HERE };
    State find(int li, int tx, int ty, const Tile **t)
    {
        const uint64_t k = key(li, tx, ty);
        for (One *o = hash[slot(k)]; o; o = o->next)
            if (o->key == k) { o->used = ++clock, *t = &o->t; return o->here ? HERE : EMPTY; }
        return GONE;
    }
    bool load(int li, int tx, int ty)   // false: it can't be read, or there's no memory for it
    {
        uint32_t e[2];
        if (!pk || !entry(li, tx, ty, e)) return false;
        if (e[1] && (e[1] > MAX_TILE || e[0] > pk->f.size || e[1] > pk->f.size - e[0])) return false;
        if (!buf && !(buf = (uint8_t *)port::big_alloc(MAX_TILE))) return false;
        if (e[1] && pk->f.at(e[0], buf, e[1]) != e[1]) return false;
        const uint32_t tab = Tile::strings(buf, e[1]) * 2, size = (uint32_t)sizeof(One) + tab + e[1];
        make_room(size);
        uint8_t *m = (uint8_t *)port::big_alloc(size);
        if (!m) { make_room(budget); m = (uint8_t *)port::big_alloc(size); }
        if (!m) return false;
        One *o = new (m) One;
        o->size = size, o->used = ++clock, o->key = key(li, tx, ty);
        memcpy(m + sizeof(One) + tab, buf, e[1]);
        o->here = e[1] && o->t.open(m + sizeof(One) + tab, e[1], (uint16_t *)(m + sizeof(One)));
        o->t.t = pk->lv[li].t, o->t.tx = (uint16_t)tx, o->t.ty = (uint16_t)ty;
        One *&h = hash[slot(o->key)];
        o->next = h, h = o, held += size, n++;
        return true;
    }
    void trim(size_t to) { const size_t b = budget; budget = to; make_room(0); budget = b; }
    void clear()
    {
        for (One *&h : hash) while (h) { One *o = h; h = o->next; port::big_free(o); }
        pages.clear(), held = 0, n = 0;
    }
    size_t bytes() const { return held; }
    int count() const { return n; }

private:
    struct One { One *next = nullptr; uint64_t key = 0; uint32_t size = 0, used = 0; bool here = false; Tile t; };
    static constexpr int SLOTS = 256;
    One *hash[SLOTS] = {};
    uint8_t *buf = nullptr;
    Pack *pk = nullptr;
    struct Page { uint32_t n = 0, used = 0; uint32_t e[128]; };   // 64 entries of a level's table
    std::unordered_map<uint32_t, Page> pages;
    size_t held = 0;
    int n = 0;
    uint32_t clock = 0;
    static int slot(uint64_t k) { return (int)((k ^ k >> 21 ^ k >> 45) & (SLOTS - 1)); }
    static uint64_t key(int li, int tx, int ty) { return (uint64_t)li << 48 | (uint64_t)tx << 24 | (uint32_t)ty; }
    void make_room(size_t want)   // the ones not looked at for longest go
    {
        while (n && held + want > budget) {
            One **old = nullptr;
            for (One *&h : hash) for (One **p = &h; *p; p = &(*p)->next) if (!old || (*p)->used < (*old)->used) old = p;
            One *o = *old;
            *old = o->next, held -= o->size, n--;
            port::big_free(o);
        }
    }
    bool entry(int li, int tx, int ty, uint32_t *e)
    {
        const Level &l = pk->lv[li];
        const uint32_t off = l.table + 8u * ((uint32_t)(ty - l.ty0) * l.nx + (uint32_t)(tx - l.tx0));
        // (a table isn't aligned to a page: an entry may lie across two)
        uint8_t b[8];
        for (int i = 0; i < 8;) {
            Page *p = page((off + (uint32_t)i) / 512);
            const uint32_t at = (off + (uint32_t)i) % 512, k = std::min<uint32_t>(8 - (uint32_t)i, 512 - at);
            if (!p || at + k > p->n) return false;
            memcpy(b + i, (uint8_t *)p->e + at, k);
            i += (int)k;
        }
        memcpy(e, b, 8);
        return true;
    }
    Page *page(uint32_t i)
    {
        auto it = pages.find(i);
        if (it != pages.end()) { it->second.used = ++clock; return &it->second; }
        if (pages.size() >= 40) { auto old = pages.begin(); for (auto k = pages.begin(); k != pages.end(); ++k) if (k->second.used < old->second.used) old = k; pages.erase(old); }
        Page &p = pages[i];
        p.n = (uint32_t)pk->f.at(i * 512, p.e, 512), p.used = ++clock;
        if (!p.n) { pages.erase(i); return nullptr; }
        return &p;
    }
};
}  // namespace maps
