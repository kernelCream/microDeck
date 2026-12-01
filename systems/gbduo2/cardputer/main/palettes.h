#pragma once
#include <stdint.h>
// Colours for original Game Boy games: 0 = Auto (the palette a Game Boy Color picks for known
// titles, from their title checksum), then fixed palettes.
int pal_count();
const char *pal_name(int i);
void pal_apply(int sel, uint8_t title_hash, uint16_t out[12]);   // OBJ0, OBJ1, BG; panel byte order
