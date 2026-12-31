// The link between the cores: 5 Mbaud, three wires, no handshake lines. Both sides and the PC tests share this file.
//
//   A5 54  type  seq  len(2)  payload  crc16(2)          little-endian; the crc covers type..payload
//
// Nothing here trusts the wire. Requests are answered and asked again; keys repeat their history; pieces of the lower
// screen are acknowledged, and the rows of a lost one are sent again.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace bus {

constexpr int VERSION = 1;
constexpr int BAUD = 5000000;
constexpr size_t MAXP = 4200;              // the longest payload
constexpr size_t CHUNK = 4096;             // file data in one request
constexpr size_t BLIT_MAX = 2048;          // one piece of the lower screen
constexpr int BLIT_AHEAD = 4;              // pieces on their way

enum Type : uint8_t {
    // Core 2 -> Core 1
    T_REQ = 1,       // u16 id, u8 op, ...
    T_BLIT,          // u8 number, then lower.h's encoding
    T_LIGHT,         // u8 percent; for trying things out also u8 refresh (the panel's C6h), u16 pulses a second (0: as measured)
    T_VOLUME,        // u8 percent
    T_TONE,          // u16 hz, u16 ms
    T_PCM,           // u32 position (samples), i16 samples
    T_SENSE,         // u8 what (S_*), what Core 1 should be sending
    T_MON,           // u8 on, u8 channel (0 hops), u16 snap
    T_PING,          // u32 Core 2's clock: there's a computer up here
    // Core 1 -> Core 2
    T_REP = 32,      // u16 id, i32 result, ...
    T_KEYS,          // u64 held, u8 count, u8 history[8] (the newest last; bit 7: down)
    T_STATUS,        // Status
    T_BLIT_OK,       // u8 number, u8 good
    T_PCM_AT,        // u32 played, u32 room
    T_GPS,           // u8 pin, u32 baud, u8 locked, bytes
    T_IMU,           // u32 ms, i16 accel[3] (mg), i16 gyro[3] (0.1 deg/s)
    T_AIR,           // u32 us, i8 rssi, u8 channel, u8 rate, u16 length on the air, bytes
    T_LOG,           // text
    T_REDRAW,        // the lower screen was set up again: all of it, please
    // both ways
    T_GROOVE = 64,   // u8 type, Groove's own payload
};
enum { S_GPS = 1, S_IMU = 2 };

enum Op : uint8_t {
    OP_HELLO = 1, OP_MOUNT, OP_UMOUNT, OP_STATFS, OP_OPEN, OP_CLOSE, OP_READ, OP_WRITE, OP_SYNC, OP_TRUNC, OP_STAT, OP_LIST, OP_MKDIR, OP_UNLINK, OP_RMDIR, OP_RENAME, OP_UTIME,
    OP_PCM_OPEN, OP_PCM_CLOSE, OP_GROOVE, OP_I2C, OP_POWER_OFF, OP_RESTART,
    OP_CLOCK,   // u32 the time, the time zone as TZ has it: files on the card are dated with it. Nothing: asks for Core 1's time (u32), which it kept while Core 2 was off
    OP_TEST,    // u16 how many bytes to answer with, then any (X-Ray fills the wire with them)
    OP_FRACTAL, // fractal::Piece -> a byte for each point (fractal.h): X-Ray has both chips draw one picture
};

#pragma pack(push, 1)
struct Status {
    uint8_t version, batt_pct /* 255 unknown */, flags /* F_* */, cpu;
    uint16_t batt_mv;
    uint32_t free_ram, up_s, bad, mon_seen, mon_drop;
    uint8_t mon_ch, sense;
    char fw[12];
};
struct FStat { uint32_t size, mtime; uint8_t dir; };
#pragma pack(pop)
enum { F_CHARGING = 1, F_CARD = 2, F_GROOVE = 4, F_MON = 8, F_PCM = 16 };

inline uint16_t crc16(const uint8_t *p, size_t n, uint16_t c = 0xFFFF)
{
    static const uint16_t T[16] = {0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7, 0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF};
    while (n--) {
        c = (uint16_t)(c << 4 ^ T[(c >> 12 ^ *p >> 4) & 15]);
        c = (uint16_t)(c << 4 ^ T[(c >> 12 ^ *p++) & 15]);
    }
    return c;
}

// buf needs room for n + 8 bytes with the payload already at buf + 6; returns the frame's length
inline size_t seal(uint8_t *buf, uint8_t type, uint8_t seq, size_t n)
{
    buf[0] = 0xA5, buf[1] = 0x54, buf[2] = type, buf[3] = seq, buf[4] = (uint8_t)n, buf[5] = (uint8_t)(n >> 8);
    const uint16_t c = crc16(buf + 2, n + 4);
    buf[6 + n] = (uint8_t)c, buf[7 + n] = (uint8_t)(c >> 8);
    return n + 8;
}

// Was `then` less than ms ago? Another thread may have written it a moment after `now` was looked up, and the plain
// difference would then be 49 days.
inline bool within(uint32_t now, uint32_t then, uint32_t ms) { return (int32_t)(now - then) < (int32_t)ms; }

// Bytes in, whole frames out. After a bad one it looks for the next start inside what it already has. A damaged length
// would have it wait for bytes that never come: idle(), when the wire has been quiet for a few ms, ends that.
struct Reader {
    uint8_t *buf;              // MAXP + 8 bytes
    size_t n = 0;
    uint32_t bad = 0;
    explicit Reader(uint8_t *b) : buf(b) {}
    template <class F> void feed(const uint8_t *p, size_t len, F got)
    {
        while (len) {
            const size_t k = len < MAXP + 8 - n ? len : MAXP + 8 - n;
            memcpy(buf + n, p, k);
            n += k, p += k, len -= k;
            scan(got);
        }
    }
    template <class F> void idle(F got) { while (n) { if (buf[0] == 0xA5) bad++; buf[0] = 0; scan(got); } }

private:
    template <class F> void scan(F got)
    {
        size_t at = 0;
        while (n - at >= 2) {
            if (buf[at] != 0xA5 || buf[at + 1] != 0x54) {
                const void *q = memchr(buf + at + 1, 0xA5, n - at - 1);
                at = q ? (size_t)((const uint8_t *)q - buf) : n;
                continue;
            }
            if (n - at < 8) break;
            const size_t l = buf[at + 4] | buf[at + 5] << 8;
            if (l > MAXP) { bad++; at += 2; continue; }
            if (n - at < l + 8) break;
            const uint16_t c = (uint16_t)(buf[at + 6 + l] | buf[at + 7 + l] << 8);
            if (c != crc16(buf + at + 2, l + 4)) { bad++; at += 2; continue; }
            got(buf[at + 2], buf[at + 3], buf + at + 6, l);
            at += l + 8;
        }
        if (n - at == 1 && buf[at] != 0xA5) at = n;
        memmove(buf, buf + at, n - at);
        n -= at;
    }
};

// ---------------------------------------------------------------- the lower screen: runs of the rows that changed
// A piece: u8 y, u8 rows, then the rows' tokens one after another, 240 pixels each:
//   00nnnnnn            skip n+1 pixels (they're as they were)
//   01nnnnnn  c c       n+1 pixels of one colour
//   10nnnnnn  c c ...   n+1 pixels as they are
//   110nnnnn n          skip n*256+n more than 64 .. 8192
//   111nnnnn n  c c     one colour, long
constexpr int LW = 240, LH = 135;

inline size_t enc_run(uint8_t *o, uint8_t kind, int n)   // kind 0 skip, 1 fill
{
    if (n <= 64) { o[0] = (uint8_t)(kind << 6 | (n - 1)); return 1; }
    o[0] = (uint8_t)(0xC0 | kind << 5 | (n >> 8)), o[1] = (uint8_t)n;
    return 2;
}
// Encodes rows from *y on while they fit; was: what the screen shows, updated; whole: rows where that isn't known, which
// go complete (and are known from then on). 0: nothing left.
inline size_t encode(const uint16_t *now, uint16_t *was, bool *whole, int *y, uint8_t *o, size_t cap)
{
    auto same = [&](int k) { return !whole[k] && !memcmp(now + k * LW, was + k * LW, LW * 2); };
    while (*y < LH && same(*y)) ++*y;
    if (*y >= LH) return 0;
    size_t n = 2;
    o[0] = (uint8_t)*y;
    int rows = 0;
    for (; *y < LH; ++*y, rows++) {
        const uint16_t *a = now + *y * LW;
        uint16_t *b = was + *y * LW;
        const bool all = whole[*y];
        if (n + LW * 2 + 32 > cap) break;
        if (rows && same(*y)) {   // a row that's the same ends the piece if more of them follow
            int k = *y;
            while (k < LH && k < *y + 4 && same(k)) k++;
            if (k == LH || k == *y + 4) break;
        }
        for (int x = 0; x < LW;) {
            int k = 0;
            if (!all) while (x + k < LW && a[x + k] == b[x + k]) k++;
            if (k > 1 || (k && x + k == LW)) { n += enc_run(o + n, 0, k); x += k; continue; }
            k = 1;
            while (x + k < LW && a[x + k] == a[x]) k++;
            if (k > 2) { n += enc_run(o + n, 1, k); o[n++] = (uint8_t)a[x], o[n++] = (uint8_t)(a[x] >> 8); x += k; continue; }
            const size_t at = n++;
            int m = 0;
            while (x < LW && m < 64) {
                if (x + 2 < LW && a[x] == a[x + 1] && a[x] == a[x + 2]) break;
                if (!all && m && x + 1 < LW && a[x] == b[x] && a[x + 1] == b[x + 1]) break;
                o[n++] = (uint8_t)a[x], o[n++] = (uint8_t)(a[x] >> 8);
                x++, m++;
            }
            o[at] = (uint8_t)(0x80 | (m - 1));
        }
        memcpy(b, a, LW * 2);
        whole[*y] = false;
    }
    o[1] = (uint8_t)rows;
    return n;
}
// put(x, y, count, pixels or nullptr, colour). False when the data makes no sense.
template <class F> bool decode(const uint8_t *p, size_t n, F put)
{
    if (n < 2) return false;
    int y = p[0], rows = p[1];
    if (y + rows > LH) return false;
    size_t i = 2;
    for (; rows; rows--, y++)
        for (int x = 0; x < LW;) {
            if (i >= n) return false;
            const uint8_t t = p[i++];
            int k = (t & 63) + 1, kind = t >> 6;
            if (kind == 3) { if (i >= n) return false; kind = t >> 5 & 1; k = (t & 31) << 8 | p[i++]; }
            if (!k || x + k > LW) return false;
            if (kind == 1) { if (i + 2 > n) return false; put(x, y, k, (const uint8_t *)nullptr, (uint16_t)(p[i] | p[i + 1] << 8)); i += 2; }
            else if (kind == 2) { if (i + (size_t)k * 2 > n) return false; put(x, y, k, p + i, (uint16_t)0); i += (size_t)k * 2; }
            x += k;
        }
    return i == n;
}

}  // namespace bus
