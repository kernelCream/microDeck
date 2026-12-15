#pragma once
#include <stdint.h>
// TinyDeck: the CYD above the Cardputer (over the EXT header, see shared/etsy_link.h) and the way back
// to TinyDeck Home (hold G0 for 2 s). Without a CYD, or flashed on its own, all of this stays quiet.
namespace deck {

void begin();                 // the link, and the way home (call early in setup)
void poll();                  // every loop: what the CYD asks for
void update(bool dimmed);     // every loop: send the CYD a new panel when what's on show changes
void pushStatus();            // after every redraw: the status line (clock, sync, battery)

// a touch on the CYD, for the loop to act on (as a key, or as a pick)
enum { T_KEY, T_OPEN, T_PICK };
struct Touch {
    uint8_t type;   // T_*
    uint8_t a;      // T_KEY: the key (etsy_link.h KC_* or a character); T_OPEN: the tab; T_PICK: PK_*
    uint16_t b;     // T_OPEN, T_PICK: the index
};
bool nextTouch(Touch& t);

}  // namespace deck
