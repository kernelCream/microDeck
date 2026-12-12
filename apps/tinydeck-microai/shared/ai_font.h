// MicroAI: the anti-aliased fonts (ai_fonts.h, VLW) handed to LovyanGFX, and the per-character advances
// the layout measures with (no drawing needed to measure).
#pragma once
#ifndef LGFX_USE_V1
#define LGFX_USE_V1
#endif
#include <LovyanGFX.hpp>
#include "ai_fonts.h"

namespace afont {

enum Id : uint8_t { SMALL, SMALL_B, SMALL_I, MONO_S, HEAD_S, BODY, BODY_B, BODY_I, MONO, H2, H1, COUNT };

struct Face {
    lgfx::PointerWrapper data;
    lgfx::VLWfont font;
    int space, ascent, descent;
    uint8_t adv[128];   // ASCII advances, the common case kept fast
    bool ok = false;
};

inline Face &face(int id)
{
    static Face faces[COUNT];
    static const uint8_t *const DATA[COUNT] = {SMALL_VLW, SMALL_B_VLW, SMALL_I_VLW, MONO_S_VLW, HEAD_S_VLW, BODY_VLW,
                                               BODY_B_VLW, BODY_I_VLW, MONO_VLW, H2_VLW, H1_VLW};
    static const int SPACE[COUNT] = {SMALL_SPACE, SMALL_B_SPACE, SMALL_I_SPACE, MONO_S_SPACE, HEAD_S_SPACE, BODY_SPACE,
                                     BODY_B_SPACE, BODY_I_SPACE, MONO_SPACE, H2_SPACE, H1_SPACE};
    static const int ASC[COUNT] = {SMALL_ASCENT, SMALL_B_ASCENT, SMALL_I_ASCENT, MONO_S_ASCENT, HEAD_S_ASCENT, BODY_ASCENT,
                                   BODY_B_ASCENT, BODY_I_ASCENT, MONO_ASCENT, H2_ASCENT, H1_ASCENT};
    static const int DESC[COUNT] = {SMALL_DESCENT, SMALL_B_DESCENT, SMALL_I_DESCENT, MONO_S_DESCENT, HEAD_S_DESCENT, BODY_DESCENT,
                                    BODY_B_DESCENT, BODY_I_DESCENT, MONO_DESCENT, H2_DESCENT, H1_DESCENT};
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
