// CLUMP's theme song: a sequencer and its little band, a sample at a time (16 kHz).
#pragma once
namespace music {
void start(int song);   // 0: the theme; -1: silence
float sample();         // the next sample, roughly -1..1
}
