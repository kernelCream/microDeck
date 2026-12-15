// TinyDeck GPS: what the Cardputer tells the top screen (2 Mbaud on the EXT header's G3/G4).
// Frames: A5 47 type len16 payload crc16 (CRC-16/CCITT over type, len and payload).
#pragma once
#include <stdint.h>
#include <string.h>

#define GL_BAUD 2000000
enum {
    GL_FIX = 0x01,    // GlFix
    GL_SATS = 0x02,   // u8 count, then count x GlSat
    GL_REQ = 0x40,    // top screen -> Cardputer: I'm here, send everything
};
enum { GLS_LOOKING, GLS_TALKING, GLS_FIX };   // no NMEA yet / NMEA but no fix / a fix
enum { GLA_UNKNOWN, GLA_OK, GLA_OPEN, GLA_SHORT };
struct __attribute__((packed)) GlFix {
    uint8_t state, fix_type;            // GLS_*, GSA's 1/2/3
    uint8_t used, inview, heard, best;  // satellites used / in view / with a signal, the best signal (dB)
    uint8_t have_time, hh, mm, ss;
    uint8_t have_date, dd, mo, yy;
    uint8_t pin, antenna;               // the Grove pin it's heard on, GLA_*
    uint8_t have_alt, have_speed;
    uint32_t baud;
    double lat, lon;
    float alt, speed_kmh, course, hdop;
    uint32_t good, bad;                 // sentences
};
struct __attribute__((packed)) GlSat {
    uint8_t sys_used;   // system (0 GPS, 1 BeiDou, 2 GLONASS, 3 Galileo) | 0x80 when the fix uses it
    uint8_t prn;
    int8_t elev;        // degrees
    uint8_t az2;        // azimuth / 2
    int8_t snr;         // dB, -1 not tracked
};
// the rest: local time, the sun, the trip (worked out on the Cardputer, see fun.h)
struct __attribute__((packed)) GlStats {
    uint8_t have_tz;                    // Home's time zone was there
    int16_t tz_min;                     // minutes east of UTC, daylight saving in
    uint8_t have_local, lhh, lmm, lss;  // local time
    uint8_t have_ldate, lwday, ldd, lmo;
    uint16_t lyy;
    uint8_t have_sun, polar;            // polar: no sunrise or sunset today
    int16_t rise_min, set_min;          // local minutes of the day
    float sun_elev, sun_az;             // now, degrees
    uint8_t have_trip;
    float trip_m, top_kmh;
    uint8_t have_start;
    float start_m, start_bearing;       // from the first fix to here
    uint8_t have_alt;
    float alt_lo, alt_hi;
    char grid[7];
    uint8_t have_ttff;
    uint16_t ttff_s;                    // the first fix, seconds after the app started
    float acc_m;                        // about how far off a fix may be (HDOP x the module's 2.5 m)
    uint8_t moving;
    float course;
    uint8_t sys_view[4], sys_used[4];   // per system: GPS, BeiDou, GLONASS, Galileo
};
enum { GL_STATS = 0x03 };
// the compass, ten times a second (compass.h)
struct __attribute__((packed)) GlCompass {
    uint8_t have, src, imu, moving;     // a heading / HS_* / the gyro works / the GPS course steers it now
    uint16_t age_s;                     // since north was set
    uint8_t err;                        // about how far off, degrees
    float heading;
};
enum { GL_COMPASS = 0x04 };
#define GL_MAX_SATS 48
#define GL_MAX_PAYLOAD (1 + GL_MAX_SATS * 5)
static_assert(sizeof(GlStats) <= GL_MAX_PAYLOAD && sizeof(GlFix) <= GL_MAX_PAYLOAD, "a message too big for a frame");

static inline uint16_t gl_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}
struct gl_parser_t { uint8_t buf[3 + GL_MAX_PAYLOAD + 2]; int state, pos, need; };
static inline int gl_feed(gl_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x47 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= GL_MAX_PAYLOAD ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != gl_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0], *payload = p->buf + 3, *len = p->need;
            return 1;
    }
}
// out needs n + 7 bytes
static inline int gl_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5, out[1] = 0x47, out[2] = type, out[3] = (uint8_t)n, out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = gl_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c, out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}
