// UMBRA's sound: every effect synthesized, and one song per place played in two arrangements at
// once: major and bright for the Light world, the same notes in a minor mode with echo for the
// Shadow. Phasing crossfades between them, in time.
#pragma once
#include <stdint.h>

namespace sound {
void start();                          // the synth task
void play(int sfx, float vol = 1, float pitch = 1);
void set_world(int w);                 // 0 Light, 1 Shadow
void set_song(int song);               // 0..4 the places, 5 title; -1 silence
void set_hum(float v);                 // 0..1 a light beam near (it crackles)
void set_duck(float v);                // 0..1 music level (menus, pause)
float load();                          // share of a core the synth takes
void render_host(int16_t *out, int n); // the PC tests: make samples without a task
}
