// TinyDeck Flight: the world and the link, shared by both chips.
//
// The Cardputer flies the airplane (flight model, engine, sound, instruments); the CYD draws the
// view out of the windshield. 50 times a second the Cardputer sends where the airplane is and how
// it sits (~80 bytes); the CYD renders the world itself. No pixels on the wire.
//
// World axes: x east, y up, z north, in meters. Headings: 0 = north, 90 = east.
// Frame: A5 46 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

#define FL_BAUD 2000000

// ---------------------------------------------------------------- the world
typedef struct {
    const char *ident, *name;
    float x, z;          // runway center
    float hdg;           // heading of the "low" end's direction of travel (e.g. 090 for runway 09/27)
    float len, wid;      // m
    int num_lo, num_hi;  // runway numbers at each end (09, 27)
} fl_runway_t;

static const fl_runway_t FL_RUNWAYS[] = {
    {"KTDK", "TinyDeck Intl", 0.0f, 0.0f, 90.0f, 1500.0f, 30.0f, 9, 27},
    {"KLKF", "Lakeside Field", 7400.0f, 6200.0f, 0.0f, 1000.0f, 23.0f, 36, 18},
};
#define FL_NRUNWAYS (int)(sizeof FL_RUNWAYS / sizeof FL_RUNWAYS[0])

// A lake, a town and some low hills (hills are scenery only: the ground is flat at 0 m for the physics).
typedef struct { float x, z, r; } fl_circle_t;
static const fl_circle_t FL_LAKE = {5200.0f, 5200.0f, 1300.0f};
static const fl_circle_t FL_TOWN = {-2600.0f, 2400.0f, 900.0f};

// Buildings: center x, z, size w (x) d (z) h, color index
typedef struct { float x, z, w, d, h; uint8_t c; } fl_box_t;
static const fl_box_t FL_BOXES[] = {
    // TinyDeck Intl: hangars, terminal, tower
    {-260, 140, 60, 40, 14, 0}, {-180, 140, 40, 36, 12, 1}, {-110, 140, 40, 36, 12, 0},
    {120, 150, 110, 40, 16, 2}, {260, 130, 10, 10, 28, 3}, {260, 130, 16, 16, 6, 4},
    // Lakeside Field
    {7480, 6100, 40, 30, 11, 1}, {7480, 6160, 30, 26, 10, 0},
    // the town
    {-2700, 2300, 40, 40, 24, 5}, {-2620, 2380, 30, 50, 40, 6}, {-2500, 2280, 50, 30, 18, 5},
    {-2780, 2460, 35, 35, 30, 6}, {-2560, 2520, 45, 25, 22, 5}, {-2440, 2420, 30, 30, 55, 7},
    {-2860, 2320, 40, 30, 16, 5}, {-2380, 2560, 40, 40, 20, 6}, {-2680, 2620, 30, 30, 26, 7},
    {-2900, 2560, 35, 45, 18, 5}, {-2520, 2160, 30, 30, 34, 6}, {-2340, 2300, 25, 25, 15, 5},
};
#define FL_NBOXES (int)(sizeof FL_BOXES / sizeof FL_BOXES[0])

// RGB565 building colors
static const uint16_t FL_BOX_COLORS[8] = {0xBDF7, 0x9CD3, 0xDEFB, 0xE71C, 0x5ACB, 0xC618, 0xAD55, 0x8C71};

// ---------------------------------------------------------------- the airplane's state, 50 Hz
enum { VIEW_COCKPIT, VIEW_CHASE, VIEW_TOWER, VIEW_COUNT };
enum {
    FS_GROUND = 1, FS_CRASHED = 2, FS_PAUSED = 4, FS_STALL = 8, FS_BRAKES = 16, FS_HUD = 32, FS_PARK = 64, FS_ENGINE = 128,
};

typedef struct {
    uint32_t t_ms;
    float x, y, z;            // CG position (m)
    float vx, vy, vz;         // velocity (m/s), for smooth motion between packets
    float hdg_deg, pitch_deg, roll_deg;   // attitude: true heading (0 north, clockwise), nose up +, right wing down +
    float ias_kt, alt_ft, vs_fpm, rpm;
    float aileron, elevator, rudder;   // -1..1, for the chase view's control surfaces
    float look_yaw, look_pitch;        // degrees, cockpit view look direction (Fn + arrows)
    uint8_t flaps;            // 0..3 notches (0/10/20/30 degrees)
    uint8_t throttle;         // 0..100
    uint8_t view;
    uint8_t flags;            // FS_*
    uint8_t shake;            // 0..255 ground rumble / stall buffet for the camera
    uint8_t tod;              // time of day: 0 day, 1 sunset, 2 night
    uint8_t reserved[2];      // [0] cockpit zoom x50, [1] weather (0 clear, 1 scattered, 2 broken, 3 overcast)
} fl_state_t;

// ---- messages
enum {
    FL_HELLO = 0x01,
    FL_STATE = 0x02,      // fl_state_t
    FL_MSG = 0x03,        // u8 kind (0 info, 1 good, 2 warn), u8 seconds, text: a banner on the CYD
    FL_TARGET = 0x04,     // f32 x, y, z, u8 kind (0 none, 1 ring, 2 waypoint): something to fly to
    FL_REQ = 0x40,        // CYD -> Cardputer: send everything
    FL_TAP = 0x41,        // CYD -> Cardputer: u8 what (0 next view, 1 pause / menu)
    FL_LOOK = 0x42,       // CYD -> Cardputer: s8 yaw, s8 pitch deltas (drag to look around)
    FL_FPS = 0x43,        // CYD -> Cardputer: u8 frames a second (shown on the engine page, logged)
};

static inline uint16_t fl_crc16(const uint8_t *p, int n, uint16_t c)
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
} fl_parser_t;

static inline int fl_feed(fl_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x46 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= 300 ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != fl_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}

static inline int fl_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x46; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = fl_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}

// ---------------------------------------------------------------- small vector math, both sides
typedef struct { float x, y, z; } fv3;
static inline fv3 v3(float x, float y, float z) { fv3 r = {x, y, z}; return r; }
static inline fv3 vadd(fv3 a, fv3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline fv3 vsub(fv3 a, fv3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline fv3 vmul(fv3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline float vdot(fv3 a, fv3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline fv3 vcross(fv3 a, fv3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline float vlen(fv3 a) { return sqrtf(vdot(a, a)); }

// The airplane's axes in world coordinates (x east, y up, z north) from heading, pitch and roll.
typedef struct { fv3 f, r, u; } fl_basis_t;
static inline fl_basis_t fl_basis(float hdg_deg, float pitch_deg, float roll_deg)
{
    const float d = 3.14159265f / 180.0f;
    float sh = sinf(hdg_deg * d), ch = cosf(hdg_deg * d), sp = sinf(pitch_deg * d), cp = cosf(pitch_deg * d);
    float sr = sinf(roll_deg * d), cr = cosf(roll_deg * d);
    fl_basis_t b;
    b.f = v3(sh * cp, sp, ch * cp);
    fv3 r0 = v3(ch, 0, -sh);
    fv3 u0 = v3(-sh * sp, cp, -ch * sp);
    b.r = vsub(vmul(r0, cr), vmul(u0, sr));   // right wing down for roll > 0
    b.u = vadd(vmul(u0, cr), vmul(r0, sr));
    return b;
}

// Runway helpers: the unit vector along the runway (from the low-number end toward the high end
// is the direction you travel when landing on the low number... e.g. runway 09 heads east).
static inline fv3 fl_rwy_dir(const fl_runway_t *r)
{
    float h = r->hdg * 3.14159265f / 180.0f;
    return v3(sinf(h), 0, cosf(h));
}
