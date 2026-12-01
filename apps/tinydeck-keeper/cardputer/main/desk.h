// The keeper's desk on the Cardputer's screen: the clock, the lamp room, tonight's duties, the log,
// the journal and the stores.
#pragma once
#include "kbd.h"

namespace desk {
enum { PG_DESK, PG_LOG, PG_JOURNAL, PG_STORES, PG_N };
void init();
void render();                         // ~15 times a second
void invalidate();
void next_page();
int page();
bool key(const kbd::Event &e);         // page-specific keys (the stores list); true if used
void status(int kind, const char *text);   // the line at the foot
void reading_dialog();                 // K: write up the weather (modal)
void letter_view();                    // J: read the latest letter (modal)
void help();
}
