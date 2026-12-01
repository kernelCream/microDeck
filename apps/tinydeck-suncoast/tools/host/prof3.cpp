#include "sim.h"
#include "render.h"
#include <stdio.h>
using namespace sim;
namespace rnd { extern long g_cnt[8]; }
static void steps(float secs, Keys k) { int n = (int)(secs * 60); for (int i = 0; i < n; i++) step(1 / 60.0f, k); }
int main()
{
    init(); rnd::init();
    static uint16_t fb[SCR_W * SCR_H]; static uint32_t zb[SCR_W * 20]; static uint8_t buf[1200];
    struct { const char *name; float x, z, yaw; } spots[] = {{"ocean drive", 1541, 770, -1.3f}, {"ocean north", 1538, 800, 0}, {"downtown", 1000, 860, 0.8f}, {"midtown", 620, 1100, 1.6f}, {"houses", 250, 700, 2.0f}};
    for (auto &sp : spots) {
        W.p.x = sp.x; W.p.z = sp.z; W.p.yaw = sp.yaw; W.cam_yaw = sp.yaw;
        steps(2, Keys{});
        pack(buf, sizeof buf);
        const ScState &s = *(const ScState *)buf;
        const ScCar *cars = (const ScCar *)(buf + sizeof(ScState));
        const ScPed *peds = (const ScPed *)(buf + sizeof(ScState) + s.ncar * sizeof(ScCar));
        for (auto &c : rnd::g_cnt) c = 0;
        rnd::frame(s, cars, peds, 0);
        for (int y = 0; y < SCR_H; y += 20) rnd::band(fb + y * SCR_W, zb, y, y + 20);
        long *c = rnd::g_cnt;
        // rough ESP32 cycles: ground px 45, tri looked at 12, tri-band setup 260, row 70, px tested 5, written +3, patterned +14
        double cyc = c[0] * 45.0 + c[6] * 12 + c[1] * 260 + c[2] * 70 + c[3] * 5 + c[4] * 3 + c[5] * 14;
        printf("%-12s tris %4d  ground px %6ld  tri-bands %5ld  rows %6ld  px tested %6ld written %6ld (patterned %6ld)  ~%.0f ms of one core\n",
               sp.name, rnd::tris(), c[0], c[1], c[2], c[3], c[4], c[5], cyc / 240e3);
        printf("    ground %.0f%%  setups %.0f%%  rows %.0f%%  pixels %.0f%%\n", c[0] * 45.0 / cyc * 100, (c[6] * 12 + c[1] * 260.0) / cyc * 100, c[2] * 70.0 / cyc * 100, (c[3] * 5 + c[4] * 3 + c[5] * 14.0) / cyc * 100);
    }
}
