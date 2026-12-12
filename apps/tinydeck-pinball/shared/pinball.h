// TinyDeck Pinball: the link between the two halves of the machine.
//
// The Cardputer runs the table: physics (2000 steps a second), the flippers, the rules, the sound and
// the lower screen. The CYD (CYD-S3) draws the upper playfield, its lamps and the score display from what it
// is told: the balls 500 times a second (it moves them on to the moment it draws them), the lamps 60 times a
// second, the display when it changes. It sends back the fingers on its screen.
//
// The two screens are one table at their real sizes and places (as in Rollaway): the ball leaves the upper
// screen through the gate (PB_GATE_L..R, straight above the Cardputer screen), goes on under the bezel for
// the real gap, and comes out on the Cardputer screen right below where it went in.
// Frame: A5 50 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload), 2 Mbaud.
#pragma once
#include <stdint.h>
#include <string.h>
#include "table_geo.h"

#define PB_BAUD 2000000
#define PB_MAXBALLS 4

enum {
    PB_BALLS = 0x02,   // pb_balls_t
    PB_LAMPS = 0x03,   // pb_lamps_t
    PB_DMD = 0x04,     // pb_dmd_t
    PB_POP = 0x05,     // pb_pop_t: a score that floats up from where it was made
    PB_REQ = 0x40,     // CYD -> Cardputer: I'm here, send everything
    PB_TOUCH = 0x41,   // CYD -> Cardputer: pb_touch_t, when the fingers change (and every 20 ms while down)
    PB_FPS = 0x43,     // CYD -> Cardputer: u8 frames a second, u16 rects a frame, u16 us a frame
};

typedef struct {
    uint8_t n;         // fingers down (0..2)
    uint8_t pad;
    int16_t x[2], y[2];   // the upper screen's pixels
} pb_touch_t;

typedef struct {
    int16_t x, y;      // 1/8 unit
    int16_t vx, vy;    // units a second
} pb_ball_t;

typedef struct {
    uint32_t t_us;     // when (Cardputer clock), to move the balls on to the moment they are drawn
    uint8_t n;
    uint8_t flags;     // PBF_*
    uint16_t plunger;  // 0..1000: how far the plunger is drawn back
    uint16_t spinner;  // the spinner's angle, 0..65535 = one turn
    uint16_t pad;
    pb_ball_t b[PB_MAXBALLS];
} pb_balls_t;
enum { PBF_SHAKE = 1, PBF_TILT = 2, PBF_ATTRACT = 4 };

typedef struct {
    uint8_t level[LAMP_COUNT];   // 0..15
    uint8_t gi;                  // general illumination 0..15 (dims on tilt and drain)
} pb_lamps_t;

enum { DMD_SCORE, DMD_TEXT, DMD_BLINK, DMD_TWO, DMD_BIG };   // TEXT/BLINK: one big line, or two small with sub
typedef struct {
    uint32_t score;
    uint8_t ball, balls, mode, frame;   // frame: bumps when the text changes (restarts its effect)
    char text[28];
    char sub[28];
} pb_dmd_t;

typedef struct {
    int16_t x, y;      // world units (upper table)
    int32_t value;
    uint8_t color;     // 0 white, 1 gold, 2 cyan, 3 pink
    uint8_t pad[3];
} pb_pop_t;

static inline uint16_t pb_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

typedef struct {
    uint8_t buf[3 + 300 + 2];
    int state, pos, need;
} pb_parser_t;

static inline int pb_feed(pb_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x50 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= 300 ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != pb_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}

static inline int pb_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x50; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = pb_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
