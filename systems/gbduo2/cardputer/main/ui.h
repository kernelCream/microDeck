#pragma once
#include <stdint.h>
#include <string>

namespace ui {
void init();
void splash(const char *line);
void message(const char *title, const char *text);
std::string browser();             // returns the cartridge to play ("" = nothing)
void play(const char *path);
void settings_menu();
uint8_t game_buttons(uint64_t held);
bool fast_held(uint64_t held);
}
