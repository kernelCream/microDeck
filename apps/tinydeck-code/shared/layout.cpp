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

OvlGeom ovl_geom(const CdOvl &o)
{
    OvlGeom g = {};
    int n = o.nitems;
    switch (o.kind) {
        case OV_PALETTE: case OV_QUICKOPEN: case OV_GOTO: case OV_INPUT: {
            const int ih = 18;
            bool extra = o.kind == OV_INPUT || o.kind == OV_GOTO || !n;
            g.w = 288, g.x = (CD_W - g.w) / 2, g.y = 4, g.rowh = 22, g.n = n;   // rows a finger's height
            g.list_y = g.y + 6 + ih + 4 + (extra ? 18 : 0);
            g.h = 8 + ih + (n ? 4 + n * g.rowh : 0) + (extra ? 18 : 0) + 4;
            g.row_x = g.x + 2, g.row_w = g.w - 4;
            break;
        }
        case OV_COMPLETE: {
            g.rowh = 18, g.w = 230, g.n = n, g.h = n * g.rowh + 2;
            g.x = CD_TEXT_X + o.anchor_col * CD_CW - 20;
            if (g.x + g.w > CD_W - 2) g.x = CD_W - 2 - g.w;
            if (g.x < 2) g.x = 2;
            g.y = CD_CODE_Y + (o.anchor_row + 1) * CD_LH + 1;
            if (g.y + g.h > CD_H - 2) g.y = CD_CODE_Y + o.anchor_row * CD_LH - g.h - 1;
            g.list_y = g.y + 1, g.row_x = g.x + 1, g.row_w = g.w - 2;
            break;
        }
        case OV_FIND: {
            bool rep = o.anchor_row == 1 || (o.caret & 0x80);
            g.w = 250, g.h = rep ? 52 : 30, g.x = CD_W - g.w - 6, g.y = CD_TABS_H;
            break;
        }
        case OV_MESSAGE: g.w = 260, g.h = 26 + n * 13, g.x = CD_W - g.w - 6, g.y = CD_H - g.h - 6; break;
        case OV_CONFIRM: g.w = 260, g.h = 84, g.x = (CD_W - g.w) / 2, g.y = 64, g.n = n; break;
        default: break;
    }
    return g;
}

void confirm_btn(const OvlGeom &g, const char *const *labels, int n, int k, int *bx, int *bw)
{
    int x = g.x + g.w - 8;
    for (int i = n - 1; i >= 0; i--) {
        int w = ui_text_w(labels[i], 0) + 26;
        if (w < 64) w = 64;   // a finger's width at least
        x -= w;
        if (i == k) { *bx = x, *bw = w; return; }
        x -= 6;
    }
    *bx = *bw = 0;
}
