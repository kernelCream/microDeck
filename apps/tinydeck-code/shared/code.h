// TinyDeck Code: a small VS Code for the TinyDeck. The Cardputer holds the files, the editor and
// Lua; the CYD is the editor's window (and a program's canvas when one runs). The Cardputer sends
// what each visible line shows (text and one colour style per character), the tabs, the cursor
// and any pop-up; the CYD draws it all and sends back touches.
//
// Frame: A5 43 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define CD_BAUD 2000000
#define CD_MAXPAY 1100

// ---- the CYD's layout (320x240), known to both sides so the Cardputer can read touches
#define CD_W 320
#define CD_H 240
#define CD_TABS_H 22            // the tab bar
#define CD_LH 12                // one line of code
#define CD_ROWS 18              // lines on screen
#define CD_CODE_Y 23            // first code row
#define CD_GUT_W 30             // line numbers
#define CD_TEXT_X 36            // first column of code
#define CD_CW 6                 // one character
#define CD_MINI_X 306           // the minimap
#define CD_MINI_W 14
#define CD_COLS 44              // characters on a line
#define CD_MINI_H (CD_ROWS * CD_LH)
// touch: the tab bar's buttons at its right end (run / stop, the command menu), the tabs to their left
#define CD_BTN_W 34
#define CD_BTN_RUN_X (CD_W - 2 * CD_BTN_W)
#define CD_BTN_MENU_X (CD_W - CD_BTN_W)
#define CD_TABS_W CD_BTN_RUN_X
// a running program's stop key, over its canvas (top right)
#define CD_STOP_X (CD_W - 40)
#define CD_STOP_Y 4
#define CD_STOP_W 36
#define CD_STOP_H 26
// the welcome page's buttons
#define CD_WEL_X 20
#define CD_WEL_Y 98
#define CD_WEL_W 180
#define CD_WEL_H 26
#define CD_WEL_N 4

// ---- colour styles of code (VS Code's Dark Modern / Dark+ theme)
enum : uint8_t {
    ST_TEXT,      // #CCCCCC plain text, operators
    ST_KEYWORD,   // #C586C0 control flow: if then end for while return...
    ST_STORAGE,   // #569CD6 local, function, true false nil, self
    ST_STRING,    // #CE9178
    ST_NUMBER,    // #B5CEA8
    ST_COMMENT,   // #6A9955
    ST_FUNC,      // #DCDCAA function names and calls
    ST_VAR,       // #9CDCFE variables, fields
    ST_TYPE,      // #4EC9B0 modules: string math table scr lcd
    ST_CONST,     // #4FC1FF CONSTANTS
    ST_PUNCT,     // #D4D4D4 brackets ( ) { } [ ]
    ST_ESCAPE,    // #D7BA7D escapes in strings
    ST_INVALID,   // #F44747
    ST_DIM,       // #6E7681 (markdown/text extras)
    ST_HEAD,      // #569CD6 bold headings in .md
    ST_COUNT
};
static const uint32_t ST_RGB[ST_COUNT] = {0xCCCCCC, 0xC586C0, 0x569CD6, 0xCE9178, 0xB5CEA8, 0x6A9955, 0xDCDCAA,
                                          0x9CDCFE, 0x4EC9B0, 0x4FC1FF, 0xD4D4D4, 0xD7BA7D, 0xF44747, 0x6E7681, 0x569CD6};
// the interface (Dark Modern)
#define UI_EDITOR_BG   0x1F1F1F
#define UI_CHROME_BG   0x181818
#define UI_BORDER      0x2B2B2B
#define UI_TAB_INACT   0x181818
#define UI_TAB_ACTIVE  0x1F1F1F
#define UI_ACCENT      0x0078D4
#define UI_TEXT        0xCCCCCC
#define UI_TEXT_DIM    0x9D9D9D
#define UI_LINENO      0x6E7681
#define UI_LINENO_ACT  0xCCCCCC
#define UI_LINE_HI     0x282828
#define UI_SELECTION   0x264F78
#define UI_SEL_INACT   0x3A3D41
#define UI_FIND_MATCH  0x623315
#define UI_GUIDE       0x404040
#define UI_GUIDE_ACT   0x707070
#define UI_WIDGET_BG   0x202020
#define UI_LIST_SEL    0x04395E
#define UI_INPUT_BG    0x313131
#define UI_ERROR       0xF14C4C
#define UI_WARN        0xCCA700
#define UI_MATCH_HL    0x2AAAFF
#define UI_BRACKET     0x888888
#define UI_RUN         0x0078D4

// ---- messages
enum : uint8_t {
    CD_STATE = 0x01,    // CdState, then the tabs: per tab u8 len, name
    CD_ROW = 0x02,      // CdRow, then n chars, then n styles
    CD_MINI = 0x03,     // u16 first, u16 count, then per minimap pixel row: u8 width (0..14), u8 style (0xFF error)
    CD_OVL = 0x04,      // the pop-up: CdOvl, then strings (see below)
    CD_GFX = 0x05,      // a program's drawing commands (GX_*)
    CD_BRIGHT = 0x06,   // u8 backlight
    CD_HELLO = 0x40,    // CYD -> Cardputer: send me everything
    CD_TOUCH = 0x41,    // CYD -> Cardputer: u8 state (1 down, 2 move, 0 up), s16 x, s16 y
    CD_FPS = 0x42,      // CYD -> Cardputer: u8 fps
};

enum : uint8_t { MODE_EDIT = 0, MODE_CANVAS = 1, MODE_WELCOME = 2 };
struct __attribute__((packed)) CdState {
    uint8_t mode;
    uint8_t ntabs, active;
    uint8_t dirty;           // a bit per tab: unsaved
    uint8_t cur_row, cur_col;   // the cursor on screen (0xFF: off screen)
    uint8_t focus;           // 1: the editor has the keyboard (the cursor blinks)
    uint16_t top, total;     // first line shown (0-based), lines in the file
    uint8_t hscroll;
    uint8_t br_row[2], br_col[2];   // a matched pair of brackets (0xFF: none)
    uint8_t errors, warnings;
    uint8_t running;         // a program is running
    uint8_t seq;             // changes with every edit: the CYD redraws
};
enum : uint8_t { RF_CURRENT = 1, RF_ERROR = 2, RF_FOUND = 4, RF_BREAK = 8, RF_RUNLINE = 16 };
struct __attribute__((packed)) CdRow {
    uint8_t row;
    uint16_t lineno;         // 1-based; 0: past the end of the file
    uint8_t flags;
    uint8_t sel0, sel1;      // selected screen columns [sel0, sel1) (sel1 0xFF: to the end of the row; sel0 0xFF: none)
    uint8_t err0, err1;      // a squiggle under these columns (err0 0xFF: none)
    uint8_t find0, find1;    // a search match on this row
    uint8_t indent;          // indent guides: leading spaces (for a blank line, its block's)
    uint8_t n;               // characters that follow (at most CD_COLS + 1)
};
// the pop-up over the editor
enum : uint8_t { OV_NONE, OV_PALETTE, OV_QUICKOPEN, OV_COMPLETE, OV_FIND, OV_GOTO, OV_MESSAGE, OV_CONFIRM, OV_INPUT };
enum : uint8_t { IK_NONE, IK_KEYWORD, IK_FUNC, IK_VAR, IK_MODULE, IK_FILE, IK_FOLDER, IK_COMMAND, IK_SNIPPET, IK_CONST, IK_LUA, IK_MD, IK_TEXT };
struct __attribute__((packed)) CdOvl {
    uint8_t kind;
    uint8_t nitems, sel, first;     // first: the list scrolled to this item
    uint8_t total;                  // items in all (for "3 of 12")
    uint8_t anchor_row, anchor_col; // for completion: where the cursor is
    uint8_t caret;                  // the caret in the input
    // then: u8 len + input, u8 len + title/placeholder, then nitems x (u8 icon, u32 match bits, u8 len + label, u8 len + detail)
};

// ---- a program's drawing (the CYD keeps a 320x240 canvas of 16 colours)
enum : uint8_t {
    GX_CLS = 1,      // c
    GX_PSET,         // x y c (s16 s16 u8)
    GX_LINE,         // x0 y0 x1 y1 c
    GX_RECT,         // x y w h c
    GX_RECTF,        // x y w h c
    GX_CIRC,         // x y r c
    GX_CIRCF,        // x y r c
    GX_TEXT,         // x y c scale u8 len chars
    GX_PAL,          // i r g b: palette entry
    GX_FLIP,         // show it
    GX_TRI,          // x0 y0 x1 y1 x2 y2 c (filled)
    GX_CAMERA,       // dx dy: offset for what follows
};
// a palette of 16 (Sweetie 16, by GrafxKid, CC0), changeable with pal()
static const uint32_t GX_PAL16[16] = {0x1A1C2C, 0x5D275D, 0xB13E53, 0xEF7D57, 0xFFCD75, 0xA7F070, 0x38B764, 0x257179,
                                     0x29366F, 0x3B5DC9, 0x41A6F6, 0x73EFF7, 0xF4F4F4, 0x94B0C2, 0x566C86, 0x333C57};

static inline uint16_t rgb565(uint32_t c) { return (uint16_t)(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)); }

// ---- framing
static inline uint16_t cd_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}
typedef struct { uint8_t buf[3 + CD_MAXPAY + 2]; int state, pos, need; } cd_parser_t;
static inline int cd_feed(cd_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x43 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= CD_MAXPAY ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != cd_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0]; *payload = p->buf + 3; *len = p->need;
            return 1;
    }
}
static inline int cd_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x43; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = cd_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c; out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
