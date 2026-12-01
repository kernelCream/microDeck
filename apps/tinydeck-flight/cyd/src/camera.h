// Where the eye is for each view, from the airplane's state. Shared by the CYD and the host tests.
#pragma once
#include "render.h"

struct ChaseCam { fv3 pos; bool init; };

inline Camera make_camera(const fl_state_t &s, int view, float look_yaw, float look_pitch, ChaseCam *cc, float dt, float zoom = 1)
{
    Camera c;
    fl_basis_t b = fl_basis(s.hdg_deg, s.pitch_deg, s.roll_deg);
    fv3 cg = v3(s.x, s.y, s.z);
    c.tod = s.tod;
    // 62 degrees across outside; 80 in the cockpit, so the side windows show (zoom narrows both)
    c.fpx = (RW / 2) / tanf((view == VIEW_COCKPIT ? 40.0f : 31.0f) * 3.14159f / 180) * zoom;
    if (view == VIEW_COCKPIT) {
        c.pos = vadd(cg, vadd(vadd(vmul(b.f, 0.4f), vmul(b.u, 0.72f)), vmul(b.r, -0.3f)));   // left seat
        fl_basis_t l = fl_basis(s.hdg_deg + look_yaw, 0, 0);
        // look around relative to the airplane: yaw about its up axis, pitch about its right axis
        float ya = look_yaw * 3.14159f / 180, pa = (look_pitch - 6) * 3.14159f / 180;   // eyes a little down, over the panel
        fv3 f1 = vadd(vmul(b.f, cosf(ya)), vmul(b.r, sinf(ya)));
        fv3 r1 = vsub(vmul(b.r, cosf(ya)), vmul(b.f, sinf(ya)));
        c.f = vadd(vmul(f1, cosf(pa)), vmul(b.u, sinf(pa)));
        c.u = vsub(vmul(b.u, cosf(pa)), vmul(f1, sinf(pa)));
        c.r = r1;
        (void)l;
        // shake: rumble on the ground, buffet in a stall
        float sh = s.shake / 255.0f * 0.025f;
        if (sh > 0) {
            float k = (float)((s.t_ms * 7919u) % 1000) / 1000.0f - 0.5f;
            c.f = vadd(c.f, vmul(c.u, k * sh));
        }
    } else if (view == VIEW_CHASE) {
        float hr = s.hdg_deg * 3.14159f / 180;
        fv3 back = v3(-sinf(hr), 0, -cosf(hr));
        fv3 want = vadd(cg, vadd(vmul(back, 16 + look_yaw * 0), v3(0, 4.5f, 0)));
        if (look_yaw != 0) {   // orbit around with the look keys
            float a = hr + 3.14159f + look_yaw * 3.14159f / 180;
            want = vadd(cg, v3(sinf(a) * 16, 4.5f + look_pitch * 0.2f, cosf(a) * 16));
        }
        if (!cc->init) { cc->pos = want; cc->init = true; }
        float k = dt * 4 > 1 ? 1 : dt * 4;
        cc->pos = vadd(cc->pos, vmul(vsub(want, cc->pos), k));
        float gmin = render_ground(cc->pos.x, cc->pos.z) + 1.5f;   // never inside a hill
        if (cc->pos.y < gmin) cc->pos.y = gmin;
        c.pos = cc->pos;
        fv3 f = vsub(vadd(cg, v3(0, 1.0f, 0)), c.pos);
        float l = vlen(f);
        c.f = vmul(f, 1 / l);
        fv3 r = vcross(v3(0, 1, 0), c.f);   // world is left-handed in components: up x forward = right
        float rl = vlen(r);
        c.r = rl > 0.01f ? vmul(r, 1 / rl) : v3(1, 0, 0);
        c.u = vcross(c.f, c.r);
    } else {   // tower view: from the top of the control tower, zooming with distance
        c.pos = v3(FL_BOXES[3].x, FL_BOXES[3].h + 3, FL_BOXES[3].z);   // on top of the tower
        fv3 f = vsub(cg, c.pos);
        float l = vlen(f);
        c.f = vmul(f, 1 / l);
        fv3 r = vcross(v3(0, 1, 0), c.f);
        float rl = vlen(r);
        c.r = rl > 0.01f ? vmul(r, 1 / rl) : v3(1, 0, 0);
        c.u = vcross(c.f, c.r);
        float zoom = l / 60 < 1 ? 1 : l / 60 > 6 ? 6 : l / 60;
        c.fpx *= zoom;
    }
    return c;
}
