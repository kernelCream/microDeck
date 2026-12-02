// The CYD's side: drawing a display list (wr.h) into bands of pixels, with the Liberation outline
// fonts (stb_truetype) and a cache of the glyphs drawn so far.
#pragma once
#include <stdint.h>

namespace rnd {
bool init(const uint8_t *const ttf[12], int cache_bytes);
void set_list(const uint8_t *items, int n, uint16_t bg565);   // the bytes stay the caller's
void set_cursor(int x, int y, int w, int h, uint16_t c565, bool on);
// rows [y0, y1) of the full width into px (RGB565, native order)
void band(uint16_t *px, int y0, int y1);
// a hash per band of BAND rows of what draws there (to redraw only what changed)
const int BAND = 16;
const int NBANDS = 240 / BAND;
void hashes(uint32_t out[NBANDS]);
void cursor_bands(int *b0, int *b1);
float text_width(int face, float size_px, const char *s, int n);   // for the CYD's own labels
// pictures: kept unpacked in a cache of `bytes` (the least recently drawn go first)
void img_budget(int bytes);
bool img_add(uint32_t id, const uint8_t *blob, int n);   // a whole picture as wr.h describes it
void img_fail(uint32_t id);                              // there is none: a grey box from now on
int img_missing(uint32_t *out, int max);                 // pictures the list shows that the cache lacks
bool img_shown(uint32_t id);                             // the current list shows it
void img_trim(int bytes);                                // drop the least recently drawn until bytes more would fit
}
