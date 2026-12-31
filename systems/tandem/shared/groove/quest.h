// Beat Quest: lessons, goals, stars/XP/levels, unlocks, and the Copy That Beat challenge.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "groove.h"

namespace quest {
enum { EV_DICE, EV_SAVE, EV_EDIT, EV_REC, EV_VIEW, EV_NOTE };
void init();
void put_progress(const uint8_t *d, size_t n);   // what Core 2 kept
const gv_quest_t &state();
int mode();
void go(int mode);              // QM_HOME, QM_MAP, QM_STUDIO, QM_CHALLENGE
void start(int lesson);
void next();                    // Enter / Continue
void hint();
void tick();                    // goal checks, the call-and-response tune, updates to Core 2
void on_event(int ev, int arg);
void map_move(int d);
void check();                   // challenge: score it
void listen_again();
void resend();                  // Core 2 asked for everything
const char *coach_text();
bool talking();
uint8_t stars(int lesson);
int challenge_level();
bool style_unlocked(int style);
}
