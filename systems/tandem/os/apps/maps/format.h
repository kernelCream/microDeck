// Maps: a city on the card, as microDeck's tools/mkmap.py (apps/tinydeck-maps) writes it. The packs are the ones the older
// Maps app used: nothing on the card has to change.
//
//   /maps/<City>/map.tdm     the vector tiles (this file's format)
//   /maps/<City>/names.dat   the search records       /maps/<City>/words.idx   the word index (sorted)
//   /maps/<City>/info.txt    name=, region=, center=, units=, built=  (for people; the chips read map.tdm)
//   /maps/<City>/trails.dat  the trails and camps (trails.h)
//
// Coordinates: Web Mercator, u32 world units (x: 0 at 180 W, y: 0 at the north edge, 2^32 across).
// A tile at zoom t covers 2^(32-t) units, 4096 tile units across (so a unit is 2^(20-t) world units);
// geometry is clipped to the tile plus a small margin, so tile units run a little outside 0..4095.
// Each level is drawn from its zmin until the next level's: its tiles are then 256 px or more across
// (at most 3 x 2 cover the screen), and a view never pulls in much more map than it shows.
//
// Little-endian throughout. Varints: 7 bits a byte, low first; signed ones zigzagged.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace mapfmt {

static const uint32_t MAGIC = 0x314D4454;   // "TDM1"
static const int MAX_LEVELS = 8;
static const int TILE_UNITS = 4096;
static const uint32_t MAX_TILE = 24576;     // the tool keeps every tile below this

// map.tdm starts with this (64 bytes), then the level table, then each level's tile table, then tiles
struct Header {
    uint32_t magic;
    uint16_t version;      // 1
    uint8_t nlevels;
    uint8_t units;         // 0 metric, 1 imperial
    uint32_t x0, y0, x1, y1;   // what the pack covers, world units
    uint32_t cx, cy;       // where it opens
    uint16_t zoom;         // the zoom it opens at, x 256
    uint16_t pad;
    char name[28];         // "Atlanta" (Latin-1, zero padded)
};
static_assert(sizeof(Header) == 64, "header");

struct Level {             // 16 bytes each, right after the header
    uint8_t t;             // tile zoom
    uint8_t zmin;          // display zoom it starts at
    uint16_t tx0, ty0, nx, ny;   // its tiles: [tx0, tx0 + nx) x [ty0, ty0 + ny)
    uint16_t pad;
    uint32_t table;        // file offset of nx * ny {u32 offset, u32 size} (row by row); size 0: empty
};
static_assert(sizeof(Level) == 16, "level");

// ---------------------------------------------------------------- a tile
//   u8 version (1), u8 flags, u16 nstr, u16 nfeat, u16 reserved
//   nstr strings: u8 length, bytes (Latin-1)
//   nfeat features, in drawing order (areas, then lines, then points; by class within each):
//     u8 cls, u8 fl  [varint name, if FL_NAMED]  varint body length  body
//     body: area   varint rings, each: varint n, n points
//           line   varint n, n points
//           point  1 point
//     points: zigzag varint dx, dy from the one before (the first from 0, 0)
enum : uint8_t { FL_BRIDGE = 1, FL_TUNNEL = 2, FL_NAMED = 4, FL_ONEWAY = 8 };   // bits 4-7: rank (points: 0 is the most important)
inline int rank_of(uint8_t fl) { return fl >> 4; }

enum Cls : uint8_t {
    // areas (filled, even-odd)
    A_INDUSTRIAL = 1, A_COMMERCIAL, A_CAMPUS, A_HOSPITAL, A_AIRPORT, A_CEMETERY, A_GRASS, A_PARK, A_FOREST,
    A_PITCH, A_WATER, A_APRON, A_BUILDING,
    A_LAST = 31,
    // lines
    L_STREAM = 32, L_RIVER, L_RUNWAY, L_PATH, L_SERVICE, L_MINOR, L_RAIL, L_SUBWAY, L_TERTIARY, L_SECONDARY,
    L_PRIMARY, L_LINK, L_TRUNK, L_MOTORWAY,
    L_TRAIL,               // a trail (trails.dat has it): drawn dashed, over the paths
    L_LAST = 63,
    // points (labels)
    P_CITY = 64, P_TOWN, P_SUBURB, P_NEIGHBOURHOOD, P_AIRPORT, P_STATION, P_PARK, P_WATER, P_CAMPUS, P_POI,
    P_TRAIL, P_CAMP,       // where a trail starts, a camp: a marker to tap; after the point, varint: its number in trails.dat
};
inline bool is_area(uint8_t c) { return c >= 1 && c <= A_LAST; }
inline bool is_line(uint8_t c) { return c >= L_STREAM && c <= L_LAST; }
inline bool is_point(uint8_t c) { return c >= P_CITY; }
inline bool is_road(uint8_t c) { return c >= L_PATH && c <= L_MOTORWAY && c != L_RAIL && c != L_SUBWAY; }

// ---------------------------------------------------------------- search
// names.dat: records, one after another:
//   u8 kind, u8 importance, u8 zoom, u8 name length, u32 x, u32 y, u8 detail length, name, detail
// words.idx: 20-byte entries sorted by key, then importance (highest first); every word of every name
enum Kind : uint8_t { K_STREET, K_PLACE, K_PARK, K_WATER, K_POI, K_STATION, K_AIRPORT, K_CAMPUS, K_TRAIL, K_CAMP };   // trails, camps: at where they start
struct Word {
    char key[10];          // the word: lower case, a-z 0-9, zero padded (longer words are cut)
    uint8_t importance;
    uint8_t kind;
    uint16_t cx, cy;       // x >> 16, y >> 16: enough to rank by distance
    uint32_t rec;          // offset in names.dat
};
static_assert(sizeof(Word) == 20, "word");

// ---------------------------------------------------------------- reading
inline uint32_t varint(const uint8_t *&p, const uint8_t *end)
{
    uint32_t v = 0;
    int s = 0;
    while (p < end) {
        uint8_t b = *p++;
        v |= (uint32_t)(b & 0x7F) << s;
        if (!(b & 0x80)) break;
        s += 7;
        if (s > 28) break;
    }
    return v;
}
inline int32_t zigzag(uint32_t v) { return (int32_t)(v >> 1) ^ -(int32_t)(v & 1); }

// A tile, decoded just far enough to walk it: the strings are found once, features on each pass.
struct Tile {
    const uint8_t *data = nullptr;
    uint32_t size = 0;
    uint8_t t = 0;
    uint16_t tx = 0, ty = 0;
    uint16_t nstr = 0, nfeat = 0;
    const uint8_t *feat = nullptr;            // the first feature
    static const int MAX_STR = 600;            // the tool keeps to this
    const uint16_t *str_off = nullptr;        // where each string starts (its length byte), from data
    static uint32_t strings(const uint8_t *d, uint32_t n) { const int k = n < 8 ? 0 : d[2] | d[3] << 8; return (uint32_t)(k < MAX_STR ? k : MAX_STR); }
    bool open(const uint8_t *d, uint32_t n, uint16_t *table)   // table: room for strings() of them
    {
        data = d, size = n, str_off = table, nstr = nfeat = 0;
        if (n < 8 || d[0] != 1) return false;
        nstr = (uint16_t)(d[2] | d[3] << 8);
        nfeat = (uint16_t)(d[4] | d[5] << 8);
        const uint8_t *p = d + 8, *end = d + n;
        for (int i = 0; i < nstr; i++) {
            if (p >= end) return false;
            if (i < MAX_STR) table[i] = (uint16_t)(p - d);
            p += 1 + *p;
        }
        if (nstr > MAX_STR) nstr = MAX_STR;
        feat = p;
        return p <= end;
    }
    // string i: its bytes and length
    const char *str(int i, int *len) const
    {
        if (i < 0 || i >= nstr) { *len = 0; return ""; }
        const uint8_t *p = data + str_off[i];
        *len = *p;
        return (const char *)p + 1;
    }
};

struct Feature {
    uint8_t cls, fl;
    int name;                                 // -1: none
    const uint8_t *body, *end;                // the geometry
};

// walks the features of a tile in order
struct Walker {
    const uint8_t *p, *end;
    int left;
    Walker(const Tile &t) : p(t.feat), end(t.data + t.size), left(t.nfeat) {}
    bool next(Feature &f)
    {
        if (left <= 0 || p + 3 > end) return false;
        left--;
        f.cls = *p++;
        f.fl = *p++;
        f.name = (f.fl & FL_NAMED) ? (int)varint(p, end) : -1;
        uint32_t n = varint(p, end);
        f.body = p;
        f.end = p + n > end ? end : p + n;
        p = f.end;
        return true;
    }
};

// reads the points of a body one after another
struct Points {
    const uint8_t *p, *end;
    int32_t x = 0, y = 0;
    Points(const uint8_t *b, const uint8_t *e) : p(b), end(e) {}
    uint32_t count() { return varint(p, end); }
    void next() { x += zigzag(varint(p, end)); y += zigzag(varint(p, end)); }
};

// ---------------------------------------------------------------- world units, degrees, metres
constexpr double PI = 3.14159265358979323846, WORLD = 4294967296.0;
inline double x_of(double lon) { return (lon + 180) / 360 * WORLD; }
inline double y_of(double lat) { const double s = sin(lat * PI / 180); return (0.5 - log((1 + s) / (1 - s)) / (4 * PI)) * WORLD; }
inline double lat_of(double y) { return atan(sinh(PI * (1 - 2 * y / WORLD))) * 180 / PI; }
inline double lon_of(double x) { return x / WORLD * 360 - 180; }
inline double metres(double y) { return 40075016.686 * cos(lat_of(y) * PI / 180) / WORLD; }   // in one unit, at y
inline double scale_of(double z) { return exp2(z - 24); }                                     // pixels in one unit, at zoom z

}  // namespace mapfmt
