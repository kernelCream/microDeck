// Made by tools/mkuifont.py from the DejaVu fonts: do not edit.
#pragma once
#include <stdint.h>

// symbols at 0x10..: 10=▸ 11=▾ 12=● 13=✕ 14=↵ 15=⚠ 16=✓ 17=◂ 18=▴ 19=↑ 1A=↓ 1B=← 1C=→ 1D=★ 1E=○ 1F=⌫
#define SYM_RIGHT "\x10"
#define SYM_DOWN "\x11"
#define SYM_DOT "\x12"
#define SYM_X "\x13"
#define SYM_ENTER "\x14"
#define SYM_WARN "\x15"
#define SYM_CHECK "\x16"
#define SYM_LEFT "\x17"
#define SYM_UPT "\x18"
#define SYM_UP "\x19"
#define SYM_DN "\x1A"
#define SYM_LARR "\x1B"
#define SYM_RARR "\x1C"
#define SYM_STAR "\x1D"
#define SYM_RING "\x1E"
#define SYM_BKSP "\x1F"

struct UGlyph { uint16_t off; uint8_t w, h; int8_t xo, yo; uint8_t adv; };
struct UFont { const UGlyph *g; const uint8_t *bits; uint8_t height, ascent; };
static inline int ufont_index(uint8_t c) { return c >= 0x10 ? c - 0x10 : '?' - 0x10; }
extern const UFont UF_S;
extern const UFont UF_B;
extern const UFont UF_M;
extern const UFont UF_T;
extern const UFont UF_I;
extern const UFont UF_R;
extern const UFont UF_C;
