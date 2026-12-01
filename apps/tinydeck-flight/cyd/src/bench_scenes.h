#pragma once
// Fixed test scenes, shared by the PC render test and the CYD benchmark build.
#include "flight.h"
#include "camera.h"
struct BenchScene { const char *name; fl_state_t s; int view, weather; float look_yaw; };
static inline int bench_scenes(BenchScene *out)
{
    int n = 0;
    fl_state_t s = {};
    s.t_ms = 123456; s.rpm = 2300; s.throttle = 80; s.ias_kt = 95; s.alt_ft = 1500; s.vs_fpm = 300;
    s.x = 700; s.y = 1.06f; s.z = 0; s.hdg_deg = 270; s.ias_kt = 0; s.throttle = 10;
    out[n++] = {"cockpit_rwy", s, VIEW_COCKPIT, 1, 0};
    s.x = -1500; s.y = 460; s.z = 3000; s.hdg_deg = 60; s.roll_deg = 15; s.pitch_deg = 2; s.ias_kt = 105; s.throttle = 75; s.aileron = 0.3f;
    out[n++] = {"cockpit_air", s, VIEW_COCKPIT, 1, 0};
    s.x = 2000; s.y = 120; s.z = 3300; s.hdg_deg = 80; s.roll_deg = -8; s.flaps = 2; s.elevator = 0.3f; s.aileron = -0.4f; s.rudder = 0.3f;
    out[n++] = {"chase_low", s, VIEW_CHASE, 1, 0};
    s.x = 0; s.y = 1900; s.z = 1500; s.hdg_deg = 30; s.roll_deg = 0; s.flaps = 0; s.elevator = 0; s.aileron = 0; s.rudder = 0;
    out[n++] = {"above_clouds", s, VIEW_CHASE, 2, 0};
    s.y = 1250;
    out[n++] = {"in_cloud", s, VIEW_COCKPIT, 2, 0};
    s.x = 750 + 1500; s.y = 95; s.z = 0; s.hdg_deg = 270; s.pitch_deg = -2; s.flaps = 3;
    out[n++] = {"overcast_final", s, VIEW_COCKPIT, 3, 0};
    s.x = 3000; s.y = 200; s.z = 2000; s.hdg_deg = 0; s.pitch_deg = 0; s.flaps = 0;
    out[n++] = {"look_left", s, VIEW_COCKPIT, 1, -90};
    s.x = 600; s.y = 1.06f; s.z = 0; s.hdg_deg = 270; s.tod = 1; s.flaps = 1;
    out[n++] = {"sunset_rwy", s, VIEW_CHASE, 1, 0};
    s.tod = 0; s.flaps = 0; s.roll_deg = 0;
    s.x = -1200; s.y = 380; s.z = 900; s.hdg_deg = 300; s.pitch_deg = -4;
    out[n++] = {"city", s, VIEW_COCKPIT, 1, 0};
    s.x = -2000; s.y = 160; s.z = 1600; s.hdg_deg = 330; s.pitch_deg = 0;
    out[n++] = {"city_low", s, VIEW_CHASE, 1, 0};
    s.x = 9000; s.y = 900; s.z = 8000; s.hdg_deg = 45; s.pitch_deg = -2;
    out[n++] = {"mountains", s, VIEW_CHASE, 1, 0};
    return n;
}
