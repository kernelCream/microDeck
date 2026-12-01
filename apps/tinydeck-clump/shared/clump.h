// CLUMP: roll a sticky ball, grow it, swallow the world. The Cardputer holds the keys, the physics,
// the sound and the menus, and sends the CYD the state 60 times a second; the CYD draws the 3D world.
// Both build the same level from the same seed, so only what changes travels.
//
// Frame: A5 4B | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define CL_BAUD 2000000
#define CL_MAXPAY 700

enum : uint8_t { M_TITLE, M_SELECT, M_INTRO, M_PLAY, M_PAUSE, M_RESULT, M_ALBUM };
enum : uint8_t { S_HOME, S_ATT, S_LOOSE, S_REST, S_GONE };

// one object's state. ATT: at p * (R + k) in the clump's frame, q relative to it.
// LOOSE / REST: p is the world centre of its box, q its rotation. HOME / GONE: nothing more.
struct __attribute__((packed)) ObjRec {
    uint16_t id;
    uint8_t st, aux;     // aux: 1 = just picked up (the CYD makes it pop)
    float p[3];          // ATT: the direction it sits in (the clump's frame)
    float k;             // ATT: how far its centre is from the clump's surface (it rides out as it grows)
    int16_t q[4];
};
enum : uint8_t { EV_NONE, EV_PICK, EV_BUMP, EV_CRASH, EV_GOAL, EV_GROW, EV_NEWKIND, EV_DASH, EV_TIME };
struct __attribute__((packed)) ClEvent {
    uint8_t seq, kind;
    uint16_t id;         // the object (EV_PICK, EV_BUMP)
    float x, y, z;       // where
    float k;             // strength / size
};
struct __attribute__((packed)) ClState {
    uint8_t mode, level, run, flags;    // run: new on every (re)start; flags 1 goal reached, 2 dashing, 4 charging, 8 clump visible
    uint32_t t_ms;                      // the level's clock (walkers follow it)
    uint32_t left_ms;                   // time left
    float p[3];                         // the clump's centre
    int16_t q[4];                       // its rotation
    float R;                            // its core radius
    float eye[3], at[3];                // the camera
    float view;                         // the camera's scale (near/far planes, fog)
    float speed;                        // m/s (the pusher's legs)
    float heading;                      // which way the pusher faces (radians)
    float D, goal;                      // size now, the goal (metres)
    uint16_t items;
    uint16_t last_pick;                 // type + 1 of the last thing rolled up (0 none)
    uint8_t stars, result_new;          // results
    uint8_t intro;                      // countdown 3,2,1,0
    uint8_t charge;                     // dash wind-up 0..255
    float shake;                        // camera shake 0..1
    ClEvent ev[4];                      // the last few events (the CYD keeps the ones it hasn't seen)
    uint16_t sup_obj;                   // what the clump stands on (0xFFFF: the floor) ...
    float sup_y;                        // ... how high, and its slope: the shadow goes there
    int8_t sup_n[3];
    uint8_t nrec;
    // then nrec ObjRec
};
#define CL_MAXREC ((CL_MAXPAY - (int)sizeof(ClState)) / (int)sizeof(ObjRec))

enum : uint8_t {
    CL_STATE = 0x01,     // ClState + ObjRec[nrec]
    CL_BRIGHT = 0x03,    // u8
    CL_HELLO = 0x40,     // CYD -> Cardputer
    CL_FPS = 0x41,       // CYD -> Cardputer: u8 fps, u8 tris/32, u16 free heap KB
    CL_DEBUG = 0x42,     // CYD -> Cardputer: u8 reset reason, u8 last step before it, u16 boots, u16 heap KB, u16 tris, u16 patterns
};

static inline uint16_t cl_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}
typedef struct { uint8_t buf[3 + CL_MAXPAY + 2]; int state, pos, need; } cl_parser_t;
static inline int cl_feed(cl_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x4B ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= CL_MAXPAY ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != cl_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0]; *payload = p->buf + 3; *len = p->need;
            return 1;
    }
}
static inline int cl_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x4B; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = cl_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c; out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
