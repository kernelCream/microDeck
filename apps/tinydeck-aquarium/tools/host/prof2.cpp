#include "aqua.h"
#include "aqua_scene.h"
#include "aqua_render.h"
#include "aqua_sim.h"
#include <stdio.h>
#include <chrono>
#include <vector>
int main()
{
    static Scene sc, keep;
    aq_scene_build(sc, 0xA0A7, AQ_DEF_GAP, AQ_DEF_OFF);
    keep = sc;
    AqView vt = {160, 120, 0, 0, 160.0f / AQ_TOP_W, true};
    static AqCache ct;
    aq_cache_build(ct, sc, vt);
    static AqFrame f;
    static aq_state_t st;
    st.seed = sc.seed; st.gap = sc.gap; st.off = sc.off; st.light = 255; st.daytime = 40000;
    std::vector<uint16_t> buf(160 * 120);
    auto now = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    auto run = [&]() { double t0 = now(); for (int k = 0; k < 200; k++) { aq_prepare(f, ct, sc, st, 5 + k * 0.03f); for (int y = 0; y < 120; y += 8) aq_band(f, ct, buf.data() + y * 160, y, y + 8, false); } return (now() - t0) / 200; };
    double base;
    sc.nplants = 0; base = run(); sc = keep;
    printf("no plants: %.3f ms (160x120)\n", base);
    const char *names[] = {"vallis", "cabomba", "ludwigia", "fern", "sag", "frogbit", "moss", "rotala"};
    for (int kind = 0; kind < 8; kind++) {
        sc = keep;
        int n = 0;
        for (int i = 0; i < keep.nplants; i++) if (keep.plants[i].kind == kind) sc.plants[n++] = keep.plants[i];
        sc.nplants = n;
        printf("  %-9s x%2d: +%.3f ms\n", names[kind], n, run() - base);
    }
}
