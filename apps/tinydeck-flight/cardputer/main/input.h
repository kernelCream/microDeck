#pragma once
namespace input {
void update(float dt);   // held keys and tilt -> sim::C
void center_tilt();      // the current hold becomes neutral
float tilt_elev();
float tilt_ail();
}
