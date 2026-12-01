// Made by tools/mkfont.py from the DejaVu fonts: do not edit.
#pragma once
#include <stdint.h>

#define CF_SYM(i) ((char)(128 + (i)))   // 0=▸ 1=▾ 2=● 3=✕ 4=… 5=↵ 6=⚠ 7=⊗ 8=→ 9=← 10=↑ 11=↓ 12=· 13=│ 14=✓ 15=▶ 16=■

#define MONO_W 6
#define MONO_H 12
#define MONO_N 113
extern const uint8_t MONO[4068];
static inline const uint8_t *mono_cell(int c) { c = (uint8_t)c; int i = c >= 32 && c < 32 + MONO_N ? c - 32 : 0; return MONO + i * (MONO_W * MONO_H / 2); }

struct CGlyph { uint16_t off; uint8_t w, h; int8_t xo, yo; uint8_t adv; };
struct CFont { const CGlyph *g; const uint8_t *bits; uint8_t height, ascent; };
extern const CFont FONT_S;
extern const CFont FONT_M;
extern const CFont FONT_B;
