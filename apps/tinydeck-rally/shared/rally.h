// TinyDeck Rally: the link between the chips.
//
// The Cardputer drives the car (physics, sound, the map and the timing screen); the CYD draws the
// stage around it. Both build the same stage from its index (stage.h), so only the car's state
// crosses the wire: ~110 bytes, 60 times a second. No pixels, no terrain.
//
// Frame: A5 52 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define RL_BAUD 2000000

// the car's geometry, for drawing it (the physics uses the same numbers)
#define RL_HP_X 0.78f      // wheel hardpoints, body frame (m)
#define RL_HP_Y (-0.15f)
#define RL_HP_ZF 1.28f
#define RL_HP_ZR (-1.22f)
#define RL_REST 0.34f      // suspension length at rest
#define RL_WHEEL_R 0.31f

enum { CAM_CHASE, CAM_NEAR, CAM_BONNET, CAM_BUMPER, CAM_HELI, CAM_COUNT };

enum {
    RS_RUNNING = 1,     // the clock is going
    RS_BRAKE = 2,       // brake lights
    RS_REVERSE = 4,
    RS_GHOST = 8,       // draw the ghost car (ghost_* fields valid)
    RS_PAUSED = 16,
    RS_MENU = 32,       // in the menus: the CYD shows an attract view of the stage
    RS_FINISHED = 64,
    RS_HEADLIGHTS = 128,
};

typedef struct {
    int16_t comp;       // suspension compression (mm)
    int16_t steer;      // wheel steering (centi-degrees)
    uint16_t spin;      // wheel rotation angle (1/65536 turn)
    uint8_t skid;       // 0..255 sliding (dust, spray, tyre marks)
    uint8_t surf;       // Surface under it
} rl_wheel_t;

typedef struct {
    uint32_t t_ms;            // the Cardputer's clock when this was sent
    uint32_t race_ms;         // the stage clock
    float x, y, z;            // the car's CG (m)
    float vx, vy, vz;         // its velocity (for smooth motion between packets)
    int16_t fwd[3], up[3];    // the body's forward and up axes, x32767
    int16_t angv[3];          // angular velocity (millirad/s), for prediction
    rl_wheel_t w[4];          // FL FR RL RR
    uint16_t rpm;
    uint8_t gear;             // 0 = R, 1 = N, 2.. = 1st..
    uint8_t kmh;
    uint8_t cam;              // CAM_*
    uint8_t flags;            // RS_*
    uint8_t stage;            // the stage index the CYD should be showing
    uint8_t damage;           // 0..255: dents, a cracked windscreen
    uint8_t hit;              // 0..255: a fresh impact (camera shake, sparks)
    uint8_t scrape;           // 0..255: the body on the ground (sparks)
    uint8_t antilag;          // 0..255: exhaust flames
    uint8_t boost;            // 0..255
    float ghost_x, ghost_y, ghost_z;
    int16_t ghost_hdg, ghost_pitch, ghost_roll;   // centi-degrees
    int16_t look;             // the driver looking left/right (degrees)
} rl_state_t;

// ---- messages
enum {
    RL_HELLO = 0x01,      // Cardputer -> CYD: u8 protocol version
    RL_STATE = 0x02,      // rl_state_t
    RL_BANNER = 0x03,     // u8 kind (0 info, 1 good, 2 bad, 3 countdown), u8 tenths of a second shown, text
    RL_NOTE = 0x04,       // u8 count, then count x {s8 dir, u8 grade, u8 flags, u8 distance/4}: the next notes
    RL_STAGE = 0x05,      // u8 stage index: build it (the CYD answers RL_READY)
    RL_REQ = 0x40,        // CYD -> Cardputer: say everything again (after a CYD reset)
    RL_TAP = 0x41,        // CYD -> Cardputer: u8 what (0 next camera, 1 pause)
    RL_FPS = 0x43,        // CYD -> Cardputer: u8 frames a second
    RL_READY = 0x44,      // CYD -> Cardputer: u8 stage index it has built
};
#define RL_PROTO 1

static inline uint16_t rl_crc16(const uint8_t *p, int n, uint16_t c)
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
} rl_parser_t;

static inline int rl_feed(rl_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x52 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= 300 ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != rl_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}

static inline int rl_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x52; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = rl_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
