// UMBRA: the game itself. Plain C++ (no ESP-IDF), so the PC tests run the very same code.
#pragma once
#include <stdint.h>
#include "umbra.h"
#include "level.h"

namespace game {

struct Input {
    bool left, right, up, down;
    bool jump, jump_pressed;
    bool shoot, shoot_pressed;
    bool phase_pressed;
    bool touch, touch_pressed;   // the CYD: a finger on the Light world
    int tx, ty;                  // where, CYD logical pixels (160 x 120)
    bool tap2;                   // a second finger tapped (the CYD-S3), while the first may hold a crate
    int t2x, t2y;
};

enum Sfx : uint8_t {
    SFX_JUMP, SFX_LAND, SFX_STEP, SFX_SHOOT_L, SFX_SHOOT_S, SFX_HIT, SFX_RICOCHET, SFX_KILL_L, SFX_KILL_S,
    SFX_PHASE_IN, SFX_PHASE_OUT, SFX_PHASE_FAIL, SFX_HURT, SFX_DIE, SFX_SOUL, SFX_HEART, SFX_CHECK, SFX_GATE,
    SFX_LEVER, SFX_CRATE, SFX_SPLASH, SFX_BURN, SFX_CRUMBLE, SFX_SPIT, SFX_BOOM, SFX_STOMP, SFX_SWING,
    SFX_HOLLOW, SFX_LURK, SFX_EXIT, SFX_MENU, SFX_SELECT, SFX_GRAB, SFX_WISP, SFX_COUNT
};

// set by the platform: plays a sound (volume 0..1, pitch ratio)
extern void (*on_sfx)(int id, float vol, float pitch);

extern Level lv;
extern bool cleared;            // the exit was reached
extern int souls, deaths;
extern float level_time;

bool load(int level);
void step(const Input &in, float dt);
void snapshot(um_state_t &s, int mode);
int player_world();
float beam_near();              // 0..1: how close the player is to a burning beam (for its hum)
void restart_from_checkpoint();
int total_souls();
void debug_tp(float x, float y, int world);   // the PC tests

}  // namespace game
