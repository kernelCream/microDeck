// The game: the car's physics on its own task (500 Hz, above the renderer on the C5's one core), the stage clock, splits, pace notes,
// resets and penalties, the ghost of your best run, and the records kept in flash.
#pragma once
#include <stdint.h>
#include "car.h"
#include "stage.h"

namespace game {

enum Phase { PH_MENU, PH_LOADING, PH_COUNTDOWN, PH_RACE, PH_FINISHED };
enum Assist { AS_FULL, AS_SOME, AS_OFF };   // ABS + traction control + counter-steer help / ABS only / none
enum Medal { MD_NONE, MD_BRONZE, MD_SILVER, MD_GOLD, MD_PLATINUM };

struct Settings {
    uint32_t version;
    uint8_t assists, manual, tilt, cam, volume, ghost, tilt_inv, pad;
    float best[8];          // best stage times (s), 0 = none
    float best_split[8][2];
};

extern Settings S;
extern Car car;                  // the physics task writes it; everyone else only reads
extern Input in;                 // the input code writes it
extern volatile int phase;
extern volatile bool paused;
extern int stage_idx;
extern volatile float race_t;    // the stage clock (s)
extern volatile float s_along;   // how far along the road (m)
extern volatile float road_d;    // across it (m)
extern float split_t[2];         // this run's split times (0 until reached)
extern volatile float finish_t;
extern float penalty;            // seconds added for resets
extern volatile float countdown; // seconds until GO (during PH_COUNTDOWN)
extern volatile int cyd_fps;
extern volatile int cyd_ready;   // the stage index the CYD has built (-1 none)
extern volatile bool new_pb;

void start();                    // the physics task
void snapshot(Car *c);           // a copy of the car between two physics steps (for drawing)
extern volatile uint32_t phys_us;   // the last second's physics time per step (microseconds)
void load_stage(int idx);        // build the stage and put the car on the start line (from the main task)
void go_countdown();
void restart_stage();
void reset_to_road(bool penalty);
void to_menu();

int medal_for(int stage, float t);
const char *medal_name(int m);
uint16_t medal_colour(int m);
bool unlocked(int stage);

// the next pace notes from where the car is: up to n, with their distances (m)
int upcoming_notes(const PaceNote **out, float *dist, int n);

// the ghost of the best run on this stage, where it is at time t; false if there is none
bool ghost_pose(float t, float *x, float *y, float *z, float *hdg, float *pitch, float *roll);
bool have_ghost();

void load_settings();
void save_settings();

}  // namespace game
