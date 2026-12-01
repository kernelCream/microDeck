// CURBSIDE: the link between the chips.
//
// The Cardputer runs everything (the keys, the physics, the rules, the sound, its own screen) and sends
// the CYD what it needs to draw a frame, 60 times a second: which level and car (the CYD builds the lot
// from the same code), the car's pose, wheels and lights, the cones, and how the go is going.
//
// Frame: A5 50 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define PK_BAUD 2000000
#define PK_MAXPAY 400

enum : uint8_t {
    PK_STATE = 0x02,      // Cardputer -> CYD: PkState + ncone x PkCone
    PK_BRIGHT = 0x04,     // u8 0..255
    PK_REQ = 0x40,        // CYD -> Cardputer: say everything again
    PK_INFO = 0x43,       // CYD -> Cardputer: u8 fps, u8 frame ms, u16 free KB, u16 bake ms
};

enum : uint8_t {
    PF_BRAKE = 1, PF_REVERSE = 2, PF_HOLD = 4, PF_INBAY = 8, PF_RIGHTWAY = 16, PF_LOCKED = 32, PF_NEWBEST = 64, PF_TITLE = 128,
};

#pragma pack(push, 1)
struct PkCone {
    int16_t x, y;          // cm
    uint8_t a;             // 1/256 turn
    uint8_t down;
};
struct PkState {
    uint8_t level, car, phase, flags;
    uint8_t gear, hold;              // hold 0..255: standing in the bay
    uint16_t t_cs, since_cs;         // the clock; time in this phase (centiseconds)
    float x, y, a;                   // the car
    int8_t wa0, wa1;                 // front wheels, half degrees
    int8_t of, or_;                  // the body on its springs, mm
    uint8_t skid[4];
    uint8_t ncone;
    uint8_t why, stars, curbs, cones;
    uint16_t acc10, time_cs, par_s;  // the result
    uint8_t best_stars;              // the menu: what this level has, and stars still needed (locked)
    uint8_t need_stars;
    uint8_t crash;                   // the impact, 0..255
    uint8_t level_no;                // shown number (1-based)
};
#pragma pack(pop)

static inline uint16_t pk_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}
struct PkParser {
    uint8_t buf[3 + PK_MAXPAY + 2];
    int state, pos, need;
};
static inline int pk_feed(PkParser *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x50 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= PK_MAXPAY ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != pk_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}
static inline int pk_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x50; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = pk_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
