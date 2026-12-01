#pragma once
#include <stdint.h>

namespace romstore {
typedef void (*progress_fn)(uint32_t done, uint32_t total, const char *what, void *user);
// Maps the cartridge at `path` (copying it into flash first if it is not cached yet).
const uint8_t *map(const char *path, progress_fn progress, void *user);
void unmap();
const char *error();
uint32_t crc();   // the mapped cartridge's CRC-32 (checked when it was mapped)
uint32_t capacity();
}
