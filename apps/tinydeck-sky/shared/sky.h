// TinyDeck Sky: a planetarium. The Cardputer knows where and when (Astronomy Engine works out the
// Sun, Moon and planets and the Earth's orientation); the CYD holds the star catalogue and draws the
// sky. Thirty times a second the Cardputer sends what the CYD needs: one rotation matrix (J2000 ->
// the local horizon, precession and nutation included), where the view points, and the solar
// system's bodies. The CYD sends back touches and what was tapped.
//
// Frame: A5 59 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

#define SK_BAUD 2000000
#define SK_BAUD_S3 5000000   // a CYD-S3 (TinyDeck Home says so: NVS "tdk"/"cydkind" = 2)

enum SkBody : uint8_t { SB_SUN, SB_MOON, SB_MERCURY, SB_VENUS, SB_MARS, SB_JUPITER, SB_SATURN, SB_URANUS, SB_NEPTUNE, SB_COUNT };

enum SkKind : uint8_t { SK_NONE, SK_STAR, SK_PLANET, SK_DSO, SK_CON };

enum {   // sk_view_t.flags
    VF_LINES = 1, VF_NAMES = 2, VF_MILKY = 4, VF_GRID = 8, VF_ATMOS = 16, VF_GROUND = 32, VF_NIGHT = 64, VF_DSO = 128,
    VF_ECLIPTIC = 256, VF_CONNAMES = 512, VF_TRACK = 1024,
};

typedef struct {
    uint8_t id, illum;   // SkBody; lit fraction 0..255
    int8_t mag10;
    uint8_t pad;
    float az, alt;       // degrees (refracted)
    float size;          // apparent diameter, degrees
} sk_body_t;

typedef struct {
    uint32_t seq;
    float m[9];          // J2000 equatorial unit vector -> horizon (x north, y west, z up): h_i = sum_j m[3i+j] v_j
    float az, alt, fov;  // view centre and horizontal field of view (degrees)
    uint16_t flags;
    uint8_t sel_kind, nbody;
    uint16_t sel_id;
    uint8_t bright, pad;
    float lat;
    sk_body_t body[SB_COUNT];
} sk_view_t;

enum {
    SK_VIEW = 0x01,      // sk_view_t
    SK_BRIGHT = 0x04,    // u8 backlight
    SK_REQ = 0x40,       // CYD -> Cardputer: hello
    SK_TOUCH = 0x41,     // CYD -> Cardputer: u8 state (1 down, 2 move, 0 up), s16 x, s16 y (CYD pixels)
    SK_PICK = 0x42,      // CYD -> Cardputer: u8 kind, u16 id (what was tapped; kind 0 = nothing)
    SK_FPS = 0x43,       // CYD -> Cardputer: u8 fps, u8 ms
    // the CYD-S3's touch UI (the classic CYD's half doesn't send or need these)
    SK_STATUS = 0x05,    // sk_status_t, twice a second
    SK_INFO = 0x06,      // sk_info_t: what's picked (or tonight), when it changes
    SK_LOOK = 0x44,      // CYD -> Cardputer: sk_look_t, the view the finger moved to
    SK_CMD = 0x45,       // CYD -> Cardputer: u8 cmd (SKC_*), u8 arg, u16 id
    SK_ZOOM = 0x46,      // CYD -> Cardputer: u16 x1000, the field of view times this (two fingers pinching)
};

// the time and place, for the top screen's corner
typedef struct {
    char time[8], date[20], place[24];
    uint8_t gps;         // SKG_*
    uint8_t sats, clock_ok, paused;
    float rate;          // 1 real time, 0 paused, else that many times
    float lat, lon;
    uint8_t gps_place, pad[3];   // the place is the GPS's (not one picked by hand)
} sk_status_t;
enum { SKG_NONE, SKG_LOOKING, SKG_NOFIX, SKG_FIX };   // no module heard / heard, no fix / a fix

typedef struct {
    uint8_t kind, tonight;
    uint16_t id;
    char title[40], sub[48], line[3][48];
} sk_info_t;

typedef struct {
    float az, alt, fov;
    uint8_t untrack, pad[3];   // the finger moved the view: stop following what's picked
} sk_look_t;

enum {
    SKC_FLAG = 1,        // arg: bit of VF_* to flip
    SKC_TIME,            // arg: SKT_*
    SKC_GOTO,            // arg: kind, id: pick it and centre on it (and follow)
    SKC_UNPICK,
    SKC_GPS_PLACE,       // use the GPS's place again
};
enum { SKT_NOW, SKT_PAUSE, SKT_HOUR_BACK, SKT_HOUR_ON, SKT_DAY_BACK, SKT_DAY_ON, SKT_SLOWER, SKT_FASTER };

#define SK_MAXPAY 400

static inline uint16_t sk_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}
typedef struct { uint8_t buf[3 + SK_MAXPAY + 2]; int state, pos, need; } sk_parser_t;
static inline int sk_feed(sk_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x59 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= SK_MAXPAY ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != sk_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0]; *payload = p->buf + 3; *len = p->need;
            return 1;
    }
}
static inline int sk_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x59; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = sk_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c; out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}

// ---- shared sky maths
struct V3 { float x, y, z; };
static inline V3 v3(float x, float y, float z) { V3 r = {x, y, z}; return r; }
static inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 cross(V3 a, V3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline V3 mul(const float *m, V3 v) { return v3(m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z, m[6] * v.x + m[7] * v.y + m[8] * v.z); }
static inline V3 mulT(const float *m, V3 v) { return v3(m[0] * v.x + m[3] * v.y + m[6] * v.z, m[1] * v.x + m[4] * v.y + m[7] * v.z, m[2] * v.x + m[5] * v.y + m[8] * v.z); }
// horizon direction from azimuth (from north through east) and altitude, degrees
static inline V3 hor_dir(float az, float alt)
{
    float a = az * 0.0174532925f, e = alt * 0.0174532925f;
    return v3(cosf(e) * cosf(a), -cosf(e) * sinf(a), sinf(e));
}
static inline void hor_azalt(V3 h, float *az, float *alt)
{
    *alt = asinf(h.z > 1 ? 1 : h.z < -1 ? -1 : h.z) * 57.29578f;
    float a = atan2f(-h.y, h.x) * 57.29578f;
    *az = a < 0 ? a + 360 : a;
}
// J2000 direction from packed RA (u16 turn) and Dec (s16, 16384 = 90 deg)
static inline V3 eq_dir(uint16_t ra, int16_t dec)
{
    float a = ra * (6.2831853f / 65536), d = dec * (1.5707963f / 16384);
    return v3(cosf(d) * cosf(a), cosf(d) * sinf(a), sinf(d));
}
// atmospheric refraction (Saemundsson), degrees to add to a true altitude
static inline float refraction(float alt)
{
    if (alt < -1.5f) return 0;
    float a = alt < -1 ? -1 : alt;
    return 1.02f / tanf((a + 10.3f / (a + 5.11f)) * 0.0174532925f) / 60.0f;
}
