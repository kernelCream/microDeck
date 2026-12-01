#include "pack.h"
#include <string.h>

namespace cb {

static inline int8_t clamp8(float v) { return (int8_t)(v > 127 ? 127 : v < -127 ? -127 : v); }

int pack_state(const Game &g, uint8_t extra, uint8_t best, uint8_t need, uint8_t *out)
{
    PkState s;
    memset(&s, 0, sizeof s);
    const Car &c = g.w.car;
    s.level = (uint8_t)g.level, s.car = (uint8_t)g.car, s.phase = g.phase;
    s.level_no = (uint8_t)(g.level + 1);
    s.flags = extra;
    if (c.brk > 0.1f || c.hold || g.phase == PH_PARKED) s.flags |= PF_BRAKE;
    if (c.gear == G_R) s.flags |= PF_REVERSE;
    if (c.hold) s.flags |= PF_HOLD;
    if (g.in_bay) s.flags |= PF_INBAY;
    if (g.right_way) s.flags |= PF_RIGHTWAY;
    s.gear = c.gear;
    s.hold = (uint8_t)(clampf(g.hold, 0, 1) * 255);
    s.t_cs = (uint16_t)fmn(g.t * 100, 65000);
    s.since_cs = (uint16_t)fmn(g.since * 100, 65000);
    s.x = c.x, s.y = c.y, s.a = c.a;
    s.wa0 = clamp8(c.wa[0] * 360 / PI), s.wa1 = clamp8(c.wa[1] * 360 / PI);
    s.of = clamp8(c.of * 1000), s.or_ = clamp8(c.or_ * 1000);
    for (int i = 0; i < 4; i++) s.skid[i] = (uint8_t)(clampf(c.skid[i], 0, 1) * 255);
    s.ncone = (uint8_t)g.w.ncone;
    s.why = g.res.why, s.stars = g.res.stars, s.curbs = g.res.curbs, s.cones = g.res.cones;
    if (g.phase == PH_DRIVE || g.phase == PH_READY) s.curbs = (uint8_t)g.curbs, s.cones = (uint8_t)g.cones;
    s.acc10 = (uint16_t)(g.res.acc * 10);
    s.time_cs = (uint16_t)fmn(g.res.time * 100, 65000);
    s.par_s = (uint16_t)g.L.par;
    s.best_stars = best, s.need_stars = need;
    s.crash = (uint8_t)clampf(g.crash_v * 120, 0, 255);
    memcpy(out, &s, sizeof s);
    PkCone *pc = (PkCone *)(out + sizeof s);
    for (int i = 0; i < g.w.ncone; i++) {
        const Cone &q = g.w.cone[i];
        pc[i].x = (int16_t)(q.x * 100), pc[i].y = (int16_t)(q.y * 100);
        pc[i].a = (uint8_t)(int)(q.a / (2 * PI) * 256);
        pc[i].down = q.down;
    }
    return (int)(sizeof s + g.w.ncone * sizeof(PkCone));
}

}  // namespace cb
