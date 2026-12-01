// The car's sound, made from the physics 32000 times a second (core 1): a turbo four with its
// whistle, blow-off and anti-lag pops, gravel and snow under the tyres, tarmac squeal, wind,
// impacts and scrapes; and the beeps (countdown, pace notes, splits).
#pragma once
namespace sound {
void start();
void beep(float hz, float secs, float vol = 0.5f);
void mute(bool m);
}
