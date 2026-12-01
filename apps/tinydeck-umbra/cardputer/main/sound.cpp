// Every sound in UMBRA is made here, 32000 times a second. Nothing is sampled.
#include "sound.h"
#include "game.h"
#include <math.h>
#include <string.h>
#ifndef UMBRA_HOST
#include "audio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

namespace sound {
namespace {

constexpr float SR = 32000.0f, INV = 1.0f / SR, TAU = 6.2831853f;
uint32_t s_rng = 0x2545F491;
inline float noise()
{
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return (int32_t)s_rng * (1.0f / 2147483648.0f);
}
float SIN[1025];
inline float fs(float ph)   // sine, phase in turns
{
    ph -= (float)(int)ph;
    if (ph < 0) ph += 1;
    float x = ph * 1024;
    int i = (int)x;
    return SIN[i] + (SIN[i + 1] - SIN[i]) * (x - i);
}
inline float frac(float p) { p -= (float)(int)p; return p < 0 ? p + 1 : p; }
inline float sq(float ph, float pw = 0.5f) { return frac(ph) < pw ? 1.f : -1.f; }
inline float saw(float ph) { return frac(ph) * 2 - 1; }
inline float tri(float ph) { float f = frac(ph); return f < 0.5f ? f * 4 - 1 : 3 - f * 4; }
inline float mtof(float m) { return 440.0f * powf(2.0f, (m - 69) / 12.0f); }
float EXPT[1025];   // e^-x for x in 0..16
inline float fexp_neg(float x)   // e^-x, x >= 0
{
    if (x >= 16) return 0;
    float f = x * 64;
    int i = (int)f;
    return EXPT[i] + (EXPT[i + 1] - EXPT[i]) * (f - i);
}
inline float env(float t, float a, float d) { return t < a ? (t < 0 ? 0 : t / a) : fexp_neg((t - a) / d); }
float SEMIT[49];    // 2^(n/12), n = -24..24
inline float semi(int n) { return SEMIT[n < -24 ? 0 : n > 24 ? 48 : n + 24]; }
inline float ftan(float x)   // tan for 0..1.2 (filter coefficients)
{
    float x2 = x * x;
    return x * (1 + x2 * (0.333333f + x2 * (0.133333f + x2 * (0.053968f + x2 * 0.021869f))));
}

struct SVF {
    float ic1 = 0, ic2 = 0, lp = 0, bp = 0, hp = 0, a1 = 0, a2 = 0, a3 = 0, k = 2;
    void set(float hz, float q)
    {
        if (hz > 12000) hz = 12000;
        if (hz < 20) hz = 20;
        float g = ftan(3.14159265f * hz * INV);
        k = 2 - 1.96f * q;
        a1 = 1 / (1 + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    inline void run(float x)
    {
        float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
};

// ---------------------------------------------------------------- effects
struct Voice {
    int id;
    float t, dur, vol, pitch;
    float ph[4];
    float lp;
    SVF f;
    bool on;
};
constexpr int NV = 12;
Voice V[NV];
struct Req { uint8_t id; float vol, pitch; };
Req s_q[32];
volatile int s_qr, s_qw;

float duration(int id)
{
    using namespace game;
    switch (id) {
        case SFX_STEP: return 0.03f;
        case SFX_JUMP: return 0.14f;
        case SFX_LAND: return 0.12f;
        case SFX_SHOOT_L: return 0.12f;
        case SFX_SHOOT_S: return 0.18f;
        case SFX_HIT: return 0.08f;
        case SFX_RICOCHET: return 0.25f;
        case SFX_KILL_L: return 0.35f;
        case SFX_KILL_S: return 0.6f;
        case SFX_PHASE_IN: return 0.7f;
        case SFX_PHASE_OUT: return 0.6f;
        case SFX_PHASE_FAIL: return 0.18f;
        case SFX_HURT: return 0.25f;
        case SFX_DIE: return 1.1f;
        case SFX_SOUL: return 0.55f;
        case SFX_HEART: return 0.4f;
        case SFX_CHECK: return 1.0f;
        case SFX_GATE: return 0.8f;
        case SFX_LEVER: return 0.12f;
        case SFX_CRATE: return 0.1f;
        case SFX_SPLASH: return 0.35f;
        case SFX_BURN: return 0.5f;
        case SFX_CRUMBLE: return 0.7f;
        case SFX_SPIT: return 0.14f;
        case SFX_BOOM: return 0.45f;
        case SFX_STOMP: return 0.3f;
        case SFX_SWING: return 0.3f;
        case SFX_HOLLOW: return 1.0f;
        case SFX_LURK: return 0.35f;
        case SFX_EXIT: return 2.0f;
        case SFX_MENU: return 0.04f;
        case SFX_SELECT: return 0.25f;
        case SFX_GRAB: return 0.12f;
        case SFX_WISP: return 0.6f;
        default: return 0.3f;
    }
}

void start_voice(const Req &r)
{
    int best = -1;
    float oldest = -1;
    for (int i = 0; i < NV; i++) {
        if (!V[i].on) { best = i; break; }
        if (V[i].id == r.id && V[i].t > oldest) { oldest = V[i].t; best = i; }
    }
    if (best < 0) {
        for (int i = 0; i < NV; i++) if (V[i].t / V[i].dur > oldest) { oldest = V[i].t / V[i].dur; best = i; }
    }
    Voice &v = V[best];
    memset(&v, 0, sizeof v);
    v.on = true; v.id = r.id; v.vol = r.vol; v.pitch = r.pitch; v.dur = duration(r.id);
}

// phase accumulators: ph += hz / SR
#define OSC(k, hz) (v.ph[k] += (hz) * INV, v.ph[k])

float voice_sample(Voice &v)
{
    using namespace game;
    float t = v.t, p = v.pitch, x = 0;
    float u = t / v.dur;   // 0..1
    switch (v.id) {
        case SFX_STEP: x = noise() * env(t, 0.001f, 0.008f) * 0.25f; v.f.set(1800 * p, 0.2f); v.f.run(x); x = v.f.bp * 2; break;
        case SFX_JUMP: {
            float hz = (260 + 520 * u) * p;
            x = sq(OSC(0, hz), 0.3f) * env(t, 0.003f, 0.05f) * 0.32f;
            v.f.set(2600, 0.1f); v.f.run(x); x = v.f.lp;
            break;
        }
        case SFX_LAND: {
            float hz = (130 - 70 * u) * p;
            x = fs(OSC(0, hz)) * env(t, 0.002f, 0.04f) * 0.6f + noise() * env(t, 0.001f, 0.015f) * 0.3f;
            break;
        }
        case SFX_SHOOT_L: {
            float hz = (1500 * fexp_neg(-1 * -t * 22) + 380) * p;
            x = sq(OSC(0, hz), 0.25f) * env(t, 0.001f, 0.04f) * 0.26f + noise() * env(t, 0.0005f, 0.006f) * 0.25f;
            v.f.set(5000, 0.2f); v.f.run(x); x = v.f.lp;
            break;
        }
        case SFX_SHOOT_S: {
            float hz = (620 * fexp_neg(-1 * -t * 14) + 120) * p;
            float m = fs(OSC(1, hz * 1.5f)) * 2.2f * fexp_neg(-1 * -t * 10);
            x = fs(OSC(0, hz) + m * 0.15f) * env(t, 0.004f, 0.06f) * 0.42f;
            break;
        }
        case SFX_HIT: {
            x = noise() * env(t, 0.001f, 0.02f) * 0.5f + sq(OSC(0, 820 * p)) * env(t, 0.001f, 0.012f) * 0.15f;
            v.f.set(2400 * p, 0.4f); v.f.run(x); x = v.f.bp * 1.6f;
            break;
        }
        case SFX_RICOCHET: {
            float hz = (2600 - 900 * u) * p * (1 + 0.04f * fs(t * 38));
            x = fs(OSC(0, hz)) * env(t, 0.001f, 0.08f) * 0.3f + noise() * env(t, 0.0005f, 0.004f) * 0.3f;
            break;
        }
        case SFX_KILL_L: {
            static const float notes[4] = {0, -5, -9, -12};
            int k = (int)(t / 0.06f);
            if (k > 3) k = 3;
            float hz = 660 * semi((int)notes[k]) * p;
            x = sq(OSC(0, hz), 0.4f) * env(t - k * 0.06f, 0.001f, 0.05f) * 0.2f + noise() * env(t, 0.001f, 0.06f) * 0.3f;
            v.f.set(3500, 0.1f); v.f.run(x); x = v.f.lp;
            break;
        }
        case SFX_KILL_S: {
            float tr = 0.6f + 0.4f * fs(t * 9);
            x = (fs(OSC(0, 523 * p * (1 + u * 0.5f))) + fs(OSC(1, 784 * p * (1 + u * 0.5f))) * 0.6f + fs(OSC(2, 1046 * p)) * 0.3f) * env(t, 0.02f, 0.18f) * 0.2f * tr;
            break;
        }
        case SFX_PHASE_IN: case SFX_PHASE_OUT: {
            bool in = v.id == SFX_PHASE_IN;
            float sweep = in ? 1 - u : u;
            v.f.set(200 + 5000 * sweep * sweep, 0.55f);
            v.f.run(noise());
            float hz = in ? 700 * fexp_neg(-1 * -t * 5) + 55 : 55 + 650 * (1 - fexp_neg(-1 * -t * 4));
            float s = fs(OSC(0, hz)) + fs(OSC(1, hz * 1.501f)) * 0.5f;
            float sub = fs(OSC(2, in ? 48 : 64)) * env(t, 0.01f, 0.18f);
            x = (v.f.bp * 0.5f + s * 0.22f + sub * 0.5f) * env(t, 0.01f, 0.25f) * 0.9f;
            break;
        }
        case SFX_PHASE_FAIL: x = (sq(OSC(0, 110)) + sq(OSC(1, 117))) * env(t, 0.002f, 0.08f) * 0.16f; break;
        case SFX_HURT: {
            float hz = (420 - 260 * u) * p;
            x = sq(OSC(0, hz), 0.5f) * env(t, 0.002f, 0.1f) * 0.25f + noise() * env(t, 0.001f, 0.05f) * 0.25f;
            break;
        }
        case SFX_DIE: {
            static const float notes[6] = {12, 7, 3, 0, -5, -12};
            int k = (int)(t / 0.1f);
            if (k > 5) k = 5;
            float hz = 440 * semi((int)notes[k]) * p;
            x = (tri(OSC(0, hz)) * 0.5f + sq(OSC(1, hz * 0.5f), 0.3f) * 0.15f) * env(t - k * 0.1f, 0.002f, 0.12f) * 0.5f;
            x += noise() * env(t, 0.001f, 0.15f) * 0.2f;
            break;
        }
        case SFX_SOUL: {
            float hz = 1318.5f * p;
            x = (fs(OSC(0, hz)) + fs(OSC(1, hz * 1.5f)) * 0.5f + fs(OSC(2, hz * 2.01f)) * 0.25f) * env(t, 0.002f, 0.16f) * 0.22f;
            break;
        }
        case SFX_HEART: {
            float hz = (t < 0.1f ? 784 : 1175) * p;
            x = (tri(OSC(0, hz)) + fs(OSC(1, hz * 2)) * 0.3f) * env(t < 0.1f ? t : t - 0.1f, 0.002f, 0.1f) * 0.3f;
            break;
        }
        case SFX_CHECK: {
            static const float notes[4] = {0, 4, 7, 12};
            float acc = 0;
            for (int k = 0; k < 4; k++) {
                float tk = t - k * 0.09f;
                if (tk < 0) break;
                acc += (tri(OSC(k, 523.25f * semi((int)notes[k]) * p)) * 0.6f) * env(tk, 0.003f, 0.35f);
            }
            x = acc * 0.2f;
            break;
        }
        case SFX_GATE: {
            v.f.set(160 + 200 * (1 - u), 0.3f);
            v.f.run(noise());
            x = v.f.lp * env(t, 0.05f, 0.35f) * 1.4f + sq(OSC(0, 70 * p)) * env(t, 0.002f, 0.06f) * 0.2f;
            if (t > 0.55f && t < 0.6f) x += noise() * 0.3f;
            break;
        }
        case SFX_LEVER: x = (noise() * env(t, 0.0005f, 0.01f) * 0.4f + sq(OSC(0, 330 * p)) * env(t, 0.001f, 0.03f) * 0.15f); break;
        case SFX_CRATE: {
            float hz = (190 - 70 * u) * p;
            x = fs(OSC(0, hz)) * env(t, 0.001f, 0.035f) * 0.5f + noise() * env(t, 0.0005f, 0.01f) * 0.25f;
            break;
        }
        case SFX_SPLASH: {
            v.f.set(900 + 2500 * (1 - u), 0.3f);
            v.f.run(noise());
            x = v.f.bp * env(t, 0.005f, 0.12f) * 0.8f;
            break;
        }
        case SFX_BURN: {
            float crack = (noise() > 0.93f) ? noise() * 0.9f : 0;
            v.f.set(3000, 0.2f);
            v.f.run(noise());
            x = (v.f.hp * 0.25f + crack) * env(t, 0.01f, 0.2f) * p;
            break;
        }
        case SFX_CRUMBLE: {
            v.f.set(300, 0.3f);
            v.f.run(noise());
            float click = (noise() > 0.97f) ? noise() * 0.6f : 0;
            x = (v.f.lp * 1.2f + click) * env(t, 0.01f, 0.25f);
            break;
        }
        case SFX_SPIT: x = (noise() * env(t, 0.001f, 0.02f) * 0.3f + sq(OSC(0, (300 - 100 * u) * p)) * env(t, 0.002f, 0.05f) * 0.2f); break;
        case SFX_BOOM: {
            v.f.set(900 * (1 - u) + 100, 0.2f);
            v.f.run(noise());
            x = v.f.lp * env(t, 0.002f, 0.14f) * 1.0f + fs(OSC(0, (90 - 50 * u) * p)) * env(t, 0.002f, 0.12f) * 0.6f;
            break;
        }
        case SFX_STOMP: x = fs(OSC(0, (72 - 35 * u) * p)) * env(t, 0.002f, 0.09f) * 0.8f + noise() * env(t, 0.001f, 0.03f) * 0.3f; break;
        case SFX_SWING: {
            v.f.set(400 + 3000 * u, 0.6f);
            v.f.run(noise());
            x = v.f.bp * sinf(u * 3.14159f) * 0.6f;
            break;
        }
        case SFX_HOLLOW: {
            float tr = 0.5f + 0.5f * fs(t * 6);
            x = (fs(OSC(0, 220 * p)) + fs(OSC(1, 233 * p)) + saw(OSC(2, 55 * p)) * 0.3f) * env(t, 0.15f, 0.35f) * 0.18f * tr;
            break;
        }
        case SFX_LURK: {
            float w = fs(t * 30) * 60;
            x = fs(OSC(0, (150 + w) * p)) * env(t, 0.01f, 0.12f) * 0.3f;
            v.f.set(600, 0.5f); v.f.run(noise()); x += v.f.bp * env(t, 0.01f, 0.1f) * 0.4f;
            break;
        }
        case SFX_EXIT: {
            static const float notes[6] = {0, 4, 7, 12, 16, 19};
            float acc = 0;
            for (int k = 0; k < 4; k++) {
                int n = (int)(t / 0.12f) - k;
                if (n < 0) continue;
                if (n > 5) n = 5;
                float ph = OSC(k, 392 * semi((int)notes[n]));
                acc += (tri(ph) + fs(ph * 2) * 0.3f) * 0.25f;
            }
            x = acc * env(t, 0.01f, 0.9f) * 0.5f;
            break;
        }
        case SFX_MENU: x = sq(OSC(0, 1200 * p)) * env(t, 0.001f, 0.012f) * 0.12f; break;
        case SFX_SELECT: x = (tri(OSC(0, (t < 0.08f ? 660 : 990) * p))) * env(t < 0.08f ? t : t - 0.08f, 0.002f, 0.07f) * 0.3f; break;
        case SFX_GRAB: x = fs(OSC(0, (500 + 400 * u) * p)) * env(t, 0.002f, 0.04f) * 0.3f; break;
        case SFX_WISP: {
            v.f.set(1500 + 800 * fs(t * 3), 0.85f);
            v.f.run(noise());
            x = v.f.bp * sinf(u * 3.14159f) * 0.25f;
            break;
        }
        default: break;
    }
    v.t += INV;
    if (v.t >= v.dur) v.on = false;
    return x * v.vol;
}

// ---------------------------------------------------------------- music
// One song per place. The notes are scale degrees; the Light plays them in a major mode, the Shadow
// in a minor one, an octave lower, slower-feeling and with echo.
struct Song {
    float bpm;
    int root;                  // MIDI note of the key
    int prog[8];               // chord per bar (scale degree)
    int light_mode, shadow_mode;
    uint32_t seed;             // the melody
};
static const int MODES[4][7] = {
    {0, 2, 4, 5, 7, 9, 11},    // ionian
    {0, 2, 4, 6, 7, 9, 11},    // lydian
    {0, 2, 3, 5, 7, 8, 10},    // aeolian
    {0, 1, 3, 5, 7, 8, 10},    // phrygian
};
static const Song SONGS[6] = {
    {104, 62, {0, 4, 5, 3, 0, 4, 3, 4}, 0, 2, 0xA11CE},      // meadow, D
    {92, 57, {5, 3, 0, 4, 5, 3, 1, 4}, 1, 3, 0xB0B},         // mill, A
    {84, 64, {0, 5, 3, 4, 0, 5, 1, 4}, 1, 2, 0xC0FFEE},      // caves, E
    {112, 55, {0, 6, 5, 4, 0, 6, 3, 4}, 0, 3, 0xDEAD},       // keep, G
    {96, 60, {5, 4, 3, 4, 5, 4, 1, 4}, 0, 3, 0xEC1},         // eclipse, C
    {76, 62, {0, 3, 5, 4, 0, 3, 1, 4}, 1, 2, 0x7171E},       // title, D
};

struct Music {
    int song = -1;
    int8_t mel[8][8];          // degree per eighth note (-99 rest), per bar
    double t = 0;              // seconds since the start of the song
    int last_step = -1;
    // voices
    float bph = 0, bph2 = 0, aph = 0, lph = 0, lph2 = 0, pph[3] = {0, 0, 0}, sph[3] = {0, 0, 0};
    float kph = 0;
    float bass_hz = 0, bass_t = 9, arp_hz = 0, arp_t = 9, lead_hz = 0, lead_t = 9, lead_glide = 0;
    float kick_t = 9, snare_t = 9, hat_t = 9, beat_t = 9, beat2_t = 9;
    float pad_hz[3] = {0, 0, 0};
    float sbass_hz = 0, slead_hz = 0, slead_t = 9, sarp_hz = 0, sarp_t = 9;
    SVF pad_f, lead_f, hat_f, sn_f, sh_f;
} M;

float s_world = 0, s_world_target = 0, s_duck = 1, s_duck_target = 1, s_hum = 0, s_hum_target = 0;
int s_song_req = -2;

int16_t *s_echo;
int s_echo_len, s_echo_pos;

void make_melody(const Song &sg)
{
    uint32_t r = sg.seed;
    auto rnd = [&]() { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return r; };
    // a two-bar motif, then variations: A A' A B (twice)
    int8_t motif[16];
    int cur = 4;
    for (int i = 0; i < 16; i++) {
        bool strong = (i % 4) == 0;
        if (!strong && rnd() % 5 == 0) { motif[i] = -99; continue; }
        int step = (int)(rnd() % 5) - 2;
        if (strong) {   // land near a chord tone of bar 0 or 1
            int ch = sg.prog[i / 8];
            int tones[3] = {ch, ch + 2, ch + 4};
            int best = tones[0], bd = 99;
            for (int t : tones) for (int o = -7; o <= 7; o += 7) { int d = abs(t + o - (cur + step)); if (d < bd) { bd = d; best = t + o; } }
            cur = best;
        } else cur += step;
        if (cur < 0) cur += 3;
        if (cur > 11) cur -= 4;
        motif[i] = (int8_t)cur;
    }
    for (int bar = 0; bar < 8; bar++)
        for (int e = 0; e < 8; e++) {
            int src = (bar % 2) * 8 + e;
            int8_t n = motif[src];
            int variant = bar % 4;
            if (n != -99 && variant == 1 && e >= 4) n = (int8_t)(n + (e % 2 ? 1 : -1));   // A'
            if (n != -99 && variant == 3) n = (int8_t)(sg.prog[bar] + ((e * 3 + bar) % 5));   // B: climbs the chord
            if (variant == 3 && e == 7) n = -99;
            M.mel[bar][e] = n;
        }
}

inline float deg_hz(const Song &sg, int mode, int deg, int oct)
{
    int o = deg >= 0 ? deg / 7 : -((-deg + 6) / 7);
    int d = deg - o * 7;
    int semi = MODES[mode][d] + 12 * (o + oct);
    return mtof((float)(sg.root + semi));
}

void music_step(const Song &sg, int step)
{
    // 16 sixteenths a bar, 8 bars
    int bar = (step / 16) % 8, s16 = step % 16;
    int ch = sg.prog[bar];
    // Light: bass on the beat, a 16th-note arp, a lead, drums
    if (s16 % 4 == 0) {
        int deg = (s16 == 8) ? ch + 4 : ch;
        M.bass_hz = deg_hz(sg, sg.light_mode, deg, -2);
        M.sbass_hz = deg_hz(sg, sg.shadow_mode, ch, -3);
        M.bass_t = 0;
    }
    static const int ARP[8] = {0, 2, 4, 7, 4, 2, 0, 4};
    M.arp_hz = deg_hz(sg, sg.light_mode, ch + ARP[s16 % 8], 0);
    M.arp_t = 0;
    if (s16 % 2 == 0) {
        int8_t n = M.mel[bar][s16 / 2];
        if (n != -99) {
            M.lead_hz = deg_hz(sg, sg.light_mode, n, 1);
            M.lead_t = 0;
            M.slead_hz = deg_hz(sg, sg.shadow_mode, n, 0);
            M.slead_t = 0;
        }
    }
    if (s16 == 0 || s16 == 8 || (s16 == 10 && bar % 2)) M.kick_t = 0;
    if (s16 == 4 || s16 == 12) M.snare_t = 0;
    if (s16 % 2 == 0) M.hat_t = 0;
    // Shadow: the chord held as a pad, a heartbeat, a slow arp
    if (s16 == 0)
        for (int k = 0; k < 3; k++) M.pad_hz[k] = deg_hz(sg, sg.shadow_mode, ch + k * 2, -1);
    if (s16 == 0 || s16 == 3) M.beat_t = 0;
    if (s16 % 4 == 2) { M.sarp_hz = deg_hz(sg, sg.shadow_mode, ch + ARP[(s16 / 4 + bar) % 8], 1); M.sarp_t = 0; }
}

void music_sample(float &light, float &shadow, bool need_l, bool need_s)
{
    light = shadow = 0;
    if (M.song < 0) return;
    const Song &sg = SONGS[M.song];
    float spb = 60.0f / sg.bpm / 4;   // seconds per sixteenth
    int step = (int)(M.t / spb);
    if (step != M.last_step) { M.last_step = step; music_step(sg, step); }
    M.t += INV;
    M.bass_t += INV; M.arp_t += INV; M.lead_t += INV; M.kick_t += INV; M.snare_t += INV; M.hat_t += INV;
    M.beat_t += INV; M.slead_t += INV; M.sarp_t += INV;
    if (need_l) {
        float b = tri(M.bph += M.bass_hz * INV) * env(M.bass_t, 0.004f, 0.22f) * 0.34f;
        float a = sq(M.aph += M.arp_hz * INV, 0.25f) * env(M.arp_t, 0.002f, 0.06f) * 0.07f;
        float vib = 1 + 0.006f * fs((float)M.t * 5.5f) * fminf(1, M.lead_t * 3);
        float ld = (sq(M.lph += M.lead_hz * vib * INV, 0.35f) * 0.6f + tri(M.lph2 += M.lead_hz * 1.003f * INV) * 0.4f) *
                   env(M.lead_t, 0.01f, 0.35f) * 0.11f;
        M.lead_f.run(ld + a);
        float kick = fs(M.kph += (50 + 110 * fexp_neg(-1 * -M.kick_t * 40)) * INV) * env(M.kick_t, 0.001f, 0.09f) * 0.42f;
        M.sn_f.run(noise());
        float sn = M.sn_f.bp * env(M.snare_t, 0.001f, 0.06f) * 0.35f;
        M.hat_f.run(noise());
        float hat = M.hat_f.hp * env(M.hat_t, 0.0005f, 0.015f) * 0.12f;
        light = b + M.lead_f.lp + kick + sn + hat;
    }
    if (need_s) {
        float b = fs(M.bph2 += M.sbass_hz * INV) * fminf(1, M.bass_t * 8) * 0.3f;
        float pad = 0;
        for (int k = 0; k < 3; k++) pad += saw(M.pph[k] += M.pad_hz[k] * (1 + 0.004f * (k - 1)) * INV) + saw(M.sph[k] += M.pad_hz[k] * 1.007f * INV);
        M.pad_f.run(pad);
        float ld = fs(M.lph2 + 0.5f) * 0;   // (unused)
        (void)ld;
        static float slph, saph;
        float sl = fs(slph += M.slead_hz * INV) * env(M.slead_t, 0.02f, 0.5f) * 0.16f;
        float sa = fs(saph += M.sarp_hz * 2 * INV) * env(M.sarp_t, 0.002f, 0.12f) * 0.07f;
        float beat = fs(M.kph += (40 + 60 * fexp_neg(-1 * -M.beat_t * 30)) * INV) * env(M.beat_t, 0.002f, 0.1f) * 0.45f;
        shadow = b + M.pad_f.lp * 0.06f + sl + sa + beat;
    }
}

float s_load;

void render(int16_t *out, int n)
{
    // requests from the game
    while (s_qr != s_qw) { start_voice(s_q[s_qr]); s_qr = (s_qr + 1) & 31; }
    if (s_song_req != -2) {
        int sg = s_song_req;
        s_song_req = -2;
        if (sg != M.song) {
            M.song = sg;
            M.t = 0;
            M.last_step = -1;
            if (sg >= 0) make_melody(SONGS[sg]);
        }
    }
    M.lead_f.set(2600, 0.15f);
    M.sn_f.set(1800, 0.3f);
    M.hat_f.set(7000, 0.2f);
    M.pad_f.set(500 + 300 * fs((float)M.t * 0.07f), 0.3f);
    for (int i = 0; i < n; i++) {
        s_world += (s_world_target - s_world) * 0.00012f;   // about half a second
        s_duck += (s_duck_target - s_duck) * 0.0002f;
        s_hum += (s_hum_target - s_hum) * 0.001f;
        float l, s;
        music_sample(l, s, s_world < 0.995f, s_world > 0.005f);
        // the Shadow's echo (it rings on after you leave)
        float e = s_echo ? s_echo[s_echo_pos] * (1.0f / 32768) : 0;
        float sh_in = s * s_world;
        if (s_echo) {
            float w = sh_in * 0.5f + e * 0.42f;
            s_echo[s_echo_pos] = (int16_t)(fmaxf(-1, fminf(1, w)) * 32767);
            s_echo_pos = (s_echo_pos + 1) % s_echo_len;
        }
        float mus = (l * (1 - s_world) + sh_in + e * 0.55f) * s_duck * 0.85f;
        float fx = 0;
        for (auto &v : V) if (v.on) fx += voice_sample(v);
        // a beam that burns nearby crackles
        if (s_hum > 0.01f) {
            static SVF hf;
            static float hph;
            if (i == 0) hf.set(2500, 0.3f);
            hf.run(noise());
            float crack = noise() > 0.985f ? noise() * 0.6f : 0;
            fx += (hf.bp * 0.25f + fs(hph += 100 * INV) * 0.12f + crack) * s_hum * 0.5f;
        }
        float x = mus + fx;
        // soft limit
        x = x / (1 + fabsf(x) * 0.6f);
        out[i] = (int16_t)(fmaxf(-1, fminf(1, x)) * 30000);
    }
}

#ifndef UMBRA_HOST
void task(void *)
{
    static int16_t buf[128];
    int64_t busy = 0, total = 0;
    int64_t t0 = esp_timer_get_time();
    for (;;) {
        int64_t a = esp_timer_get_time();
        render(buf, 128);
        busy += esp_timer_get_time() - a;
        audio::write(buf, 128);
        int64_t now = esp_timer_get_time();
        total = now - t0;
        if (total > 1000000) { s_load = (float)busy / total; busy = 0; t0 = now; }
    }
}
#endif

void init_tables()
{
    for (int i = 0; i <= 1024; i++) SIN[i] = sinf(i * TAU / 1024);
    for (int i = 0; i <= 1024; i++) EXPT[i] = expf(-i / 64.0f);
    for (int i = 0; i < 49; i++) SEMIT[i] = powf(2.0f, (i - 24) / 12.0f);
    s_echo_len = (int)(SR * 0.36f);
    s_echo = new int16_t[s_echo_len];
    memset(s_echo, 0, s_echo_len * 2);
}

}  // namespace

void start()
{
    init_tables();
#ifndef UMBRA_HOST
    audio::init((int)SR);
    xTaskCreatePinnedToCore(task, "sound", 4096, nullptr, 20, nullptr, 0);
#endif
}

void play(int sfx, float vol, float pitch)
{
    int w = s_qw, nw = (w + 1) & 31;
    if (nw == s_qr) return;
    s_q[w] = {(uint8_t)sfx, vol, pitch};
    s_qw = nw;
}
void set_world(int w) { s_world_target = w ? 1.0f : 0.0f; }
void set_song(int song) { s_song_req = song; }
void set_hum(float v) { s_hum_target = v; }
void set_duck(float v) { s_duck_target = v; }
float load() { return s_load; }
void render_host(int16_t *out, int n) { render(out, n); }

}  // namespace sound
