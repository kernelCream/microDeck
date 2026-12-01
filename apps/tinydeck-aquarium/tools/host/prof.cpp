// how long each part of the CYD's picture takes (PC times; the ESP32 is ~40-60x slower)
#include "aqua.h"
#include "aqua_scene.h"
#include "aqua_render.h"
#include "aqua_sim.h"
#include <stdio.h>
#include <chrono>
#include <vector>
int main()
{
    static Scene sc;
    aq_scene_build(sc, 0xA0A7, AQ_DEF_GAP, AQ_DEF_OFF);
    aqsim::init(sc);
    for (int i = 0; i < 300; i++) aqsim::step(1 / 60.0f, 1);
    AqView vt = {320, 240, 0, 0, 320.0f / AQ_TOP_W, true};
    static AqCache ct;
    aq_cache_build(ct, sc, vt);
    static AqFrame f;
    static aq_state_t st;
    st.seed = sc.seed; st.gap = sc.gap; st.off = sc.off; st.light = 255; st.daytime = 40000;
    aqsim::snapshot(st);
    std::vector<uint16_t> buf(320 * 240);
    auto now = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    double t0 = now();
    for (int k = 0; k < 50; k++) {
        aq_prepare(f, ct, sc, st, 5 + k * 0.03f);
        for (int y = 0; y < 240; y += 16) aq_band(f, ct, buf.data() + y * 320, y, y + 16, true);
    }
    printf("whole frame: %.2f ms (PC)\n", (now() - t0) / 50);
    // without creatures, without plants
    aq_state_t empty = st; empty.ncr = 0; empty.nfood = 0;
    t0 = now();
    for (int k = 0; k < 50; k++) { aq_prepare(f, ct, sc, empty, 5); for (int y = 0; y < 240; y += 16) aq_band(f, ct, buf.data() + y * 320, y, y + 16, true); }
    printf("no creatures: %.2f ms\n", (now() - t0) / 50);
    int np = sc.nplants; sc.nplants = 0;
    t0 = now();
    for (int k = 0; k < 50; k++) { aq_prepare(f, ct, sc, empty, 5); for (int y = 0; y < 240; y += 16) aq_band(f, ct, buf.data() + y * 320, y, y + 16, true); }
    printf("no plants either (water, light, wood, grading): %.2f ms\n", (now() - t0) / 50);
    sc.nplants = np;
    printf("creatures %d, plants %d\n", st.ncr, np);
}
