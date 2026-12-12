// The link to the CYD: G3 (TX) / G4 (RX), 2 Mbaud, pinball.h frames.
#pragma once
#include <stdint.h>
#include "pinball.h"
namespace wire {
void start();
void send(uint8_t type, const void *p, int n);
void poll();                // read what the CYD says (from the physics task)
bool connected();
int cyd_fps();
bool wants_all();           // the CYD asked for everything (it just started)
pb_touch_t touch();         // the fingers on the CYD's screen now
}
