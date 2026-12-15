// The game picture on the CYD's panel. The emulator (core 1) writes a frame into one of two buffers;
// the display task (core 0) follows it down the frame line by line, scales the lines that changed and
// sends them by DMA, so a frame is on the panel a few milliseconds after the emulator finishes it.
#pragma once
#include <stdint.h>

namespace video {
void init();
void start(int mode, bool turned);   // a session: the game owns the panel
void stop();                         // the panel link may draw again
bool active();
void set_mode(int mode);
void set_rotation(bool turned);
void set_dim(bool dim);              // paused: the picture at half brightness
void progress(int pct);              // a cartridge coming in (-1: hide)
// emulator side
int begin_frame();                   // a buffer to draw into, or -1 (the panel is still on it: skip)
void end_frame(int buf);
uint32_t shown();                    // frames that reached the panel
void stats(char *out, int n);        // for the log: frames sent since the last call, their timing
void lock();                         // the panel, between the display task and the link
void unlock();
}
