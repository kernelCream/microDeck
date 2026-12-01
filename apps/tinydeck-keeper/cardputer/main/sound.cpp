// The island's sound, synthesized 32000 times a second on core 1: the sea on the rocks, the wind,
// rain, gulls by day and crickets at night, the clockwork ticking, and the keeper's own noises.
#include "sound.h"
#include "game.h"
#include "audio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <string.h>

namespace sound {
namespace {

constexpr float SR = 32000.0f, INV = 1.0f / SR;
uint32_t s_rng = 0x2545F491;
inline float noise()
{
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return (int32_t)s_rng * (1.0f / 2147483648.0f);
}
inline float rnd01() { return noise() * 0.5f + 0.5f; }

float SIN[1025];
inline float fsin(float ph)   // ph in turns
{
    ph -= floorf(ph);
    float x = ph * 1024;
    int i = (int)x;
    return SIN[i] + (SIN[i + 1] - SIN[i]) * (x - i);
}

struct SVF {
    float ic1 = 0, ic2 = 0, lp = 0, bp = 0, hp = 0, a1 = 0, a2 = 0, a3 = 0, k = 2;
    void set(float hz, float res)
    {
        if (hz > 12000) hz = 12000;
        if (hz < 20) hz = 20;
        float g = tanf(3.14159265f * hz * INV);
        k = 2 - 1.96f * res;
        a1 = 1 / (1 + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    inline float run(float x)
    {
        float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        lp = v2; bp = v1; hp = x - k * v1 - v2;
        return lp;
    }
};

// ---------------------------------------------------------------- the ambience
SVF f_wash, f_crash, f_hiss, f_wind, f_whistle, f_rain, f_drip;
float wave_t = 0, wave_len = 7, wave_amp = 1;   // the current wave: seconds into it, its length
float gust = 0.5f, gust_to = 0.5f;
float rain_hp_x, rain_hp_y;

// gulls: a few calls ("kyow"), now and then by day
struct Gull { float t, len, f0, f1, ph, amp; int notes; float gap; };
Gull gull;
float gull_wait = 3;
// crickets
float crick_t[3], crick_rate[3] = {2.3f, 2.9f, 3.4f}, crick_ph;
// the clockwork's tick
float tick_t = 0;
int tick_n = 0;
float ping_ph, ping_env, ping_f;
// the fog signal, repeating while it is on
float horn_wait = 0;

// ---------------------------------------------------------------- one-shot sounds
struct Voice { int cue; float t; float a, b, c; bool on; };
Voice V[8];
SVF vf[8];
void start_cue(int c)
{
    for (int i = 0; i < 8; i++)
        if (!V[i].on) {
            V[i] = {c, 0, 0, 0, 0, true};
            vf[i] = SVF();
            switch (c) {
                case game::CUE_HORN: vf[i].set(700, 0.2f); break;
                case game::CUE_SHIP_HORN: vf[i].set(520, 0.25f); V[i].a = 0.25f + rnd01() * 0.5f; break;   // a ship: near or far
                case game::CUE_THUNDER: vf[i].set(160, 0.1f); V[i].a = 0.5f + rnd01() * 0.5f; break;
                case game::CUE_POUR: vf[i].set(500, 0.5f); break;
                case game::CUE_CLOTH: vf[i].set(2200, 0.3f); break;
                case game::CUE_PENCIL: vf[i].set(4500, 0.4f); break;
                case game::CUE_LAMP_ON: vf[i].set(3500, 0.2f); break;
                case game::CUE_LAMP_OFF: vf[i].set(400, 0.1f); break;
                default: break;
            }
            return;
        }
}
inline float saw(float ph) { ph -= floorf(ph); return ph * 2 - 1; }
inline float bell(float t, float f)   // a struck bell: inharmonic partials, decaying
{
    float e = expf(-t * 2.2f);
    return e * (fsin(f * t) + 0.5f * fsin(f * 2.76f * t) * expf(-t * 3) + 0.25f * fsin(f * 5.4f * t) * expf(-t * 6));
}
inline float click(float t, float f) { return t < 0 ? 0 : fsin(f * t) * expf(-t * 900); }

float voice(Voice &v, SVF &f)
{
    float t = v.t, s = 0;
    v.t += INV;
    switch (v.cue) {
        case game::CUE_HORN: {   // a diaphone: "BEEEE-ohh", with the grunt at the end
            const float L = 2.6f;
            if (t > L + 1.5f) { v.on = false; return 0; }
            float fq = t < L - 0.45f ? 172 : 172 - (t - (L - 0.45f)) * 90;
            float env = t < 0.15f ? t / 0.15f : t < L ? 1 : expf(-(t - L) * 9);
            v.a += fq * INV;
            float x = saw(v.a) + 0.6f * saw(v.a * 2.003f) + 0.3f * noise();
            s = f.run(x) * env * 0.55f;
            break;
        }
        case game::CUE_SHIP_HORN: {   // a steamer's chord, far or near
            const float L = 1.8f;
            if (t > L + 0.6f) { v.on = false; return 0; }
            float env = (t < 0.1f ? t / 0.1f : t < L ? 1 : expf(-(t - L) * 7)) * v.a;
            v.b += 110 * INV; v.c += 131 * INV;
            s = f.run(saw(v.b) + saw(v.c)) * env * 0.5f;
            break;
        }
        case game::CUE_BELL:   // two strikes of the watch bell
            if (t > 3) { v.on = false; return 0; }
            s = bell(t, 880) * 0.18f + (t > 0.45f ? bell(t - 0.45f, 880) * 0.18f : 0);
            break;
        case game::CUE_CHIME:
            if (t > 2.5f) { v.on = false; return 0; }
            s = bell(t, 1047) * 0.12f + (t > 0.18f ? bell(t - 0.18f, 1568) * 0.1f : 0);
            break;
        case game::CUE_WIND:   // the crank's ratchet: three clicks
            if (t > 0.2f) { v.on = false; return 0; }
            s = (click(t, 2300) + click(t - 0.05f, 2100) + click(t - 0.1f, 2400)) * 0.5f;
            break;
        case game::CUE_PENCIL: {   // scratches in the log
            if (t > 0.9f) { v.on = false; return 0; }
            float ph = fmodf(t, 0.22f);
            float env = ph < 0.14f ? sinf(ph / 0.14f * 3.14159f) : 0;
            f.run(noise());
            s = f.bp * env * 0.35f;
            break;
        }
        case game::CUE_LAMP_ON: {   // a match struck, then the wick takes
            if (t > 1.2f) { v.on = false; return 0; }
            f.run(noise());
            float strike = t < 0.09f ? 1 - t / 0.09f : 0;
            float whoomp = t > 0.25f ? sinf(fminf((t - 0.25f) / 0.9f, 1) * 3.14159f) : 0;
            v.a += (noise() - v.a) * 0.02f;
            s = f.hp * strike * 0.6f + v.a * whoomp * 2.5f;
            break;
        }
        case game::CUE_LAMP_OFF:
            if (t > 0.35f) { v.on = false; return 0; }
            s = f.run(noise()) * sinf(t / 0.35f * 3.14159f) * 0.8f;
            break;
        case game::CUE_POUR: {   // oil glugging into the reservoir
            if (t > 1.6f) { v.on = false; return 0; }
            float glug = 0.5f + 0.5f * fsin(t * 7);
            f.run(noise());
            v.a += (900 + 500 * fsin(t * 13)) * INV;
            s = (f.bp * 0.5f + fsin(v.a) * 0.08f) * glug * fminf(1, (1.6f - t) * 3);
            break;
        }
        case game::CUE_CLOTH: {   // polishing the prisms
            if (t > 1.3f) { v.on = false; return 0; }
            f.run(noise());
            s = f.bp * (0.5f + 0.5f * fsin(t * 3.2f)) * 0.35f * fminf(1, (1.3f - t) * 4);
            break;
        }
        case game::CUE_THUNDER: {   // a rumble rolling in
            if (t > 5) { v.on = false; return 0; }
            float env = (t < 0.3f ? t / 0.3f : expf(-(t - 0.3f) * 0.9f)) * (0.7f + 0.3f * fsin(t * 1.7f));
            s = f.run(noise()) * env * 2.2f * v.a;
            break;
        }
        default: v.on = false;
    }
    return s;
}

// ---------------------------------------------------------------- the mix
float hp1x, hp1y, lim = 1;
volatile bool s_mute;

void block(int16_t *out, int n)
{
    using game::W;
    // what the world sounds like now (read once a block)
    int view = W.view % KV_COUNT;
    float sea = view == KV_SHORE ? 1.0f : view == KV_GALLERY ? 0.55f : 0.4f;
    float windk = view == KV_GALLERY ? 1.4f : 1.0f;
    float sw = W.swell, wind = W.wind, rain = W.rain, h = game::hour();
    bool paused = W.paused;
    float vol = W.volume * 0.01f;
    int c;
    while (game::next_cue(&c)) start_cue(c);
    // filters for the block
    f_wash.set(view == KV_GALLERY ? 380 : 650, 0.1f);
    f_crash.set(view == KV_GALLERY ? 900 : 1500, 0.2f);
    f_hiss.set(3800, 0.1f);
    gust += (gust_to - gust) * 0.004f;
    if (fabsf(gust - gust_to) < 0.02f) gust_to = 0.3f + rnd01() * 0.9f;
    float wamp = powf(fminf(wind / 40, 1.3f), 1.5f) * 0.5f * windk * gust;
    f_wind.set(180 + wind * 11 * (0.7f + gust * 0.5f), 0.35f);
    f_whistle.set(700 + wind * 22 * gust, 0.9f);
    float whistle = wind > 18 ? fminf((wind - 18) / 20, 1) * 0.08f * windk * gust : 0;
    f_rain.set(5000, 0.1f);
    f_drip.set(2500 + rnd01() * 2000, 0.85f);
    bool day = h > 6.3f && h < 19.3f && rain < 0.2f && wind < 30;
    bool crickets = (h > 20.5f || h < 4.5f) && wind < 12 && rain < 0.05f && view != KV_ISLAND;
    float tick_k = game::lens_turning() ? (view == KV_GALLERY ? 0.45f : 0.12f) : 0;
    float gull_k = view == KV_ISLAND ? 0.45f : 0.8f;
    // the fog signal repeats while it sounds
    if (W.horn && !paused) {
        horn_wait -= n * INV;
        if (horn_wait <= 0) { start_cue(game::CUE_HORN); horn_wait = 20; }
    } else horn_wait = 3;
    for (int i = 0; i < n; i++) {
        float s = 0;
        if (!paused) {
            // the sea: a wash that swells, crashes and draws back over the stones
            wave_t += INV;
            if (wave_t > wave_len) { wave_t = 0; wave_len = 5.5f + rnd01() * 3 - sw * 1.5f; wave_amp = 0.6f + rnd01() * 0.6f; }
            float u = wave_t / wave_len;
            float rise = u < 0.45f ? u / 0.45f : 1;
            float crash = u > 0.45f ? expf(-(u - 0.45f) * 9) : 0;
            float back = u > 0.5f ? expf(-(u - 0.5f) * 4) * (u - 0.5f) * 4 : 0;
            float nz = noise();
            f_wash.run(nz);
            f_crash.run(nz);
            f_hiss.run(nz);
            float seak = sea * (0.35f + sw * 0.9f) * wave_amp;
            s += f_wash.lp * (0.25f + 0.35f * rise * rise) * seak * 1.6f;
            s += f_crash.lp * crash * crash * seak * 1.1f;
            s += f_hiss.hp * back * seak * 0.12f;
            // the wind
            float nz2 = noise();
            f_wind.run(nz2);
            s += f_wind.bp * wamp;
            if (whistle > 0) { f_whistle.run(nz2); s += f_whistle.bp * whistle; }
            // rain: a hiss, and drops
            if (rain > 0.02f) {
                float x = noise();
                float y = 0.9f * (rain_hp_y + x - rain_hp_x); rain_hp_x = x; rain_hp_y = y;
                s += y * rain * 0.12f;
                if (rnd01() < rain * 0.012f) f_drip.ic1 += noise() * 0.8f;
                f_drip.run(0);
                s += f_drip.bp * 0.25f;
            }
            // gulls
            if (gull.notes > 0) {
                gull.t += INV;
                if (gull.t < gull.len) {
                    float u2 = gull.t / gull.len;
                    float fq = u2 < 0.3f ? gull.f0 + (gull.f1 - gull.f0) * (u2 / 0.3f) : gull.f1 - (gull.f1 - gull.f0 * 0.8f) * ((u2 - 0.3f) / 0.7f);
                    gull.ph += fq * INV;
                    float env = (u2 < 0.08f ? u2 / 0.08f : 1) * (1 - u2) * (1 - u2) * 1.3f;
                    float x = fsin(gull.ph);
                    x = x * x * x + 0.35f * fsin(gull.ph * 2) + 0.2f * fsin(gull.ph * 3) + 0.15f * noise();
                    s += x * env * gull.amp;
                } else if (gull.t > gull.len + gull.gap) {
                    gull.t = 0;
                    gull.notes--;
                    gull.f1 *= 0.96f;
                }
            } else if (day) {
                gull_wait -= INV;
                if (gull_wait <= 0) {
                    gull = {0, 0.22f + rnd01() * 0.12f, 1300 + rnd01() * 300, 2100 + rnd01() * 500, 0, (0.05f + rnd01() * 0.08f) * gull_k, 2 + (int)(rnd01() * 3), 0.08f + rnd01() * 0.1f};
                    gull_wait = 4 + rnd01() * 14;
                }
            }
            // crickets: three of them, chirping in their own time
            if (crickets) {
                crick_ph += 4400 * INV;
                for (int k = 0; k < 3; k++) {
                    crick_t[k] += INV;
                    float per = 1 / crick_rate[k];
                    if (crick_t[k] > per) crick_t[k] -= per;
                    float tt = crick_t[k];
                    if (tt < 0.075f) {
                        float p = fmodf(tt, 0.025f);
                        if (p < 0.016f) s += fsin(crick_ph + k * 0.3f) * sinf(p / 0.016f * 3.14159f) * 0.018f;
                    }
                }
            }
            // the clockwork: tick... tock
            if (tick_k > 0) {
                tick_t += INV;
                if (tick_t > 0.5f) { tick_t = 0; tick_n++; ping_env = 1; ping_f = (tick_n & 1) ? 2600 : 2150; }
                if (ping_env > 0.001f) { ping_ph += ping_f * INV; s += fsin(ping_ph) * ping_env * tick_k * 0.25f; ping_env *= 0.9965f; }
            }
        }
        for (int v = 0; v < 8; v++) if (V[v].on) s += voice(V[v], vf[v]);
        s *= vol * 1.3f;
        // the speaker: a high-pass, and a limiter that turns down rather than clips
        const float a = 0.985f;
        float y1 = a * (hp1y + s - hp1x); hp1x = s; hp1y = y1;
        float x = y1;
        float ax = fabsf(x) * lim;
        if (ax > 0.6f) lim = 0.6f / fabsf(x);
        else lim += (1 - lim) * 0.0002f;
        float o = x * lim;
        o = o > 0.7f ? 0.7f : o < -0.7f ? -0.7f : o;
        out[i] = s_mute ? 0 : (int16_t)(o * 32000);
    }
}

void task(void *)
{
    static int16_t buf[64];
    for (;;) {
        block(buf, 64);
        audio::write(buf, 64, true);
    }
}

}  // namespace

void start()
{
    for (int i = 0; i <= 1024; i++) SIN[i] = sinf(i * 6.2831853f / 1024);
    xTaskCreatePinnedToCore(task, "sound", 4096, nullptr, 22, nullptr, 1);
}
void mute(bool m) { s_mute = m; }

}  // namespace sound
