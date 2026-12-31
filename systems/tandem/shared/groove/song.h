#pragma once
#include <stddef.h>
#include "groove.h"

namespace song {
extern gv_song_t S;
void init();                         // empty, until Core 2 sends one or asks for a new one
void new_song(int style);
void apply_style(int style, bool sounds_only);
void set_step(int t, int s, gv_step_t st);
void toggle(int t, int s, int note);  // note < 0: pick one that fits
void cycle_step(int t, int s);        // accent / rolls
void set_param(int t, int p, int v);
void changed_global();
void select(int t);
void mute(int t);
void solo(int t);
void queue_pattern(int p);
void transport(int cmd);              // 0 play/stop, 1 record, 2 stop
void dice(int t);                     // 0xFF = the whole pattern
void clear(int t);                    // 0xFF = the whole pattern
void copy();
bool paste();
void live_note(int t, int note, bool accent);
void put_pattern(int p, const uint8_t *d);            // a song from a file
void put_rest(const gv_global_t &g, const uint8_t *prm);
}
