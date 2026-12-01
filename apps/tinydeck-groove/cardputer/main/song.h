#pragma once
#include <stddef.h>
#include "groove.h"

namespace song {
extern gv_song_t S;
void init();                         // autosave, or a fresh Lo-fi song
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
bool save(const char *name);
bool load(const char *name);
int list(char names[][24], int max);
bool next_name(char *out, size_t n);
bool dirty();
}
