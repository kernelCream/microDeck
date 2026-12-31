// Made by tools/mkbookfonts.py. Do not edit.
#pragma once
#include <stdint.h>

namespace book {
struct Letter { uint16_t off; uint8_t w, h; int8_t x, y; uint8_t adv; };   // 4-bit alpha, rows end to end
struct Face {   // the glyphs by their byte of Windows-1252, from 0x20 on
    const Letter *g;
    const uint8_t *bits;
    uint8_t h, asc;      // a line, and a capital
    const Letter &at(uint8_t c) const { return g[c < 0x20 ? 0 : c - 0x20]; }
};
extern const Face TINY, R11, B11, I11, R13, B13, I13, R15, B15, I15, B19, M10, M12;
}  // namespace book
