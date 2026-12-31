// Rally's sound (rally/race.h): everything is made here, a block at a time, from the car as it is.
#include "rally/race.h"
#include <math.h>

namespace rally {

namespace {
constexpr float SR = SOUND_HZ, INV = 1.0f / SR;
struct SVF {
    float ic1 = 0, ic2 = 0, bp = 0, lp = 0, hp = 0, a1 = 0, a2 = 0, a3 = 0, k = 0;
    void set(float hz, float res)
    {
        if (hz > SR * 0.4f) hz = SR * 0.4f;
        if (hz < 20) hz = 20;
        float g = tanf(3.14159265f * hz * INV);
        k = 2 - 1.96f * res;
        a1 = 1 / (1 + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    void run(float x)
    {
        float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
};
}  // namespace

struct Synth {
    uint32_t rng = 0x9E3779B9;
    float fire_ph = 0, fire_amp = 1, eng_lp = 0, eng_lp2 = 0, exh = 0;
    float turbo_ph = 0, bov = 0, pop = 0, hit = 0, shift_cut = 0;
    float beep_hz = 0, beep_t = 0, beep_vol = 0, beep_ph = 0;
    SVF intake, gravel, squeal, wind, bovf, thump, scrape;
    float hp1x = 0, hp1y = 0, hp2x = 0, hp2y = 0, lim = 1;
    float last_boost = 0, last_hit = 0;
    int last_gear = 0;
    float noise()
    {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        return (float)(int32_t)rng * (1.0f / 2147483648.0f);
    }
};
Synth *synth_new() { return new Synth; }
void synth_free(Synth *s) { delete s; }
void synth_beep(Synth *s, float hz, float secs, float vol) { s->beep_hz = hz, s->beep_t = secs, s->beep_vol = vol; }

void synth_block(Synth *sy, const Now &now, bool quiet, int16_t *out, int n)
{
    Synth &S = *sy;
    const Car &c = now.car;
    float rpm = c.rpm, thr = now.gas, boost = c.boost;
    float v = fabsf(c.speed);
    // per block: the events
    if (S.last_boost > 0.6f && thr < 0.15f && boost > 0.4f && S.bov < 0.05f) S.bov = boost;   // blow-off
    S.last_boost = thr > 0.3f ? boost : S.last_boost * 0.98f;
    if (c.hit > S.last_hit + 0.08f) S.hit = fminf(1, c.hit * 1.3f);
    S.last_hit = c.hit;
    if (c.gear != S.last_gear) { S.shift_cut = 1; S.last_gear = c.gear; }
    // the tyres: how much each kind of surface is being worked
    float gravel = 0, squeal = 0, snow = 0;
    for (int i = 0; i < 4; i++) {
        const Wheel &w = c.w[i];
        if (!w.contact) continue;
        float roll = fminf(v / 30, 1.0f) * 0.25f + w.skid;
        switch (w.surf) {
            case SF_TARMAC: squeal += w.skid > 0.15f ? (w.skid - 0.15f) : 0; break;
            case SF_SNOW: case SF_ICE: snow += roll; break;
            default: gravel += roll; break;
        }
    }
    gravel *= 0.25f, squeal *= 0.4f, snow *= 0.25f;
    float fire_hz = rpm / 60 * 2;   // four cylinders: two firings a revolution
    float load = 0.35f + 0.65f * thr;
    float eng_amp = (0.45f + 0.55f * load) * (1 - S.shift_cut * 0.6f);
    float lp_k = 1 - expf(-6.2832f * (260 + rpm * 0.5f) * INV);
    S.intake.set(600 + rpm * 0.25f, 0.5f);
    S.gravel.set(1700 + v * 30, 0.15f);
    S.squeal.set(950 + 60 * sinf(rpm * 0.01f), 0.92f);
    S.wind.set(300 + v * 10, 0.2f);
    S.bovf.set(2600, 0.5f);
    S.thump.set(110, 0.5f);
    S.scrape.set(2200, 0.7f);
    float wind_amp = (v / 60) * (v / 60) * 0.3f;
    float turbo_hz = 2200 + boost * 3800, turbo_amp = boost * boost * 0.035f * thr;
    float antilag = c.antilag, scrape = c.scrape;
    for (int i = 0; i < n; i++) {
        float s = 0;
        if (!quiet) {
            // the engine: a burst per firing, uneven, through a two-stage low-pass, with a growl on top
            S.fire_ph += fire_hz * INV;
            if (S.fire_ph >= 1) { S.fire_ph -= 1; S.fire_amp = 0.75f + 0.5f * (S.noise() * 0.5f + 0.5f); }
            float burst = S.fire_amp * expf(-6 * S.fire_ph) * (1 - 1.8f * S.fire_ph);
            S.eng_lp += (burst - S.eng_lp) * lp_k;
            S.eng_lp2 += (S.eng_lp - S.eng_lp2) * lp_k;
            S.exh += (S.noise() * expf(-10 * S.fire_ph) - S.exh) * 0.57f;
            float e = S.eng_lp2 * 2.2f + S.exh * 0.4f * load;
            e = e / (1 + fabsf(e) * 0.8f);   // a little saturation: rasp
            s += e * eng_amp;
            S.intake.run(S.noise());
            s += S.intake.bp * 0.08f * thr * fminf(rpm / 3000, 1.5f);
            // the turbo: a whistle that rises with boost; the blow-off valve when you lift
            S.turbo_ph += turbo_hz * INV;
            if (S.turbo_ph >= 1) S.turbo_ph -= 1;
            s += sinf(S.turbo_ph * 6.2832f) * turbo_amp;
            if (S.bov > 0.002f) { S.bovf.run(S.noise()); s += S.bovf.bp * S.bov * 0.5f; S.bov *= 0.9995f; }
            // anti-lag: cracks from the exhaust after a lift at high revs
            if (antilag > 0.2f && S.pop < 0.01f && S.noise() > 1 - antilag * 0.0032f) S.pop = 0.6f + 0.4f * (S.noise() * 0.5f + 0.5f);
            if (S.pop > 0.002f) { s += S.noise() * S.pop * 0.7f; S.pop *= 0.995f; }
            // the ground: gravel spray, snow crunch, tarmac squeal, the wind
            S.gravel.run(S.noise());
            s += S.gravel.bp * gravel * 0.9f;
            if (gravel > 0.05f && S.noise() > 1 - gravel * 0.008f) s += S.noise() * 0.4f;   // a stone on the floor
            s += (S.noise() * 0.5f) * snow * 0.18f * (S.noise() > 0.3f ? 1 : 0.2f);
            S.squeal.run(S.noise());
            s += S.squeal.bp * fminf(squeal, 1.0f) * 1.2f;
            S.wind.run(S.noise());
            s += S.wind.bp * wind_amp;
            // a hit: a thump and a crunch; the body on the ground: a scrape
            if (S.hit > 0.002f) { S.thump.run(S.noise()); s += S.thump.lp * S.hit * 3 + S.noise() * S.hit * 0.3f; S.hit *= 0.9986f; }
            if (scrape > 0.05f) { S.scrape.run(S.noise()); s += S.scrape.bp * scrape * 0.5f; }
        }
        S.shift_cut *= 0.999f;
        if (S.beep_t > 0) {
            S.beep_t -= INV;
            S.beep_ph += S.beep_hz * INV;
            if (S.beep_ph >= 1) S.beep_ph -= 1;
            s += (S.beep_ph < 0.5f ? 1 : -1) * S.beep_vol * 0.25f * fminf(1, S.beep_t * 200);
        }
        s *= 1.3f;
        // the speaker: high-pass, then a limiter that turns down instead of clipping
        const float a = 0.955f;
        float y1 = a * (S.hp1y + s - S.hp1x); S.hp1x = s; S.hp1y = y1;
        float y2 = a * (S.hp2y + y1 - S.hp2x); S.hp2x = y1; S.hp2y = y2;
        float x = y2 * 1.1f;
        float ax = fabsf(x) * S.lim;
        if (ax > 0.55f) S.lim = 0.55f / fabsf(x);
        else S.lim += (1 - S.lim) * 0.0005f;
        float o = x * S.lim;
        o = o > 0.62f ? 0.62f : o < -0.62f ? -0.62f : o;
        out[i] = (int16_t)(o * 32000);
    }
}

}  // namespace rally
