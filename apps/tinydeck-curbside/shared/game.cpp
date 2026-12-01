#include "game.h"
#include <string.h>

namespace cb {

void Game::load(int lv, int c)
{
    level = lv, car = c;
    build_level(lv, c, L);
    world_init(w, L, PLAYER[c]);
    phase = PH_READY;
    t = since = hold = acc = 0;
    curbs = cones = 0;
    on_curb = in_bay = right_way = false;
    crash_v = 0;
    memset(&res, 0, sizeof res);
    for (float &s : sens) s = 9;
}

float Game::accuracy() const
{
    const Car &c = w.car;
    const Bay &b = L.bay;
    Frame bf(b.x, b.y, b.a);
    V2 p = bf.to_local(c.x, c.y);
    float d = wrap(c.a - b.a);
    float dang;
    switch (b.need) {
        case NEED_FWD: dang = fabsf(d); break;
        case NEED_REV: dang = fabsf(wrap(d - PI)); break;
        case NEED_ALONG: dang = fmn(fabsf(d), fabsf(wrap(d - PI))); break;
        default: dang = fmn(fmn(fabsf(d), fabsf(wrap(d - PI))), fmn(fabsf(wrap(d - PI / 2)), fabsf(wrap(d + PI / 2)))); break;
    }
    float slat = fmx(b.hw - c.spec->hw, 0.08f), slon = fmx(b.hl - c.spec->hl, 0.15f);
    float plat = clampf(fabsf(p.y) / slat, 0, 1), plon = clampf(fabsf(p.x) / slon, 0, 1), pang = clampf(dang / (8 * PI / 180), 0, 1);
    return clampf(100 - 40 * plat - 20 * plon - 40 * pang, 0, 100);
}

void Game::step(float dt, const Keys &k)
{
    since += dt;
    refused = shifted = curb_bump = cone_bump = false;
    Car &c = w.car;
    bool live = phase == PH_READY || phase == PH_DRIVE;
    Pedals p = {};
    if (live) {
        p = {k.gas, k.brake, k.left, k.right, k.fine};
        if (phase == PH_READY && (k.gas || k.brake || k.left || k.right || k.gear || k.to_d || k.to_r)) phase = PH_DRIVE, since = 0;
        uint8_t want = c.gear;
        if (k.gear) want = c.gear == G_R ? G_D : G_R;
        if (k.to_d) want = G_D;
        if (k.to_r) want = G_R;
        if (want != c.gear) {
            if (shift(w, want)) shifted = true;
            else refused = true;
        }
    } else {
        p.brake = phase == PH_PARKED;   // parked: the foot stays on the brake
    }
    cb::step(w, p, dt);
    if (phase == PH_DRIVE) t += dt;
    sensors(w, sens);
    // the bay
    {
        const Bay &b = L.bay;
        Frame bf(b.x, b.y, b.a);
        V2 o[8];
        V2 corner[4];
        Frame cf(c.x, c.y, c.a);
        corner[0] = cf.to_world(c.spec->hl, c.spec->hw);
        corner[1] = cf.to_world(c.spec->hl, -c.spec->hw);
        corner[2] = cf.to_world(-c.spec->hl, c.spec->hw);
        corner[3] = cf.to_world(-c.spec->hl, -c.spec->hw);
        (void)o;
        in_bay = true;
        for (auto &q : corner) {
            V2 l = bf.to_local(q.x, q.y);
            if (fabsf(l.x) > b.hl || fabsf(l.y) > b.hw) in_bay = false;
        }
        float d = wrap(c.a - b.a);
        const float tol = 15 * PI / 180;
        switch (b.need) {
            case NEED_FWD: right_way = fabsf(d) < tol; break;
            case NEED_REV: right_way = fabsf(wrap(d - PI)) < tol; break;
            case NEED_ALONG: right_way = fabsf(d) < tol || fabsf(wrap(d - PI)) < tol; break;
            default: right_way = true; break;
        }
        acc = in_bay ? accuracy() : 0;
    }
    if (phase != PH_DRIVE && phase != PH_READY) return;
    // kerbs and cones: counted once a touch
    if (c.curb && !on_curb) { curbs++; curb_bump = true; }
    on_curb = c.curb;
    if (c.cone_hit) { cones++; cone_bump = true; }
    // the end of it: a crash, or off the edge of the screen
    if (c.solid) {
        phase = PH_CRASHED, since = 0;
        crash_v = c.hit_v;
        static const uint8_t WHY[] = {WHY_CAR, WHY_WALL, WHY_PILLAR, WHY_HEDGE, WHY_TREE, WHY_POST, WHY_NONE, WHY_BIN, WHY_OUT};
        res = {};
        res.why = c.hit_what < sizeof WHY ? WHY[c.hit_what] : WHY_WALL;
        res.time = t;
        res.curbs = (uint8_t)curbs, res.cones = (uint8_t)cones;
        return;
    }
    if (c.x < -0.3f || c.y < -0.3f || c.x > WORLD_W + 0.3f || c.y > WORLD_H + 0.3f) {
        phase = PH_CRASHED, since = 0;
        res = {};
        res.why = WHY_OUT;
        res.time = t;
        return;
    }
    // parked: still, inside, the right way round, for a second
    float v = sqrtf(c.vx * c.vx + c.vy * c.vy);
    if (phase == PH_DRIVE && in_bay && right_way && v < 0.06f && fabsf(c.w) < 0.03f) {
        hold += dt;
        if (hold >= 1.0f) {
            phase = PH_PARKED, since = 0;
            shift(w, G_P);
            res = {};
            res.acc = accuracy();
            res.time = t;
            res.curbs = (uint8_t)curbs, res.cones = (uint8_t)cones;
            res.stars = 1;
            if (!curbs && !cones) res.stars = 2;
            if (res.stars == 2 && t <= L.par && res.acc >= 80) res.stars = 3;
            res.perfect = res.acc >= 95;
        }
    } else hold = fmx(0, hold - dt * 3);
}

}  // namespace cb
