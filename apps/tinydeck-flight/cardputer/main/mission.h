#pragma once
namespace mission {
enum { M_FREE, M_CHALLENGE, M_LESSON };
constexpr int M_LESSONS = 5;
void begin(int mode, int lesson = 0);   // M_FREE: lesson = the start position (sim::Start)
void restart_same();
void tick();               // ~20 Hz from the UI loop
const char *coach();       // the instruction / result line for the Cardputer's panel
int mode();
const char *lesson_title(int i);
}
