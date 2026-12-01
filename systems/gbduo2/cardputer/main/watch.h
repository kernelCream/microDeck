// Live values from the running game, read straight from this side's copy of the console (it is the
// same, frame for frame, as the one on the CYD). Described per game in /gbduo/guides/<rom>.watch:
//
//   # comment
//   Money  = bcd3 D347        name = type address (hex)
//   Badges = bits D356        types: u8 u16 s8 hex bcd1..bcd4 bits
//   Money  = u24be D84E       types: u8 u16 u16be u24be s8 hex bcd1..bcd4 bits
//   map    = D35E             the MAPS page follows this byte: pictures whose names start with its
//                             value in hex ("0c town.png", "0C.jpg") are picked as it changes
//   map    = DCB5 DCB6        or two bytes (group, number): names start with 4 hex digits ("1a03 ...")
//   pos    = DCB8 DCB7 16     the player's X and Y bytes and pixels per step: the MAPS page keeps
//                             them in view and marks them
#pragma once
#include <stddef.h>

namespace watch {
void load(const char *base);
void clear();
int count();
const char *name(int i);
bool value(int i, char *out, size_t n);
int follow();          // the map byte(s) now (-1: none)
int follow_digits();   // hex digits a picture name starts with: 2, or 4 for a two-byte map
bool position(int *x, int *y);   // the player in picture pixels (pos line), false: unknown
}
