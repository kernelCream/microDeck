// ES8311 codec over I2S. The emulator writes one frame of mono samples at a time; the write blocks
// while the DMA ring is full, which is what paces the emulation to real time.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace audio {
bool init(int rate);
// Returns the microseconds the call spent waiting for room in the ring.
int64_t write(int16_t *mono, size_t n, bool wait = true);
void set_volume(int v);   // 0..10
int volume();
}
