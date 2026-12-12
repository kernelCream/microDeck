// The fonts themselves (ai_fonts.h, made by tools/mkfonts.py), kept in this one file.
#include "ai_font.h"
#include "ai_fonts.h"

#ifdef KN_CYD   // the CYD never draws the Cardputer's italic, small code or small headings: they stay out of its flash
#undef SMALL_I_VLW
#undef MONO_S_VLW
#undef HEAD_S_VLW
#define SMALL_I_VLW SMALL_VLW
#define MONO_S_VLW SMALL_VLW
#define HEAD_S_VLW SMALL_B_VLW
#endif

namespace afont {

Face &face(int id)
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

}  // namespace afont
