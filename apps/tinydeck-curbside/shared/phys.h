// CURBSIDE: the physics, run by the Cardputer at 480 Hz (and by the PC tests).
//
// The car is a rigid body on four tyres. Each tyre's force comes from how it slides: across its wheel
// a stiff, load-sensitive cornering force (so at parking speeds it rolls where it points, and at speed
// it can let go), along it the drive, the brakes and rolling resistance, all held inside a friction
// circle. The loads shift with braking and cornering (which also rocks the body on its springs, for
// the drawing). An automatic gearbox with a torque converter makes the car creep at idle; Auto Hold
// keeps it still once it has been braked to a stop, until the accelerator is pressed.
// It hits the level as a chamfered box: impulses with friction against cars, walls and columns; its
// wheels against kerbs; cones are light bodies of their own that it pushes, spins and knocks over.
#pragma once
#include "level.h"

namespace cb {

enum Gear : uint8_t { G_P, G_R, G_N, G_D };

struct Pedals {
    bool gas, brake, left, right, fine;   // fine: steer at half speed
};

struct Cone {
    float x, y, vx, vy, a, w;
    float x0, y0;
    bool down, touched;
};

struct Car {
    const CarSpec *spec;
    float x, y, a;              // the body's middle, heading
    float vx, vy, w;            // m/s, rad/s
    float steer;                // the steering wheel, -1 (left lock) .. +1 (right lock)
    float thr, brk, torque;     // pedals 0..1, the engine's response to the accelerator
    uint8_t gear;
    bool hold;                  // Auto Hold
    float rpm;
    float u;                    // speed along the car (+ forward)
    float af, ar;               // the body's acceleration, forward and to the right (filtered)
    float of, or_, ofv, orv;    // the body on its springs: offset forward and right (m), and their rates
    float wa[4];                // each wheel's steering angle (rad): FL FR RL RR
    float skid[4];              // how hard each tyre slides, 0..1
    float roll_ang;             // the wheels' rotation (for the sound's rhythm)
    // this step's events (read and cleared by the game)
    float hit_v;                // the hardest impact speed (m/s), and what it was
    uint8_t hit_what;
    float hit_x, hit_y;
    bool solid;                 // touching something solid
    bool curb;                  // a wheel against a kerb
    float curb_v;
    bool cone_hit;
};

struct World {
    const Level *L;
    Car car;
    Cone cone[MAXCONE];
    int ncone;
};

void world_init(World &w, const Level &L, const CarSpec &spec);
void step(World &w, const Pedals &p, float dt);
bool shift(World &w, uint8_t gear);     // false: the car is moving too fast for it

// the car's outline (chamfered box) in the world, 8 points
void car_outline(const Car &c, V2 out[8], float grow = 0);
// the wheel centres in the world: FL FR RL RR
void wheel_pos(const Car &c, V2 out[4]);
// distances from 8 parking sensors (0..3 front left to right, 4..7 rear left to right), metres, to
// anything solid (cones too, not kerbs) up to `range`
void sensors(const World &w, float out[8], float range = 2.0f);
// does the car's outline at this pose overlap anything? (kerbs count when `kerbs`)
bool pose_hits(const Level &L, const CarSpec &spec, float x, float y, float a, float grow, bool kerbs,
               const uint16_t *only = nullptr, int nonly = -1);   // only: just these shapes (and no cones)

}  // namespace cb
