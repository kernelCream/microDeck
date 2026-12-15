// TinyDeck Notes: the link between the chips (Cardputer G3/G4 <-> CYD UART0, 2 Mbaud).
//
// The Cardputer holds the notes (the SD card), the keys and the editor; the CYD shows the note that is
// open, or picked in the list, laid out in big type. The note's text crosses whole whenever it changes
// (in pieces), with a small state message beside it; the CYD sends back taps on checkboxes and swipes.
// The list of notes crosses too (a row a frame, again whenever it changes), so the CYD can show it to
// tap; what a tap asks of the Cardputer goes back as NL_DO.
//
// Frame: A5 4E | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define NL_BAUD 2000000
#define NL_MAX 420          // largest payload
#define NOTE_MAX 12000      // largest note, bytes

enum : uint8_t {
    // Cardputer -> CYD
    NL_STATE = 0x01,        // NState
    NL_TEXT_BEGIN = 0x02,   // u16 rev, u16 len: a note's text follows
    NL_TEXT_DATA = 0x03,    // u16 rev, u16 offset, bytes
    NL_LIST_BEGIN = 0x04,   // u16 list rev, u16 count: the list of notes follows
    NL_LIST_ROW = 0x05,     // u16 list rev, u16 i, u32 mtime, u8 pinned, u8 n, title, u8 n, snippet
    // CYD -> Cardputer
    NL_REQ = 0x40,          // say everything again (the CYD started, or lost a piece)
    NL_TOGGLE = 0x41,       // u16 rev, u16 offset of the line: tick or untick its box
    NL_SWIPE = 0x42,        // i8 direction: the next (+1) or previous (-1) note
    NL_TOUCHED = 0x43,      // the screen was touched (wakes the Cardputer's screen)
    NL_DO = 0x44,           // u8 DO_, then its arguments: what a tap asks
};

// what a tap on the CYD asks (NL_DO); "index" is the list's, 1 = the first note (0 is the Cardputer's "New note")
enum : uint8_t {
    DO_OPEN,                // u16 index: show this note
    DO_NEW,                 // write a new note
    DO_EDIT,                // u16 index, u16 rev, u16 offset: write in the note on show, the cursor there
    DO_CURSOR,              // u16 rev, u16 offset: the cursor there (writing)
    DO_DONE,                // done writing: back to the list (the note stays on show)
    DO_PIN,                 // pin or unpin the note on show
    DO_DELETE,              // delete the note on show (asks first: NM_CONFIRM)
    DO_CONFIRM,             // u8 yes: the answer
    DO_STYLE,               // u8 ntext kind (K_TEXT, K_TODO, K_BULLET, K_HEAD): the cursor's line becomes that
};

enum : uint8_t { NM_LIST, NM_EDIT, NM_CONFIRM, NM_NOSD };

struct NState {
    uint8_t mode;           // NM_
    uint8_t flags;          // NS_
    uint16_t rev;           // the text this goes with
    uint16_t cursor;        // byte offset (edit mode)
    uint16_t index, count;  // which note, of how many (index 0: a new note)
    uint16_t words;
    uint32_t now;           // local time, seconds (0: the clock isn't set)
    uint32_t mtime;         // the note's last change, local time (0: not saved yet)
    int8_t battery;         // %, -1 unknown
    uint8_t bright;         // the CYD's backlight 0..255
    uint16_t lrev;          // the list this goes with (NL_LIST_BEGIN)
};
enum : uint8_t { NS_PINNED = 1, NS_SAVED = 2, NS_CHARGING = 4, NS_ACTIVE = 8 };   // ACTIVE: keys lately (the CYD shows its key hints)

static inline uint16_t nl_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

typedef struct {
    uint8_t buf[3 + NL_MAX + 2];
    int state, pos, need;
    uint32_t errors;
} nl_parser_t;

static inline int nl_feed(nl_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x4E ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= NL_MAX ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != nl_crc16(p->buf, 3 + p->need, 0xFFFF)) { p->errors++; return 0; }
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}

static inline int nl_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x4E; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = nl_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
