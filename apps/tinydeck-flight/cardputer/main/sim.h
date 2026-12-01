// The simulation: the flight model on its own task at 250 Hz, the settings, and where to start.
#pragma once
#include "fdm.h"
#include "flight.h"

namespace sim {

struct Settings {
    uint32_t version;
    uint8_t auto_rudder, tilt, tilt_inv_pitch, tilt_inv_roll, hud, tod, volume, view;
    float zoom;
    float best_landing;   // best challenge score
    uint8_t weather;      // 0 clear, 1 scattered, 2 broken, 3 overcast
    uint8_t detail;       // the big screen: 0 fast, 1 balanced, 2 sharp
};

enum Start { START_KTDK27, START_KTDK09, START_KLKF36, START_KLKF18, START_FINAL27, START_AIR, START_COUNT };

extern Settings S;
extern Fdm F;          // the flight model (read by the panel, the sound and the link)
extern Controls C;     // the pilot's inputs (written by the input code)
extern volatile bool paused;
extern float look_yaw, look_pitch;
extern volatile int cyd_fps;

void start();
void restart(int where);     // done by the flight task between two steps
const char *start_name(int where);
void load_settings();
void save_settings();

}  // namespace sim
