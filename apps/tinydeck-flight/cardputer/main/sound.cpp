// Cockpit sound, synthesized from the flight model 32000 times a second (core 1).
#include "sound.h"
#include "sim.h"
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
    float ic1 = 0, ic2 = 0;
    float bp, lp, hp;
    float a1, a2, a3, k;
    void set(float hz, float res)   // once per block: tanf is too slow per sample
    {
        if (hz > 12000) hz = 12000;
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

float s_fire_ph, s_fire_amp = 1, s_prop_ph, s_engine_lp, s_exh_lp;
SVF s_wind, s_rumble, s_chirp_f;
float s_horn_ph, s_flap_ph;
float s_chirp, s_crash;
float s_last_flap;
bool s_was_crashed;
float s_hp1x, s_hp1y, s_hp2x, s_hp2y, s_lim = 1;
volatile bool s_mute;

void block(int16_t *out, int n)
{
    const Fdm &F = sim::F;
    const Controls &C = sim::C;
    bool paused = sim::paused;
    float rpm = F.crashed ? 0 : F.rpm;
    float thr = C.throttle;
    float V = F.tas;
    float vol = sim::S.volume * 0.01f;
    // events: a new touchdown, a crash, the flaps moving
    static float last_fpm = 0;
    if (F.last_td.valid && F.last_td.fpm != last_fpm) { last_fpm = F.last_td.fpm; s_chirp = 0.25f + fminf(fabsf(F.last_td.fpm) / 600.0f, 0.7f); }
    if (F.crashed && !s_was_crashed) s_crash = 1;
    s_was_crashed = F.crashed;
    bool flaps_moving = fabsf(F.flap_deg - s_last_flap) > 0.0005f;
    s_last_flap = F.flap_deg;
    float wind_hz = 250 + V * 14, wind_amp = (V / 55) * (V / 55) * 0.35f;
    float rumble_amp = F.on_ground ? fminf(V / 25, 1.0f) * 0.5f : 0;
    float fire_hz = rpm / 60 * 2;   // a 4-cylinder four-stroke fires twice a revolution
    float eng_amp = rpm > 100 ? (0.30f + 0.55f * powf(thr, 0.7f)) * fminf(rpm / 600, 1.0f) : 0;
    float lp_k = 1 - expf(-6.2832f * (180 + rpm * 0.45f) * INV);
    float horn = F.stall_warn;
    s_wind.set(wind_hz, 0.3f);
    s_rumble.set(90 + V * 2, 0.4f);
    s_chirp_f.set(900 + s_chirp * 1200, 0.6f);
    for (int i = 0; i < n; i++) {
        float s = 0;
        if (!paused) {
            // engine: a burst per firing, slightly uneven, low-passed into a growl, plus the prop's buzz
            s_fire_ph += fire_hz * INV;
            if (s_fire_ph >= 1) { s_fire_ph -= 1; s_fire_amp = 0.8f + 0.4f * (noise() * 0.5f + 0.5f); }
            float burst = s_fire_amp * expf(-7 * s_fire_ph) * (1 - 2 * s_fire_ph);
            s_engine_lp += (burst - s_engine_lp) * lp_k;
            s_exh_lp += (noise() * expf(-12 * s_fire_ph) - s_exh_lp) * 0.3f;
            s_prop_ph += fire_hz * INV;   // two blades: the same frequency, a different colour
            if (s_prop_ph >= 1) s_prop_ph -= 1;
            float prop = (s_prop_ph * 2 - 1) * 0.18f * thr;
            s += (s_engine_lp * 1.6f + s_exh_lp * 0.35f * thr + prop) * eng_amp;
            // wind and the runway
            s_wind.run(noise());
            s += s_wind.bp * wind_amp;
            s_rumble.run(noise());
            s += s_rumble.lp * rumble_amp;
            // stall horn: the 172's reed, ~1.6 kHz with a warble
            if (horn > 0.02f) {
                s_horn_ph += (1650 + 40 * sinf(s_horn_ph * 0.001f)) * INV;
                if (s_horn_ph > 1e6f) s_horn_ph = 0;
                float ph = s_horn_ph - (int)s_horn_ph;
                s += (ph < 0.5f ? 0.22f : -0.22f) * horn;
            }
            if (flaps_moving) {
                s_flap_ph += 380 * INV;
                if (s_flap_ph >= 1) s_flap_ph -= 1;
                s += (s_flap_ph < 0.5f ? 0.05f : -0.05f);
            }
            if (s_chirp > 0.001f) {
                s_chirp_f.run(noise());
                s += s_chirp_f.bp * s_chirp * 1.4f;
                s_chirp *= 0.99965f;
            }
        }
        if (s_crash > 0.001f) { s += noise() * s_crash * 0.9f; s_crash *= 0.99993f; }
        s *= vol * 1.4f;
        // speaker stage: high-pass, then a limiter that turns down instead of clipping
        const float a = 0.977f;
        float y1 = a * (s_hp1y + s - s_hp1x); s_hp1x = s; s_hp1y = y1;
        float y2 = a * (s_hp2y + y1 - s_hp2x); s_hp2x = y1; s_hp2y = y2;
        float x = y2 * 1.15f;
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

}  // namespace sound
