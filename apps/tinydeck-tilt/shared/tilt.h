// TILT WORLDS: a marble labyrinth across the TinyDeck's two screens. The Cardputer holds the
// accelerometer, runs the physics and the sound, and draws its own board; the CYD draws the main
// board from what the Cardputer sends 60 times a second.
//
// Frame: A5 54 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define TL_BAUD 2000000
#define TL_MAXPAY 256

// ---- the two boards: 16-pixel tiles
#define TILE 16
#define TOP_W 20          // the CYD: 20 x 14 tiles under a 16-pixel bar
#define TOP_H 14
#define TOP_Y0 16
#define BOT_W 15          // the Cardputer: 15 x 8 tiles
#define BOT_H 8
#define BOT_Y0 4
#define BALL_R 5.5f

// ---- tiles
enum : uint8_t {
    T_FLOOR = 0, T_WALL, T_HOLE, T_ICE, T_SAND, T_BUMPER, T_GATE, T_SWITCH,
    T_CONV_R, T_CONV_L, T_CONV_U, T_CONV_D, T_GEM, T_START, T_GOAL, T_PORTAL_A, T_PORTAL_B,
};

// ---- what the CYD needs, 60 times a second
enum : uint8_t { MODE_TITLE, MODE_SELECT, MODE_READY, MODE_PLAY, MODE_PAUSE, MODE_WON, MODE_FALL };
struct __attribute__((packed)) TlState {
    uint8_t mode, level;
    uint8_t screen;              // which board the marble is on (0 the CYD, 1 the Cardputer, 2 between)
    uint8_t flags;               // 1 goal open, 2 gates open, 4 marble visible
    int16_t x, y;                // the marble, 1/16 pixel, on its board
    int8_t tx, ty;               // the tilt, -100..100 (walls lean with it)
    uint8_t fall;                // 0..255: sinking into a hole / spinning into the goal
    uint8_t stars;               // the result (MODE_WON)
    uint32_t gems;               // collected, a bit per gem in the level's order
    uint32_t t_ms;               // the level's clock (moving blocks follow it)
    int16_t q[4];                // the marble's orientation (quaternion x 16384): its pattern rolls
    uint8_t ready_count;         // 3 2 1 (MODE_READY)
    uint8_t seq;
};
enum : uint8_t {
    TL_STATE = 0x01,     // TlState
    TL_EVENT = 0x02,     // u8 kind, u8 screen, s16 x, s16 y (pixels), u8 strength: sparks and bursts
    TL_BRIGHT = 0x03,    // u8
    TL_HELLO = 0x40,     // CYD -> Cardputer
    TL_FPS = 0x41,
};
enum : uint8_t { EV_HIT, EV_GEM, EV_FALL, EV_GOAL, EV_PORTAL, EV_BUMP, EV_SWITCH, EV_GOAL_OPEN };

static inline uint16_t tl_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}
typedef struct { uint8_t buf[3 + TL_MAXPAY + 2]; int state, pos, need; } tl_parser_t;
static inline int tl_feed(tl_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x54 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= TL_MAXPAY ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != tl_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0]; *payload = p->buf + 3; *len = p->need;
            return 1;
    }
}
static inline int tl_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x54; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = tl_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c; out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
