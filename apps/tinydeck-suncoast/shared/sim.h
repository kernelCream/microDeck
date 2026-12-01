// SUNCOAST: the game, without any hardware (the Cardputer runs it; so do the PC tests).
//
// You: on foot (walk, run) or in a car (TinyDeck Rally's physics). Traffic: cars that keep to their
// lanes, turn at junctions, wait for each other and stop behind you. People: walking round their
// blocks, crossing at corners, knocked over by careless drivers. Any car can be taken: walk up to it
// and get in (its driver gets out and runs). Step it 60 times a second.
#pragma once
#include <stdint.h>
#include "car.h"
#include "sc.h"
#include "city.h"

namespace sim {

constexpr int MAX_TRAFFIC = 14, MAX_PARKED = 6, MAX_PEDS = 14;

struct Keys {
    bool fwd, back, left, right;   // W S A D (or the arrows)
    bool sprint;                   // Space: run on foot, handbrake in a car
    bool action;                   // F / Enter: get in, get out (one step)
    bool cam;                      // C: the next camera distance (one step)
    bool horn;                     // H
};

enum TState : uint8_t { T_DRIVE, T_STALLED, T_PARKED };
struct Traffic {
    bool live;
    uint8_t id, model, color, look;
    uint8_t state;
    float x, z, yaw;               // yaw radians, 0 north, + toward east
    float speed, cruise;
    float vx, vz, spin_v;          // pushed (stalled)
    float wheel;                   // rotation (rad)
    float steer;                   // for drawing
    bool brake;
    float wait;                    // waiting at a junction (s)
    float stall_t;
    // the path: a straight piece, or a curve through a junction
    uint8_t seg;                   // 0 straight, 1 curve
    float p0x, p0z, p1x, p1z, cx, cz, len, s;
    int dir, ni, nj;               // heading, and the junction it is going to
};
enum PMode : uint8_t { PM_LOOP, PM_CROSS };
struct Ped {
    bool live;
    uint8_t id, state;             // PS_*
    uint16_t look;
    float x, z, y, yaw, speed, anim;
    uint8_t mode;
    int bx, bz;                    // the block it walks round
    float s;                       // where on its round (m from the south-west corner, anticlockwise)
    int sgn;                       // +1 anticlockwise, -1 clockwise
    float tx, tz;                  // crossing: where to
    float vx, vy, vz, lean, t;     // falling, lying, fleeing time
    bool flee;
};

struct Player {
    bool in_car;
    float x, z, yaw, speed, anim;  // on foot
    uint16_t look;
    phys::Car car;                 // the car, when in one
    uint8_t model, color;
    phys::Input in;
    float thr, brk, steer;         // smoothed controls
    float safe_x, safe_z, safe_t;  // the last place on dry land
    float splash_t;                // in the water: seconds until you're back on the shore
};

struct World {
    Player p;
    Traffic cars[MAX_TRAFFIC + MAX_PARKED];
    Ped peds[MAX_PEDS];
    float t;                       // seconds since the start
    float clock;                   // the time of day (hours)
    uint32_t rng;
    // the camera
    float cam_yaw, cam_dist;
    int cam_mode;
    float eye[3], at[3];
    // what the screens show
    const char *district;
    float district_t;              // seconds since it changed (the title card)
    char hint[40];
    bool near_car;                 // a car you could get into
    int next_id;
};

extern World W;

void init();                       // a new game: you on Ocean Drive, beside a car
void step(float dt, const Keys &k);
// the state for the CYD: returns its size in bytes (header + cars + people)
int pack(uint8_t *out, int max);
float player_x();
float player_z();
float player_heading();            // radians
float player_speed();              // m/s (along the car, or walking)

}  // namespace sim
