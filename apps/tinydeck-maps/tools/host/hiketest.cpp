// TinyDeck Maps on the PC: walks made up along real trails, through shared/hike.h, checked.
//   ./build/hiketest <pack dir>
// A walk the whole way (with GPS wander), standing still at the start (the wander mustn't add up),
// a loop (its end is its start: it mustn't be done at once), a detour off the trail and back.
#include "hike.h"
#include <stdio.h>
#include <stdlib.h>
#include <random>

static std::mt19937 rng(7);
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

// the point d metres along the track, nudged by up to wander metres
static void at(const hike::Track &t, float d, float wander, uint32_t *x, uint32_t *y)
{
    int i = 0;
    while (i + 2 < t.n && t.cum[i + 1] < d) i++;
    float l = t.cum[i + 1] - t.cum[i], u = l > 0 ? (d - t.cum[i]) / l : 0;
    u = u < 0 ? 0 : u > 1 ? 1 : u;
    std::normal_distribution<float> n(0, wander);
    *x = (uint32_t)(t.pt[i * 2] + u * ((double)t.pt[i * 2 + 2] - t.pt[i * 2]) + n(rng) / t.m);
    *y = (uint32_t)(t.pt[i * 2 + 1] + u * ((double)t.pt[i * 2 + 3] - t.pt[i * 2 + 1]) + n(rng) / t.m);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: hiketest <pack dir>\n"); return 1; }
    mtrails::File f;
    if (!f.open(argv[1])) { fprintf(stderr, "no trails.dat in %s\n", argv[1]); return 1; }
    static hike::Track t;
    int tested = 0, loops = 0;
    for (uint32_t id = 0; id < f.count && tested < 40; id++) {
        mtrails::Info in;
        int n = 0;
        if (!f.info(id, in, t.pt, mtrails::MAX_PTS, &n) || in.e.kind == mtrails::TK_CAMP || n < 2) continue;
        bool loop = in.e.flags & mtrails::TF_LOOP;
        if (tested >= 30 && !loop) continue;   // the last few: loops
        t.n = n;
        t.measure();
        CHECK(fabsf(t.total - in.e.len_m) < in.e.len_m * 0.02f + 20, "%s: line %.0f m, index says %u m", in.name, t.total, (unsigned)in.e.len_m);
        uint32_t x, y, ms = 0;
        // standing at the start for 5 minutes, the GPS wandering 4 m
        hike::Hike h;
        h.begin(id, t, 4, true, 0);
        for (int s = 0; s < 300; s++, ms += 1000) at(t, 0, 4, &x, &y), h.fix(ms, x, y, 5, 0.4f, true, 300 + (rng() % 5));
        CHECK(h.walked < 40, "%s: standing still walked %.0f m", in.name, h.walked);
        CHECK(h.along < 30, "%s: standing still got %.0f m along", in.name, h.along);
        CHECK(h.state == hike::ON, "%s: done while standing at the start", in.name);
        CHECK(h.up < 8, "%s: standing still climbed %.0f m", in.name, h.up);
        // the walk, 1.3 m a second, with a 150 m detour 80 m off the trail a third of the way
        float detour = t.total / 3;
        bool was_off = false;
        float max_back = 0, last_along = 0;
        for (float d = 0; d <= t.total + 2 && h.state == hike::ON; d += 1.3f, ms += 1000) {
            at(t, d, 4, &x, &y);
            if (t.total > 1200 && d > detour && d < detour + 150) y += (uint32_t)(80 / t.m), x += (uint32_t)(80 / t.m);
            float before = h.along;
            h.fix(ms, x, y, 5, 4.7f, true, 300 + d / 50);
            if (getenv("TRACE") && strstr(in.name, getenv("TRACE")) && (fabsf(h.along - before) > 20 || (int)d % 200 == 0))
                printf("    walked to %6.0f: along %6.0f (was %6.0f) off %5.0f%s\n", d, h.along, before, h.off, h.off_trail ? " OFF" : "");
            was_off |= h.off_trail;
            bool after_detour = t.total > 1200 && d > detour && d < detour + 400;   // (it may cross another stretch of the trail)
            if (!after_detour && last_along - h.along > max_back) max_back = last_along - h.along;
            last_along = h.along;
        }
        CHECK(h.state == hike::DONE, "%s (%s, %.0f m): not done at the end (%.0f m along)", in.name, loop ? "loop" : "line", t.total, h.along);
        CHECK(max_back < 160, "%s: went back %.0f m along the way", in.name, max_back);
        CHECK(fabsf(h.walked - t.total - (t.total > 1200 ? 226 : 0)) < t.total * 0.08f + 60, "%s: walked %.0f m of %.0f", in.name, h.walked, t.total);
        CHECK(h.up > t.total / 50 - 10 && h.up < t.total / 50 + 10, "%s: climbed %.0f m, should be about %.0f", in.name, h.up, t.total / 50);
        CHECK(h.elapsed_ms >= 300000, "%s: clock %u ms", in.name, h.elapsed_ms);
        tested++, loops += loop;
        printf("%-40s %-4s %6.0f m  walked %6.0f  up %4.0f  %s\n", in.name, loop ? "loop" : "", t.total, h.walked, h.up, was_off ? "(detour seen)" : "");
    }
    printf("%d trails (%d loops), %d failures\n", tested, loops, fails);
    return fails ? 1 : 0;
}
