// MicroKnowledge: the link between the chips (Cardputer G3/G4 <-> CYD UART0, 2 Mbaud).
//
// The Cardputer is the computer: it holds the library, the keys and every decision. The CYD is its big
// screen: it keeps one document (Markdown, up to KL_DOC_MAX bytes) and lays it out, or draws the home
// dashboard. A document goes as KL_DOC (a new, empty one, with its length) then KL_DATA pieces; `rev`
// ties them together, so a piece of an older document is ignored and a gap makes the CYD ask again.
//
// Links in a document are Markdown links whose target is a short key: [Paris](12) or [[Paris]]. The
// CYD lets you pick and tap them and sends the key back (KL_FOLLOW); the Cardputer knows what it means.
//
// Frame: A5 4D | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define KL_BAUD 2000000
#define KL_MAX 420              // the largest payload
#define KL_DOC_MAX 49152        // the longest document the CYD keeps

enum : uint8_t {
    // Cardputer -> CYD
    KL_STATE = 0x01,      // KState
    KL_DOC = 0x02,        // u16 rev, u32 length, u8 view (KV_), u32 anchor (where to open it; 0 the top): a new document
    KL_DATA = 0x03,       // u16 rev, u32 offset, bytes
    KL_CMD = 0x04,        // u8 command (KC_), i32 argument
    KL_HOME = 0x05,       // KHome: the dashboard
    // CYD -> Cardputer
    KL_REQ = 0x40,        // say everything again (the CYD started, or missed a piece)
    KL_TOUCH = 0x41,      // the screen was touched (wakes the Cardputer)
    KL_FOLLOW = 0x42,     // u16 rev, the link's key (bytes): a link was tapped or chosen
    KL_POS = 0x43,        // u16 rev, u32 the first byte on show, u8 percent read, u8 flags (KP_)
    KL_TAP = 0x44,        // i16 x, i16 y: a tap that wasn't on a link
};

// what the CYD shows
enum : uint8_t { KV_HOME, KV_DOC, KV_CARD };

// commands
enum : uint8_t {
    KC_SCROLL = 1,        // pixels (+ down)
    KC_PAGE,              // pages (+ down)
    KC_TOP,
    KC_END,
    KC_ANCHOR,            // a byte in the document: its line to the top
    KC_CURSOR,            // a byte in the document: keep its line in view (a note being written)
    KC_LINK,              // +1 / -1: pick the next / previous link on show
    KC_FOLLOW,            // follow the picked link (the CYD answers KL_FOLLOW)
    KC_UNPICK,            // no link picked
    KC_REPORT,            // say what part is on show (KL_POS), even if it hasn't changed
};
enum : uint8_t { KP_END = 1, KP_PICKED = 2 };   // KL_POS flags: at the end, a link is picked

// the apps, in the home screen's order
enum : uint8_t { KA_HOME, KA_WIKI, KA_NOTES, KA_LEARN, KA_REF, KA_CARDS, KA_COUNT };

struct KState {
    uint8_t view;           // KV_
    uint8_t app;            // KA_: whose page it is
    int8_t battery;         // %, -1 unknown
    uint8_t bright;         // the CYD's backlight 0..255
    uint16_t rev;           // the document it goes with
    uint8_t flags;          // KF_
    uint8_t pad;
    uint32_t now;           // local time, seconds (0: the clock isn't set)
    char title[48];         // the header: where you are ("Simple English Wikipedia", "Notes / Garden")
    char right[24];         // the header's right side ("Part 2 of 3", "12 left")
};
enum : uint8_t { KF_CHARGING = 1, KF_REVEALED = 2 };

struct KTile {
    char stat[30];          // "286,133 articles"
    char sub[30];           // "3 favourites"
    int8_t progress;        // 0..100, -1: none
};
struct KHome {
    uint8_t sel;            // the app picked on the Cardputer (KA_WIKI ..)
    uint8_t pad[3];
    KTile tile[5];
    char cont[64];          // "Continue: Photosynthesis"
    char line[64];          // "12 cards due today"
};

static inline uint16_t kl_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

typedef struct {
    uint8_t buf[3 + KL_MAX + 2];
    int state, pos, need;
    uint32_t errors;
} kl_parser_t;

static inline int kl_feed(kl_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x4D ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= KL_MAX ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != kl_crc16(p->buf, 3 + p->need, 0xFFFF)) { p->errors++; return 0; }
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}

static inline int kl_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x4D; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = kl_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}

static inline void kl_put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static inline uint32_t kl_get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
