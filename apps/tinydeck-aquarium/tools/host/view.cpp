// PC harness: the real simulation and renderer. Writes both screens (out/top_NNN.ppm, out/bot_NNN.ppm);
// tools/host/compose.py puts them side by side in their real places on the TinyDeck.
//   view SECONDS [every_seconds] [day 0..1] [feed_at_s]
#include "aqua.h"
#include "aqua_scene.h"
#include "aqua_render.h"
#include "aqua_sim.h"
#include <stdio.h>
#include <stdlib.h>
#include <vector>

static void ppm(const char *path, const uint16_t *px, int W, int H)
{
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        uint16_t c = px[i];
        uint8_t rgb[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    float secs = argc > 1 ? atof(argv[1]) : 5, every = argc > 2 ? atof(argv[2]) : 1, day = argc > 3 ? atof(argv[3]) : 1;
    float feed_at = argc > 4 ? atof(argv[4]) : -1;
    if (system("mkdir -p out")) {}
    static Scene sc;
    aq_scene_build(sc, 0xA0A7, AQ_DEF_GAP, AQ_DEF_OFF);
    aqsim::init(sc);
    AqView vt = {320, 240, 0, 0, 320.0f / AQ_TOP_W, true};
    AqView vb = {240, 135, (float)sc.bot_x, (float)sc.bot_y, 240.0f / AQ_BOT_W, false};
    static AqCache ct, cb;
    aq_cache_build(ct, sc, vt);
    aq_cache_build(cb, sc, vb);
    static AqFrame ft, fb;
    static aq_state_t st;
    std::vector<uint16_t> top(320 * 240), bot(240 * 135);
    float dt = 1 / 30.0f, next = 0;
    int shot = 0;
    bool fed = false;
    FILE *wf = getenv("WIRE") ? fopen(getenv("WIRE"), "wb") : nullptr;
    float wire_next = 0;
    for (float t = 0; t < secs; t += dt) {
        aqsim::step(dt, day);
        if (feed_at >= 0 && t >= feed_at && !fed) { aqsim::feed(260); fed = true; }
        if (wf && t + 1e-4f >= wire_next) {   // the snapshots the Cardputer would send, 30 a second
            wire_next += 1 / 30.0f;
            static aq_state_t ws;
            memset(&ws, 0, AQ_HDR);
            ws.t_ms = (uint32_t)(t * 1000); ws.seed = sc.seed; ws.gap = sc.gap; ws.off = sc.off;
            ws.light = (uint8_t)(day * 255); ws.daytime = (uint16_t)((0.3f + 0.4f * day) * 65535);
            aqsim::snapshot(ws);
            static uint8_t pk[AQ_MAXPAY], fr[AQ_MAXPAY + 8];
            int n = aq_pack(&ws, pk), m = aq_frame(fr, AQ_STATE, pk, n);
            fwrite(fr, 1, m, wf);
        }
        if (t + 1e-4f < next) continue;
        next += every;
        memset(&st, 0, AQ_HDR);
        st.t_ms = (uint32_t)(t * 1000); st.seed = sc.seed; st.gap = sc.gap; st.off = sc.off;
        st.light = (uint8_t)(day * 255); st.daytime = (uint16_t)((0.3f + 0.4f * day) * 65535);
        aqsim::snapshot(st);
        aq_prepare(ft, ct, sc, st, t);
        aq_prepare(fb, cb, sc, st, t);
        for (int y = 0; y < 240; y += 16) aq_band(ft, ct, top.data() + y * 320, y, y + 16, false);
        for (int y = 0; y < 135; y += 27) aq_band(fb, cb, bot.data() + y * 240, y, y + 27, false);
        char p[64];
        snprintf(p, sizeof p, "out/top_%03d.ppm", shot); ppm(p, top.data(), 320, 240);
        snprintf(p, sizeof p, "out/bot_%03d.ppm", shot); ppm(p, bot.data(), 240, 135);
        shot++;
    }
    if (wf) fclose(wf);
    printf("%d shots\n", shot);
}
