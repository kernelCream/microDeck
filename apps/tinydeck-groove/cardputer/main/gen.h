// The dice: grooves that fit the style, the key and the chords already there.
#pragma once
#include <stdint.h>

namespace gen {
void pattern(int p);                 // every track
void track(int p, int t);            // one track, in harmony with the chord track
uint8_t note_for(int t, int p, int s);   // a good note for a tap on an empty step
int chord_at(int p, int s);          // the chord degree sounding at step s
}
