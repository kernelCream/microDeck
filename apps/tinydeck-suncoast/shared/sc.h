// SUNCOAST: the link between the chips.
//
// The Cardputer runs the game (the player, the cars, the people, the camera) and sends the CYD what
// it needs to draw a frame, 60 times a second: the camera, then every car and person near it. The
// city itself is built on both sides from the same tables (city.h), so it never crosses the wire.
//
// Frame: A5 53 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define SC_BAUD 2000000
#define SC_BAUD_S3 5000000   // a CYD-S3 (TinyDeck Home says so: NVS "tdk"/"cydkind" = 2)
#define SC_MAXPAY 1000
#define SC_MAXCAR 16
#define SC_MAXPED 16

// the cars' shapes (the voxel models on the CYD; their sizes for the physics on the Cardputer)
enum : uint8_t { CM_SEDAN, CM_SPORT, CM_PICKUP, CM_VAN, CM_TAXI, CM_CONVERT, CM_COUNT };
struct CarDims { float hw, hl, h; const char *name; float power; };
static const CarDims CAR_DIMS[CM_COUNT] = {
    {0.90f, 2.25f, 1.45f, "Seabreeze sedan", 0.55f},
    {0.94f, 2.15f, 1.15f, "Riptide GT", 1.00f},
    {0.98f, 2.60f, 1.75f, "Mangrove pickup", 0.62f},
    {1.00f, 2.45f, 2.05f, "Heron van", 0.48f},
    {0.90f, 2.25f, 1.45f, "Sun Cab", 0.55f},
    {0.92f, 2.20f, 1.20f, "Flamingo ragtop", 0.80f},
};

enum : uint8_t {
    CF_BRAKE = 1,      // brake lights
    CF_PLAYER = 2,     // the player is driving it
    CF_DRIVER = 4,     // someone sits in it (draw a head)
    CF_STALLED = 8,    // crashed into: hazard lights
    CF_REVERSE = 16,
    CF_HORN = 32,
};
enum : uint8_t { PS_WALK, PS_RUN, PS_STAND, PS_FALL, PS_DOWN, PS_PLAYER = 0x80 };

#pragma pack(push, 1)
struct ScCar {
    uint8_t id, model, color, flags;
    float x, z;
    int16_t y_cm;
    int16_t yaw, pitch, roll;   // centi-degrees (yaw 0 = north, 90 = east)
    int8_t steer;               // front wheels, degrees
    uint8_t spin;               // wheel rotation, 1/256 turn
    uint8_t look;               // the driver's look (see ScPed)
    uint8_t pad;
};
struct ScPed {
    uint8_t id, state;          // PS_*, | PS_PLAYER for the player
    uint16_t look;              // skin 2 bits, hair 3, shirt 4, pants 3, hat 1, build 1
    float x, z;
    int16_t y_cm, yaw;          // yaw centi-degrees
    uint8_t anim;               // the walk cycle, 1/256
    uint8_t lean;               // falling over: 0 upright .. 255 flat
};
struct ScState {
    uint32_t t_ms;
    float eye[3], at[3];
    float fov;                  // the focal length as a fraction of the width
    uint8_t ncar, nped, flags, sun;   // sun: time of day, 0..255 = 0..24 h
    float speed;                // the player's (m/s), for the speed lines
    // then ncar x ScCar, nped x ScPed
};
#pragma pack(pop)

enum : uint8_t {
    SC_HELLO = 0x01,      // Cardputer -> CYD
    SC_STATE = 0x02,      // ScState + cars + people
    SC_TEXT = 0x03,       // u8 kind (0 district card, 1 hint, 2 big message), u8 tenths shown, text
    SC_BRIGHT = 0x04,     // u8 0..255
    SC_REQ = 0x40,        // CYD -> Cardputer: say everything again
    SC_FPS = 0x43,        // CYD -> Cardputer: u8 fps, u8 triangles/32, u16 free KB
    SC_PAD = 0x44,        // CYD -> Cardputer: u8 held (PAD_*), u8 pressed (PADP_*): the touch controls, every 16 ms while touched
};
enum : uint8_t { PAD_FWD = 1, PAD_BACK = 2, PAD_LEFT = 4, PAD_RIGHT = 8, PAD_SPRINT = 16 };
enum : uint8_t { PADP_ACTION = 1, PADP_CAM = 2, PADP_HORN = 4 };

static inline uint16_t sc_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}
struct ScParser {
    uint8_t buf[3 + SC_MAXPAY + 2];
    int state, pos, need;
};
static inline int sc_feed(ScParser *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x53 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= SC_MAXPAY ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != sc_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}
static inline int sc_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x53; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = sc_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
