#include "sound.h"
#include "game.h"
#include "audio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>

namespace sound {
namespace {

constexpr float SR = 32000.0f, INV = 1.0f / SR;
uint32_t s_rng = 0x9E3779B9;
inline float noise()
{
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return (int32_t)s_rng * (1.0f / 2147483648.0f);
}

struct SVF {
    float ic1 = 0, ic2 = 0, bp = 0, lp = 0, hp = 0, a1 = 0, a2 = 0, a3 = 0, k = 0;
    void set(float hz, float res)
    {
        if (hz > 12000) hz = 12000;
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

float s_fire_ph, s_fire_amp = 1, s_eng_lp, s_eng_lp2, s_exh;
float s_turbo_ph, s_bov, s_pop, s_hit, s_shift_cut;
float s_beep_hz, s_beep_t, s_beep_vol, s_beep_ph;
SVF s_intake, s_gravel, s_squeal, s_wind, s_bovf, s_thump, s_scrape;
float s_hp1x, s_hp1y, s_hp2x, s_hp2y, s_lim = 1;
float s_last_boost, s_last_hit;
int s_last_gear;
volatile bool s_mute;

void block(int16_t *out, int n)
{
    const Car &c = game::car;
    bool quiet = game::paused || game::phase == game::PH_LOADING || !sim::W.p.in_car;
    float vol = game::S.volume * 0.01f;
    float rpm = c.rpm, thr = game::in.throttle, boost = c.boost;
    float v = fabsf(c.speed);
    // per block: the events
    if (s_last_boost > 0.6f && thr < 0.15f && boost > 0.4f && s_bov < 0.05f) s_bov = boost;   // blow-off
    s_last_boost = thr > 0.3f ? boost : s_last_boost * 0.98f;
    if (c.hit > s_last_hit + 0.08f) s_hit = fminf(1, c.hit * 1.3f);
    s_last_hit = c.hit;
    if (c.gear != s_last_gear) { s_shift_cut = 1; s_last_gear = c.gear; }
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
    float eng_amp = (0.45f + 0.55f * load) * (1 - s_shift_cut * 0.6f);
    float lp_k = 1 - expf(-6.2832f * (260 + rpm * 0.5f) * INV);
    s_intake.set(600 + rpm * 0.25f, 0.5f);
    s_gravel.set(1700 + v * 30, 0.15f);
    s_squeal.set(950 + 60 * sinf(rpm * 0.01f), 0.92f);
    s_wind.set(300 + v * 10, 0.2f);
    s_bovf.set(2600, 0.5f);
    s_thump.set(110, 0.5f);
    s_scrape.set(2200, 0.7f);
    float wind_amp = (v / 60) * (v / 60) * 0.3f;
    float turbo_hz = 2500 + boost * 4500, turbo_amp = boost * boost * 0.035f * thr;
    float antilag = c.antilag, scrape = c.scrape;
    for (int i = 0; i < n; i++) {
        float s = 0;
        if (!quiet) {
            // the engine: a burst per firing, uneven, through a two-stage low-pass, with a growl on top
            s_fire_ph += fire_hz * INV;
            if (s_fire_ph >= 1) { s_fire_ph -= 1; s_fire_amp = 0.75f + 0.5f * (noise() * 0.5f + 0.5f); }
            float burst = s_fire_amp * expf(-6 * s_fire_ph) * (1 - 1.8f * s_fire_ph);
            s_eng_lp += (burst - s_eng_lp) * lp_k;
            s_eng_lp2 += (s_eng_lp - s_eng_lp2) * lp_k;
            s_exh += (noise() * expf(-10 * s_fire_ph) - s_exh) * 0.35f;
            float e = s_eng_lp2 * 2.2f + s_exh * 0.4f * load;
            e = e / (1 + fabsf(e) * 0.8f);   // a little saturation: rasp
            s += e * eng_amp;
            s_intake.run(noise());
            s += s_intake.bp * 0.08f * thr * fminf(rpm / 3000, 1.5f);
            // the turbo: a whistle that rises with boost; the blow-off valve when you lift
            s_turbo_ph += turbo_hz * INV;
            if (s_turbo_ph >= 1) s_turbo_ph -= 1;
            s += sinf(s_turbo_ph * 6.2832f) * turbo_amp;
            if (s_bov > 0.002f) { s_bovf.run(noise()); s += s_bovf.bp * s_bov * 0.5f; s_bov *= 0.99975f; }
            // anti-lag: cracks from the exhaust after a lift at high revs
            if (antilag > 0.2f && s_pop < 0.01f && noise() > 1 - antilag * 0.0016f) s_pop = 0.6f + 0.4f * (noise() * 0.5f + 0.5f);
            if (s_pop > 0.002f) { s += noise() * s_pop * 0.7f; s_pop *= 0.9975f; }
            // the ground: gravel spray, snow crunch, tarmac squeal, the wind
            s_gravel.run(noise());
            s += s_gravel.bp * gravel * 0.9f;
            if (gravel > 0.05f && noise() > 1 - gravel * 0.004f) s += noise() * 0.4f;   // a stone on the floor
            s += (noise() * 0.5f) * snow * 0.18f * (noise() > 0.3f ? 1 : 0.2f);
            s_squeal.run(noise());
            s += s_squeal.bp * fminf(squeal, 1.0f) * 1.2f;
            s_wind.run(noise());
            s += s_wind.bp * wind_amp;
            // a hit: a thump and a crunch; the body on the ground: a scrape
            if (s_hit > 0.002f) { s_thump.run(noise()); s += s_thump.lp * s_hit * 3 + noise() * s_hit * 0.3f; s_hit *= 0.9993f; }
            if (scrape > 0.05f) { s_scrape.run(noise()); s += s_scrape.bp * scrape * 0.5f; }
        }
        s_shift_cut *= 0.9995f;
        if (s_beep_t > 0) {
            s_beep_t -= INV;
            s_beep_ph += s_beep_hz * INV;
            if (s_beep_ph >= 1) s_beep_ph -= 1;
            s += (s_beep_ph < 0.5f ? 1 : -1) * s_beep_vol * 0.25f * fminf(1, s_beep_t * 200);
        }
        s *= vol * 1.4f;
        // the speaker: high-pass, then a limiter that turns down instead of clipping
        const float a = 0.977f;
        float y1 = a * (s_hp1y + s - s_hp1x); s_hp1x = s; s_hp1y = y1;
        float y2 = a * (s_hp2y + y1 - s_hp2x); s_hp2x = y1; s_hp2y = y2;
        float x = y2 * 1.1f;
        float ax = fabsf(x) * s_lim;
        if (ax > 0.55f) s_lim = 0.55f / fabsf(x);
        else s_lim += (1 - s_lim) * 0.00025f;
        float o = x * s_lim;
        o = o > 0.62f ? 0.62f : o < -0.62f ? -0.62f : o;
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

void start() { xTaskCreatePinnedToCore(task, "sound", 4096, nullptr, 22, nullptr, 1); }
void mute(bool m) { s_mute = m; }
void beep(float hz, float secs, float vol)
{
    s_beep_hz = hz;
    s_beep_vol = vol;
    s_beep_t = secs;
}

}  // namespace sound
