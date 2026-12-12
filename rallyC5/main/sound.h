// Beeps from the speaker on IO26: square waves from an LEDC channel (the C5 has no DAC).
#pragma once

namespace sound {
void init();
void beep(int hz, float seconds, float vol = 1.0f);   // queued, plays in the background
void set_on(bool on);
}
