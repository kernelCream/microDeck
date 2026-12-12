// The CYD's picture of the editor: what the Cardputer last sent, and how to draw it (band by band).
// Shared so the PC can draw exactly what the CYD will.
#pragma once
#include "code.h"
#include "code_font.h"

#define VM_ITEMS 10
struct VRow { CdRow h; char c[CD_COLS + 2]; uint8_t s[CD_COLS + 2]; };
struct VItem { uint8_t icon; uint32_t bits; char label[52]; char detail[52]; };
struct VModel {
    CdState st;
    char tab[8][24];
    VRow rows[CD_ROWS];
    uint16_t mini_total;
    uint8_t mini[CD_MINI_H][2];
    CdOvl ov;
    char ov_input[64], ov_title[80];
    VItem item[VM_ITEMS];
    // a program's canvas (MODE_CANVAS), 8 bits a pixel, 16 colours
    uint8_t *canvas;
    uint16_t pal[16];
    int16_t cam_x, cam_y;
};

void vm_init(VModel &m, uint8_t *canvas);
// a message from the Cardputer; true when the screen needs drawing again (GX: *flip says a frame is done)
bool vm_apply(VModel &m, uint8_t type, const uint8_t *p, int len, bool *flip);
// rows [y0, y1) of the screen, RGB565 (byte-swapped for the panel if swap)
void vm_band(const VModel &m, uint16_t *out, int y0, int y1, bool swap, uint32_t ms);

// shared layout: the tabs' x positions (n+1 entries) for these names
int tab_layout(const char names[][24], int n, int active, int *x);
int ui_text_w(const char *s, int font);   // font 0 S, 1 M, 2 B

// Where a pop-up sits (both sides use it: the CYD to draw, the Cardputer to read taps)
struct OvlGeom {
    int x, y, w, h;          // the box
    int list_y, rowh, n;     // its list: first row's top, row height, rows
    int row_x, row_w;
};
OvlGeom ovl_geom(const CdOvl &o);
// the confirm box's buttons: button k's x and width (labels: the buttons' names)
void confirm_btn(const OvlGeom &g, const char *const *labels, int n, int k, int *bx, int *bw);
constexpr int CONFIRM_BTN_H = 24;
// the find box's keys (previous, next, close): 22 x 22 each, at the right of its first row
constexpr int FIND_KEY = 22;
inline int find_key_x(const OvlGeom &g, int k) { return g.x + g.w - 3 * FIND_KEY - 4 + k * FIND_KEY; }
