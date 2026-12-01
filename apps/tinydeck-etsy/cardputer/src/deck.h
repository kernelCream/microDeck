#pragma once
// TinyDeck: the CYD above the Cardputer (over the EXT header, see shared/etsy_link.h) and the way back
// to TinyDeck Home (hold G0 for 2 s). Without a CYD, or flashed on its own, all of this stays quiet.
namespace deck {

void begin();                 // the link, and the way home (call early in setup)
void poll();                  // every loop: what the CYD asks for
void update(bool dimmed);     // every loop: send the CYD a new panel when what's on show changes
void pushStatus();            // after every redraw: the status line (clock, sync, battery)

}  // namespace deck
