// The driver's hands, every 10 ms: the touch screen (and tilt, with a sensor on CN1) -> game::in.
//
// The panel feels one finger, so the throttle is automatic (it eases off on full lock):
//   touch mode   hold left or right of centre to steer (further out = more), the BRAKE pad at the
//                bottom centre to brake (and reverse when stopped)
//   tilt mode    tilt to steer; hold the left half to brake, the right half for the handbrake
// Taps in the top corners: pause (left), camera (right).
#pragma once

namespace input {

// the touch areas on the driving screen (320 x 240)
constexpr int ZONE_H = 48, PAUSE_W = 72, CAM_X = 248;
constexpr int BRAKE_X0 = 108, BRAKE_X1 = 212, BRAKE_Y = 184;

enum Event { EV_NONE, EV_PAUSE, EV_CAMERA };

void start();                 // the input task
void set_driving(bool on);    // the driving screen is up: touches drive the car
Event next_event();
void center_tilt();
float tilt();                 // -1..1, for the screen
bool tilt_mode();             // steering by tilt right now
int finger(int *x, int *y);   // where the finger is on the driving screen (for the screen), 0 if up

}  // namespace input
