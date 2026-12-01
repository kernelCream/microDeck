// GBDuo 2: the game link between the Cardputer (leader) and the CYD (follower).
//
// Both chips run the same Game Boy, frame for frame. The Cardputer has the card, the keys and the
// speaker; it sends the CYD the cartridge once (the CYD keeps it in flash), then a copy of the whole
// console, then only the buttons of every frame. The CYD runs each frame as its buttons arrive and
// draws it; nothing but the buttons crosses the wire while playing, so the picture is never limited
// by the link. Every 32 frames both chips hash what the game can see and the CYD reports its hash:
// a difference (or a CYD that restarted) makes the Cardputer send the console again.
//
// Frame: A5 47 | type | len LE16 | hchk | payload | CRC16-CCITT LE (over type, len, hchk, payload).
// hchk (type ^ len ^ 0x5A) catches a broken length at once: without it a reader would take the next
// kilobyte, the following frames with it, as the payload of a frame that was never that long.
// The same UART also carries the panel link (A5 6B) the library screens are drawn with, and the CYD's
// touch samples (A5 6B 91), so the two are told apart by their second sync byte.
#pragma once
#include <stdint.h>
#include <string.h>

#define GL_SYNC0 0xA5
#define GL_SYNC1 0x47
#define GL_BAUD 2000000
#define GL_VERSION 1
#define GL_MAXPAY 1056
#define GL_CHUNK 1024        // blob bytes per DATA frame
#define GL_WINDOW 4096       // blob bytes in flight before an ACK (the CYD reads into 8 KB)
#define GL_HASH_EVERY 32     // frames between hashes
#define GL_INPUT_HISTORY 16  // each INPUT frame repeats this many frames of buttons
#define GL_RING 256          // the CYD keeps this many frames of buttons

enum : uint8_t {
    // Cardputer -> CYD
    GL_HELLO = 0x01,        // -
    GL_ROM_QUERY = 0x02,    // GlRomId
    GL_BLOB_BEGIN = 0x03,   // GlBlobBegin
    GL_BLOB_DATA = 0x04,    // u8 kind, u32 off, bytes
    GL_BLOB_END = 0x05,     // u8 kind
    GL_OPEN = 0x06,         // GlOpen: a session (the cartridge must be on the CYD)
    GL_INPUT = 0x07,        // u32 first, u8 n, n x buttons (frames first .. first+n-1)
    GL_CFG = 0x08,          // GlCfg
    GL_CLOSE = 0x09,        // - : back to the library (panel link)
    // CYD -> Cardputer
    GL_HELLO_R = 0x81,      // GlHelloR
    GL_ROM_R = 0x82,        // u8 have
    GL_ACK = 0x83,          // GlAck
    GL_OPEN_R = 0x84,       // u8 result (0 ok), u16 session
    GL_DONE = 0x85,         // GlDone: after every frame, and every 100 ms while waiting
};

enum : uint8_t { GL_KIND_ROM = 1, GL_KIND_STATE = 2 };
enum : uint8_t { GL_ACK_OK = 0, GL_ACK_BUSY = 1, GL_ACK_FAIL = 2, GL_ACK_DONE = 3 };
enum : uint8_t { GL_SCALE_SMOOTH = 0, GL_SCALE_SHARP = 1, GL_SCALE_15X = 2, GL_SCALE_FULL = 3, GL_SCALE_COUNT = 4 };
enum : uint8_t { GL_DONE_PAUSED = 1, GL_DONE_NOSESSION = 2, GL_DONE_STATE_OK = 4 };

#pragma pack(push, 1)
struct GlRomId {
    uint32_t size, crc;
};
struct GlBlobBegin {
    uint8_t kind;
    uint32_t total, crc;
    uint32_t frame, aacc;   // STATE: the frame the copy was taken after, and the sound clock
};
struct GlAck {
    uint8_t kind, st;
    uint32_t off;           // OK: bytes received in order; BUSY: percent done preparing
};
struct GlHelloR {
    uint8_t version;
    uint8_t panel_mhz;      // 80 or 40
    uint16_t cache_kb;      // room for cartridges
    uint32_t boot_id;       // changes every start
    uint16_t session;       // 0: none
    uint16_t free_kb;
};
struct GlOpen {
    uint16_t session;
    uint8_t cgb_core;       // 1: Walnut-CGB, 0: Peanut-GB
    uint8_t hdr_type, hdr_rom, hdr_ram, hdr_sum;
    uint8_t scale, rot, bright, smooth_frames;
    uint32_t rom_size, rom_crc, ram_size;
    uint32_t core_struct, apu_size;   // sizeof checks: the two chips must agree on the layout
    uint16_t pal[12];       // DMG colours, panel byte order
};
struct GlCfg {
    uint8_t scale, rot, bright, paused;
    uint16_t pal[12];
};
struct GlDone {
    uint32_t done;          // last frame run
    uint32_t next_need;     // the first frame whose buttons it does not have
    uint32_t hframe, hash;  // the last hash (frame 0: none yet)
    uint16_t fps10, shown10;   // frames run / drawn per second x10
    uint16_t session;
    uint8_t flags;
    uint8_t frame_ms;       // CPU time of the last frame
};
#pragma pack(pop)

// ---- checks -------------------------------------------------------------------------------------
static inline uint16_t gl_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n-- > 0) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

// CRC-32 (zlib's), table made on first use.
static inline uint32_t gl_crc32(uint32_t c, const void *data, uint32_t n)
{
    static uint32_t tab[256];
    static bool made = false;
    if (!made) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = (v & 1) ? (v >> 1) ^ 0xEDB88320u : v >> 1;
            tab[i] = v;
        }
        made = true;
    }
    const uint8_t *p = (const uint8_t *)data;
    c = ~c;
    while (n--) c = tab[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return ~c;
}

static inline uint8_t gl_hchk(uint8_t type, int n) { return (uint8_t)(type ^ n ^ (n >> 8) ^ 0x5A); }

// A frame into out (8 + n bytes for the game link, 7 + n for the panel link). Returns its length.
static inline int gl_frame(uint8_t *out, uint8_t sync1, uint8_t type, const void *p, int n)
{
    out[0] = GL_SYNC0;
    out[1] = sync1;
    out[2] = type;
    out[3] = (uint8_t)n;
    out[4] = (uint8_t)(n >> 8);
    int h = 5;
    if (sync1 == GL_SYNC1) out[h++] = gl_hchk(type, n);
    if (n) memcpy(out + h, p, n);
    uint16_t c = gl_crc16(out + 2, h - 2 + n, 0xFFFF);
    out[h + n] = (uint8_t)c;
    out[h + n + 1] = (uint8_t)(c >> 8);
    return h + n + 2;
}

// Byte-at-a-time reader for both links. feed() returns the frame's second sync byte (0x47 or 0x6B)
// once a whole, checked frame is in; type / payload / len are then set. Each link has its own longest
// frame, so a broken length on the panel link (which has no header check) costs little.
struct GlParser {
    uint8_t buf[4 + GL_MAXPAY + 2];
    int state = 0, pos = 0, need = 0, hlen = 3;
    uint8_t sync1 = 0;
    uint32_t bad = 0;
    int max47, max6b;
    explicit GlParser(int max_game = GL_MAXPAY, int max_panel = 646) : max47(max_game), max6b(max_panel) {}
    int feed(uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
    {
        switch (state) {
            case 0:
                if (c == GL_SYNC0) state = 1;
                return 0;
            case 1:
                if (c == GL_SYNC1 || c == 0x6B) {
                    sync1 = c;
                    hlen = c == GL_SYNC1 ? 4 : 3;
                    state = 2;
                    pos = 0;
                } else state = c == GL_SYNC0 ? 1 : 0;
                return 0;
            case 2:
                buf[pos++] = c;
                if (pos == 3) {
                    need = buf[1] | buf[2] << 8;
                    if (need > (sync1 == GL_SYNC1 ? max47 : max6b)) { state = buf[0] == GL_SYNC0 ? 1 : 0; bad++; return 0; }
                }
                if (pos == hlen) {
                    if (sync1 == GL_SYNC1 && buf[3] != gl_hchk(buf[0], need)) {
                        bad++;
                        state = c == GL_SYNC0 ? 1 : 0;   // (a frame may start right here)
                        return 0;
                    }
                    state = 3;
                }
                return 0;
            default:
                buf[pos++] = c;
                if (pos < hlen + need + 2) return 0;
                state = 0;
                if ((uint16_t)(buf[hlen + need] | buf[hlen + need + 1] << 8) != gl_crc16(buf, hlen + need, 0xFFFF)) {
                    bad++;
                    return -1;   // a broken frame of this link
                }
                *type = buf[0];
                *payload = buf + hlen;
                *len = need;
                return sync1;
        }
    }
};

// Sound samples for the next frame (32768 Hz, 70224 of 4194304 cycles a frame): the same count on both
// chips, from the same clock, because the sound chip's status register depends on what was rendered.
static inline unsigned gl_audio_samples(uint32_t *acc)
{
    *acc += (uint32_t)(548.6328125 * 65536.0);
    unsigned n = *acc >> 16;
    *acc &= 0xFFFF;
    return n;
}
