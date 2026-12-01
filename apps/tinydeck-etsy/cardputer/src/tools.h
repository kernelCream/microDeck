#pragma once
#include "app.h"

// Offline tools (level, calculator, notes, timer, WiFi analyzer, sound meter,
// TV remote, dice, flashlight). T opens the menu from the Etsy screens.
namespace tools {

void begin();
void openMenu(Screen returnTo);  // show the Tools grid; leaving it goes back to returnTo
void key(const KeyEv& e);        // keys while on Screen::Tools / Screen::Tool
void draw();                     // draws into ui::gfx()
bool tick();                     // every loop; true = redraw needed
bool keepAwake();                // the open tool wants the screen to stay bright
bool wantsWake();                // a countdown alarm just went off (once)
bool dismissAlarm();             // a key was pressed: stop a ringing alarm (true = key used up)
int count();                     // for the CYD: the tools, the one picked in the menu, the one open
const char* name(int i);
int selected();
const char* openName();          // nullptr when none is open

}  // namespace tools
