// The marble: rolling on a tilted board (gravity along the board, rolling friction, the surface
// underfoot), bouncing off walls and bumpers, pulled into holes over their rim, carried by belts,
// through the portals between the screens. Pixels and seconds; about 480 small steps a second.
#pragma once
#include "world.h"

enum PState : uint8_t { P_ROLL, P_FALL, P_TRANSIT, P_GOAL, P_DONE };

struct Phys {
    const World *w = nullptr;
    int board = 0;
    float x = 0, y = 0, vx = 0, vy = 0;
    float q[4] = {0, 0, 0, 1};          // orientation (x y z w)
    uint32_t gems = 0;
    bool gates = false, goal_open = false;
    float t = 0;                        // the level's clock
    PState st = P_ROLL;
    float anim = 0;                     // 0..1 through a fall / the goal / a portal
    int safe_board = 0;                 // where the marble comes back after a fall
    float safe_x = 0, safe_y = 0;
    uint8_t portal_block = 0;           // the portal just come out of (until the marble leaves it)
    int to_board = 0;
    float to_x = 0, to_y = 0;
    int falls = 0;
    float roll_speed = 0;               // for the rolling sound
    float surface = 0;                  // 0 floor, 1 ice, 2 sand, 3 belt
    void (*event)(int kind, int board, float x, float y, int strength) = nullptr;

    void reset(const World *wd);
    void step(float dt, float gx, float gy);   // gx, gy: the tilt along the board, in g
    int stars() const;
};
