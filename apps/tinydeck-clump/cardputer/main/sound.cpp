#include "sound.h"
#include "audio.h"
#include "music.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

namespace sound {
static const int SR = 16000;
struct Voice { float f, f_end, t, dur, amp, ph; uint8_t wave; bool on; };   // wave 0 sine 1 square 2 tri 3 noise 4 pluck
static Voice V[10];
static SemaphoreHandle_t s_mux;
static volatile float s_roll_amp, s_roll_tone, s_charge;
static volatile int s_vol = 7, s_mus = 6;
static uint32_t s_seed = 1;
static inline float noise() { s_seed ^= s_seed << 13; s_seed ^= s_seed >> 17; s_seed ^= s_seed << 5; return (int32_t)s_seed / 2147483648.0f; }

static void play(float f, float f_end, float dur, float amp, uint8_t wave, float delay = 0)
{
    xSemaphoreTake(s_mux, portMAX_DELAY);
    int best = 0;
    for (int i = 0; i < 10; i++) { if (!V[i].on) { best = i; break; } if (V[i].t / V[i].dur > V[best].t / V[best].dur) best = i; }
    V[best] = {f, f_end, -delay, dur, amp, 0, wave, true};
    xSemaphoreGive(s_mux);
}

// ================================================================ the tunes (all made for this game)
// a token per eighth note: a note (C4, F#5, Bb3), '.' holds the last, '-' rests
struct Tune { int bpm; const char *lead; const char *bass; const char *chords; };   // chords: a triad per bar, roots
static const Tune TUNES[5] = {
    // the kitchen: F major, bouncy
    {132,
     "A4 C5 F5 . E5 D5 C5 . D5 F5 A5 . G5 F5 E5 D5 D5 . C5 Bb4 C5 D5 F5 . E5 . G5 . C5 . - . "
     "A4 C5 F5 . A5 G5 F5 . F5 . E5 D5 E5 F5 A5 . Bb5 . A5 G5 F5 . D5 . E5 G5 C6 . F5 . - .",
     "F2 - F3 - C3 - F3 - D2 - D3 - A2 - D3 - Bb1 - Bb2 - F2 - Bb2 - C2 - C3 - G2 - C3 - "
     "F2 - F3 - C3 - F3 - D2 - D3 - A2 - D3 - Bb1 - Bb2 - F2 - Bb2 - C2 - C3 - E2 - C3 -",
     "F4 Dm4 Bb3 C4 F4 Dm4 Bb3 C4"},
    // the garden: G major, lilting
    {120,
     "B4 D5 G5 . F#5 . D5 . E5 . G5 . B5 . A5 G5 E5 . C5 . E5 G5 E5 . F#5 . A5 . D5 . - . "
     "G5 . D5 B4 D5 . G5 . B5 . A5 G5 E5 . G5 . C6 . B5 A5 G5 . E5 . F#5 E5 D5 . G5 . - .",
     "G2 - D3 - G3 - D3 - E2 - B2 - E3 - B2 - C2 - G2 - C3 - G2 - D2 - A2 - D3 - A2 - "
     "G2 - D3 - G3 - D3 - E2 - B2 - E3 - B2 - C2 - G2 - C3 - G2 - D2 - A2 - D3 - F#2 -",
     "G3 Em3 C4 D4 G3 Em3 C4 D4"},
    // the town: C major, busy
    {140,
     "E5 G5 C6 . G5 . E5 . A5 . C6 . A5 G5 E5 . F5 A5 C6 . A5 . F5 . G5 . B5 . D6 . - . "
     "C6 . B5 C6 G5 . E5 . E5 . A5 . C6 . B5 A5 A5 . G5 F5 E5 . D5 . D5 E5 F5 G5 C6 . - .",
     "C2 C3 G2 C3 C2 C3 G2 C3 A1 A2 E2 A2 A1 A2 E2 A2 F1 F2 C2 F2 F1 F2 C2 F2 G1 G2 D2 G2 G1 G2 B1 G2 "
     "C2 C3 G2 C3 C2 C3 G2 C3 A1 A2 E2 A2 A1 A2 E2 A2 F1 F2 C2 F2 F1 F2 C2 F2 G1 G2 D2 G2 G1 G2 B1 G2",
     "C4 Am3 F3 G3 C4 Am3 F3 G3"},
    // the island: D major, wide open
    {116,
     "F#5 . A5 . D6 . A5 . B5 . A5 F#5 D5 . F#5 . G5 . B5 . D6 . B5 A5 A5 . . . E5 . - . "
     "D6 . C#6 B5 A5 . F#5 . F#5 . B5 . D6 . C#6 B5 B5 . A5 G5 F#5 . E5 . E5 F#5 G5 A5 D6 . - .",
     "D2 - A2 - D3 - A2 - B1 - F#2 - B2 - F#2 - G1 - D2 - G2 - D2 - A1 - E2 - A2 - E2 - "
     "D2 - A2 - D3 - A2 - B1 - F#2 - B2 - F#2 - G1 - D2 - G2 - D2 - A1 - E2 - A2 - C#3 -",
     "D4 Bm3 G3 A3 D4 Bm3 G3 A3"},
    // the title: a gentle version of the kitchen's, slower
    {104,
     "C5 . - . A4 . C5 . D5 . - . C5 . A4 . Bb4 . D5 . F5 . D5 . C5 . . . - . - . "
     "C5 . - . A4 . C5 . F5 . - . E5 . D5 . D5 . C5 . Bb4 . A4 . G4 . . . - . - .",
     "F2 - - - C3 - - - D2 - - - A2 - - - Bb1 - - - F2 - - - C2 - - - G2 - - - "
     "F2 - - - C3 - - - D2 - - - A2 - - - Bb1 - - - F2 - - - C2 - - - C2 - - -",
     "F4 Dm4 Bb3 C4 F4 Dm4 Bb3 C4"},
};
static int8_t s_lead[5][128], s_bass[5][128];
static int8_t s_chord[5][8][3];
static int s_len[5];
static int parse_note(const char *&p)
{
    while (*p == ' ') p++;
    if (!*p) return -2;
    if (*p == '.') { p++; return -1; }
    if (*p == '-') { p++; return 0; }
    static const int base[7] = {9, 11, 0, 2, 4, 5, 7};   // A B C D E F G
    int n = base[*p - 'A'];
    p++;
    if (*p == '#') { n++; p++; }
    else if (*p == 'b') { n--; p++; }
    bool minor = false;
    if (*p == 'm') { minor = true; p++; }
    int oct = *p++ - '0';
    int midi = 12 * (oct + 1) + n;
    return minor ? -(midi + 100) : midi;
}
static void parse_all()
{
    for (int t = 0; t < 5; t++) {
        const char *p = TUNES[t].lead;
        int len = 0;
        for (int i = 0; i < 128; i++) { int n = parse_note(p); if (n == -2) n = 0; else len = i + 1; s_lead[t][i] = (int8_t)n; }
        p = TUNES[t].bass;
        for (int i = 0; i < 128; i++) { int n = parse_note(p); if (n == -2) n = 0; else if (i + 1 > len) len = i + 1; s_bass[t][i] = (int8_t)n; }
        s_len[t] = len ? len : 64;
        p = TUNES[t].chords;
        for (int i = 0; i < 8; i++) {
            int n = parse_note(p);
            bool minor = n < -99;
            int root = minor ? -n - 100 : n;
            s_chord[t][i][0] = (int8_t)root; s_chord[t][i][1] = (int8_t)(root + (minor ? 3 : 4)); s_chord[t][i][2] = (int8_t)(root + 7);
        }
    }
}
static inline float mtof(int m) { return 440.0f * powf(2.0f, (m - 69) / 12.0f); }

// the band: four instruments the sequencer plays, apart from the sound effects
struct Inst { float f, ph, env, decay, amp; float vib; };
static Inst s_ld, s_bs, s_ch[3], s_kick, s_snare, s_hat;
static volatile int s_tune = -1;

static void task(void *)
{
    static int16_t buf[256];
    float lp = 0, lp2 = 0, roll_a = 0, hp = 0, chg_ph = 0, chg_a = 0;
    int step = 0, last_tune = -2;
    float step_t = 0;
    for (;;) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        int tune = s_tune;
        if (tune != last_tune) {
            step = 0; step_t = 0; last_tune = tune; s_ld.env = s_bs.env = 0;
            music::start(tune == 0 || tune == 4 ? 0 : -1);   // the kitchen and the title: the theme song
        }
        bool theme = tune == 0 || tune == 4;
        float mus = s_mus / 10.0f;
        for (int n = 0; n < 256; n++) {
            float out = 0;
            // ---- the band
            if (theme) out += music::sample() * mus * 0.9f;
            else if (tune >= 0) {
                const float step_len = 30.0f / TUNES[tune].bpm;   // an eighth note
                step_t -= 1.0f / SR;
                if (step_t <= 0) {
                    step_t += step_len;
                    int s = step % s_len[tune];
                    int ln = s_lead[tune][s];
                    if (ln > 0) { s_ld.f = mtof(ln); s_ld.env = 1; s_ld.decay = 2.2f; s_ld.vib = 0; }
                    else if (ln == 0) s_ld.decay = 18;
                    int bn = s_bass[tune][s];
                    if (bn > 0) { s_bs.f = mtof(bn); s_bs.env = 1; s_bs.decay = 5; }
                    // chords on the off-beats
                    if (s & 1) {
                        int bar = (s * 8 / s_len[tune]) % 8;
                        for (int k = 0; k < 3; k++) { s_ch[k].f = mtof(s_chord[tune][bar][k]); s_ch[k].env = 1; s_ch[k].decay = 14; }
                    }
                    // drums
                    int b = s % 8;
                    if (b == 0 || b == 4) { s_kick.env = 1; s_kick.f = 150; }
                    if (b == 2 || b == 6) s_snare.env = 1;
                    s_hat.env = (s & 1) ? 0.6f : 0.25f;
                    step++;
                }
                float dt = 1.0f / SR;
                // lead: a soft square with vibrato
                s_ld.vib += dt;
                float vib = 1 + 0.006f * sinf(s_ld.vib * 34) * fminf(1, s_ld.vib * 3);
                s_ld.ph += s_ld.f * vib * dt; if (s_ld.ph >= 1) s_ld.ph -= 1;
                float lv = (s_ld.ph < 0.5f ? 1.0f : -1.0f) * 0.5f + sinf(s_ld.ph * 6.2831853f) * 0.5f;
                out += lv * s_ld.env * 0.16f * mus;
                s_ld.env *= 1 - s_ld.decay * dt;
                // bass: triangle
                s_bs.ph += s_bs.f * dt; if (s_bs.ph >= 1) s_bs.ph -= 1;
                float bv = s_bs.ph < 0.5f ? s_bs.ph * 4 - 1 : 3 - s_bs.ph * 4;
                out += bv * s_bs.env * 0.30f * mus;
                s_bs.env *= 1 - s_bs.decay * dt;
                // chord stabs
                for (auto &c : s_ch) {
                    c.ph += c.f * dt; if (c.ph >= 1) c.ph -= 1;
                    out += (c.ph < 0.3f ? 1.0f : -0.45f) * c.env * 0.045f * mus;
                    c.env *= 1 - c.decay * dt;
                }
                // drums
                s_kick.ph += s_kick.f * dt; if (s_kick.ph >= 1) s_kick.ph -= 1;
                out += sinf(s_kick.ph * 6.2831853f) * s_kick.env * 0.35f * mus;
                s_kick.f *= 1 - 9 * dt; if (s_kick.f < 45) s_kick.f = 45;
                s_kick.env *= 1 - 16 * dt;
                float nz = noise();
                out += nz * s_snare.env * 0.12f * mus;
                s_snare.env *= 1 - 22 * dt;
                hp += (nz - hp) * 0.6f;
                out += (nz - hp) * s_hat.env * 0.06f * mus;
                s_hat.env *= 1 - 60 * dt;
            }
            // ---- the roll: filtered noise, a rumble under it
            roll_a += (s_roll_amp - roll_a) * 0.002f;
            float nz = noise();
            float k = 0.01f + s_roll_tone * 0.12f;
            lp += (nz - lp) * k;
            lp2 += (lp - lp2) * k;
            out += lp2 * roll_a * 3.0f;
            // ---- the dash winding up: a rising whirr
            chg_a += (s_charge - chg_a) * 0.003f;
            if (chg_a > 0.01f) {
                chg_ph += (180 + chg_a * 700) / SR;
                if (chg_ph >= 1) chg_ph -= 1;
                out += (chg_ph < 0.5f ? 0.3f : -0.3f) * chg_a * 0.25f + nz * chg_a * 0.05f;
            }
            // ---- the moments
            for (auto &v : V) {
                if (!v.on) continue;
                v.t += 1.0f / SR;
                if (v.t < 0) continue;
                if (v.t >= v.dur) { v.on = false; continue; }
                float x = v.t / v.dur;
                float f = v.f + (v.f_end - v.f) * x;
                v.ph += f / SR;
                if (v.ph >= 1) v.ph -= 1;
                float s;
                switch (v.wave) {
                    case 1: s = v.ph < 0.5f ? 0.6f : -0.6f; break;
                    case 2: s = v.ph < 0.5f ? v.ph * 4 - 1 : 3 - v.ph * 4; break;
                    case 3: s = noise(); break;
                    case 4: s = sinf(v.ph * 6.2831853f) + 0.3f * sinf(v.ph * 12.566f); break;
                    default: s = sinf(v.ph * 6.2831853f);
                }
                float env = (v.wave == 4 || v.wave == 3) ? expf(-x * 6) : (x < 0.05f ? x / 0.05f : 1 - (x - 0.05f) / 0.95f);
                out += s * env * v.amp;
            }
            float o = out * 9000;
            buf[n] = (int16_t)(o > 32000 ? 32000 : o < -32000 ? -32000 : o);
        }
        xSemaphoreGive(s_mux);
        audio::write(buf, 256, true);
    }
}

void start()
{
    s_mux = xSemaphoreCreateMutex();
    parse_all();
    audio::init(SR);
    audio::set_volume(s_vol);
    xTaskCreatePinnedToCore(task, "sound", 4096, nullptr, 9, nullptr, 0);
}
void volume(int v) { s_vol = v; audio::set_volume(v); }
void music_level(int v) { s_mus = v; }
void music(int t) { s_tune = t; }
void roll(float sp, float size, bool on)
{
    float a = on ? fminf(1.0f, sp) : 0;
    s_roll_amp = a * a * 0.55f;
    // bigger rumbles lower
    float z = 1.0f - fminf(1.0f, log10f(fmaxf(size, 0.02f) / 0.02f) / 4.0f);
    s_roll_tone = (0.25f + 0.75f * z) * (0.4f + 0.6f * fminf(1, sp));
}
void pick(float ratio, bool fresh)
{
    float f = 1900 - 1500 * fminf(1, ratio * 1.6f);
    play(f, f * 1.5f, 0.07f, 0.35f, 4);
    play(f * 1.5f, f * 2, 0.06f, 0.18f, 0, 0.04f);
    if (fresh) { static const float N[4] = {1568, 1976, 2349, 3136}; for (int i = 0; i < 4; i++) play(N[i], N[i], 0.1f, 0.22f, 0, 0.06f + i * 0.05f); }
}
void bump(float s) { float k = fminf(1, s / 2); play(260 - 80 * k, 120, 0.14f, 0.35f + 0.3f * k, 0); play(0, 0, 0.05f, 0.08f + 0.1f * k, 3); }
void crash(int lost)
{
    play(180, 60, 0.35f, 0.6f, 0);
    play(0, 0, 0.3f, 0.35f, 3);
    for (int i = 0; i < lost && i < 5; i++) play(900 + i * 140, 500, 0.06f, 0.25f, 4, 0.06f + i * 0.07f);
}
void charge(float k) { s_charge = k; }
void dash() { s_charge = 0; play(300, 1400, 0.28f, 0.35f, 2); play(0, 0, 0.25f, 0.2f, 3); }
void goal() { static const float N[6] = {698, 880, 1047, 1397, 1047, 1397}; for (int i = 0; i < 6; i++) play(N[i], N[i], i == 5 ? 0.5f : 0.14f, 0.35f, i & 1 ? 2 : 1, i * 0.11f); }
void grow() { static const float N[3] = {1047, 1319, 1568}; for (int i = 0; i < 3; i++) play(N[i], N[i], 0.12f, 0.25f, 0, i * 0.07f); }
void tick(bool last) { play(last ? 1319 : 880, last ? 1319 : 880, last ? 0.35f : 0.12f, 0.4f, 1); }
void hurry() { play(1760, 1760, 0.05f, 0.25f, 1); }
void time_up() { play(784, 392, 0.6f, 0.5f, 1); play(523, 262, 0.7f, 0.4f, 2, 0.1f); }
void fanfare(int stars)
{
    static const float N[7] = {523, 659, 784, 1047, 784, 1047, 1319};
    for (int i = 0; i < 7; i++) play(N[i], N[i], i == 6 ? 0.6f : 0.13f, 0.32f, i % 2 ? 2 : 1, i * 0.12f);
    for (int i = 0; i < stars; i++) play(2093 + i * 300, 2093 + i * 300, 0.25f, 0.28f, 0, 1.1f + i * 0.35f);
}
void click() { play(1500, 1200, 0.025f, 0.2f, 4); }
void nope() { play(220, 180, 0.15f, 0.3f, 1); }
}  // namespace sound
