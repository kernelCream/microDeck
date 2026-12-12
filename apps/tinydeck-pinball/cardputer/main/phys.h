// The table's physics: balls, walls, rubbers, bumpers, slingshots, targets, the saucer, the plunger and
// the two flippers, stepped 2000 times a second. Plain C++ (the host tests run the same code).
#pragma once
#include <stdint.h>
#include "pinball.h"

namespace phys {

enum { BM_OFF, BM_FREE, BM_HELD, BM_LOCKED };   // a ball's state

struct Ball {
    float x, y, vx, vy;
    uint8_t mode;
    uint8_t pad[3];
    uint32_t sens;       // the switches it is over (bit per switch)
    float cool;          // the saucer won't grab it again until this runs out
    float held_t;        // time in the saucer
    float still_t;       // time it has barely moved (stuck detection)
};

struct Flipper {
    float px, py, len, r0, r1;
    float rest, up;      // radians
    float a, w;          // angle, angular speed
    bool held;
};

enum {   // what happened, for the rules and the sound
    EV_HIT,        // a = material, b = id, v = impact speed
    EV_SWITCH,     // a = switch, v = vertical speed (negative: going up)
    EV_BUMPER,     // b = bumper
    EV_SLING,      // b = sling
    EV_DROP,       // b = target knocked down
    EV_STANDUP,    // b = target
    EV_SAUCER,     // b = ball, captured
    EV_DRAIN,      // b = ball, gone
    EV_FLIPHIT,    // b = side, v = speed
    EV_LAUNCH,     // v = speed
    EV_FLIP,       // b = side, a = 1 up / 0 down
    EV_LOST,       // b = ball left the table somehow
};
struct Event { uint8_t type, a, b, pad; float v; };

struct Prim {        // a wall piece (segment) or a round thing (circle), in world units
    float ax, ay, bx, by, t, r;
    uint8_t mat, id, circle, pad;
};

struct Table {
    Ball ball[PB_MAXBALLS];
    Flipper fl[2];
    float g = 1150;            // units/s^2 down the table (game::gravity() sets it)
    float ox = 0, oy = 0;      // where the lower screen's table sits
    // the plunger
    float pull = 0;            // 0..1 drawn back
    bool pulling = false;
    float plunger_y = PB_PLUNGER_Y;
    // drop targets (down = 1)
    uint8_t drop_down[3] = {0, 0, 0};
    float bump_cool[3] = {0, 0, 0}, sling_cool[2] = {0, 0};
    bool tilted = false;       // flippers dead

    void build(float gap_mm, float off_mm);
    void step(float dt);
    void flip(int side, bool held);
    void nudge(float dvx, float dvy);
    int add_ball(float x, float y, float vx, float vy, uint8_t mode = BM_FREE);
    int add_ball_plunger();
    void eject(int b, float vx, float vy);   // out of the saucer
    void release_plunger();
    void autolaunch(float strength);
    int balls_in_play() const;
    bool ball_on_plunger() const;
    void reset_drops();
    float bottom_x(float x) const { return x - ox; }
    // events
    bool next_event(Event *e);

    // internals
    Prim prims[160];
    int nprims = 0;
    int plunger_prim = -1;
    static const int GW = 24, GH = 38, CELL = 32;
    static const float GX0, GY0;
    uint8_t cell_n[GW * GH];
    uint16_t cell_start[GW * GH];
    uint8_t cell_idx[4096];
    struct { float x0, y0, x1, y1; uint8_t sw; } sens[24];
    int nsens = 0;
    Event ev[64];
    volatile uint32_t ev_w = 0, ev_r = 0;
    void push(uint8_t type, uint8_t a, uint8_t b, float v);
    void add_seg(float ax, float ay, float bx, float by, float t, uint8_t mat, uint8_t id);
    void add_circ(float x, float y, float r, uint8_t mat, uint8_t id);
    void grid();
    void collide(Ball &b, float dt);
    void flipper_collide(Ball &b, Flipper &f, int side);
};

}  // namespace phys
