// MicroKnowledge: the anti-aliased fonts (ai_fonts.h, VLW) handed to LovyanGFX, and the per-character advances
// the layout measures with (no drawing needed to measure).
#pragma once
#ifndef LGFX_USE_V1
#define LGFX_USE_V1
#endif
#include <LovyanGFX.hpp>

namespace afont {

enum Id : uint8_t { SMALL, SMALL_B, SMALL_I, MONO_S, HEAD_S, BODY, BODY_B, BODY_I, MONO, H2, H1, COUNT };

struct Face {
    lgfx::PointerWrapper data;
    lgfx::VLWfont font;
    int space, ascent, descent;
    uint8_t adv[128];   // ASCII advances, the common case kept fast
    bool ok = false;
};

Face &face(int id);   // ai_font.cpp: the font data lives in one place

inline const lgfx::IFont *get(int id) { return &face(id).font; }
inline int height(int id) { return face(id).font.yAdvance; }   // the line box (top_left datum)

// one UTF-8 character at s: its code point, and how many bytes it takes (a cut-off one reads as '?')
inline uint32_t utf8(const char *s, int n, int *len)
{
    uint8_t c = (uint8_t)s[0];
    if (c < 0x80) { *len = 1; return c; }
    if ((c & 0xE0) == 0xC0 && n >= 2) { *len = 2; return (uint32_t)(c & 0x1F) << 6 | (s[1] & 0x3F); }
    if ((c & 0xF0) == 0xE0 && n >= 3) { *len = 3; return (uint32_t)(c & 0x0F) << 12 | (uint32_t)(s[1] & 0x3F) << 6 | (s[2] & 0x3F); }
    if ((c & 0xF8) == 0xF0 && n >= 4) { *len = 4; return 0xFFFD; }   // beyond the fonts (emoji): drawn as nothing
    *len = 1;
    return 0xFFFD;
}

inline bool has(int id, uint32_t cp)
{
    uint16_t gi;
    return cp < 0xFFFF && face(id).font.getUnicodeIndex((uint16_t)cp, &gi);
}

inline int advance(int id, uint32_t cp)
{
    Face &f = face(id);
    if (cp < 128) return f.adv[cp];
    uint16_t gi;
    if (cp <= 0xFFFF && f.font.getUnicodeIndex((uint16_t)cp, &gi)) return f.font.gxAdvance[gi];
    return 0xFFFD == cp ? 0 : f.space;
}

inline int width(int id, const char *s, int n)
{
    int w = 0;
    for (int i = 0; i < n;) {
        int k;
        w += advance(id, utf8(s + i, n - i, &k));
        i += k;
    }
    return w;
}

}  // namespace afont
