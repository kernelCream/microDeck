// The console: one terminal shown on the CYD (when connected) and the Cardputer's screen, typed on
// with the Cardputer keyboard, and mirrored on the USB serial port (screen /dev/ttyACM0 115200).
#pragma once
#include <stddef.h>
#include <string>

namespace console {
void start();                              // after the kernel: input, display and link tasks
void write(const char *s, size_t n);       // the tty's output
std::string info();
bool set_font(const char *name);           // for the main display (the CYD when present)
std::string font();
bool cyd_present();
void set_cyd_brightness(int pct);
void beep_visual();
}
