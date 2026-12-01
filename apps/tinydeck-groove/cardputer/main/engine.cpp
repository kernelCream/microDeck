// The sound. Everything is synthesized (no samples): five drum voices, a mono bass, a mono lead and a
// four-voice chord synth, mixed with a tempo-synced delay, a small reverb, sidechain "pump" from the
// kick, a DJ filter on the XY pad, stutter and lo-fi dust. The sequencer clock lives here too, counted
// in samples, so timing is exact whatever the screens are doing. Runs alone on core 1.
#include "engine.h"
#include "song.h"
#include "audio.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <math.h>
#include <string.h>

namespace engine {
namespace {

constexpr float SR = (float)SAMPLE_RATE;
constexpr float INV_SR = 1.0f / SR;
constexpr int BLOCK = 64;
constexpr float TWO_PI = 6.2831853f;

// ---------------------------------------------------------------- small DSP parts
uint32_t s_rng = 0x1234567;
inline float noise()
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (int32_t)s_rng * (1.0f / 2147483648.0f);
}
inline float rnd01() { return (noise() + 1) * 0.5f; }

inline float fsin(float ph)   // ph in turns; fast parabolic sine, good to ~0.1 %
{
    ph -= (float)(int)ph;
    if (ph < 0) ph += 1;
    float x = ph * TWO_PI - 3.14159265f;   // -pi..pi, sin(x + pi) = -sin(x)
    float y = 1.27323954f * x - 0.405284735f * x * fabsf(x);
    y = 0.225f * (y * fabsf(y) - y) + y;
    return -y;
}

inline float decay_coef(float seconds) { return seconds <= 0 ? 0 : expf(-1.0f / (seconds * SR)); }

inline float soft(float x)   // tanh-like, exact limit +-1
{
    if (x > 3) return 1;
    if (x < -3) return -1;
    return x * (27 + x * x) / (27 + 9 * x * x);
}
inline float clamp1(float x) { return x > 1 ? 1 : x < -1 ? -1 : x; }

inline float p01(uint8_t v) { return v * (1.0f / 127.0f); }
inline float expmap(uint8_t v, float lo, float hi) { return lo * powf(hi / lo, p01(v)); }

inline float midi_hz(float m) { return 440.0f * powf(2.0f, (m - 69.0f) / 12.0f); }

inline float blep(float t, float dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1; }
    if (t > 1 - dt) { t = (t - 1) / dt; return t * t + t + t + 1; }
    return 0;
}

// wave: 0 saw, 1 square, 2 triangle, 3 pulse 25 %
struct Osc {
    float ph = 0, tri = 0;
    inline float run(float hz, int wave)
    {
        float dt = hz * INV_SR;
        if (dt > 0.45f) dt = 0.45f;
        float o;
        switch (wave) {
            case 0: o = 2 * ph - 1 - blep(ph, dt); break;
            case 2: {
                float sq = (ph < 0.5f ? 1.f : -1.f) + blep(ph, dt) - blep(ph + 0.5f - (ph >= 0.5f), dt);
                tri = tri * 0.998f + sq * 4 * dt;   // leaky integration of the square
                o = tri;
                break;
            }
            case 3: o = (ph < 0.25f ? 1.f : -1.f) + blep(ph, dt) - blep(ph + 0.75f - (ph >= 0.25f), dt); break;
            default: o = (ph < 0.5f ? 1.f : -1.f) + blep(ph, dt) - blep(ph + 0.5f - (ph >= 0.5f), dt); break;
        }
        ph += dt;
        if (ph >= 1) ph -= 1;
        return o;
    }
};

// Zavalishin state-variable filter (stable when swept fast).
struct SVF {
    float ic1 = 0, ic2 = 0, lp = 0, bp = 0, hp = 0;
    inline void run(float x, float hz, float res)
    {
        if (hz > 12000) hz = 12000;
        if (hz < 20) hz = 20;
        float w = 3.14159265f * hz * INV_SR;
        float w2 = w * w;
        float g = w * (15 - w2) / (15 - 6 * w2);   // tan(w), Pade
        float k = 2 - 1.96f * res;
        float a1 = 1 / (1 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        float v3 = x - ic2;
        float v1 = a1 * ic1 + a2 * v3;
        float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;
        lp = v2;
        bp = v1;
        hp = x - k * v1 - v2;
    }
};

const uint8_t *prm(int t) { return song::S.prm[t]; }

// ---------------------------------------------------------------- drums
struct Kick {
    float ph, base, sweep, penv, pc, amp, ac, click, drive, vel;
    void trig(float v)
    {
        const uint8_t *p = prm(TR_KICK);
        base = 36 + p01(p[0]) * 44;
        sweep = base * (1.5f + p01(p[3]) * 7);
        penv = 1;
        pc = decay_coef(0.012f + p01(p[3]) * 0.03f);
        amp = 1;
        ac = decay_coef(0.06f + p01(p[1]) * p01(p[1]) * 1.4f);
        click = p01(p[2]) * 0.6f;
        drive = 1 + p01(p[4]) * 6;
        vel = v;
        ph = 0;
    }
    inline float run()
    {
        if (amp < 0.0005f) return 0;
        float f = base + sweep * penv;
        penv *= pc;
        ph += f * INV_SR;
        float s = fsin(ph) * amp;
        amp *= ac;
        s += noise() * click;
        click *= 0.94f;
        return soft(s * drive) * vel * (drive > 1.5f ? 1.0f / soft(drive) : 1.0f);
    }
} s_kick;

struct Snare {
    float ph1, ph2, f1, f2, tamp, tc, namp, nc, mix, vel;
    SVF bpf;
    float tone_hz;
    void trig(float v)
    {
        const uint8_t *p = prm(TR_SNARE);
        float t = 0.7f + p01(p[0]) * 0.8f;
        f1 = 180 * t;
        f2 = 330 * t;
        tamp = 1;
        tc = decay_coef(0.04f + p01(p[3]) * 0.08f);
        namp = 1;
        nc = decay_coef(0.06f + p01(p[1]) * 0.35f);
        mix = p01(p[2]);
        tone_hz = 2500 + mix * 4000;
        vel = v;
    }
    inline float run()
    {
        if (namp < 0.0005f && tamp < 0.0005f) return 0;
        ph1 += f1 * INV_SR;
        ph2 += f2 * INV_SR;
        float body = (fsin(ph1) + 0.6f * fsin(ph2)) * tamp;
        tamp *= tc;
        bpf.run(noise(), tone_hz, 0.2f);
        float n = (bpf.hp * 0.6f + bpf.bp) * namp;
        namp *= nc;
        float d = 1 + p01(prm(TR_SNARE)[4]) * 4;
        return soft((body * (1.1f - mix) + n * (0.4f + mix)) * d) * vel;
    }
} s_snare;

struct Clap {
    float env, ec, tail, tlc, vel;
    int t, bursts;
    SVF bpf;
    float hz;
    void trig(float v)
    {
        const uint8_t *p = prm(TR_CLAP);
        hz = 900 + p01(p[0]) * 1400;
        tail = 0;
        tlc = decay_coef(0.05f + p01(p[1]) * 0.45f);
        t = 0;
        bursts = 3 + p[3] / 43;
        env = 1;
        ec = decay_coef(0.004f);
        vel = v;
    }
    inline float run()
    {
        if (t > SR) return 0;
        int burst_len = (int)(0.009f * SR);
        if (t < burst_len * bursts) {
            if (t % burst_len == 0) env = 1;
            if (t == burst_len * (bursts - 1)) tail = 1;
        }
        t++;
        float a = env + tail * 0.8f;
        env *= ec;
        tail *= tlc;
        bpf.run(noise(), hz, 0.35f + p01(prm(TR_CLAP)[2]) * 0.4f);
        float d = 1 + p01(prm(TR_CLAP)[4]) * 4;
        return soft(bpf.bp * a * 2.2f * d) * vel;
    }
} s_clap;

struct Hat {
    float amp, ac, vel, mix;
    float ph[6];
    SVF hpf;
    float hz;
    void trig(float v, bool open)
    {
        const uint8_t *p = prm(TR_HAT);
        amp = 1;
        float d = 0.015f + p01(p[1]) * 0.1f;
        ac = decay_coef(open ? d * 5 + 0.15f : d);
        hz = 6000 + p01(p[0]) * 5000;
        mix = p01(p[2]);   // 0 = noise, 1 = metallic
        vel = v;
    }
    inline float run()
    {
        if (amp < 0.0005f) return 0;
        static const float F[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f};
        float m = 0;
        float k = 1 + p01(prm(TR_HAT)[3]) * 1.5f;
        for (int i = 0; i < 6; i++) {
            ph[i] += F[i] * k * INV_SR;
            if (ph[i] >= 1) ph[i] -= 1;
            m += ph[i] < 0.5f ? 1 : -1;
        }
        float x = noise() * (1 - mix) + m * 0.25f * mix;
        hpf.run(x, hz, 0.3f);
        float o = hpf.hp * amp;
        amp *= ac;
        return o * vel * 0.9f;
    }
} s_hat;

// Perc: the VARI knob picks tom, rim, cowbell or blip.
struct Perc {
    float ph, ph2, f, sweep, penv, pc, amp, ac, vel;
    int kind;
    SVF bpf;
    void trig(float v)
    {
        const uint8_t *p = prm(TR_PERC);
        kind = p[5] / 32;
        float t = p01(p[0]);
        amp = 1;
        penv = 1;
        vel = v;
        ph = ph2 = 0;
        switch (kind) {
            case 0: f = 90 + t * 160; sweep = f * 0.8f; pc = decay_coef(0.05f); ac = decay_coef(0.1f + p01(p[1]) * 0.5f); break;
            case 1: f = 1200 + t * 1400; sweep = 0; pc = 0; ac = decay_coef(0.012f + p01(p[1]) * 0.03f); break;
            case 2: f = 540 * (0.8f + t * 0.5f); sweep = 0; pc = 0; ac = decay_coef(0.05f + p01(p[1]) * 0.3f); break;
            default: f = 400 + t * 1600; sweep = f * 2; pc = decay_coef(0.02f); ac = decay_coef(0.04f + p01(p[1]) * 0.2f); break;
        }
    }
    inline float run()
    {
        if (amp < 0.0005f) return 0;
        float hz = f + sweep * penv;
        penv *= pc;
        ph += hz * INV_SR;
        if (ph >= 1) ph -= 1;
        float o;
        if (kind == 0) o = fsin(ph);
        else if (kind == 1) o = (ph < 0.5f ? 1 : -1) * 0.6f + noise() * 0.4f * amp;
        else if (kind == 2) {
            ph2 += hz * 1.48f * INV_SR;
            if (ph2 >= 1) ph2 -= 1;
            bpf.run((ph < 0.5f ? 1 : -1) + (ph2 < 0.5f ? 1 : -1), 2600, 0.5f);
            o = bpf.bp * 1.3f;
        } else o = ph < 0.5f ? 0.7f : -0.7f;
        o *= amp;
        amp *= ac;
        float d = 1 + p01(prm(TR_PERC)[4]) * 4;
        return soft(o * d) * vel * (0.7f + p01(prm(TR_PERC)[2]) * 0.5f);
    }
} s_perc;

// ---------------------------------------------------------------- synths
float note_hz(int t, int deg)
{
    const gv_global_t &g = song::S.g;
    int oct = t == TR_BASS ? 2 : 3;   // lead degrees run 7..14, i.e. an octave above its base
    int sh = g.octave[t - TR_BASS] - 4;
    int m = 12 * (oct + 1 + sh) + g.key + gv_degree_semis(g.scale, deg);
    return midi_hz((float)m);
}

struct Mono {   // bass and lead
    int track;
    Osc o1, o2;
    SVF f;
    float hz = 110, target = 110, glide = 0;
    float amp = 0, fenv = 0, ac, fc, rel;
    float vel = 1, accent = 0;
    int gate = 0;   // samples left with the key down
    void trig(int deg, float v, bool acc, bool slide, int gate_samples)
    {
        const uint8_t *p = prm(track);
        target = note_hz(track, deg);
        float gl = 0.01f + p01(p[5]) * 0.25f;
        if (slide && amp > 0.01f) glide = 1 - expf(-1.0f / (gl * SR));
        else { hz = target; glide = 0; }
        float dec = 0.05f + p01(p[4]) * p01(p[4]) * 1.8f;
        ac = decay_coef(dec);
        fc = decay_coef(dec * 0.5f);
        rel = decay_coef(0.02f);
        vel = v;
        accent = acc ? 1 : 0;
        gate = gate_samples;
        if (!slide || amp < 0.01f) { fenv = 1; amp = 1; }
    }
    inline float run()
    {
        if (amp < 0.0003f && gate <= 0) return 0;
        const uint8_t *p = prm(track);
        if (glide > 0) hz += (target - hz) * glide;
        int wave = p[0] / 32;
        float s = o1.run(hz, wave);
        if (track == TR_LEAD) s = 0.6f * (s + o2.run(hz * 1.006f, wave));
        else s += 0.5f * o2.run(hz * 0.5f, 2);   // bass: a sub an octave down
        float cut = expmap(p[1], 60, 6000) * (1 + (p01(p[3]) * 6 + accent * 3) * fenv);
        f.run(s, cut, p01(p[2]) * 0.92f + accent * 0.05f);
        fenv *= fc;
        float o = f.lp * amp * vel * (1 + accent * 0.35f);
        if (gate > 0) { gate--; amp *= ac; }
        else amp *= rel;
        return o * 0.85f;   // clean: no saturation on the synths
    }
} s_bass{TR_BASS}, s_lead{TR_LEAD};

struct Chord {
    Osc o[4][2];
    SVF f;
    float hz[4];
    int nv = 0;
    float amp = 0, att = 0, attc, ac, rel, fenv, fc, vel = 1;
    int gate = 0;
    bool attacking = false;
    void trig(int deg, float v, bool acc, int gate_samples)
    {
        const uint8_t *p = prm(TR_CHORD);
        int spread = p[3] / 32;   // 0 triad, 1 seventh, 2 open, 3 with the root an octave down
        static const int8_t shapes[4][4] = {{0, 2, 4, 0}, {0, 2, 4, 6}, {0, 4, 7, 9}, {-7, 0, 2, 4}};
        static const uint8_t counts[4] = {3, 4, 4, 4};
        nv = counts[spread];
        for (int i = 0; i < nv; i++) hz[i] = note_hz(TR_CHORD, deg + shapes[spread][i]);
        attc = 1 - expf(-1.0f / ((0.002f + p01(p[5]) * p01(p[5]) * 0.6f) * SR));
        ac = decay_coef(0.1f + p01(p[4]) * p01(p[4]) * 2.5f);
        fc = decay_coef(0.15f + p01(p[4]) * 0.6f);
        rel = decay_coef(0.06f + p01(p[4]) * 0.3f);
        attacking = true;
        fenv = 1;
        vel = v * (acc ? 1.2f : 1.0f);
        gate = gate_samples;
    }
    inline float run()
    {
        if (amp < 0.0003f && !attacking && gate <= 0) return 0;
        const uint8_t *p = prm(TR_CHORD);
        int wave = p[0] / 32;
        float s = 0;
        for (int i = 0; i < nv; i++) s += o[i][0].run(hz[i], wave) + o[i][1].run(hz[i] * 1.004f, wave);
        s *= 0.22f;
        float cut = expmap(p[1], 150, 9000) * (1 + 1.5f * fenv);
        f.run(s, cut, p01(p[2]) * 0.85f);
        fenv *= fc;
        if (attacking) {
            amp += (1.05f - amp) * attc;
            if (amp >= 1) { amp = 1; attacking = false; }
        } else if (gate > 0) amp *= ac;
        else amp *= rel;
        if (gate > 0) gate--;
        return f.lp * amp * vel;
    }
} s_chord;

// ---------------------------------------------------------------- effects
int16_t *s_delay;          // mono delay line
constexpr int DELAY_MAX = 24000;
int s_dpos;
float s_dlp;

struct Comb { float *b; int n, i; float fb, lp; };
struct AP { float *b; int n, i; };
Comb s_comb[4];
AP s_ap[2];
float *s_rvb_mem;

int16_t *s_loop;           // stutter: the last bit of output, replayed while held
constexpr int LOOP_MAX = 16384;
int s_lw, s_lr, s_llen;
volatile bool s_stutter, s_crush;
float s_hold, s_hold_n;

SVF s_dj;
float s_djx = 64, s_space = 0, s_duck = 0;
// Output stage for a tiny speaker: a high-pass below what it can play (that rumble only eats
// headroom and makes the amp clip), then a peak limiter that turns the gain down instead of
// clipping, so loud moments stay clean.
float s_hp1x, s_hp1y, s_hp2x, s_hp2y, s_lim = 1;
volatile bool s_speaker = true;
float s_warm;
float s_dust_lp;

// ---------------------------------------------------------------- sequencer
volatile int s_step = -1;
double s_count = 1;
int s_step_len;
struct Ratchet { int left, every, cnt; uint8_t f, n; } s_rat[GV_TRACKS];
int s_bar;

QueueHandle_t s_events, s_live;
struct Live { uint8_t track, note, vel; };

float s_level[GV_TRACKS + 1];
int16_t s_ring[512];
volatile int s_ring_pos;

bool audible(int t)
{
    const gv_global_t &g = song::S.g;
    if (g.solo) return (g.solo >> t) & 1;
    return !((g.mute >> t) & 1);
}

int step_len(int step)
{
    const gv_global_t &g = song::S.g;
    float base = SR * 60.0f / (g.bpm ? g.bpm : 120) / 4.0f;
    float sw = g.swing * 0.0033f;   // 100 % swing = a dotted (2:1) feel
    return (int)(base * ((step & 1) ? 1 - sw : 1 + sw));
}

void hit(int t, uint8_t f, uint8_t n, int len)
{
    float v = (f & ST_ACCENT) ? 1.0f : 0.78f;
    int gate = (int)(len * 0.8f);
    switch (t) {
        case TR_KICK: s_kick.trig(v); s_duck = 1; break;
        case TR_SNARE: s_snare.trig(v); break;
        case TR_CLAP: s_clap.trig(v); break;
        case TR_HAT: s_hat.trig(v, (f & ST_ACCENT) && !(f & ST_RATCHET)); break;
        case TR_PERC: s_perc.trig(v); break;
        case TR_BASS: s_bass.trig(n, v, f & ST_ACCENT, f & ST_SLIDE, gate); break;
        case TR_LEAD: s_lead.trig(n, v, f & ST_ACCENT, f & ST_SLIDE, gate); break;
        case TR_CHORD: s_chord.trig(n, v, f & ST_ACCENT, gate * 2); break;
    }
}

void do_step()
{
    gv_song_t &S = song::S;
    gv_global_t &g = S.g;
    s_step = (s_step + 1) % GV_STEPS;
    if (s_step == 0) {
        s_bar++;
        if (g.next != g.pattern) g.pattern = g.next;
        else if (g.chain) {
            g.pattern = (uint8_t)((g.pattern + 1) % (g.chain + 1));
            g.next = g.pattern;
        }
    }
    s_step_len = step_len(s_step);
    uint8_t trig = 0, acc = 0;
    for (int t = 0; t < GV_TRACKS; t++) {
        gv_step_t st = S.pat[g.pattern][t][s_step];
        s_rat[t].left = 0;
        if (!(st.f & ST_ON)) continue;
        if ((st.f & ST_CHANCE) && rnd01() < 0.5f) continue;
        trig |= 1 << t;
        if (st.f & ST_ACCENT) acc |= 1 << t;
        if (!audible(t)) continue;
        int r = gv_ratchet(st.f);
        hit(t, st.f, st.n, s_step_len / r);
        if (r > 1) s_rat[t] = {r - 1, s_step_len / r, s_step_len / r, st.f, st.n};
    }
    Event e = {(uint8_t)s_step, g.pattern, trig, acc};
    xQueueSend(s_events, &e, 0);
}

// ---------------------------------------------------------------- the loop
void render(int16_t *out, int n)
{
    gv_song_t &S = song::S;
    gv_global_t &g = S.g;
    Live lv;
    while (xQueueReceive(s_live, &lv, 0) == pdTRUE) {
        if (lv.track == 0xFE) { s_step = -1; s_count = 1; continue; }   // rewind
        hit(lv.track, lv.vel > 100 ? ST_ACCENT : 0, lv.note, step_len(0));
    }
    // per block: send levels, DJ filter smoothing, delay time
    float send[GV_TRACKS], lvl[GV_TRACKS];
    for (int t = 0; t < GV_TRACKS; t++) {
        send[t] = p01(S.prm[t][P_6_SEND]);
        float l = p01(S.prm[t][P_7_LEVEL]);
        lvl[t] = l * l * 0.55f;   // eight full tracks sum to ~ +6 dB: leave room for that
    }
    float tx = g.fx_down ? g.fx_x : 64;
    s_djx += (tx - s_djx) * 0.08f;
    float ty = g.fx_down ? p01(g.fx_y) : 0;
    s_space += (ty - s_space) * 0.05f;
    int dlen = (int)(SR * 60.0f / (g.bpm ? g.bpm : 120) * 0.75f);   // dotted eighth
    if (dlen > DELAY_MAX - 1) dlen = DELAY_MAX - 1;
    static const float DUCK_DEPTH[STYLE_COUNT] = {0.3f, 0.65f, 0.35f, 0.55f, 0.0f};
    float duck_depth = DUCK_DEPTH[g.style % STYLE_COUNT];
    float duck_c = decay_coef(0.14f);
    float master = g.volume * 0.01f;
    bool lofi = g.style == STYLE_LOFI, chip = g.style == STYLE_CHIP;
    float blk_peak[GV_TRACKS + 1] = {};

    for (int i = 0; i < n; i++) {
        if (g.playing) {
            if (--s_count <= 0) {
                do_step();
                s_count += s_step_len;
            }
            for (int t = 0; t < GV_TRACKS; t++) {
                Ratchet &r = s_rat[t];
                if (r.left > 0 && --r.cnt <= 0) {
                    r.left--;
                    r.cnt = r.every;
                    if (audible(t)) hit(t, r.f & ~ST_ACCENT, r.n, r.every);
                }
            }
        }
        float v[GV_TRACKS] = {s_kick.run(), s_snare.run(), s_clap.run(), s_hat.run(),
                              s_perc.run(), s_bass.run(), s_lead.run(), s_chord.run()};
        float duck = 1 - duck_depth * s_duck;
        s_duck *= duck_c;
        float mix = 0, dsend = 0;
        for (int t = 0; t < GV_TRACKS; t++) {
            float x = v[t] * lvl[t] * (t >= TR_BASS ? duck : 1);
            float a = fabsf(x);
            if (a > blk_peak[t]) blk_peak[t] = a;
            mix += x;
            dsend += x * send[t];
        }
        // delay (with a darkening feedback path) and reverb
        float d = s_delay[(s_dpos - dlen + DELAY_MAX) % DELAY_MAX] * (1.0f / 16384.0f);
        s_dlp += (d - s_dlp) * 0.35f;
        float fb = 0.38f + s_space * 0.4f;
        float w = dsend + s_dlp * fb;
        s_delay[s_dpos] = (int16_t)(clamp1(w * 0.5f) * 32767);
        s_dpos = (s_dpos + 1) % DELAY_MAX;
        mix += d * 0.5f;
        float rin = (mix * 0.12f + dsend * 0.3f) * (0.3f + s_space * 1.8f + (lofi ? 0.4f : 0));
        float rv = 0;
        for (auto &c : s_comb) {
            float y = c.b[c.i];
            c.lp = y * 0.6f + c.lp * 0.4f;
            c.b[c.i] = rin + c.lp * c.fb;
            if (++c.i >= c.n) c.i = 0;
            rv += y;
        }
        for (auto &a : s_ap) {
            float y = a.b[a.i];
            a.b[a.i] = rv + y * 0.5f;
            rv = y - rv;
            if (++a.i >= a.n) a.i = 0;
        }
        mix += rv * 0.25f;
        // DJ filter: left half low-pass, right half high-pass, middle untouched
        if (s_djx < 60) {
            s_dj.run(mix, 18000 * powf(0.012f, (60 - s_djx) / 60), 0.45f);
            mix = s_dj.lp;
        } else if (s_djx > 68) {
            s_dj.run(mix, 20 * powf(150.0f, (s_djx - 68) / 59), 0.45f);
            mix = s_dj.hp;
        } else s_dj.run(mix, 1000, 0);
        // colour
        if (lofi) {
            s_warm += (mix - s_warm) * 0.45f;   // a gentle top-end roll-off
            mix = s_warm;
            float crackle = (s_rng & 0x1FFF) == 0 ? noise() * 0.05f : 0;   // a soft vinyl tick
            s_dust_lp += (noise() - s_dust_lp) * 0.05f;
            mix += crackle + s_dust_lp * 0.01f;
        }
        if (s_crush) {   // the CRUSH button: deliberately rough
            s_hold_n -= 1;
            if (s_hold_n <= 0) { s_hold = mix; s_hold_n = 4; }
            mix = roundf(s_hold * 24) / 24;
        }
        (void)chip;
        // stutter: freeze the last slice and repeat it
        // speaker high-pass (2 x one-pole at ~120 Hz), then the limiter
        float x = mix * master * 2.0f;
        if (s_speaker) {
            const float a = 0.977f;   // exp(-2 pi 120 / 32000)
            float y1 = a * (s_hp1y + x - s_hp1x);
            s_hp1x = x; s_hp1y = y1;
            float y2 = a * (s_hp2y + y1 - s_hp2x);
            s_hp2x = y1; s_hp2y = y2;
            x = y2 * 1.15f;
        }
        float ax = fabsf(x) * s_lim;
        const float thr = 0.55f;   // ~ -5 dBFS: what the speaker takes cleanly
        if (ax > thr) s_lim = thr / fabsf(x);                 // instant attack
        else s_lim += (1 - s_lim) * 0.00025f;                 // ~120 ms release
        float o = x * s_lim;
        o = o > 0.62f ? 0.62f : o < -0.62f ? -0.62f : o;      // never past -4 dBFS
        if (s_stutter) {
            o = s_loop[s_lr] * (1.0f / 32767.0f);
            if (++s_lr >= s_llen) s_lr = 0;
        } else {
            s_loop[s_lw] = (int16_t)(clamp1(o) * 32767);
            s_lw = (s_lw + 1) % LOOP_MAX;
        }
        float a = fabsf(o);
        if (a > blk_peak[GV_TRACKS]) blk_peak[GV_TRACKS] = a;
        int16_t sm = (int16_t)(clamp1(o) * 32000);
        out[i] = sm;
        s_ring[s_ring_pos] = sm;
        s_ring_pos = (s_ring_pos + 1) & 511;
    }
    for (int t = 0; t <= GV_TRACKS; t++) {
        float pk = blk_peak[t];
        s_level[t] = pk > s_level[t] ? pk : s_level[t] * 0.92f;
    }
}

void audio_task(void *)
{
    static int16_t buf[BLOCK];
    for (;;) {
        render(buf, BLOCK);
        audio::write(buf, BLOCK, true);
    }
}

}  // namespace

static void init_buffers()
{
    s_events = xQueueCreate(16, sizeof(Event));
    s_live = xQueueCreate(16, sizeof(Live));
    s_delay = (int16_t *)heap_caps_calloc(DELAY_MAX, 2, MALLOC_CAP_INTERNAL);
    s_loop = (int16_t *)heap_caps_calloc(LOOP_MAX, 2, MALLOC_CAP_INTERNAL);
    static const int comb_n[4] = {810, 862, 927, 984}, ap_n[2] = {403, 320};
    int total = 810 + 862 + 927 + 984 + 403 + 320;
    s_rvb_mem = (float *)heap_caps_calloc(total, sizeof(float), MALLOC_CAP_INTERNAL);
    float *m = s_rvb_mem;
    for (int i = 0; i < 4; i++) { s_comb[i] = {m, comb_n[i], 0, 0.8f, 0}; m += comb_n[i]; }
    for (int i = 0; i < 2; i++) { s_ap[i] = {m, ap_n[i], 0}; m += ap_n[i]; }
}

void start()
{
    init_buffers();
    xTaskCreatePinnedToCore(audio_task, "audio", 6144, nullptr, 22, nullptr, 1);
}

void init_for_test() { init_buffers(); }
void render_for_test(int16_t *out, int n) { render(out, n); }

void play_live(int track, int note, int vel)
{
    Live l = {(uint8_t)track, (uint8_t)note, (uint8_t)vel};
    xQueueSend(s_live, &l, 0);
}

void rewind()
{
    Live l = {0xFE, 0, 0};
    xQueueSend(s_live, &l, 0);
}

bool next_event(Event *e) { return xQueueReceive(s_events, e, 0) == pdTRUE; }

int current_step() { return s_step; }

// Where the next step starts, 0..1 through the current one: lets live notes land on the nearer step.
float step_phase() { return s_step_len ? 1.0f - (float)(s_count / s_step_len) : 0; }

void set_fx(int id, int v)
{
    if (id == FX_STUTTER) {
        if (v && !s_stutter) {
            const gv_global_t &g = song::S.g;
            int len = (int)(SR * 60.0f / (g.bpm ? g.bpm : 120) / (v == 2 ? 2 : 4));   // 1/16 or 1/8
            if (len > LOOP_MAX - 1) len = LOOP_MAX - 1;
            // copy the last slice to the start of the buffer and loop it
            static int16_t tmp[LOOP_MAX];
            for (int i = 0; i < len; i++) tmp[i] = s_loop[(s_lw - len + i + LOOP_MAX) % LOOP_MAX];
            memcpy(s_loop, tmp, len * 2);
            s_llen = len;
            s_lr = 0;
            s_stutter = true;
        } else if (!v) {
            s_stutter = false;
            s_lw = 0;
        }
    } else if (id == FX_CRUSH) s_crush = v != 0;
}

void levels(uint8_t out[GV_TRACKS + 1])
{
    for (int t = 0; t <= GV_TRACKS; t++) {
        float l = s_level[t] * 1.4f;
        out[t] = (uint8_t)(l > 1 ? 255 : l * 255);
    }
}

int scope(int16_t *out, int n)
{
    // the latest n samples, starting at a rising zero crossing so the wave stands still
    int end = s_ring_pos;
    int start = (end - n - 200 + 512) & 511;
    for (int k = 0; k < 200; k++) {
        int i = (start + k) & 511, j = (i + 1) & 511;
        if (s_ring[i] <= 0 && s_ring[j] > 0) { start = j; break; }
    }
    for (int i = 0; i < n; i++) out[i] = s_ring[(start + i) & 511];
    return n;
}

// 16 log-spaced bands from a 256-point FFT of the latest output (on the caller's core).
void spectrum(uint8_t bands[GV_BANDS])
{
    constexpr int N = 256;
    static float re[N], im[N], win[N];
    static bool init = false;
    if (!init) {
        for (int i = 0; i < N; i++) win[i] = 0.5f - 0.5f * cosf(TWO_PI * i / (N - 1));
        init = true;
    }
    int end = s_ring_pos;
    for (int i = 0; i < N; i++) {
        re[i] = s_ring[(end - N + i + 512) & 511] * (1.0f / 32768.0f) * win[i];
        im[i] = 0;
    }
    for (int i = 1, j = 0; i < N; i++) {   // bit reversal
        int bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; }
    }
    for (int len = 2; len <= N; len <<= 1) {
        float a = -TWO_PI / len;
        float wr = cosf(a), wi = sinf(a);
        for (int i = 0; i < N; i += len) {
            float cr = 1, ci = 0;
            for (int k = 0; k < len / 2; k++) {
                int u = i + k, v = u + len / 2;
                float xr = re[v] * cr - im[v] * ci, xi = re[v] * ci + im[v] * cr;
                re[v] = re[u] - xr; im[v] = im[u] - xi;
                re[u] += xr; im[u] += xi;
                float t = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = t;
            }
        }
    }
    static const uint8_t edges[GV_BANDS + 1] = {1, 2, 3, 4, 5, 6, 8, 10, 13, 16, 20, 26, 33, 42, 54, 70, 127};
    static float smooth[GV_BANDS];
    for (int b = 0; b < GV_BANDS; b++) {
        float m = 0;
        for (int k = edges[b]; k < edges[b + 1]; k++) m = fmaxf(m, sqrtf(re[k] * re[k] + im[k] * im[k]));
        float db = 20 * log10f(m + 1e-4f);   // ~ -80..+24
        float v = (db + 48) / 60;
        v = v < 0 ? 0 : v > 1 ? 1 : v;
        smooth[b] = v > smooth[b] ? v : smooth[b] * 0.8f + v * 0.2f;
        bands[b] = (uint8_t)(smooth[b] * 255);
    }
}

}  // namespace engine
