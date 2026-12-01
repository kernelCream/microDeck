// The CYD: the game while one runs (streamed by the display task), the library card otherwise.
#pragma once

namespace cydui {
void start();
bool present();                                               // on, and answering
bool can_show_game();                                         // ...and its firmware has the game stream
void show_library(const char *path, int index, int count);
void show_progress(const char *what, int pct);
void show_message(const char *title, const char *text);
void show_game();                                             // returns once the panel is free for the stream
void reconnect();
void apply_settings();                                        // rotation / brightness changed

enum Req { R_NONE, R_MENU };
bool take_request(int *req, int *arg);                        // a tap on the game asks for the menu
}
