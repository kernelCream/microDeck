// TinyDeck Keeper: the world, shared by both chips.
// World axes: x east, y up, z north, metres. The island is centred on the origin.
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

// ---------------------------------------------------------------- small vector maths
typedef struct { float x, y, z; } fv3;
static inline fv3 v3(float x, float y, float z) { fv3 r = {x, y, z}; return r; }
static inline fv3 vadd(fv3 a, fv3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline fv3 vsub(fv3 a, fv3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline fv3 vmul(fv3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline float vdot(fv3 a, fv3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline fv3 vcross(fv3 a, fv3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline float vlen(fv3 a) { return sqrtf(vdot(a, a)); }
static inline fv3 vnorm(fv3 a) { float l = vlen(a); return l > 0 ? vmul(a, 1 / l) : a; }

// ---------------------------------------------------------------- the island
#define KP_LIGHT_X (-96.0f)     // the lighthouse, on the north-west cliff top
#define KP_LIGHT_Z (44.0f)
#define KP_LIGHT_H 30.0f        // tower height above the ground (the lamp is near the top)
#define KP_COTTAGE_X (-66.0f)
#define KP_COTTAGE_Z (62.0f)
#define KP_JETTY_X 172.0f       // the jetty on the sandy east cove, running east
#define KP_JETTY_Z 6.0f
#define KP_ISLET_X 560.0f       // a little rocky islet to the south-east
#define KP_ISLET_Z (-420.0f)
#define KP_MAINLAND_X 6200.0f   // the mainland's coast, far to the east (mountains on the horizon)

// ---------------------------------------------------------------- the view's state, 20 times a second
// The Cardputer runs the game (clock, weather, duties, ships, sound); the CYD draws the view from this.
enum { KV_ISLAND, KV_GALLERY, KV_SHORE, KV_COUNT };
enum { KW_CLEAR, KW_FAIR, KW_CLOUDY, KW_FOG, KW_RAIN, KW_STORM, KW_COUNT };
enum { KS_STEAMER, KS_SCHOONER, KS_FISHING, KS_TENDER, KS_COUNT };   // ships
enum { KF_PAUSED = 1, KF_REST = 2, KF_HORN = 4 };

typedef struct {
    float x, z;          // metres
    float hdg;           // degrees, 0 = north (+z), 90 = east
    float speed;         // m per real second, to move it on between packets
    uint8_t kind;        // KS_*
    uint8_t lights;      // navigation lights on
    uint8_t pad[2];
} kp_ship_t;
#define KP_MAXSHIPS 3

typedef struct {
    uint32_t t_ms;              // real milliseconds (waves, clouds, rain)
    float hour;                 // time of day, 0..24
    float hour_rate;            // game hours per real second (the CYD moves the clock on between packets)
    float cam_yaw, cam_pitch;   // degrees: where the keeper looks (view-dependent meaning)
    float wind_dir, wind_kt;    // where the wind comes from (deg), strength
    float cloud, fog, rain;     // 0..1
    float swell;                // 0..1: sea state
    float lens_deg;             // the lens's rotation (the beam's direction)
    float lens_rate;            // degrees per real second (0: the clockwork has run down)
    uint8_t view;               // KV_*
    uint8_t lamp;               // lamp lit (0/1)
    uint8_t day;                // day of the season
    uint8_t flags;              // KF_*
    uint8_t beam;               // 0..255: how bright the light is (a sooty lens is dim)
    uint8_t nships;
    uint8_t pad[2];
    kp_ship_t ships[KP_MAXSHIPS];
} kp_state_t;

// ---------------------------------------------------------------- the link: CYD RXD <- Cardputer G3, TXD -> G4
// Frame: A5 4B | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#define KP_BAUD 2000000
#define KP_BAUD_S3 5000000   // a CYD-S3 (TinyDeck Home says so: NVS "tdk"/"cydkind" = 2)
enum {
    KP_STATE = 0x02,   // kp_state_t
    KP_MSG = 0x03,     // u8 kind (0 info, 1 good, 2 warn), u8 seconds, text: a line at the foot of the view
    KP_REQ = 0x40,     // CYD -> Cardputer: say something (sent while waiting)
    KP_TAP = 0x41,     // CYD -> Cardputer: u8 what (0 next view)
    KP_LOOK = 0x42,    // CYD -> Cardputer: s8 yaw, s8 pitch: a drag, in half degrees
    KP_FPS = 0x43,     // CYD -> Cardputer: u8 frames a second, u16 setup, render (0.1 ms)
};

static inline uint16_t kp_crc16(const uint8_t *p, int n, uint16_t c)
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
} kp_parser_t;

static inline int kp_feed(kp_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x4B ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= 300 ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != kp_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}

static inline int kp_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x4B; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = kp_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
