// The link to the CYD: G3 (TX) / G4 (RX), 2 Mbaud, flight.h frames.
#pragma once
#include <stdint.h>
namespace wire {
void start();                                  // sends the airplane's state 50 times a second
void msg(int kind, int secs, const char *text);   // a banner on the CYD
bool next_tap(int *what);                      // taps on the CYD: 0 next view, 1 pause
bool connected();
extern volatile float touch_look_yaw, touch_look_pitch;
}
