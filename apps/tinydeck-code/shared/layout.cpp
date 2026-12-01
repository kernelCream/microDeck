// What both sides must agree on: where the tabs are (the Cardputer reads taps on them).
#include "view.h"

int ui_text_w(const char *s, int font)
{
    const CFont &fn = font == 0 ? FONT_S : font == 1 ? FONT_M : FONT_B;
    int w = 0;
    for (; *s; s++) {
        int c = (uint8_t)*s;
        w += fn.g[c >= 32 && c < 32 + MONO_N ? c - 32 : '?' - 32].adv;
    }
    return w;
}

int tab_layout(const char names[][24], int n, int active, int *x)
{
    (void)active;
    int at = 0;
    for (int t = 0; t < n; t++) {
        x[t] = at;
        int w = ui_text_w(names[t], 0) + 44;
        if (w < 56) w = 56;
        at += w;
    }
    x[n] = at;
    return at;
}
