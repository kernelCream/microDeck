#pragma once
#include <stdint.h>
#include "groove.h"

#define SAMPLE_RATE 32000

namespace engine {
struct Event { uint8_t step, pattern, trig, accent; };   // one per sequencer step

bool open();                                   // its buffers, about 97 KB; false when there is no room
void close();
void block(int16_t *out, int n);               // the next n samples, 16-bit mono: the audio thread calls this
void play_live(int track, int note, int vel);  // a key of the piano
void rewind();                                 // next step played is step 0
bool next_event(Event *e);
int current_step();
float step_phase();
void set_fx(int id, int v);
void levels(uint8_t out[GV_TRACKS + 1]);       // per track + master, 0..255
int scope(int16_t *out, int n);
void spectrum(uint8_t bands[GV_BANDS]);
}
