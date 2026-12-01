// The wire to the CYD: G3 (TX) / G4 (RX), 2 Mbaud, groove.h frames.
#pragma once
#include <stdint.h>
#include "groove.h"

namespace wire {
struct Cmd { uint8_t type, len; uint8_t d[8]; };
void start();
bool connected();                    // the CYD has spoken
bool next_cmd(Cmd *c);               // its taps, for the UI task
void send_all();
void send_global();
void send_params();
void send_param(int t, int p);
void send_step(int p, int t, int s);
void send_pattern(int p);
void toast(const char *msg);
void send_quest(const gv_quest_t &q);
void send_ghost(const uint8_t *m, int n);
void send_map(const uint8_t *stars, int n);
}
