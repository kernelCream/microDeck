// TinyDeck Maps on the PC: the CYD's side of the tile traffic, with its memory budget. Views around a
// city are drawn; the tiles they want go through the link's framing (in 1 KB pieces, as the Cardputer
// sends them) into the CYD's cache; reports how many bytes crossed and what was still missing.
//   ./build/linktest <pack dir> [budget KB]
#include "maprender.h"
#include "tilecache.h"
#include "maplink.h"
#include "../../cardputer/main/pack.h"
#include <vector>

using namespace mrender;

int main(int argc, char **argv)
{
    pack::Reader rd;
    if (argc < 2 || !rd.open(argv[1])) { fprintf(stderr, "usage: linktest <pack dir> [budget KB]\n"); return 1; }
    mcache::Cache cache;
    cache.budget = (argc > 2 ? atoi(argv[2]) : 55) * 1024;
    cache.pk = &rd.pk;
    static Renderer r;
    static uint8_t fb[320 * 240];
    ml_parser_t ps = {};
    static uint8_t buf[mapfmt::MAX_TILE], frame[ML_MAX + 8], m[13 + ML_CHUNK];
    double cx = rd.pk.hdr.cx, cy = rd.pk.hdr.cy;
    struct Step { double dx, dy; float z; } steps[] = {
        {0, 0, 13}, {0, 0, 14}, {0, 0, 14.5f}, {0, 0, 15}, {0, 0, 16}, {0, 0, 17}, {0, 0, 18},
        {300, 0, 14}, {600, 0, 14}, {900, 300, 14}, {900, 900, 14}, {-900, -1800, 14.2f}, {0, -2400, 14}, {0, -3000, 13.6f},
        {0, -3000, 12}, {0, 0, 10}, {0, 0, 9}, {2000, 2000, 15.5f},
    };
    uint32_t now = 0;
    long total = 0;
    for (auto &s : steps) {
        double ppu = ppu_of(s.z);
        View v = {cx + s.dx / ppu_of(14), cy + s.dy / ppu_of(14), s.z};
        (void)ppu;
        int rounds = 0, bytes = 0;
        for (; rounds < 30; rounds++) {
            cache.frame++;
            r.render(fb, 320, 240, v, rd.pk, cache);
            now += 100;
            // what the CYD would ask for
            std::vector<Need> want;
            for (int i = 0; i < r.nneed; i++)
                if (!cache.known(r.need[i].li, r.need[i].tx, r.need[i].ty, now)) { cache.asked(r.need[i].li, r.need[i].tx, r.need[i].ty, now); want.push_back(r.need[i]); }
            if (want.empty()) break;
            for (auto &w : want) {
                int n = rd.read(w.li, w.tx, w.ty, buf, sizeof buf);
                ml_put32(m, 1);
                m[4] = w.li;
                ml_put16(m + 5, w.tx), ml_put16(m + 7, w.ty), ml_put16(m + 9, (uint16_t)n);
                int off = 0;
                do {
                    int k = n - off < ML_CHUNK ? n - off : ML_CHUNK;
                    ml_put16(m + 11, (uint16_t)off);
                    memcpy(m + 13, buf + off, k);
                    int fl = ml_frame(frame, ML_TILE, m, 13 + k);
                    bytes += fl;
                    for (int i = 0; i < fl; i++) {
                        uint8_t type;
                        const uint8_t *p;
                        int len;
                        if (ml_feed(&ps, frame[i], &type, &p, &len))
                            cache.piece(p[4], ml_get16(p + 5), ml_get16(p + 7), ml_get16(p + 9), ml_get16(p + 11), p + 13, len - 13, now);
                    }
                    off += k;
                } while (off < n);
            }
        }
        total += bytes;
        printf("z %5.2f  level %d  rounds %2d  %6.1f KB over the link (%4.0f ms at 2 Mbaud)  cache %3zu KB in %2d tiles  still missing %d\n", s.z,
               r.level, rounds, bytes / 1024.0, bytes / 200.0, cache.bytes / 1024, cache.ready(), r.nneed);
    }
    printf("%.1f KB in all, parser errors %u\n", total / 1024.0, ps.errors);
}
