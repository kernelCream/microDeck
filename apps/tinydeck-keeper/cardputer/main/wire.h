// The link to the CYD: G3 (TX) / G4 (RX), 2 Mbaud, keeper.h frames.
#pragma once
#include <stdint.h>
namespace wire {
void start();                                   // sends the view's state 20 times a second
void msg(int kind, int secs, const char *text); // a line at the foot of the CYD's view
bool next_tap(int *what);                       // taps on the CYD: 0 next view
bool next_look(int *dyaw, int *dpitch);         // drags on the CYD, half degrees
bool connected();
int cyd_fps();
}
