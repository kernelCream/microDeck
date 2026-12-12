// The cameras: chase (behind, smoothed like a camera on a spring arm), near chase, bonnet, bumper,
// and a helicopter high behind. Plain C++ (the host renders with it too).
#pragma once
#include "render.h"
#include "stage.h"
#include <math.h>

struct CamState {
    P3 pos, look;
    bool init = false;
};

inline Camera make_camera(const CarView &cv, int mode, CamState &cs, float dt, float shake)
{
    Camera c;
    c.fpx = 205 * (RW / 320.0f);   // about 76 degrees across
    P3 hf = pnorm(P3(cv.f.x, 0, cv.f.z));
    if (mode == CAM_BONNET || mode == CAM_BUMPER) {
        P3 eye = mode == CAM_BONNET ? cv.pos + cv.u * 0.62f + cv.f * 0.15f : cv.pos + cv.u * 0.05f + cv.f * 2.15f;
        c.pos = eye;
        c.f = cv.f;
        // level the horizon a little: the head stays more upright than the car
        P3 up = pnorm(cv.u + P3(0, 1.2f, 0));
        c.r = pnorm(pcross(up, c.f));
        c.u = pcross(c.f, c.r);
        c.fpx = (mode == CAM_BONNET ? 195 : 210) * (RW / 320.0f);
        cs.init = false;
    } else {
        float dist = mode == CAM_NEAR ? 4.6f : mode == CAM_HELI ? 15 : 6.4f;
        float hgt = mode == CAM_NEAR ? 1.55f : mode == CAM_HELI ? 8.5f : 2.25f;
        // the arm points back along where the car goes, a little toward where it points
        P3 hv = P3(cv.pos.x - cs.look.x, 0, cv.pos.z - cs.look.z);
        P3 want = cv.pos - hf * dist + P3(0, hgt, 0);
        if (!cs.init || dt <= 0) {
            cs.pos = want;
            cs.look = cv.pos;
            cs.init = true;
        }
        float k = 1 - expf(-dt * (mode == CAM_HELI ? 3.5f : 6.0f));
        cs.pos = cs.pos + (want - cs.pos) * k;
        // keep the arm's length (so the camera swings round in a drift instead of lagging)
        P3 d = cs.pos - cv.pos;
        float hd = sqrtf(d.x * d.x + d.z * d.z) + 1e-4f;
        cs.pos.x = cv.pos.x + d.x / hd * dist;
        cs.pos.z = cv.pos.z + d.z / hd * dist;
        float g = g_stage.ground(cs.pos.x, cs.pos.z) + 0.6f;
        if (cs.pos.y < g) cs.pos.y = g;
        P3 look = cv.pos + hf * 2.5f + P3(0, mode == CAM_HELI ? 0.0f : 0.55f, 0);
        cs.look = cs.look + (look - cs.look) * (1 - expf(-dt * 12));
        (void)hv;
        c.pos = cs.pos;
        c.f = pnorm(cs.look - cs.pos);
        c.r = pnorm(pcross(P3(0, 1, 0), c.f));
        c.u = pcross(c.f, c.r);
    }
    if (shake > 0) {
        static uint32_t s = 1;
        s = s * 1664525u + 1013904223u;
        float a = ((s >> 9) & 1023) / 1023.0f - 0.5f, b = ((s >> 19) & 1023) / 1023.0f - 0.5f;
        c.pos = c.pos + c.u * (a * shake * 0.12f) + c.r * (b * shake * 0.08f);
    }
    return c;
}

// the menus: a slow circle around the car on the start line
inline Camera orbit_camera(const CarView &cv, float t)
{
    Camera c;
    c.fpx = 220 * (RW / 320.0f);
    float a = t * 0.25f;
    P3 eye = cv.pos + P3(sinf(a) * 7.5f, 0, cosf(a) * 7.5f);
    float g = g_stage.ground(eye.x, eye.z) + 1.3f;
    eye.y = fmaxf(cv.pos.y + 1.0f, g);
    c.pos = eye;
    c.f = pnorm(cv.pos + P3(0, 0.1f, 0) - eye);
    c.r = pnorm(pcross(P3(0, 1, 0), c.f));
    c.u = pcross(c.f, c.r);
    return c;
}
