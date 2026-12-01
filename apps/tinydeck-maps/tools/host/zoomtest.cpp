// TinyDeck Maps on the PC: zooming out and back in as a person does, with the CYD's request logic and a
// link of real speed (2 Mbaud; the Cardputer serves the latest list it was sent, one tile at a time).
// Reports, along the way, how much of the view had its own tiles and what the cache holds.
//   ./build/zoomtest <pack dir> [budget KB] [lost pieces, %] [cycles]
#include "maprender.h"
#include "tilecache.h"
#include "../../cardputer/main/pack.h"
#include <vector>
#include <deque>

using namespace mrender;

int main(int argc, char **argv)
{
    pack::Reader rd;
    if (argc < 2 || !rd.open(argv[1])) { fprintf(stderr, "usage: zoomtest <pack dir> [budget KB]\n"); return 1; }
    mcache::Cache cache;
    cache.budget = (argc > 2 ? atoi(argv[2]) : 55) * 1024;
    cache.pk = &rd.pk;
    static Renderer r;
    static uint8_t fb[320 * 240], buf[mapfmt::MAX_TILE];
    View v = {(double)rd.pk.hdr.cx, (double)rd.pk.hdr.cy, 16};
    std::deque<Need> queue;            // the Cardputer's: replaced by each list the CYD sends
    Need sending = {};
    int left = 0, size = 0, off = 0;   // the tile on the wire
    uint32_t now = 0, want_at = 0;
    const int FRAME_MS = 50;
    int loss = argc > 3 ? atoi(argv[3]) : 0, cycles = argc > 4 ? atoi(argv[4]) : 1;
    srand(1);
    // the zoom over time: out to 9 over 4 s, a pause, back in to 16 over 4 s, a pause
    auto zoom_at = [](uint32_t t) -> float {
        float s = (t % 12000) / 1000.0f;
        if (s < 1) return 16;
        if (s < 5) return 16 - (s - 1) * 7 / 4;
        if (s < 7) return 9;
        if (s < 11) return 9 + (s - 7) * 7 / 4;
        return 16;
    };
    for (; now < 12000u * cycles + 4000; now += FRAME_MS) {
        v.z = zoom_at(now);
        cache.frame++;
        r.render(fb, 320, 240, v, rd.pk, cache);
        // the CYD asks (as in cyd/src/main.cpp ask_for_tiles)
        if (now - want_at >= 60) {
            std::vector<Need> w;
            for (int i = 0; i < r.nneed && (int)w.size() < 8; i++) {
                const Need &q = r.need[i];
                if (cache.known(q.li, q.tx, q.ty, now)) continue;
                cache.asked(q.li, q.tx, q.ty, now);
                w.push_back(q);
            }
            if (!w.empty()) { queue.assign(w.begin(), w.end()); want_at = now; }
        }
        // the link: 200 bytes a millisecond
        int budget = 200 * FRAME_MS;
        while (budget > 0) {
            if (!left) {
                if (queue.empty()) break;
                sending = queue.front();
                queue.pop_front();
                size = rd.read(sending.li, sending.tx, sending.ty, buf, sizeof buf);
                if (size < 0) continue;
                left = size, off = 0;
                if (!size) { cache.piece(sending.li, sending.tx, sending.ty, 0, 0, buf, 0, now); continue; }
            }
            int k = left < 1024 ? left : 1024;
            if (rand() % 100 >= loss) cache.piece(sending.li, sending.tx, sending.ty, size, off, buf + off, k, now);   // else: lost on the way
            off += k, left -= k, budget -= k + 20;
        }
        if (now % (cycles > 1 ? 6000 : 1000) == 0) {
            int st[5] = {};
            for (auto &e : cache.e) st[e.state]++;
            printf("%5.1f s  z %5.2f  level %d  missing %d   cache: %2d ready, %2d loading, %2d empty, %2d no room, %2d free  (%zu KB)\n", now / 1000.0, v.z,
                   r.level, r.nneed, st[mcache::READY], st[mcache::LOADING], st[mcache::EMPTY], st[mcache::NOROOM], st[mcache::FREE], cache.bytes / 1024);
        }
    }
}
