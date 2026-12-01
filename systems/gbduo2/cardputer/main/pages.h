// Companion pages on the Cardputer's screen while the game is on the CYD.
#pragma once
#include "gfx.h"
#include "kbd.h"

namespace pages {
void enter(Surface *surf);   // the game started or came back from the menu
void leave(bool game_over);
void key(const kbd::Event &e);
void tick();                 // from the UI loop: lit keys, status line, toasts
void toast(const char *msg);
void refresh_saves();
void redraw();
void show_game_page();   // the picture here (the big screen was lost)
}
