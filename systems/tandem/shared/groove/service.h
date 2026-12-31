// Groove's engine as a service of Core 1: sound, the sequencer, the lessons. The platform gives it a thread for the
// audio (engine::block in a loop) and calls tick() about every 5 ms from another.
#pragma once
#include <functional>
#include <stddef.h>
#include <stdint.h>

namespace groove {
using Out = std::function<void(uint8_t type, const void *p, size_t n)>;
bool open(Out out);                                       // false: no memory for it
void message(uint8_t type, const uint8_t *p, size_t n);   // from Core 2
void tick();
void close();                                             // after the audio thread has stopped
}
