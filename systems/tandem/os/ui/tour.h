// The tour: how the deck works, shown on both screens and tried out on the real keys. The shell opens it on the first
// start, gives it every key while it's open (so nothing it asks for does anything yet), and draws both its screens.
#pragma once
#include "wm.h"

namespace tour {
void begin();
bool key(const Key &k, const Keyboard &kb);     // true: draw again
bool held(uint8_t mods);                        // which modifiers are down now; true: draw again
void view(Ui &ui);                              // Core 2's 320 x 240
void lower(Gfx &g, uint64_t down);              // Core 1's; down: the keys that are pressed right now
bool shows_mods();                              // this step is about the modifiers: Core 1 shows what each does
bool wants_g0();                                // and this one about G0
enum Done { NO, YES, WIFI };
Done done();                                    // it was finished or left
void keyboard(Gfx &g, Rect r, const std::vector<int> &lit, uint64_t down, bool names = true);   // the deck's keyboard, small
}
