#pragma once
#include "gfx.h"
#include "library.h"
#include <stddef.h>

void fmt_time(char *out, size_t n, uint32_t s);
void fmt_size(char *out, size_t n, uint32_t b);
const char *system_name(const RomInfo &ri);
uint16_t accent_for(const RomInfo &ri);
int wrap(LGFX_Sprite *s, const IFont *f, const char *text, int w, char out[][64], int maxl);
void ellipsize(LGFX_Sprite *s, const IFont *f, const char *in, int w, char *out, size_t n);
bool find_file(const char *dir, const char *base, char *out, size_t n);
bool draw_image_file(LovyanGFX *dst, const char *p, int x, int y, int mw, int mh, int ox, int oy, float sc);
bool image_size(const char *p, int *w, int *h);
