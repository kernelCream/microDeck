// MicroAI: the link between the chips (Cardputer G3/G4 <-> CYD UART0, 2 Mbaud).
//
// The Cardputer holds the conversation, the keys and the network; the CYD keeps a copy of the
// conversation and lays it out as formatted text. Messages only ever grow (an answer streams in), so
// the Cardputer sends what the CYD doesn't have yet: a new message, or the bytes past what it sent.
// Anything else (a new chat, a message taken back) changes `rev`, and the whole conversation goes again.
//
// Frame: A5 4D | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define AL_BAUD 2000000
#define AL_MAX 420              // the largest payload
#define AI_TEXT_MAX 30000       // the most conversation either side keeps (older messages go first)
#define AI_MSGS_MAX 64

enum : uint8_t {
    // Cardputer -> CYD
    AL_STATE = 0x01,      // AState
    AL_RESET = 0x02,      // u16 rev: the conversation starts over (empty); its messages follow
    AL_MSG = 0x03,        // u16 rev, u8 index, u8 role (AR_): a new, empty message at `index`
    AL_APPEND = 0x04,     // u16 rev, u8 index, u16 offset, bytes: more of message `index`
    AL_SCROLL = 0x05,     // i16: pixels (+ down); AL_SCROLL_END = to the end (and follow it), AL_SCROLL_TOP
    // CYD -> Cardputer
    AL_REQ = 0x40,        // say everything again (the CYD started, or missed a piece)
    AL_TOUCHED = 0x41,    // the screen was touched (wakes the Cardputer's screen)
    AL_DO = 0x42,         // u8 AD_: a button on the CYD
};
enum : uint8_t { AD_NEW, AD_STOP, AD_AGAIN };   // a new chat, stop the answer, the last question again
// The link runs at 5 Mbaud when the CYD is a CYD-S3 (TinyDeck Home says so: NVS "tdk"/"cydkind" = 2)
#define AL_BAUD_S3 5000000
#define AL_SCROLL_END 0x7FFF
#define AL_SCROLL_TOP (-0x7FFF)

enum : uint8_t { AR_USER, AR_AI, AR_NOTE };   // NOTE: a line from MicroAI itself (an error, "stopped")

// what is happening
enum : uint8_t { AP_OFFLINE, AP_JOINING, AP_READY, AP_SENDING, AP_THINKING, AP_WRITING, AP_ERROR };

struct AState {
    uint8_t phase;          // AP_
    uint8_t flags;          // AF_
    uint16_t rev;           // the conversation this goes with
    uint8_t nmsg;           // how many messages it has
    int8_t battery;         // %, -1 unknown
    uint8_t bright;         // the CYD's backlight 0..255
    uint8_t pad;
    uint32_t now;           // local time, seconds (0: the clock isn't set)
    char model[28];         // "Opus 5.5", "llama3.2 (local)"
    char status[44];        // "Ready", "No Wi-Fi saved", "Rate limited: try again in 20 s"
};
enum : uint8_t { AF_WIFI = 1, AF_CHARGING = 2, AF_LOCAL = 4 };

static inline uint16_t al_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

typedef struct {
    uint8_t buf[3 + AL_MAX + 2];
    int state, pos, need;
    uint32_t errors;
} al_parser_t;

static inline int al_feed(al_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x4D ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= AL_MAX ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != al_crc16(p->buf, 3 + p->need, 0xFFFF)) { p->errors++; return 0; }
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}

static inline int al_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x4D; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = al_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
