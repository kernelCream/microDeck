#pragma once
#include <stdint.h>
#include "groove.h"

#define SAMPLE_RATE 32000

namespace engine {
struct Event { uint8_t step, pattern, trig, accent; };   // one per sequencer step

void start();                                  // the audio task, alone on core 1
void play_live(int track, int note, int vel);  // a key on the Cardputer's piano
void rewind();                                 // next step played is step 0
bool next_event(Event *e);
int current_step();
float step_phase();
void set_fx(int id, int v);
void levels(uint8_t out[GV_TRACKS + 1]);       // per track + master, 0..255
int scope(int16_t *out, int n);
void spectrum(uint8_t bands[GV_BANDS]);
void init_for_test();                          // host tests: buffers without the task
void render_for_test(int16_t *out, int n);
}
