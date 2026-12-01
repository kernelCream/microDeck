// The rules of Nebula: scoring, modes, lamps, the score display, ball save, multiball, tilt, high scores.
// Runs in the physics task, a thousand times a second.
#pragma once
#include <stdint.h>
#include "phys.h"

namespace game {

enum Mode { M_ATTRACT, M_PLAY, M_BONUS, M_OVER, M_ENTRY };

void init(phys::Table *t);
void tick(float dt);
void on_event(const phys::Event &e);
void start_game();
void nudge(float strength);       // the table was bumped (0.5 a tap, more for a shove)
Mode mode();
bool paused();
void pause(bool p);
uint32_t score();
void message(const char *text, const char *sub, float secs);   // on the score display

// what the screens show
extern uint8_t lamp[LAMP_COUNT];
extern uint8_t gi;
extern float spinner;             // turns
const pb_dmd_t &dmd();
bool dmd_changed();               // since the last call
bool next_pop(pb_pop_t *p);

// high scores
struct Hi { char name[4]; uint32_t score; };
extern Hi hi[5];
int entry_rank();                 // where the last game placed (-1: not in the table)
void entry_done(const char *name);
void save_settings();

struct Settings {
    uint32_t magic;
    float gap_mm, off_mm;
    uint8_t volume, music, balls, speed;   // speed: 0 gentle, 1 normal, 2 fast
    uint8_t tilt_sense, shake, pad[2];   // shake: nudge by shaking the deck (off by default)
};
extern Settings S;
float gravity();

}  // namespace game
