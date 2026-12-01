// CURBSIDE: one go at a level. The clock starts with your first touch of anything; you have parked
// when the car is wholly inside the bay, the right way round, and has stood still for a second.
// Touching anything solid ends it; kerbs and cones only cost the second star.
//   one star     parked
//   two stars    and no kerb, no cone
//   three stars  and inside the par time, and 80% or better: centred, straight
#pragma once
#include "phys.h"

namespace cb {

enum Phase : uint8_t { PH_MENU, PH_READY, PH_DRIVE, PH_PARKED, PH_CRASHED };
enum Why : uint8_t { WHY_NONE, WHY_CAR, WHY_WALL, WHY_PILLAR, WHY_HEDGE, WHY_TREE, WHY_POST, WHY_BIN, WHY_OUT };

struct Result {
    uint8_t stars;           // 0 when crashed
    uint8_t why;             // what ended it, when crashed
    float acc;               // 0..100
    float time;              // seconds
    uint8_t curbs, cones;
    bool perfect;            // 95% or better
};

struct Keys {
    bool gas, brake, left, right, fine;
    bool gear;               // pressed this frame: Drive <-> Reverse
    bool to_d, to_r;         // pressed: straight to D or R
};

struct Game {
    Level L;
    World w;
    int level = 0, car = 0;
    uint8_t phase = PH_MENU;
    float t = 0;             // the clock
    float since = 0;         // in this phase
    float hold = 0;          // 0..1: standing still in the bay
    bool in_bay = false;     // wholly inside
    bool right_way = false;  // and pointing the way it should
    float acc = 0;           // how well, live
    int curbs = 0, cones = 0;
    bool on_curb = false;
    float sens[8];
    bool refused = false;    // a gear change refused this frame (moving)
    bool shifted = false;    // a gear changed this frame
    bool curb_bump = false;  // a kerb touched this frame (the sound)
    bool cone_bump = false;
    float crash_v = 0;       // the impact that ended it
    Result res = {};

    void load(int lv, int c);   // and stand ready
    void step(float dt, const Keys &k);
    float accuracy() const;     // for the car as it stands
};

}  // namespace cb
