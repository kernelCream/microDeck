// Cartridges kept in flash and mapped into the address space, so the emulator reads them through the
// flash cache like memory. Both chips use it.
//
// Where: as a TinyDeck SD app, GBDuo 2 runs from Home's shared "sd" slot. Its image fills only the
// start of that slot, so the cartridges go after it (64 KB aligned) to the slot's end, and on the CYD
// on through the "gbcart" partition that follows the slot. Flashed on its own, a "romcache" partition
// is used instead.
//
// Other SD apps write the same slot, so nothing here is trusted on its own: a cartridge's whole CRC-32
// is checked against the catalog before it is used (about 0.1-0.2 s for 2 MB).
#pragma once
#include <stdint.h>

namespace cartstore {
bool init(const char *own_partition, const char *follow_partition);   // e.g. ("romcache", "gbcart")
uint32_t capacity();
bool have(uint32_t size, uint32_t crc);           // there, and checked
bool begin(uint32_t size, uint32_t crc, void (*busy)(int pct));   // erases room for it
bool write(uint32_t off, const uint8_t *p, uint32_t n);
bool end(uint32_t size, uint32_t crc);            // checks it, keeps it
const uint8_t *map(uint32_t size, uint32_t crc);  // nullptr: not here (or no longer intact)
void unmap();
const char *where();                              // for the logs
}
