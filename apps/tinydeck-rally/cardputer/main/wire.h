// The link to the CYD: G3 (TX) / G4 (RX), 2 Mbaud, rally.h frames. Sends the car 60 times a second.
#pragma once
#include <stdint.h>
namespace wire {
void start();
void banner(int kind, float secs, const char *text);   // kind: 0 info, 1 good, 2 bad, 3 countdown
void stage(int idx);                                   // tell the CYD to build this stage
bool next_tap(int *what);                              // taps on the CYD: 0 next camera, 1 pause
bool connected();
}
