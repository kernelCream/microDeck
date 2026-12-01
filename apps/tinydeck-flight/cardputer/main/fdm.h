// Cessna 172 flight model. Standard aerospace frames inside: world NED (x north, y east, z down),
// body FRD (x forward, y right, z down), so the published C172 stability derivatives apply as is.
// Portable C++ (no ESP-IDF): the same file runs in the host tests.
#pragma once
#include <stdint.h>

struct Controls {
    float elev = 0, ail = 0, rud = 0;   // -1..1: elev +1 = pull (nose up), ail +1 = roll right, rud +1 = yaw right
    float throttle = 0;                  // 0..1
    int flaps = 0;                       // lever: 0..3 = 0/10/20/30 degrees
    float trim = 0;                      // -1..1 (+ = nose up)
    float brake = 0;                     // 0..1 both toe brakes
    bool park = false;
    bool auto_rudder = true;             // assist: coordinate turns, steer on the ground with the yoke
};

struct Touchdown {
    bool valid;
    float fpm;          // sink rate when the mains touched
    float ias_kt;
    float along_m;      // distance past the threshold of the runway landed on
    float offset_m;     // from the centerline
    int runway;         // index into FL_RUNWAYS, -1 off-airport
    bool on_runway;
    int bounces;
};

class Fdm {
public:
    // --- state (NED / FRD)
    float pn, pe, pd;           // position, m
    float ground_h = 0;         // the land's height under us (m)
    float vn, ve, vd;           // velocity, m/s
    float q0, q1, q2, q3;       // attitude quaternion, body -> NED
    float p, q, r;              // body rates, rad/s
    float rpm = 0;
    float flap_deg = 0;
    float de = 0, da = 0, dr = 0;   // surface positions, rad
    bool on_ground = true, crashed = false;
    char crash_reason[40] = "";
    float time = 0;

    // --- derived, for instruments and the CYD
    float ias_kt, tas, alt_ft, agl_m, vs_fpm, hdg, pitch, roll, alpha, beta, turn_rate, slip, g_load;
    float stall_warn;           // 0..1, the stall horn
    float buffet;               // 0..1, stall buffet / ground rumble for the camera
    bool on_runway;
    Touchdown last_td = {};

    void reset_runway(int runway, bool low_end);
    void reset_final(int runway, bool low_end, float dist_m, float alt_m, float kt);
    void step(const Controls &c, float dt);

private:
    void derive();
    void touchdown_check(bool mains_now);
    bool mains_prev = true;
    float air_time = 0;
    int bounce_count = 0;
    bool scoring = false;
    float drop_bias = 0;
    float step_dt = 0.004f;
};

const char *runway_name(int i, bool low_end, char *buf, int n);
