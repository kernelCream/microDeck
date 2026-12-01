#pragma once
#include <stdint.h>

namespace touch {
void init();
// Every 20 ms: true when there is a sample to send (cyd-mirror's C_TOUCH payload: down, x, y, z).
bool poll(uint8_t out[7]);
}
