// TinyDeck Etsy: the link between the two halves (Cardputer G3 -> CYD RXD, CYD TXD -> Cardputer G4).
// The Cardputer runs the app (Etsy, Instagram, the keys, its own screen) and sends the CYD a "panel":
// whatever deserves the big screen right now (the selected order in full, a tab's dashboard, help...).
// The CYD lays it out at 320x240 and draws it; it only ever asks for a resend.
//
// Frame: A5 45 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define ET_BAUD 2000000
#define ET_MAX 600   // largest payload

enum {
    // Cardputer -> CYD
    ET_BEGIN = 0x10,    // u16 rev, u16 count, u8 right colour, then title \0 sub \0 right \0
    ET_PARA = 0x11,     // u16 rev, u16 index, u8 style, u8 colour, u8 indent, text (not terminated)
    ET_END = 0x12,      // u16 rev: the panel is complete
    ET_SCROLL = 0x13,   // u16 rev, u16 position in thousandths (0xFFFF: not driven, the CYD scrolls by touch)
    ET_STATUS = 0x14,   // EtStatus
    // CYD -> Cardputer
    ET_REQ = 0x40,      // send everything again (sent on start, and when a panel came incomplete)
};

// paragraph styles: the CYD wraps them to its own width
enum {
    ES_BODY = 0,    // text
    ES_HEAD = 1,    // a section's label (small capitals, grey, space above)
    ES_SMALL = 2,   // a note
    ES_BOLD = 3,    // emphasised text
    ES_KV = 4,      // "label\tvalue": label on the left, value on the right
    ES_BIG = 5,     // a big figure
    ES_GAP = 6,     // a little space
    ES_STATE = 7,   // a status line under the title (coloured, bold)
};

// colours by meaning (the CYD maps them to the deck's palette)
enum { EC_TEXT, EC_DIM, EC_FAINT, EC_GOOD, EC_WARN, EC_BAD, EC_INFO, EC_PURPLE, EC_ACCENT, EC_COUNT };

enum { EF_SYNCING = 1, EF_OFFLINE = 2, EF_ERROR = 4, EF_DIMMED = 8, EF_TIME = 16 };
typedef struct {
    uint8_t flags;      // EF_*
    uint8_t battery;    // percent, 255 unknown
    uint8_t hour, minute;
    char where[40];     // left of the status line: "To ship  3", "Order 2 of 5", "Tools"...
} EtStatus;

static inline uint16_t et_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

typedef struct {
    uint8_t buf[3 + ET_MAX + 2];
    int state, pos, need;
} et_parser_t;

// Feed one byte; returns 1 when a whole, good frame has arrived.
static inline int et_feed(et_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x45 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= ET_MAX ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != et_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}

static inline int et_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x45; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = et_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
