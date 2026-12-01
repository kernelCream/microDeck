// TinyDeck Notes: the anti-aliased fonts (notes_fonts.h, VLW), ready to hand to LovyanGFX, and the
// per-character advances the layout measures with (no drawing needed to measure).
#pragma once
#ifndef LGFX_USE_V1
#define LGFX_USE_V1
#endif
#include <LovyanGFX.hpp>
#include "notes_fonts.h"

namespace nfont {

enum Id : uint8_t { SMALL, SMALL_B, LIST, EDIT, BODY, HEAD, TITLE, COUNT };

struct Face {
    lgfx::PointerWrapper data;
    lgfx::VLWfont font;
    int space, ascent, descent;
    uint8_t adv[128];   // ASCII advances (0x20..0x7F), the common case kept fast
    bool ok = false;
};

inline Face &face(int id)
{
    static Face faces[COUNT];
    static const uint8_t *const DATA[COUNT] = {SMALL_VLW, SMALL_B_VLW, LIST_VLW, EDIT_VLW, BODY_VLW, HEAD_VLW, TITLE_VLW};
    static const int SPACE[COUNT] = {SMALL_SPACE, SMALL_B_SPACE, LIST_SPACE, EDIT_SPACE, BODY_SPACE, HEAD_SPACE, TITLE_SPACE};
    static const int ASC[COUNT] = {SMALL_ASCENT, SMALL_B_ASCENT, LIST_ASCENT, EDIT_ASCENT, BODY_ASCENT, HEAD_ASCENT, TITLE_ASCENT};
    static const int DESC[COUNT] = {SMALL_DESCENT, SMALL_B_DESCENT, LIST_DESCENT, EDIT_DESCENT, BODY_DESCENT, HEAD_DESCENT, TITLE_DESCENT};
    Face &f = faces[id];
    if (!f.ok) {
        f.data.set(DATA[id]);
        f.font.loadFont(&f.data);
        f.font.spaceWidth = (uint16_t)SPACE[id];
        f.space = SPACE[id];
        f.ascent = ASC[id];
        f.descent = DESC[id];
        for (int c = 0; c < 128; c++) {
            uint16_t gi;
            f.adv[c] = c == ' ' ? (uint8_t)SPACE[id] : (c > ' ' && f.font.getUnicodeIndex((uint16_t)c, &gi)) ? f.font.gxAdvance[gi] : (uint8_t)SPACE[id];
        }
        f.ok = true;
    }
    return f;
}

inline const lgfx::IFont *get(int id) { return &face(id).font; }
inline int height(int id) { Face &f = face(id); return f.font.yAdvance; }   // the line box LovyanGFX uses (top_left datum)

// one UTF-8 character at s: its code point, and how many bytes it takes
inline uint32_t utf8(const char *s, int n, int *len)
{
    uint8_t c = (uint8_t)s[0];
    if (c < 0x80 || n < 2) { *len = 1; return c; }
    if ((c & 0xE0) == 0xC0) { *len = 2; return (uint32_t)(c & 0x1F) << 6 | (s[1] & 0x3F); }
    if ((c & 0xF0) == 0xE0 && n >= 3) { *len = 3; return (uint32_t)(c & 0x0F) << 12 | (uint32_t)(s[1] & 0x3F) << 6 | (s[2] & 0x3F); }
    if ((c & 0xF8) == 0xF0 && n >= 4) { *len = 4; return '?'; }
    *len = 1;
    return '?';
}

inline int advance(int id, uint32_t cp)
{
    Face &f = face(id);
    if (cp < 128) return f.adv[cp];
    uint16_t gi;
    return cp <= 0xFFFF && f.font.getUnicodeIndex((uint16_t)cp, &gi) ? f.font.gxAdvance[gi] : f.space;
}

// the width of n bytes of text
inline int width(int id, const char *s, int n)
{
    int w = 0;
    for (int i = 0; i < n;) {
        int k;
        uint32_t cp = utf8(s + i, n - i, &k);
        w += advance(id, cp);
        i += k;
    }
    return w;
}

}  // namespace nfont
