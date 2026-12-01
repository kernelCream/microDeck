// Everything you hear: a bouncy little tune for each place (bass, chords, a lead, drums), the clump
// rumbling along (deeper as it grows), and the moments: things sticking on (higher for small things),
// bumps, crashes, the dash, the goal, the clock running out.
#pragma once
namespace sound {
void start();
void volume(int v);            // 0..10 (the codec)
void music_level(int v);       // 0..10
void music(int tune);          // 0..3 a level's, 4 the title, -1 none
void roll(float speed_ratio, float size, bool on);   // every frame: speed / top speed, diameter in metres
void pick(float ratio, bool fresh);                   // ratio: the thing's size against the clump
void bump(float strength);
void crash(int lost);
void charge(float k);          // the dash wind-up 0..1 (0: none)
void dash();
void goal();
void grow();
void tick(bool last);
void hurry();
void time_up();
void fanfare(int stars);
void click();
void nope();
}
