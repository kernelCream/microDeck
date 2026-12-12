// Every sound is made here, 32000 times a second: nothing is sampled. Core 1.
#include "sound.h"
#include "audio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/portmacro.h"
#include <math.h>
#include <string.h>

namespace sound {
namespace {

constexpr float SR = 32000.0f, INV = 1.0f / SR, TAU = 6.2831853f;
uint32_t s_rng = 0x1234567;
inline float noise()
{
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return (int32_t)s_rng * (1.0f / 2147483648.0f);
}
float SIN[1025];
inline float fs(float ph)   // sine, phase in turns
{
    ph -= floorf(ph);
    float x = ph * 1024;
    int i = (int)x;
    return SIN[i] + (SIN[i + 1] - SIN[i]) * (x - i);
}
inline float sq(float ph) { ph -= floorf(ph); return ph < 0.5f ? 1.f : -1.f; }
inline float sw(float ph) { ph -= floorf(ph); return ph * 2 - 1; }

struct SVF {
    float ic1 = 0, ic2 = 0, lp = 0, bp = 0, hp = 0, a1 = 0, a2 = 0, a3 = 0, k = 2;
    void set(float hz, float q)
    {
        if (hz > 13000) hz = 13000;
        if (hz < 20) hz = 20;
        float g = tanf(3.14159265f * hz * INV);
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

// ---------------------------------------------------------------- one-shot voices
struct Voice {
    int sfx;
    float t, vol, pitch, dur;
    float ph[4];
    SVF f;
    uint32_t n;      // samples made (filter sweeps update every 16th)
    bool on;
};
const int NV = 14;
Voice V[NV];
struct Req { uint8_t sfx; float vol, pitch; };
Req s_q[32];
volatile int s_qr, s_qw;

float DUR[S_COUNT];
void durations()
{
    for (float &d : DUR) d = 0.3f;
    DUR[S_FLIP_UP] = 0.16f; DUR[S_FLIP_DOWN] = 0.1f; DUR[S_HIT_RAIL] = 0.08f; DUR[S_HIT_RUBBER] = 0.07f;
    DUR[S_HIT_FLIP] = 0.07f; DUR[S_BALLHIT] = 0.1f; DUR[S_BUMPER] = 0.3f; DUR[S_SLING] = 0.12f; DUR[S_DROP] = 0.2f;
    DUR[S_DROP_RESET] = 0.3f; DUR[S_STANDUP] = 0.25f; DUR[S_HOLE_IN] = 0.9f; DUR[S_HOLE_OUT] = 0.3f; DUR[S_SPIN] = 0.03f;
    DUR[S_LANE] = 0.5f; DUR[S_LANES_DONE] = 0.9f; DUR[S_LAUNCH] = 0.5f; DUR[S_PULL] = 0.05f; DUR[S_DRAIN] = 1.1f;
    DUR[S_SAVE] = 0.7f; DUR[S_JACKPOT] = 1.8f; DUR[S_MULTIBALL] = 1.8f; DUR[S_EXTRA] = 1.2f; DUR[S_TILT] = 0.9f;
    DUR[S_WARN] = 0.45f; DUR[S_SKILL] = 1.0f; DUR[S_ORBIT] = 0.6f; DUR[S_BONUS_TICK] = 0.12f; DUR[S_LOCK] = 0.8f;
    DUR[S_MYSTERY] = 0.8f; DUR[S_START] = 1.2f; DUR[S_GAMEOVER] = 1.6f; DUR[S_CLICK] = 0.02f; DUR[S_SUPER] = 0.9f;
}

void start_voice(const Req &r)
{
    // steal the oldest voice playing the same sound (rapid hits), else a free one, else the oldest
    int best = -1;
    float bt = -1;
    for (int i = 0; i < NV; i++)
        if (V[i].on && V[i].sfx == r.sfx && V[i].t < 0.02f) return;   // (just started: once is enough)
    for (int i = 0; i < NV; i++)
        if (!V[i].on) { best = i; break; }
    if (best < 0)
        for (int i = 0; i < NV; i++)
            if (V[i].t > bt) { bt = V[i].t; best = i; }
    Voice &v = V[best];
    memset(&v, 0, sizeof v);
    v.f = SVF();
    v.sfx = r.sfx; v.vol = r.vol; v.pitch = r.pitch; v.dur = DUR[r.sfx]; v.on = true;
    switch (r.sfx) {
        case S_HIT_RUBBER: v.f.set(520, 0.3f); break;
        case S_SLING: v.f.set(1800, 0.5f); break;
        case S_HOLE_IN: v.f.set(180, 0.2f); break;
        case S_LAUNCH: v.f.set(900, 0.2f); break;
        case S_JACKPOT: case S_MULTIBALL: case S_SKILL: case S_SUPER: v.f.set(3000, 0.3f); break;
        case S_DRAIN: case S_TILT: v.f.set(900, 0.4f); break;
        case S_FLIP_UP: case S_FLIP_DOWN: v.f.set(1150, 0.75f); break;
        default: v.f.set(2500, 0.5f); break;
    }
}

inline float env(float t, float a, float d) { return t < a ? t / a : expf(-(t - a) * d); }
inline float bellv(float t, float f) { return expf(-t * 4) * (fs(f * t) + 0.45f * fs(f * 2.76f * t) * expf(-t * 4) + 0.2f * fs(f * 5.4f * t) * expf(-t * 9)); }
float NOTE[128];
inline float note(int n) { return NOTE[n & 127]; }
float arp(float t, const int *notes, int n, float step, float (*wave)(float), float decay)   // a quick run of notes
{
    int i = (int)(t / step);
    if (i >= n) i = n - 1;
    float tt = t - i * step;
    return wave(note(notes[i]) * tt) * expf(-tt * decay);
}
float sqw(float p) { return sq(p) * 0.6f; }
float sinw(float p) { return fs(p); }
float saww(float p) { return sw(p) * 0.6f; }

float voice(Voice &v)
{
    float t = v.t;
    v.t += INV;
    if (t > v.dur) { v.on = false; return 0; }
    float p = v.pitch, s = 0;
    float n = noise();
    switch (v.sfx) {
        case S_FLIP_UP: {   // the coil: a deep thump, a click, the bat slapping its stop
            float f = 55 + 70 * expf(-t * 60);
            v.ph[0] += f * INV;
            s = fs(v.ph[0]) * expf(-t * 30) * 0.9f + n * expf(-t * 900) * 0.6f;
            if (t > 0.022f) { v.f.run(n); s += v.f.bp * expf(-(t - 0.022f) * 55) * 1.4f; }
            break;
        }
        case S_FLIP_DOWN:
            v.f.run(n);
            s = v.f.bp * expf(-t * 70) * 1.0f;
            v.ph[0] += 80 * INV;
            s += fs(v.ph[0]) * expf(-t * 50) * 0.3f;
            break;
        case S_HIT_RAIL:   // steel on steel
            v.ph[0] += 2900 * p * INV; v.ph[1] += 4730 * p * INV;
            s = (fs(v.ph[0]) * 0.6f + fs(v.ph[1]) * 0.4f) * expf(-t * 85) + n * expf(-t * 1500) * 0.5f;
            break;
        case S_HIT_RUBBER:
            v.f.run(n);
            v.ph[0] += 190 * INV;
            s = v.f.lp * expf(-t * 70) * 1.6f + fs(v.ph[0]) * expf(-t * 55) * 0.5f;
            break;
        case S_HIT_FLIP:
            v.ph[0] += 880 * p * INV;
            s = fs(v.ph[0]) * expf(-t * 75) * 0.7f + n * expf(-t * 1200) * 0.5f;
            break;
        case S_BALLHIT:
            v.ph[0] += 3400 * INV; v.ph[1] += 5150 * INV;
            s = (fs(v.ph[0]) + fs(v.ph[1]) * 0.6f) * expf(-t * 55) * 0.6f;
            break;
        case S_BUMPER: {   // THWOCK: the coil, the snap of the skirt, and a little "pew" from space
            float f = 45 + 60 * expf(-t * 30);
            v.ph[0] += f * INV;
            float pew = (900 * expf(-t * 9) + 240) * p;
            v.ph[1] += pew * INV;
            s = fs(v.ph[0]) * expf(-t * 18) * 1.0f + n * expf(-t * 260) * 0.8f + fs(v.ph[1]) * expf(-t * 11) * 0.35f;
            break;
        }
        case S_SLING:
            v.f.run(n);
            v.ph[0] += 110 * INV;
            s = v.f.bp * expf(-t * 110) * 2.0f + fs(v.ph[0]) * expf(-t * 38) * 0.7f;
            break;
        case S_DROP: {
            v.f.run(n);
            v.ph[0] += (1200 * expf(-t * 12) + 250) * INV;
            s = v.f.bp * expf(-t * 90) * 1.2f + sq(v.ph[0]) * expf(-t * 14) * 0.15f;
            break;
        }
        case S_DROP_RESET: {   // the bank pops back up: three clacks
            float tt = fmodf(t, 0.07f);
            v.ph[0] += 90 * INV;
            s = (fs(v.ph[0]) * expf(-tt * 50) * 0.6f + n * expf(-tt * 400) * 0.5f) * (t < 0.21f ? 1 : 0);
            break;
        }
        case S_STANDUP:
            v.ph[0] += 1480 * INV;
            s = n * expf(-t * 800) * 0.5f + fs(v.ph[0] + 0.8f * fs(v.ph[0] * 1.41f)) * expf(-t * 14) * 0.35f;
            break;
        case S_HOLE_IN: {   // swallowed by the black hole
            float f = 40 + 300 * expf(-t * 4);
            v.ph[0] += f * INV;
            v.f.run(n);
            s = fs(v.ph[0]) * env(t, 0.02f, 3) * 0.8f + v.f.lp * env(t, 0.1f, 2.5f) * 2.0f;
            break;
        }
        case S_HOLE_OUT: {
            v.ph[0] += (70 + 30 * expf(-t * 30)) * INV;
            v.ph[1] += (200 + 1500 * t) * INV;
            s = fs(v.ph[0]) * expf(-t * 22) * 0.9f + n * expf(-t * 300) * 0.7f + sq(v.ph[1]) * expf(-t * 9) * 0.1f;
            break;
        }
        case S_SPIN:   // the spinner's click
            s = n * expf(-t * 900) * 0.6f + fs(t * 2100 * p) * expf(-t * 300) * 0.4f;
            break;
        case S_LANE:
            s = bellv(t, 1320 * p) * 0.35f;
            break;
        case S_LANES_DONE: {
            static const int N[4] = {72, 76, 79, 84};
            s = arp(t, N, 4, 0.11f, sinw, 6) * 0.45f + arp(t, N, 4, 0.11f, sqw, 9) * 0.12f;
            break;
        }
        case S_LAUNCH: {   // the plunger: a thunk, the spring, the whoosh up the lane
            v.ph[0] += (130 + 25 * fs(t * 30) * expf(-t * 8)) * INV;
            v.f.run(n);
            s = (fs(v.ph[0]) * expf(-t * 12) * 0.6f + n * expf(-t * 500) * 0.6f + v.f.bp * env(t, 0.05f, 6) * 0.6f) * v.vol;
            break;
        }
        case S_DRAIN: {   // the sad one
            float f = 330 * expf(-t * 1.6f);
            v.ph[0] += f * INV; v.ph[1] += f * 1.01f * INV;
            v.f.run((sw(v.ph[0]) + sw(v.ph[1])) * 0.5f);
            s = v.f.lp * env(t, 0.02f, 1.6f) * 0.7f + fs(t * 60) * expf(-t * 15) * 0.6f;
            break;
        }
        case S_SAVE: {
            static const int N[5] = {67, 71, 74, 79, 83};
            s = arp(t, N, 5, 0.09f, sqw, 7) * 0.3f + arp(t, N, 5, 0.09f, sinw, 4) * 0.3f;
            break;
        }
        case S_JACKPOT: {   // a fanfare, a sweep and a gong-ish bell
            static const int N[8] = {60, 64, 67, 72, 76, 79, 84, 88};
            float a = arp(t, N, 8, 0.07f, saww, 3) * 0.35f;
            if ((v.n++ & 15) == 0) v.f.set(400 + 6000 * fminf(t / 1.2f, 1), 0.6f);   // (every 0.5 ms: a tanf each)
            v.f.run(n);
            s = a + v.f.bp * env(t, 0.6f, 2) * 0.25f + bellv(t, 523) * 0.25f + (t > 0.56f ? bellv(t - 0.56f, 1047) * 0.3f : 0);
            break;
        }
        case S_MULTIBALL: {   // sirens rising, three times
            float tt = fmodf(t, 0.6f);
            v.ph[0] += (300 + 1200 * tt / 0.6f) * INV;
            v.ph[1] += (302 + 1210 * tt / 0.6f) * 1.5f * INV;
            s = (sq(v.ph[0]) * 0.18f + sw(v.ph[1]) * 0.18f) * (1 - tt / 0.6f * 0.5f);
            break;
        }
        case S_EXTRA: {
            static const int N[6] = {72, 79, 84, 88, 91, 96};
            s = arp(t, N, 6, 0.1f, sinw, 3) * 0.45f;
            break;
        }
        case S_TILT:
            v.ph[0] += 70 * INV;
            v.f.run(sw(v.ph[0]) + sw(v.ph[0] * 1.02f));
            s = v.f.lp * env(t, 0.01f, 2) * 0.8f;
            break;
        case S_WARN:
            s = (t < 0.15f || (t > 0.25f && t < 0.4f)) ? sq(t * 880) * 0.2f : 0;
            break;
        case S_SKILL: {
            v.ph[0] += (300 + 2000 * t) * INV;
            static const int N[3] = {79, 83, 86};
            s = sw(v.ph[0]) * expf(-t * 4) * 0.2f + (t > 0.3f ? arp(t - 0.3f, N, 3, 0.08f, sinw, 4) * 0.4f : 0);
            break;
        }
        case S_ORBIT: {   // a comet: a whoosh and a chime
            if ((v.n++ & 15) == 0) v.f.set(600 + 3000 * fs(t * 0.8f) * fs(t * 0.8f), 0.6f);
            v.f.run(n);
            s = v.f.bp * env(t, 0.15f, 5) * 0.5f + bellv(t, 988 * p) * 0.3f;
            break;
        }
        case S_BONUS_TICK:
            v.ph[0] += 1046 * p * INV;
            s = sq(v.ph[0]) * expf(-t * 25) * 0.2f;
            break;
        case S_LOCK: {
            v.ph[0] += (60 + 50 * expf(-t * 20)) * INV;
            s = fs(v.ph[0]) * expf(-t * 10) * 0.8f + (t > 0.15f ? bellv(t - 0.15f, 659) * 0.35f : 0);
            break;
        }
        case S_MYSTERY:
            v.ph[0] += (600 + 300 * fs(t * 13) + 200 * fs(t * 3.1f)) * INV;
            s = fs(v.ph[0] + 0.5f * fs(v.ph[0] * 2)) * env(t, 0.05f, 4) * 0.35f;
            break;
        case S_START: {
            static const int N[4] = {57, 64, 69, 76};
            s = arp(t, N, 4, 0.12f, saww, 2) * 0.3f + bellv(t, 220) * 0.2f;
            break;
        }
        case S_GAMEOVER: {
            static const int N[5] = {76, 72, 69, 64, 57};
            s = arp(t, N, 5, 0.22f, sqw, 3) * 0.25f;
            break;
        }
        case S_CLICK:
            s = n * expf(-t * 1500) * 0.4f;
            break;
        case S_SUPER: {
            v.ph[0] += (200 + 1800 * t * t) * INV;
            s = (sq(v.ph[0]) * 0.15f + sw(v.ph[0] * 1.5f) * 0.15f) * env(t, 0.02f, 2.5f);
            break;
        }
        default: v.on = false;
    }
    return s * (v.sfx == S_LAUNCH ? 1 : v.vol);
}

// ---------------------------------------------------------------- the ball rolling
SVF f_roll;
volatile float s_roll_target;
float s_roll;

// ---------------------------------------------------------------- the music: a little synth loop
volatile int s_track = T_OFF;
volatile int s_vol = 8, s_mus = 5;
float m_t;             // seconds into the bar
int m_step = -1;
float m_ph[6];
float m_env[6];
uint32_t m_n;
SVF f_bass, f_pad, f_hat;
// A minor, 16 steps a bar, four bars. 0 = rest
const uint8_t BASS[4][16] = {{45, 0, 45, 0, 57, 0, 45, 0, 45, 0, 45, 0, 55, 0, 57, 0}, {41, 0, 41, 0, 53, 0, 41, 0, 41, 0, 41, 0, 52, 0, 53, 0},
                             {43, 0, 43, 0, 55, 0, 43, 0, 43, 0, 43, 0, 50, 0, 55, 0}, {40, 0, 40, 0, 52, 0, 40, 0, 44, 0, 44, 0, 47, 0, 52, 0}};
const uint8_t CHORD[4][3] = {{69, 72, 76}, {65, 69, 72}, {67, 71, 74}, {64, 68, 71}};
const uint8_t LEAD[4][16] = {{81, 0, 0, 79, 0, 76, 0, 0, 74, 0, 76, 0, 0, 0, 0, 0}, {77, 0, 0, 76, 0, 72, 0, 0, 74, 0, 72, 0, 69, 0, 0, 0},
                             {79, 0, 0, 77, 0, 74, 0, 0, 79, 0, 81, 0, 83, 0, 0, 0}, {80, 0, 0, 0, 76, 0, 0, 0, 71, 0, 74, 0, 76, 0, 0, 0}};
float music_sample()
{
    int tr = s_track;
    if (tr == T_OFF || s_mus == 0) { for (float &e : m_env) e *= 0.999f; return 0; }
    float bpm = tr == T_MULTIBALL ? 138 : tr == T_ATTRACT ? 96 : 118;
    float step_t = 60.f / bpm / 4;
    m_t += INV;
    int step = (int)(m_t / step_t);
    if (step >= 64) { m_t -= 64 * step_t; step -= 64; }
    int bar = step / 16, st = step % 16;
    float tin = m_t - step * step_t;
    if (step != m_step) {   // a new sixteenth
        m_step = step;
        if (BASS[bar][st] && tr != T_ATTRACT) m_env[0] = 1;
        if (st % 2 == 0) m_env[1] = tr == T_ATTRACT ? 0.5f : 0.7f;   // the arpeggio
        if (tr != T_ATTRACT && st % 4 == 2) m_env[2] = 1;           // hi-hat
        if (tr != T_ATTRACT && st % 8 == 0) m_env[3] = 1;           // kick
        if (tr == T_MULTIBALL && st % 8 == 4) m_env[4] = 1;         // snare
        if (tr == T_MULTIBALL && LEAD[bar][st]) m_env[5] = 1;
    }
    float s = 0;
    // bass
    int bn = BASS[bar][st] ? BASS[bar][st] : BASS[bar][st > 0 ? st - 1 : 0];
    m_ph[0] += note(bn) * INV;
    if ((m_n++ & 15) == 0) f_bass.set(300 + 1400 * m_env[0], 0.55f);   // (every 0.5 ms: a tanf each)
    f_bass.run(sw(m_ph[0]) + sw(m_ph[0] * 1.005f));
    s += f_bass.lp * m_env[0] * 0.32f;
    m_env[0] *= 0.99985f;
    // arpeggio over the bar's chord
    int cn = CHORD[bar][(st / 2) % 3] + ((st / 6) % 2) * 12;
    m_ph[1] += note(cn) * INV;
    s += (sq(m_ph[1]) * 0.5f + fs(m_ph[1]) * 0.5f) * m_env[1] * m_env[1] * 0.07f;
    m_env[1] *= 0.9996f;
    // a soft pad
    float pad = 0;
    for (int k = 0; k < 3; k++) pad += sw(note(CHORD[bar][k] - 12) * m_t * (1 + k * 0.002f));
    f_pad.run(pad);
    s += f_pad.lp * (tr == T_ATTRACT ? 0.08f : 0.045f);
    // drums
    if (m_env[2] > 0.001f) { f_hat.run(noise()); s += f_hat.hp * m_env[2] * 0.05f; m_env[2] *= 0.9985f; }
    if (m_env[3] > 0.001f) { float f = 45 + 110 * m_env[3] * m_env[3]; m_ph[3] += f * INV; s += fs(m_ph[3]) * m_env[3] * 0.4f; m_env[3] *= 0.9993f; }
    if (m_env[4] > 0.001f) { s += noise() * m_env[4] * 0.12f; m_env[4] *= 0.9988f; }
    if (m_env[5] > 0.001f) {
        int ln = LEAD[bar][st];
        for (int k = st; !ln && k >= 0; k--) ln = LEAD[bar][k];
        m_ph[5] += note(ln) * (1 + 0.006f * fs(m_t * 5.5f)) * INV;
        s += (sw(m_ph[5]) * 0.5f + sq(m_ph[5] * 0.5f) * 0.2f) * m_env[5] * 0.09f;
        m_env[5] *= 0.99993f;
    }
    (void)tin;
    return s * s_mus * 0.1f;
}

// ---------------------------------------------------------------- the mix
float hp_x, hp_y, lim = 1;
void block(int16_t *out, int n)
{
    while (s_qr != s_qw) { start_voice(s_q[s_qr & 31]); s_qr = s_qr + 1; }
    // the rolling ball: rumble that brightens with speed
    float rt = s_roll_target;
    for (int i = 0; i < n; i++) {
        s_roll += (rt - s_roll) * 0.0015f;
        float s = 0;
        if (s_roll > 20) {
            float k = fminf(s_roll / 2600, 1.2f);
            if ((i & 15) == 0) f_roll.set(140 + s_roll * 0.35f, 0.25f);
            f_roll.run(noise());
            s += f_roll.lp * k * 0.55f;
        }
        for (int v = 0; v < NV; v++) if (V[v].on) s += voice(V[v]);
        s += music_sample();
        s *= s_vol * 0.11f;
        // the speaker: a high-pass, and a limiter that turns down rather than clips
        const float a = 0.985f;
        float y = a * (hp_y + s - hp_x); hp_x = s; hp_y = y;
        float ax = fabsf(y) * lim;
        if (ax > 0.62f) lim = 0.62f / fabsf(y);
        else lim += (1 - lim) * 0.00012f;
        float o = y * lim;
        o = o > 0.7f ? 0.7f : o < -0.7f ? -0.7f : o;
        out[i] = (int16_t)(o * 32000);
    }
}

volatile uint32_t s_busy_us;
void task(void *)
{
    static int16_t buf[64];
    for (;;) {
        int64_t t0 = esp_timer_get_time();
        block(buf, 64);
        s_busy_us = s_busy_us + (uint32_t)(esp_timer_get_time() - t0);
        audio::write(buf, 64, true);
    }
}

}  // namespace

void start()
{
    for (int i = 0; i <= 1024; i++) SIN[i] = sinf(i * TAU / 1024);
    for (int i = 0; i < 128; i++) NOTE[i] = 440.f * powf(2.f, (i - 69) / 12.f);
    durations();
    f_hat.set(7000, 0.2f);
    f_pad.set(900, 0.2f);
    xTaskCreatePinnedToCore(task, "sound", 4096, nullptr, 22, nullptr, 1);
}
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
void play(int sfx, float vol, float pitch)
{
    if (sfx < 0 || sfx >= S_COUNT || vol <= 0.01f) return;
    portENTER_CRITICAL(&s_mux);
    if (s_qw - s_qr < 32) {
        s_q[s_qw & 31] = {(uint8_t)sfx, vol, pitch};
        s_qw = s_qw + 1;
    }
    portEXIT_CRITICAL(&s_mux);
}
void roll(float speed, float) { s_roll_target = speed; }
void music(int track) { s_track = track; }
void volume(int v) { s_vol = v; }
void music_level(int v) { s_mus = v; }
unsigned busy_us() { uint32_t v = s_busy_us; s_busy_us = 0; return v; }

}  // namespace sound
