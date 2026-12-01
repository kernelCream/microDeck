// TinyDeck Groove: the song model and the link protocol, shared by both chips.
//
// The Cardputer (ESP32-S3) owns the song and makes the sound; the CYD (ESP32) keeps a mirror of it
// and draws the touch surface. Nothing on the wire is pixels: a toggled step is a few bytes, the
// playhead is a few bytes per step, so the 2 Mbaud link is never the bottleneck.
//
// Frame: A5 47 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
#pragma once
#include <stdint.h>
#include <string.h>

#define GV_TRACKS 8
#define GV_STEPS 16
#define GV_PATTERNS 8
#define GV_PARAMS 8
#define GV_BANDS 16
#define GV_VERSION 1
#define GV_BAUD 2000000

enum { TR_KICK, TR_SNARE, TR_CLAP, TR_HAT, TR_PERC, TR_BASS, TR_LEAD, TR_CHORD };
static inline int gv_is_melodic(int t) { return t >= TR_BASS; }

// A step: flags + note. For melodic tracks the note is a scale degree (0 = the key's root in the
// track's home octave; 7 per octave in 7-note scales); for the chord track it is the chord's degree.
#define ST_ON 0x01
#define ST_ACCENT 0x02
#define ST_RATCHET 0x0C   // 2 bits: 1..4 hits in the step (rolls)
#define ST_SLIDE 0x10     // glide into this note (bass, lead)
#define ST_CHANCE 0x20    // plays half the time
typedef struct { uint8_t f, n; } gv_step_t;
static inline int gv_ratchet(uint8_t f) { return ((f & ST_RATCHET) >> 2) + 1; }

// Per-track sound parameters, 0..127. p6 is the delay send and p7 the level on every track.
enum { P_6_SEND = 6, P_7_LEVEL = 7 };

enum { STYLE_LOFI, STYLE_HOUSE, STYLE_TRAP, STYLE_SYNTHWAVE, STYLE_CHIP, STYLE_COUNT };
enum { SC_MINOR, SC_MAJOR, SC_DORIAN, SC_PENTA_MIN, SC_PENTA_MAJ, SC_BLUES, SC_HARM_MIN, SC_PHRYGIAN, SC_COUNT };

typedef struct {
    uint8_t bpm;          // 60..200
    uint8_t swing;        // 0..100 (%)
    uint8_t key;          // 0..11 (C..B)
    uint8_t scale;
    uint8_t style;
    uint8_t pattern;      // playing
    uint8_t next;         // queued (switches at the end of the bar), = pattern when none
    uint8_t playing;
    uint8_t rec;
    uint8_t sel;          // selected track
    uint8_t mute, solo;   // bit per track
    uint8_t fx_x, fx_y, fx_down;   // the XY pad (filter / space)
    uint8_t volume;       // 0..100
    uint8_t chain;        // play patterns 0..chain in turn (0 = loop the current one)
    uint8_t cyd_rot;
    uint8_t octave[3];    // bass, lead, chord octave shift (signed, stored +4)
    uint8_t reserved[6];
} gv_global_t;

typedef struct {
    gv_global_t g;
    gv_step_t pat[GV_PATTERNS][GV_TRACKS][GV_STEPS];
    uint8_t prm[GV_TRACKS][GV_PARAMS];
} gv_song_t;

// ---- messages, Cardputer -> CYD ----
enum {
    GV_HELLO = 0x01,      // u8 version
    GV_GLOBAL = 0x02,     // gv_global_t
    GV_PATTERN = 0x03,    // u8 index, gv_step_t[TRACKS][STEPS]
    GV_ALLPARAMS = 0x04,  // u8 prm[TRACKS][PARAMS]
    GV_STEP = 0x05,       // u8 pattern, track, step, f, n
    GV_PLAY = 0x06,       // u8 step, pattern, trig mask, accent mask
    GV_METER = 0x07,      // u8 level[TRACKS], master, band[BANDS]
    GV_PARAM = 0x08,      // u8 track, param, value
    GV_TOAST = 0x09,      // text
    GV_QUEST = 0x0A,      // gv_quest_t
    GV_GHOST = 0x0B,      // u16 mask[TRACKS] (steps to tap), u8 note[STEPS] (degree for melodic targets)
    GV_MAP = 0x0C,        // u8 stars[GV_LESSONS]
};
// ---- messages, CYD -> Cardputer ----
enum {
    GV_REQ_SYNC = 0x40,   // send everything
    GV_TOGGLE = 0x41,     // u8 track, step [, note] : flip a step (a melodic tap gives the note)
    GV_SETSTEP = 0x42,    // u8 track, step, f, n
    GV_SELECT = 0x43,     // u8 track
    GV_MUTE = 0x44,       // u8 track
    GV_SOLO = 0x45,       // u8 track
    GV_XY = 0x46,         // u8 x, y, down
    GV_TRANSPORT = 0x47,  // u8 0 play/stop, 1 record, 2 stop
    GV_SELPAT = 0x48,     // u8 pattern
    GV_DICE = 0x49,       // u8 track (0xFF = all)
    GV_SETPARAM = 0x4A,   // u8 track, param, value
    GV_FX = 0x4B,         // u8 id, value  (FX_STUTTER, FX_CRUSH, FX_TAPESTOP)
    GV_CLEAR = 0x4D,      // u8 track (0xFF = pattern)
    GV_TEMPO = 0x4E,      // u8 bpm
    GV_VIEW = 0x4F,       // u8 view index the CYD switched to
    GV_Q_START = 0x50,    // u8 lesson
    GV_Q_NEXT = 0x51,     // continue
    GV_Q_GO = 0x52,       // u8 mode: QM_HOME, QM_MAP, QM_STUDIO, QM_CHALLENGE
    GV_Q_HINT = 0x53,
    GV_Q_CHECK = 0x54,    // challenge: score my beat
    GV_Q_LISTEN = 0x55,   // challenge: play the target again
};
enum { FX_STUTTER = 1, FX_CRUSH = 2, FX_TAPESTOP = 3 };

// ---- Beat Quest: the guided game -------------------------------------------------------------
enum { QM_HOME, QM_MAP, QM_LESSON, QM_DONE, QM_STUDIO, QM_CHALLENGE };
enum { QP_TALK, QP_TASK, QP_LISTEN, QP_BUILD };   // phase inside a lesson / challenge
// What the CYD should point at
enum { HL_NONE, HL_PLAY, HL_GRID, HL_LABELS, HL_PATTERNS, HL_TAB_BEAT, HL_TAB_NOTE, HL_TAB_FX, HL_TAB_MIX, HL_FX_PAD, HL_DICE };
enum { VIEW_BEAT = 1, VIEW_NOTE = 2, VIEW_FX = 4, VIEW_MIX = 8, VIEW_ALL = 15 };

typedef struct {
    uint8_t mode, phase;
    uint8_t lesson;        // the lesson (or the map's selected node, or the challenge level)
    uint8_t views;         // views the CYD may show (VIEW_*)
    uint8_t tracks;        // tracks you can touch (others are dimmed)
    uint8_t highlight;     // HL_*
    uint8_t progress;      // 0..100 on the current goal
    uint8_t step, nsteps;  // goal number in the lesson
    uint8_t stars;         // QM_DONE: stars earned (0..3)
    uint8_t level;         // player level
    uint8_t unlocked;      // lessons open (index of the highest + 1)
    uint16_t xp, xp_gain;  // total, and earned just now
    uint16_t level_xp, next_xp;   // xp at this level's start and the next level's
    char goal[48];         // the banner on the CYD
    char unlock[32];       // QM_DONE: what this unlocked
} gv_quest_t;

#define GV_LESSONS 16
static const char *const GV_LESSON_TITLES[GV_LESSONS] = {
    "Hello, Beep", "The Kick", "The Snare", "Hi-Hats", "Make It Yours",
    "Roll the Dice", "Mute & Drop", "Claps & Ghosts", "Turn a Knob", "The Filter Drop",
    "Bass Line", "Play It Back", "Chords", "Record a Melody",
    "Pattern B", "Chain & Save",
};
static const uint8_t GV_LESSON_CHAPTER[GV_LESSONS] = {0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3};
static const char *const GV_CHAPTERS[4] = {"First Beat", "Groove", "Notes", "Song"};
static const char *const GV_LEVEL_TITLES[6] = {"Newcomer", "Beat Maker", "Groover", "Producer", "Hitmaker", "Legend"};

static inline uint16_t gv_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

// Byte-at-a-time frame parser. Returns 1 when a whole, valid frame is in (type, payload, len).
typedef struct {
    uint8_t buf[3 + 600 + 2];
    int state, pos, need;
} gv_parser_t;

static inline int gv_feed(gv_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x47 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) {
                p->need = p->buf[1] | p->buf[2] << 8;
                p->state = p->need <= 600 ? 3 : 0;
            }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            {
                uint16_t got = p->buf[3 + p->need] | p->buf[4 + p->need] << 8;
                if (got != gv_crc16(p->buf, 3 + p->need, 0xFFFF)) return 0;
            }
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}

// Frame into out (needs n + 7 bytes); returns its length.
static inline int gv_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x47; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = gv_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}

// ---- names and colours both screens use ----
static const char *const GV_TRACK_NAMES[GV_TRACKS] = {"KICK", "SNARE", "CLAP", "HAT", "PERC", "BASS", "LEAD", "CHORD"};
// RGB565, one per track: warm drums, cool synths
static const uint16_t GV_TRACK_COLORS[GV_TRACKS] = {0xF9A6, 0xFC60, 0xFEA0, 0x9FE0, 0x2FF5, 0x2D7F, 0x9A7F, 0xF89D};
static const char *const GV_STYLE_NAMES[STYLE_COUNT] = {"Lo-fi", "House", "Trap", "Synthwave", "Chip"};
static const char *const GV_SCALE_NAMES[SC_COUNT] = {"Minor", "Major", "Dorian", "Penta min", "Penta maj", "Blues", "Harm min", "Phrygian"};
static const char *const GV_KEY_NAMES[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const GV_DRUM_PARAMS[GV_PARAMS] = {"TUNE", "DECAY", "TONE", "PUNCH", "DRIVE", "VARI", "DELAY", "LEVEL"};
static const char *const GV_SYNTH_PARAMS[GV_PARAMS] = {"WAVE", "CUTOFF", "RESO", "ENV", "DECAY", "GLIDE", "DELAY", "LEVEL"};
static const char *const GV_CHORD_PARAMS[GV_PARAMS] = {"WAVE", "CUTOFF", "RESO", "SPREAD", "DECAY", "ATTACK", "DELAY", "LEVEL"};
static inline const char *gv_param_name(int t, int p)
{
    return t == TR_CHORD ? GV_CHORD_PARAMS[p] : gv_is_melodic(t) ? GV_SYNTH_PARAMS[p] : GV_DRUM_PARAMS[p];
}

// Scale intervals (semitones), padded to 7 by repeating up an octave for the 5/6-note scales.
static const uint8_t GV_SCALES[SC_COUNT][7] = {
    {0, 2, 3, 5, 7, 8, 10}, {0, 2, 4, 5, 7, 9, 11}, {0, 2, 3, 5, 7, 9, 10}, {0, 3, 5, 7, 10, 12, 15},
    {0, 2, 4, 7, 9, 12, 14}, {0, 3, 5, 6, 7, 10, 12}, {0, 2, 3, 5, 7, 8, 11}, {0, 1, 3, 5, 7, 8, 10},
};
static const uint8_t GV_SCALE_LEN[SC_COUNT] = {7, 7, 7, 5, 5, 6, 7, 7};

// Semitones above the key's root for a scale degree (any degree, wraps into octaves).
static inline int gv_degree_semis(int scale, int deg)
{
    int len = GV_SCALE_LEN[scale];
    int oct = deg >= 0 ? deg / len : -((-deg + len - 1) / len);
    int d = deg - oct * len;
    return oct * 12 + GV_SCALES[scale][d];
}
