// TinyDeck Maps: the link between the chips (Cardputer G3/G4 <-> CYD UART0, 2 Mbaud).
//
// The Cardputer has the SD card: it tells the CYD which map is open (the pack's header), serves the
// tiles it asks for, and passes on the keys (held directions, zoom steps, a place picked in search).
// The CYD holds the view: it moves it (keys, touch, flights to a place), asks for the tiles it lacks,
// and says now and then where it is and what street is under the centre (for the Cardputer's screen).
//
// Frame: A5 4D | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define ML_BAUD 2000000
#define ML_MAX 1100         // largest payload
#define ML_CHUNK 1024       // tile bytes in one frame

enum : uint8_t {
    // Cardputer -> CYD
    ML_PACK = 0x01,         // u32 id, mapfmt::Header, nlevels x mapfmt::Level (id 0: no map open)
    ML_INPUT = 0x02,        // u8 held (MI_ bits): while any are held it comes again every 150 ms
    ML_GOTO = 0x03,         // u32 x, u32 y, u16 zoom x 256, u8 flags (MG_)
    ML_TILE = 0x04,         // u32 pack id, u8 level, u16 tx, u16 ty, u16 size, u16 offset, bytes (size 0: empty)
    ML_SET = 0x05,          // u8 night, u8 backlight, u8 debug (the CYD shows timings and memory)
    ML_ZOOM = 0x06,         // i8 steps, quarter zooms (+ in, - out)
    ML_LIST = 0x07,         // what the Cardputer has open over the map, for touch: u8 kind (LK_), u8 sel, u8 first,
                            // u8 n, u8 flags (LF_), u8 len + header, then n x {u8 len + name, u8 len + detail}
    ML_GPS = 0x08,          // MlGps: the GPS module on the Cardputer's Grove port, about once a second
    ML_FOLLOW = 0x09,       // u8 1: go to where you are and follow (Space, the first fix); 0: stop
    ML_TRAIL = 0x0A,        // MlTrail, then u8 len + name, u8 len + detail, u16 len + description: the trail or camp
                            // shown on its card (id NO_TRAIL: none); its line comes in ML_TRACK frames
    ML_TRACK = 0x0B,        // u32 id, u16 n (all of it), u16 first, then points {u32 x, u32 y}: the shown trail's line
    ML_HIKE = 0x0C,         // MlHike: a hike's numbers, about once a second (state HK_OFF: none)
    // CYD -> Cardputer
    ML_HELLO = 0x40,        // say everything again (the CYD started)
    ML_WANT = 0x41,         // u32 pack id, then up to 8 x {u8 level, u16 tx, u16 ty}, the most wanted first
    ML_VIEW = 0x42,         // u32 x, u32 y, u16 zoom x 256, u8 flags (MV_), u8 len, street, u8 len, hood
    ML_TOUCH = 0x43,        // the screen was touched (wakes the Cardputer's screen)
    ML_ACK = 0x44,          // u32: every byte the CYD has read off the link so far (the tile sender keeps
                            // within ML_WINDOW of it, so a frame being drawn never overflows the CYD's buffer)
    ML_DO = 0x45,           // u8 what (DO_), then its arguments: a touch on the CYD asks the Cardputer
};
#define ML_WINDOW 8192
enum : uint8_t { MI_UP = 1, MI_DOWN = 2, MI_LEFT = 4, MI_RIGHT = 8, MI_FAST = 16 };
enum : uint8_t { MG_PIN = 1, MG_UNPIN = 2, MG_FLY = 4, MG_KEEP_ZOOM = 8, MG_NOMOVE = 16 };   // NOMOVE: only the pin changes
enum : uint8_t { MV_MOVING = 1, MV_LOADING = 2, MV_PIN = 4, MV_FOLLOW = 8 };   // FOLLOW: the map follows you

// where you are (Web Mercator world units, as the map's)
enum : uint8_t { MGS_NONE, MGS_NOFIX, MGS_FIX };   // no module heard / heard, no fix / a fix
struct __attribute__((packed)) MlGps {
    uint8_t state, sats, moving, pad;
    uint32_t x, y;
    uint16_t acc_dm;        // about how far off, decimetres
    uint16_t course_d10;    // degrees x 10, clockwise from north (while moving)
    uint16_t speed_d10;     // km/h x 10
    int16_t alt_m;
};
enum : uint8_t { LK_NONE, LK_CITIES, LK_SEARCH, LK_TRAILS };   // ML_LIST kinds
// ML_LIST flags: there is a map to go back to; a search is running; (trails) the camps are listed, not the
// trails; the distances are from you (else from the map's centre); the pack has no trails.dat
enum : uint8_t { LF_BACK = 1, LF_BUSY = 2, LF_CAMPS = 4, LF_FROM_YOU = 8, LF_NO_TRAILS = 16, LF_MORE = 32 };   // MORE: more after these
enum : uint8_t {
    DO_NIGHT = 1,           // day / night
    DO_SEARCH,              // open the search (typing is on the Cardputer)
    DO_CITIES,              // the cities on the card
    DO_PICK,                // u8 index: in the list open (a city, a search result, a trail)
    DO_BACK,                // close the list (back to the map, back where it was)
    DO_PIN,                 // u32 x, u32 y, u16 zoom x 256: a pin dropped here (a long press)
    DO_UNPIN,               // the pin goes
    DO_TRAILS,              // the trails near here
    DO_TAB,                 // u8 0 trails, 1 camps (in the trails list)
    DO_TRAIL,               // u32 id: a trail's or camp's marker was tapped (its card)
    DO_CLOSE,               // the card goes (and a finished hike's summary)
    DO_START,               // a hike along the trail on the card
    DO_END,                 // the hike ends (its summary shows)
    DO_PAGE,                // u8 1 the trails list's next page, 0 the nearer one
};

// a trail or camp on its card
static const uint32_t NO_TRAIL = 0xFFFFFFFFu;
enum : uint8_t { TS_FIT = 1 };   // MlTrail.show: fit the trail on the map (else leave the map be)
struct __attribute__((packed)) MlTrail {
    uint32_t id;
    uint8_t kind, flags, diff, show;   // mtrails TK_, TF_; 0..3 (255 a camp); TS_
    uint32_t len_m;
    uint16_t est_min, facil;           // one way; what a camp has (mtrails CF_)
    uint8_t surface, dog;
    uint16_t away_m;                   // from you, else from the map's centre (0xFFFF: far)
};

// a hike
enum : uint8_t { HK_OFF, HK_ON, HK_DONE };
enum : uint8_t { HF_OFF_TRAIL = 1, HF_AUTO = 2, HF_LOOP = 4, HF_CLOCK = 8 };   // CLOCK: eta is a time of day
struct __attribute__((packed)) MlHike {
    uint8_t state, flags;
    uint16_t seg;                      // where along its line: the segment, and 0..255 of the way along it
    uint8_t frac, pad;
    uint16_t off_m;                    // how far off the line
    uint32_t id;
    uint32_t total_m, along_m, walked_m;
    uint32_t elapsed_s, moving_s, left_s;
    uint16_t speed_d10, max_d10, pace_d10;   // km/h x 10 (pace: the one the time left is from)
    int16_t alt_m;
    uint16_t up_m, down_m, kcal;
    uint32_t eta;                      // seconds of the local day (HF_CLOCK)
    char name[40];
};

static inline uint16_t ml_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

typedef struct {
    uint8_t buf[3 + ML_MAX + 2];
    int state, pos, need;
    uint32_t errors;
} ml_parser_t;

static inline int ml_feed(ml_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x4D ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= ML_MAX ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != ml_crc16(p->buf, 3 + p->need, 0xFFFF)) { p->errors++; return 0; }
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}

static inline int ml_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x4D; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = ml_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}

static inline void ml_put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void ml_put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static inline uint16_t ml_get16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static inline uint32_t ml_get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
