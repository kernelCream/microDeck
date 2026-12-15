// UMBRA - two worlds, one soul. The link between the chips, and everything both of them must agree on.
//
// The Cardputer runs the game (input, physics, enemies, sound) and the Shadow world's screen; the CYD
// draws the Light world. Both load the same level from levels.h, so only a snapshot of what moves
// crosses the wire: ~300-600 bytes, 60 times a second. Both screens are drawn from the very same
// snapshot, so the two worlds stay in step to the pixel.
//
// Frame: A5 55 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>
#include <stddef.h>

#define UM_BAUD 2000000
#define UM_BAUD_S3 5000000   // a CYD-S3 (TinyDeck Home says so: NVS "tdk"/"cydkind" = 2)
#define UM_PROTO 1

enum { W_LIGHT = 0, W_SHADOW = 1 };

// ---- entity types (what the renderer draws; the game keeps more state of its own)
enum EntType : uint8_t {
    E_NONE,
    // the Light world: physical things
    E_CRATE, E_BEETLE, E_SPITTER, E_WARDEN, E_TOTEM, E_MIRROR, E_EMITTER, E_LEVER_L, E_PLATE, E_RECEIVER, E_SEED, E_HEART,
    // the Shadow world: things of the veil
    E_WISP, E_LURKER, E_HOLLOW, E_WHEART, E_SOUL, E_LEVER_S,
    // in both
    E_CHECK, E_EXIT,
    E_COUNT
};

// which world an entity lives in (it is only a silhouette or a shimmer in the other one)
static inline int ent_world(int t)
{
    if (t >= E_WISP && t <= E_LEVER_S) return W_SHADOW;
    if (t >= E_CHECK) return 2;   // both
    return W_LIGHT;
}

enum {   // um_ent_t.flags
    EF_LEFT = 1,       // facing left
    EF_FLASH = 2,      // just hit: draw white
    EF_ON = 4,         // levers, plates, receivers, checkpoints: active; mirrors: '\' instead of '/'
    EF_DYING = 8,      // fading out (extra = 255..0)
    EF_HELD = 16,      // held by the touch hand
};

typedef struct {
    uint8_t type, frame;   // EntType; animation frame / phase (0..255)
    int16_t x, y;          // pixels: the bottom centre of the thing
    uint8_t flags, extra;  // EF_*; per type (hp, direction 0..3 = R D L U, ...)
} um_ent_t;

typedef struct {
    int16_t x, y;
    int8_t vx, vy;         // pixels per frame x4 (for drawing streaks)
    uint8_t world, kind;   // kind: 0 player's, 1 ricochet, 2 seed
} um_bullet_t;

typedef struct { int16_t x0, y0, x1, y1; } um_beam_t;   // axis-aligned beam segment (pixels)

// one-shot effects: particles, flashes. Sent in two snapshots in a row; seq tells repeats apart.
enum FxKind : uint8_t {
    FX_NONE, FX_HIT, FX_SPARK, FX_DEATH_L, FX_DEATH_S, FX_SOUL_OUT, FX_SPLASH, FX_DUST, FX_LAND, FX_BOOM,
    FX_PHASE, FX_PHASE_FAIL, FX_BURN, FX_CRUMBLE, FX_PICKUP, FX_CHECK, FX_GATE, FX_HURT, FX_DIE, FX_MUZZLE,
    FX_EXIT,
};
typedef struct { uint8_t seq, kind; int16_t x, y; uint8_t world, a; } um_fx_t;

typedef struct { uint16_t x, y; uint8_t tile, idx; } um_chg_t;   // tile (x,y) changed for good

// ---- what the screens show
enum Mode : uint8_t { M_BOOT, M_TITLE, M_SELECT, M_PLAY, M_PAUSE, M_CLEAR, M_LOADING, M_CREDITS };

enum {   // um_state_t.flags
    SF_DEAD = 1,       // the player is dying (respawn soon)
    SF_HURT = 2,       // invulnerable blink
    SF_CANPHASE = 4,   // the other world has room for you here
    SF_SWIM = 8,
    SF_TOUCH = 16,     // the touch hand is holding something
    SF_DEBUG = 128,
};

enum PAnim : uint8_t { PA_IDLE, PA_RUN, PA_JUMP, PA_FALL, PA_HURT, PA_SWIM, PA_PUSH };

#define UM_MAX_ENT 48
#define UM_MAX_BUL 16
#define UM_MAX_BEAM 12
#define UM_MAX_FX 6
#define UM_MAX_CHG 3

typedef struct {
    uint32_t tick;            // 60 Hz game frames
    uint8_t mode, level, world, flags;   // Mode, level index, the player's world, SF_*
    int32_t camx, camy;       // the camera's centre, 1/16 pixel
    int32_t px, py;           // the player's feet, 1/16 pixel
    int16_t pvx, pvy;         // pixels/s
    uint8_t panim, pframe;    // PAnim, frame counter
    uint8_t pdir, hp;         // 1 = facing left; hearts (halves are not used)
    uint8_t hpmax, souls;
    uint8_t phase_t, shake;   // 0..255 phase ripple (255 = none); camera shake 0..255
    uint16_t gates;           // bit per gate group: open
    uint8_t sel, unlocked;    // menus: selection, levels unlocked
    uint8_t hint, hint_t;     // tutorial text index (0 = none), 0..255 fade
    uint8_t aim;              // 0 forward, 1 up, 2 down
    uint8_t touch_x, touch_y; // the touch hand, CYD logical pixels /1 (when SF_TOUCH)
    uint8_t deaths;           // this level
    uint16_t time_s;          // this level's clock
    uint8_t total_souls;      // souls in this level
    uint8_t nent, nbul, nbeam, nfx, nchg;
    uint8_t chg_total;        // how many tile changes the level has had in all
    um_ent_t ent[UM_MAX_ENT];
    um_bullet_t bul[UM_MAX_BUL];
    um_beam_t beam[UM_MAX_BEAM];
    um_fx_t fx[UM_MAX_FX];
    um_chg_t chg[UM_MAX_CHG];
} um_state_t;

#define UM_HDR_BYTES ((int)offsetof(um_state_t, ent))

// ---- messages
enum {
    UM_HELLO = 0x01,     // Cardputer -> CYD: u8 protocol
    UM_STATE = 0x02,     // the packed snapshot
    UM_LEVEL = 0x03,     // u8 level: load it (the CYD answers UM_READY)
    UM_BRIGHT = 0x04,    // u8 0..255 backlight
    UM_REQ = 0x40,       // CYD -> Cardputer: say everything again (after a CYD reset)
    UM_TOUCH = 0x41,     // CYD -> Cardputer: u8 down, u8 x, u8 y (logical 160x120 pixels)
    UM_FPS = 0x43,       // CYD -> Cardputer: u8 frames a second, u8 ms per frame
    UM_READY = 0x44,     // CYD -> Cardputer: u8 level loaded
    UM_TAP = 0x45,       // CYD -> Cardputer: u8 x, u8 y: a second finger tapped there (the CYD-S3: two fingers)
};

#define UM_MAXPAY 1100

static inline uint16_t um_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

typedef struct {
    uint8_t buf[3 + UM_MAXPAY + 2];
    int state, pos, need;
} um_parser_t;

static inline int um_feed(um_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x55 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= UM_MAXPAY ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != um_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}

static inline int um_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x55; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = um_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}

// The snapshot on the wire: the header, then only the used part of each array.
static inline int um_pack(const um_state_t *s, uint8_t *out)
{
    int n = UM_HDR_BYTES;
    memcpy(out, s, n);
    memcpy(out + n, s->ent, s->nent * sizeof(um_ent_t)); n += s->nent * sizeof(um_ent_t);
    memcpy(out + n, s->bul, s->nbul * sizeof(um_bullet_t)); n += s->nbul * sizeof(um_bullet_t);
    memcpy(out + n, s->beam, s->nbeam * sizeof(um_beam_t)); n += s->nbeam * sizeof(um_beam_t);
    memcpy(out + n, s->fx, s->nfx * sizeof(um_fx_t)); n += s->nfx * sizeof(um_fx_t);
    memcpy(out + n, s->chg, s->nchg * sizeof(um_chg_t)); n += s->nchg * sizeof(um_chg_t);
    return n;
}

static inline int um_unpack(um_state_t *s, const uint8_t *in, int len)
{
    if (len < UM_HDR_BYTES) return 0;
    memcpy(s, in, UM_HDR_BYTES);
    if (s->nent > UM_MAX_ENT || s->nbul > UM_MAX_BUL || s->nbeam > UM_MAX_BEAM || s->nfx > UM_MAX_FX || s->nchg > UM_MAX_CHG) return 0;
    int need = UM_HDR_BYTES + s->nent * sizeof(um_ent_t) + s->nbul * sizeof(um_bullet_t) + s->nbeam * sizeof(um_beam_t) +
               s->nfx * sizeof(um_fx_t) + s->nchg * sizeof(um_chg_t);
    if (len < need) return 0;
    int n = UM_HDR_BYTES;
    memcpy(s->ent, in + n, s->nent * sizeof(um_ent_t)); n += s->nent * sizeof(um_ent_t);
    memcpy(s->bul, in + n, s->nbul * sizeof(um_bullet_t)); n += s->nbul * sizeof(um_bullet_t);
    memcpy(s->beam, in + n, s->nbeam * sizeof(um_beam_t)); n += s->nbeam * sizeof(um_beam_t);
    memcpy(s->fx, in + n, s->nfx * sizeof(um_fx_t)); n += s->nfx * sizeof(um_fx_t);
    memcpy(s->chg, in + n, s->nchg * sizeof(um_chg_t));
    return 1;
}
