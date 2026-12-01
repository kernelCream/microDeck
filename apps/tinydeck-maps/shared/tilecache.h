// TinyDeck Maps: the tiles a chip holds in memory, as they come in (from the link, or the card).
// A budget in bytes; when a new tile needs room, the one drawn longest ago goes (tiles of other levels
// first; the tiles of its own level the last frame drew are kept).
//
// A tile on its way that stops coming (a piece lost, or the request replaced by a newer one) is let go
// after a moment and asked for again if it is still wanted: it never holds memory or a slot for good.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <new>
#include "maprender.h"

namespace mcache {

using mapfmt::Tile;

enum : uint8_t { FREE, LOADING, READY, EMPTY, NOROOM };   // NOROOM: didn't fit (a coarser tile stands in)

struct Entry {
    uint8_t state = FREE, li = 0;
    uint16_t tx = 0, ty = 0;
    uint8_t *data = nullptr;   // the tile's bytes, with its Tile in front
    uint32_t size = 0, got = 0;
    uint32_t used = 0;         // the frame it was last drawn in
    uint32_t last = 0;         // when it was last asked for, or a piece of it came (ms)
    Tile *tile() { return (Tile *)data; }
};

class Cache : public mrender::Source {
public:
    static const int MAXE = 32;
    static const uint32_t STALL_MS = 900;     // a tile on its way with nothing new for this long has stalled
    static const uint32_t PATIENCE_MS = 1500; // asked, nothing at all: ask again
    static const uint32_t NOROOM_MS = 4000;   // didn't fit: not again straight away
    Entry e[MAXE];
    size_t bytes = 0, budget = 96 * 1024;
    uint32_t frame = 1;
    const mrender::Pack *pk = nullptr;

    void clear()
    {
        for (auto &x : e) drop(x);
        bytes = 0;
    }
    Entry *find(int li, int tx, int ty)
    {
        for (auto &x : e)
            if (x.state != FREE && x.li == li && x.tx == tx && x.ty == ty) return &x;
        return nullptr;
    }
    const Tile *tile(int li, int tx, int ty) override
    {
        Entry *x = find(li, tx, ty);
        if (!x || x->state != READY) return nullptr;
        x->used = frame;
        return x->tile();
    }
    // known: here, known to be empty, on its way, or just found not to fit
    bool known(int li, int tx, int ty, uint32_t now)
    {
        Entry *x = find(li, tx, ty);
        if (!x) return false;
        if (x->state == LOADING) return now - x->last < (x->data ? STALL_MS : PATIENCE_MS);
        if (x->state == NOROOM) return now - x->last < NOROOM_MS;
        return true;
    }
    void asked(int li, int tx, int ty, uint32_t now)
    {
        Entry *x = find(li, tx, ty);
        if (x && x->state == LOADING) {
            if (x->data && now - x->last >= STALL_MS) free_data(*x);   // stalled: it starts again
            x->last = now;
            return;
        }
        if (x && x->state != NOROOM) return;
        if (!x) x = slot(now);
        if (!x) return;
        free_data(*x);
        x->state = LOADING, x->li = (uint8_t)li, x->tx = (uint16_t)tx, x->ty = (uint16_t)ty, x->last = now;
    }
    // a piece of a tile: true when the tile is complete (and can be drawn)
    bool piece(int li, int tx, int ty, uint32_t size, uint32_t off, const uint8_t *p, int n, uint32_t now)
    {
        Entry *x = find(li, tx, ty);
        if (x && x->state != LOADING && x->state != NOROOM) return false;   // had it already
        if (size == 0) {
            if (!x) x = slot(now);
            if (!x) return false;
            free_data(*x);
            x->state = EMPTY, x->li = (uint8_t)li, x->tx = (uint16_t)tx, x->ty = (uint16_t)ty;
            return true;
        }
        if (off == 0) {   // the start (again): whatever came before goes
            if (!x) x = slot(now);
            if (!x) return false;
            free_data(*x);
            x->state = LOADING, x->li = (uint8_t)li, x->tx = (uint16_t)tx, x->ty = (uint16_t)ty, x->last = now;
            if (!room(sizeof(Tile) + size, x, li, now) || !(x->data = (uint8_t *)malloc(sizeof(Tile) + size))) {
                x->state = NOROOM;
                return false;
            }
            bytes += sizeof(Tile) + size;
            x->size = size, x->got = 0;
        }
        if (!x || x->state != LOADING || !x->data || off != x->got || off + n > x->size) return false;   // out of step: asked for again
        memcpy(x->data + sizeof(Tile) + off, p, n);
        x->got += n;
        x->last = now;
        if (x->got < x->size) return false;
        Tile *t = new (x->data) Tile;
        t->t = pk ? pk->lv[li].t : 0, t->tx = (uint16_t)tx, t->ty = (uint16_t)ty;
        if (!t->open(x->data + sizeof(Tile), x->size)) { drop(*x); return false; }
        x->state = READY;
        x->used = frame;
        return true;
    }
    int ready() const
    {
        int n = 0;
        for (auto &x : e) n += x.state == READY;
        return n;
    }

private:
    void free_data(Entry &x)
    {
        if (x.data) {
            free(x.data);
            bytes -= sizeof(Tile) + x.size;
        }
        x.data = nullptr;
        x.size = x.got = 0;
    }
    void drop(Entry &x)
    {
        free_data(x);
        x.state = FREE;
    }
    bool stalled(const Entry &x, uint32_t now) const
    {
        return x.state == LOADING && now - x.last >= (x.data ? STALL_MS : PATIENCE_MS);
    }
    // the entry to use: a free one; else one that holds nothing useful (empty, didn't fit, stalled),
    // the oldest first; else the tile drawn longest ago
    Entry *slot(uint32_t now)
    {
        for (auto &x : e)
            if (x.state == FREE) return &x;
        Entry *old = nullptr;
        for (auto &x : e)
            if ((x.state == EMPTY || x.state == NOROOM || stalled(x, now)) && (!old || x.last < old->last)) old = &x;
        if (!old)
            for (auto &x : e)
                if (x.state == READY && (!old || x.used < old->used)) old = &x;
        if (old) drop(*old);
        return old;
    }
    // makes room for n more bytes, sparing `keep` and the tiles of its level the last frame drew (tiles of
    // other levels go first: a coarser tile standing in is what the new one replaces); false if it can't
    bool room(size_t n, Entry *keep, int li, uint32_t now)
    {
        if (bytes + n > budget)   // stalled tiles first: they hold memory for nothing
            for (auto &x : e)
                if (&x != keep && x.data && stalled(x, now)) drop(x);
        while (bytes + n > budget) {
            Entry *old = nullptr;
            auto worse = [&](Entry &x) {   // the better one to let go
                bool xo = x.li != li, oo = old->li != li;
                return xo != oo ? xo : x.used < old->used;
            };
            for (auto &x : e)
                if (&x != keep && x.data && x.state == READY && (x.li != li || x.used + 1 < frame) && (!old || worse(x))) old = &x;
            if (!old) return false;
            drop(*old);
        }
        return true;
    }
};

}  // namespace mcache
