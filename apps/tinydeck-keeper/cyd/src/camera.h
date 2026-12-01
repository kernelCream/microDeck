// Where the keeper looks from, for each view.
#pragma once
#include "render.h"

inline Camera kp_camera(const kp_state_t &s)
{
    Camera c;
    c.fpx = (RW / 2) / tanf(30.0f * 3.14159265f / 180);   // 60 degrees across
    float ya = s.cam_yaw * 3.14159265f / 180, pa = s.cam_pitch * 3.14159265f / 180;
    fv3 look = v3(sinf(ya) * cosf(pa), sinf(pa), cosf(ya) * cosf(pa));
    float lg = render_ground(KP_LIGHT_X, KP_LIGHT_Z);
    if (s.view == KV_GALLERY) {   // on the lighthouse gallery, looking out
        c.pos = v3(KP_LIGHT_X + sinf(ya) * 3.6f, lg + KP_LIGHT_H - 1.2f, KP_LIGHT_Z + cosf(ya) * 3.6f);
    } else if (s.view == KV_SHORE) {   // at the end of the jetty
        c.pos = v3(KP_JETTY_X + 70, 2.4f, KP_JETTY_Z - 30);
    } else {   // the island from out at sea, circling it
        float d = 420;
        fv3 target = v3(KP_LIGHT_X * 0.4f, lg * 0.6f, KP_LIGHT_Z * 0.4f);
        c.pos = v3(target.x - sinf(ya) * d, 60 + s.cam_pitch * -4, target.z - cosf(ya) * d);
        look = vnorm(vsub(target, c.pos));
    }
    c.f = vnorm(look);
    fv3 r = vcross(v3(0, 1, 0), c.f);   // the world is left-handed in components: up x forward = right
    c.r = vlen(r) > 0.01f ? vnorm(r) : v3(1, 0, 0);
    c.u = vcross(c.f, c.r);
    return c;
}
