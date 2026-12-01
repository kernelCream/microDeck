// One busy view (Ocean Drive), drawn 20 times: for callgrind's instruction counts.
#include "sim.h"
#include "render.h"
using namespace sim;
int main()
{
    init(); rnd::init();
    static uint16_t fb[SCR_W * SCR_H]; static uint32_t zb[SCR_W * 20]; static uint8_t buf[1200];
    for (int i = 0; i < 60; i++) step(1 / 60.0f, Keys{});
    pack(buf, sizeof buf);
    const ScState &s = *(const ScState *)buf;
    const ScCar *cars = (const ScCar *)(buf + sizeof(ScState));
    const ScPed *peds = (const ScPed *)(buf + sizeof(ScState) + s.ncar * sizeof(ScCar));
    for (int i = 0; i < 20; i++) { rnd::frame(s, cars, peds, i * 0.016f); for (int y = 0; y < SCR_H; y += 20) rnd::band(fb + y * SCR_W, zb, y, y + 20); }
}
