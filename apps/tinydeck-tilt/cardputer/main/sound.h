// Everything you hear: the marble rolling (louder and brighter the faster it goes, a different
// grain on ice, sand and belts) and the moments: clicks, chimes, boings, the drop, the fanfare.
#pragma once
namespace sound {
void start();
void volume(int v);                 // 0..10
void roll(float speed, int surface, bool on);   // every frame
void hit(int strength);
void gem();
void bump();
void fall();
void portal();
void gate();
void goal_open();
void win(int stars);
void tick(bool last);               // the countdown
void click();
}
