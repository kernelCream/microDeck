// The driver's hands, every 4 ms: keys (and tilt) -> game::in. Keys are on or off, so the steering
// moves at a speed that depends on the car's speed (quick when slow, gentle when fast), and the
// pedals ramp in over a fraction of a second.
#pragma once
namespace input {
void update(float dt);
void center_tilt();
float tilt();   // -1..1, for the screen
}
