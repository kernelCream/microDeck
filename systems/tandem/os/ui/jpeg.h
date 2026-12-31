// Reads our own wallpapers: baseline JPEG, three colours, no subsampling (tools/mkart.py writes them so).
#pragma once
#include <stddef.h>
#include <stdint.h>
namespace jpeg {
// row(y, rgb) gets each row in turn, w * 3 bytes. False when the file is something else, or damaged.
struct Sink { int w, h; void *ctx; void (*row)(void *ctx, int y, const uint8_t *rgb); };
bool read(const uint8_t *p, size_t n, const Sink &to);
}
