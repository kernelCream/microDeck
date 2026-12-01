// TinyDeck Aquarium: one tank seen through two windows. The CYD is the upper water column, the
// Cardputer (below it, a little left, with a gap between) shows the floor. World units are tenths of a
// millimetre of real screen, so a fish is the same size on both screens and swims behind the bezel
// from one to the other.
//
// The Cardputer runs the life (every creature, the food, the clock) and sends a snapshot 30 times a
// second; plants, bubbles, plankton and light are computed on both chips from the shared clock and
// the scene seed, so they never need to cross the wire.
//
// Frame: A5 57 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>
#include <stddef.h>

#define AQ_BAUD 2000000
#define AQ_PROTO 1

// ---- the windows (0.1 mm units)
#define AQ_TOP_W 576          // CYD 57.6 x 43.2 mm at the top-left of the world
#define AQ_TOP_H 432
#define AQ_BOT_W 264          // Cardputer 26.4 x 14.85 mm
#define AQ_BOT_H 148
#define AQ_DEF_GAP 200        // gap between the screens
#define AQ_DEF_OFF 80         // the Cardputer's centre is this far left of the CYD's
#define AQ_SURFACE 16         // the water surface, just under the CYD's top edge
#define AQ_TANK_W AQ_TOP_W

static inline int aq_bot_x(int off) { return AQ_TOP_W / 2 - off - AQ_BOT_W / 2; }
static inline int aq_bot_y(int gap) { return AQ_TOP_H + gap; }
// the floor: sand surface height at x (world units), for a given gap (the floor sits low on the Cardputer)
int aq_floor(int gap, float x);

// ---- living things
enum Species : uint8_t {
    SP_NEON, SP_GUPPY_M, SP_GUPPY_F, SP_ANGEL, SP_GOURAMI, SP_CORY, SP_PLECO, SP_SHRIMP, SP_SNAIL,
    SP_NSPECIES
};
enum {   // aq_cr_t.flags
    CF_LEFT = 1,       // facing left (turn animates the change)
    CF_ON_GLASS = 2,   // the pleco/snail clings to the front glass (seen from its belly side: drawn flat)
    CF_EATING = 4,
    CF_SLEEP = 8,
    CF_SCARED = 16,
};

typedef struct {
    uint8_t sp, flags;
    int16_t x, y;       // world units (centre of the body)
    uint8_t z;          // depth 0 near .. 255 far
    int8_t pitch;       // nose up/down, degrees / 2
    int8_t turn;        // -127..127: the body's side-on width while turning (127 = facing right fully)
    uint8_t phase;      // swimming wave phase
    uint8_t beat;       // tail-beat strength 0..255
    uint8_t seed;       // looks: colour variant, size
} aq_cr_t;             // 12 bytes

typedef struct { int16_t x, y; } aq_food_t;

#define AQ_MAX_CR 64
#define AQ_MAX_FOOD 40

enum {   // aq_state_t.flags
    AF_FIT = 1,        // fitting the screens: draw the guide
    AF_INFO = 2,
};

typedef struct {
    uint32_t t_ms;      // the tank's clock (shared animation time)
    uint32_t seed;      // the scene
    int16_t gap, off;   // where the Cardputer's window is
    uint16_t daytime;   // 0..65535 over 24 h
    uint8_t light;      // 0..255 how bright the tank lights are
    uint8_t flags;
    uint8_t ncr, nfood;
    uint8_t ripple;     // a tap on the glass: 0..255 fading
    uint8_t pad;
    int16_t tap_x, tap_y;
    aq_cr_t cr[AQ_MAX_CR];
    aq_food_t food[AQ_MAX_FOOD];
} aq_state_t;
#define AQ_HDR ((int)offsetof(aq_state_t, cr))

enum {
    AQ_STATE = 0x01,    // the packed snapshot (Cardputer -> CYD)
    AQ_BRIGHT = 0x04,   // u8 backlight
    AQ_REQ = 0x40,      // CYD -> Cardputer: hello / say everything
    AQ_TOUCH = 0x41,    // CYD -> Cardputer: u8 down, u16 x, u16 y (CYD pixels)
    AQ_FPS = 0x43,      // CYD -> Cardputer: u8 fps, u8 ms render
};

#define AQ_MAXPAY 1200

static inline uint16_t aq_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}
typedef struct { uint8_t buf[3 + AQ_MAXPAY + 2]; int state, pos, need; } aq_parser_t;
static inline int aq_feed(aq_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x57 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= AQ_MAXPAY ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != aq_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0]; *payload = p->buf + 3; *len = p->need;
            return 1;
    }
}
static inline int aq_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x57; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = aq_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c; out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
static inline int aq_pack(const aq_state_t *s, uint8_t *out)
{
    int n = AQ_HDR;
    memcpy(out, s, n);
    memcpy(out + n, s->cr, s->ncr * sizeof(aq_cr_t)); n += s->ncr * sizeof(aq_cr_t);
    memcpy(out + n, s->food, s->nfood * sizeof(aq_food_t)); n += s->nfood * sizeof(aq_food_t);
    return n;
}
static inline int aq_unpack(aq_state_t *s, const uint8_t *in, int len)
{
    if (len < AQ_HDR) return 0;
    aq_state_t h;
    memcpy(&h, in, AQ_HDR);
    if (h.ncr > AQ_MAX_CR || h.nfood > AQ_MAX_FOOD) return 0;
    if (len < AQ_HDR + h.ncr * (int)sizeof(aq_cr_t) + h.nfood * (int)sizeof(aq_food_t)) return 0;
    memcpy(s, &h, AQ_HDR);
    int n = AQ_HDR;
    memcpy(s->cr, in + n, s->ncr * sizeof(aq_cr_t)); n += s->ncr * sizeof(aq_cr_t);
    memcpy(s->food, in + n, s->nfood * sizeof(aq_food_t));
    return 1;
}
