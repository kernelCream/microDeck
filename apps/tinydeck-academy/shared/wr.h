// TinyDeck Academy (on TinyDeck Writer's engine): the Cardputer holds the page, its layout and the
// pack on the card; the CYD is the page: the Cardputer sends it what to draw (a display list of
// rectangles, runs of text in the document fonts and pictures, already placed), the CYD draws it with
// real outline fonts, asks for the pictures it lacks and sends back touches.
//
// Frame: A5 57 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define WR_BAUD 2000000
#define WR_BAUD_S3 5000000   // a CYD-S3 (TinyDeck Home says so: NVS "tdk"/"cydkind" = 2)
#define WR_MAXPAY 1100
#define WR_LIST_MAX 24000        // the biggest display list the CYD takes

#define WR_W 320
#define WR_H 240

// ---- messages
enum : uint8_t {
    W_BEGIN = 0x01,     // u16 seq, u16 background (RGB565): a new picture starts
    W_ITEMS = 0x02,     // the next bytes of the display list
    W_END = 0x03,       // u16 seq, u32 bytes: the picture is complete, show it
    W_CURSOR = 0x04,    // i16 x, y, h, u8 w, u16 colour, u8 on (the CYD blinks it)
    W_BRIGHT = 0x05,    // u8 0..255
    W_PING = 0x06,      // nothing: the Cardputer is there (twice a second)
    W_IMG_DATA = 0x07,  // u32 id, u32 total, u32 offset, bytes: a piece of a picture (total 0: there is none)
    W_HELLO = 0x40,     // CYD -> Cardputer: (re)started, send everything
    W_TOUCH = 0x41,     // CYD -> Cardputer: u8 state (0 up, 1 down, 2 held), i16 x, i16 y
    W_FPS = 0x42,       // CYD -> Cardputer: u8 pictures per second
    W_NEED = 0x43,      // CYD -> Cardputer: a picture arrived broken, send it again
    W_IMG_NEED = 0x44,  // CYD -> Cardputer: u32 id ...: send these pictures
};

// ---- display list items (little-endian, packed)
enum : uint8_t {
    IT_RECT = 1,        // i16 x, y, w, h, u16 colour
    IT_TEXT = 2,        // i16 x (1/4 px), i16 baseline y, u8 face, u16 size (1/16 px), u16 colour, u8 flags,
                        // i16 extra per space (1/16 px), u8 n, n bytes (Windows-1252)
    IT_WAVE = 3,        // i16 x, y, w, u16 colour: a spelling squiggle
    IT_DASH = 4,        // i16 x, y, w, u16 colour: a dashed line
    IT_FRAME = 5,       // i16 x, y, w, h, u16 colour: a 1 px outline
    IT_SHADE = 6,       // i16 x, y, w, h, u16 colour, u8 alpha (0..255): a see-through rectangle
    IT_IMAGE = 7,       // i16 x, y, w, h, u32 picture id, u16 colour (a mask's ink): a picture (see IMG_*)
};
enum : uint8_t { TF_UNDER = 1, TF_STRIKE = 2, TF_DUNDER = 4, TF_BOLDER = 8 };

// faces: family * 4 + style (0 regular, 1 bold, 2 italic, 3 bold italic)
enum : uint8_t { FAM_SERIF = 0, FAM_SANS = 1, FAM_MONO = 2, FAM_COUNT = 3 };
static inline int face_of(int fam, bool bold, bool italic) { return fam * 4 + (bold ? 1 : 0) + (italic ? 2 : 0); }
static const char *const FAM_NAME[FAM_COUNT] = {"Liberation Serif", "Liberation Sans", "Liberation Mono"};

// ---- colours of the page area (LibreOffice's Colibre / light look)
#define C_APPBG    0xD9DCE0   // around the pages
#define C_PAGE     0xFFFFFF
#define C_SHADOW   0xA9AEB5
#define C_BOUNDS   0xC0C0C0   // text boundaries
#define C_SEL      0x99C1EE   // selection (drawn under the text)
#define C_CURSOR   0x000000
#define C_MARK     0x2A7FD4   // formatting marks
#define C_FIELD    0xE0E0E0   // field shading
#define C_SPELL    0xE01B24
#define C_FIND     0xCFE0F7   // (Wiki: the chosen link)
#define C_RULER    0xF3F3F3
#define C_RULERTX  0x5A5A5A
#define C_TABLE    0xA2A9B1

static inline uint16_t rgb565(uint32_t c) { return (uint16_t)(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)); }

// ---- pictures (as kept in the pack's images.bin and sent with W_IMG_DATA):
//   u16 w, u16 h, u8 kind, u8 colours - 1 (IMG_PAL), [colours x u16 RGB565 (IMG_PAL)], then raw deflate of
//   IMG_PAL: w*h colour indices        IMG_MASK: rows of (w+1)/2 bytes, 4-bit coverage, high nibble first
//   (a mask is drawn in the item's colour: formulas, words in other scripts)
enum : uint8_t { IMG_PAL = 0, IMG_MASK = 1 };
#define IMG_HEAD 6

// ---- the frame
static inline uint16_t wr_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}
typedef struct { uint8_t buf[3 + WR_MAXPAY + 2]; int state, pos, need; } wr_parser_t;
static inline int wr_feed(wr_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x57 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= WR_MAXPAY ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != wr_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0]; *payload = p->buf + 3; *len = p->need;
            return 1;
    }
}
static inline int wr_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x57; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = wr_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c; out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}

// ---- Windows-1252, the document's characters (and 0x01/0x02: the page number / page count fields)
static const uint16_t CP1252_HI[32] = {0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
                                       0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178};
static inline uint32_t cp_to_uni(uint8_t b) { return b >= 0x80 && b < 0xA0 ? (CP1252_HI[b - 0x80] ? CP1252_HI[b - 0x80] : '?') : b; }
static inline uint8_t uni_to_cp(uint32_t u)
{
    if (u < 0x80 || (u >= 0xA0 && u < 0x100)) return (uint8_t)u;
    for (int i = 0; i < 32; i++) if (CP1252_HI[i] == u) return (uint8_t)(0x80 + i);
    switch (u) {
        case 0x2010: case 0x2011: case 0x2012: case 0x2212: return '-';
        case 0x2015: return 0x97;
        case 0x00A0: return 0xA0;
        case 0x2023: case 0x25CF: case 0x25E6: case 0x25AA: case 0x25A0: case 0x2043: return 0x95;
        case 0x201B: return 0x91;
        case 0x201F: return 0x93;
        case 0x2032: return '\'';
        case 0x2033: return '"';
        case 0x2044: return '/';
        case 0x2028: return '\n';
    }
    return '?';
}
// UTF-8 <-> Windows-1252
#include <string>
static inline std::string utf8_to_cp(const char *s, size_t n)
{
    std::string o;
    o.reserve(n);
    for (size_t i = 0; i < n;) {
        uint8_t c = (uint8_t)s[i];
        uint32_t u;
        int k;
        if (c < 0x80) { u = c; k = 1; }
        else if ((c & 0xE0) == 0xC0) { u = c & 0x1F; k = 2; }
        else if ((c & 0xF0) == 0xE0) { u = c & 0x0F; k = 3; }
        else if ((c & 0xF8) == 0xF0) { u = c & 0x07; k = 4; }
        else { o += '?'; i++; continue; }
        if (i + k > n) break;
        for (int j = 1; j < k; j++) u = u << 6 | ((uint8_t)s[i + j] & 0x3F);
        i += k;
        if (u == 0xFEFF) continue;
        o += (char)uni_to_cp(u);
    }
    return o;
}
static inline void cp_to_utf8(uint8_t b, std::string &o)
{
    uint32_t u = cp_to_uni(b);
    if (u < 0x80) o += (char)u;
    else if (u < 0x800) { o += (char)(0xC0 | u >> 6); o += (char)(0x80 | (u & 63)); }
    else { o += (char)(0xE0 | u >> 12); o += (char)(0x80 | ((u >> 6) & 63)); o += (char)(0x80 | (u & 63)); }
}
