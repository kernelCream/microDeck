#include "sound.h"
#include "audio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <string.h>

namespace sound {
namespace {

constexpr float SR = 32000.0f, INV = 1.0f / SR, TAU = 6.2831853f;
uint32_t s_rng = 0x9E3779B9;
inline float noise()
{
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return (int32_t)s_rng * (1.0f / 2147483648.0f);
}
struct SVF {
    float ic1 = 0, ic2 = 0, bp = 0, lp = 0, a1 = 0, a2 = 0, a3 = 0, k = 0;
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
        lp = v2; bp = v1;
    }
};

volatile Live s_live = {780, 0, 0, 0, false, 0, 6};
// the events, from the game task
volatile uint8_t s_q[16];
volatile float s_qs[16];
volatile uint32_t s_qw, s_qr;

// voices for the moments: a few tones with their own envelopes
struct Tone { float hz, ph, amp, decay, delay, bend; uint8_t wave; };   // wave: 0 sine, 1 soft square, 2 bell
Tone s_tone[12];
void tone(float hz, float amp, float decay, float delay = 0, uint8_t wave = 0, float bend = 0)
{
    for (auto &t : s_tone)
        if (t.amp < 0.001f) { t = {hz, 0, amp, decay, delay, bend, wave}; return; }
}

float s_fire_ph, s_fire_amp = 1, s_eng1, s_eng2, s_hum_ph;
float s_thud, s_crunch, s_glass, s_scrape, s_tock;
float s_beep_t, s_beep_ph, s_beep_on;
SVF s_squeal, s_crunchf, s_tockf, s_thudf, s_intake;
float s_hp1x, s_hp1y, s_lim = 1;

void event(uint8_t e, float k)
{
    switch (e) {
        case E_CLICK: tone(2400, 0.10f, 60); break;
        case E_SELECT: tone(1320, 0.14f, 30); tone(1980, 0.12f, 30, 0.05f); break;
        case E_DENY: tone(220, 0.2f, 14, 0, 1); tone(185, 0.2f, 14, 0.09f, 1); break;
        case E_GEAR: s_thud = 0.35f; tone(140, 0.15f, 40); break;
        case E_CURB: s_thud = 0.7f; tone(90, 0.3f, 18); break;
        case E_CONE: s_tock = 0.9f; s_scrape = 0.4f; break;
        case E_CRASH: s_thud = 1.0f; s_crunch = 0.6f + 0.4f * k; s_glass = 0.5f + 0.5f * k; tone(70, 0.5f, 6); break;
        case E_PARKED:
            tone(659, 0.22f, 5, 0.00f, 2); tone(831, 0.20f, 5, 0.09f, 2); tone(988, 0.20f, 5, 0.18f, 2);
            break;
        case E_PERFECT:
            tone(659, 0.22f, 4, 0.00f, 2); tone(831, 0.20f, 4, 0.08f, 2); tone(988, 0.20f, 4, 0.16f, 2); tone(1319, 0.22f, 3, 0.26f, 2);
            break;
        case E_STAR: tone(1046 * (1 + 0.26f * k), 0.18f, 9, 0, 2, 0.0f); tone(2093 * (1 + 0.26f * k), 0.06f, 12, 0, 0); break;
        case E_HORN: tone(392, 0.25f, 3, 0, 1); tone(494, 0.22f, 3, 0, 1); break;
        case E_START: tone(523, 0.12f, 10); tone(784, 0.12f, 10, 0.07f); break;
    }
}

void block(int16_t *out, int n)
{
    while (s_qr != s_qw) {
        uint32_t i = s_qr % 16;
        event(s_q[i], s_qs[i]);
        s_qr++;
    }
    Live L;
    memcpy(&L, (const void *)&s_live, sizeof L);
    float vol = L.volume * 0.1f;
    float rpm = L.rpm, load = L.load;
    float fire_hz = rpm / 60 * 2;   // four cylinders
    float eng_amp = L.engine ? (0.16f + 0.22f * load) * (0.8f + rpm / 6000) : 0;
    float lp_k = 1 - expf(-TAU * (180 + rpm * 0.35f) * INV);
    s_intake.set(420 + rpm * 0.18f, 0.4f);
    s_squeal.set(1050 + 120 * L.speed, 0.9f);
    s_crunchf.set(700, 0.3f);
    s_tockf.set(950, 0.8f);
    s_thudf.set(85, 0.6f);
    float squeal = L.skid > 0.25f ? (L.skid - 0.25f) * 1.2f : 0;
    for (int i = 0; i < n; i++) {
        float s = 0;
        // the engine: firing pulses through two low-passes, a steady hum under them
        if (eng_amp > 0) {
            s_fire_ph += fire_hz * INV;
            if (s_fire_ph >= 1) { s_fire_ph -= 1; s_fire_amp = 0.85f + 0.3f * (noise() * 0.5f + 0.5f); }
            float burst = s_fire_amp * expf(-7 * s_fire_ph) * (1 - 1.6f * s_fire_ph);
            s_eng1 += (burst - s_eng1) * lp_k;
            s_eng2 += (s_eng1 - s_eng2) * lp_k;
            s_hum_ph += fire_hz * 0.5f * INV;
            if (s_hum_ph >= 1) s_hum_ph -= 1;
            float e = s_eng2 * 2.0f + sinf(s_hum_ph * TAU) * 0.18f;
            e = e / (1 + fabsf(e) * 0.6f);
            s += e * eng_amp;
            s_intake.run(noise());
            s += s_intake.bp * 0.05f * load;
        }
        if (squeal > 0) { s_squeal.run(noise()); s += s_squeal.bp * squeal * 0.7f; }
        // the moments
        if (s_thud > 0.002f) { s_thudf.run(noise()); s += s_thudf.lp * s_thud * 4; s_thud *= 0.9993f; }
        if (s_crunch > 0.002f) { s_crunchf.run(noise()); s += s_crunchf.bp * s_crunch * 1.6f + noise() * s_crunch * 0.15f; s_crunch *= 0.99975f; }
        if (s_glass > 0.002f) { if (noise() > 1 - s_glass * 0.004f) tone(3000 + 3000 * (noise() * 0.5f + 0.5f), 0.08f * s_glass, 40); s_glass *= 0.99985f; }
        if (s_tock > 0.002f) { s_tockf.run(noise()); s += s_tockf.bp * s_tock * 2.2f; s_tock *= 0.9985f; }
        if (s_scrape > 0.002f) { s += noise() * s_scrape * 0.06f; s_scrape *= 0.9996f; }
        for (auto &t : s_tone) {
            if (t.amp < 0.001f) continue;
            if (t.delay > 0) { t.delay -= INV; continue; }
            t.ph += t.hz * INV;
            if (t.ph >= 1) t.ph -= 1;
            float w;
            if (t.wave == 1) w = t.ph < 0.5f ? 0.7f : -0.7f;
            else if (t.wave == 2) w = sinf(t.ph * TAU) + 0.35f * sinf(t.ph * TAU * 2.76f) * t.amp * 4;
            else w = sinf(t.ph * TAU);
            s += w * t.amp;
            t.amp *= 1 - t.decay * INV;
            t.hz *= 1 + t.bend * INV;
        }
        // the parking sensors: a pip at 2 kHz, faster as you get closer, steady at the end
        if (L.beep != 0) {
            float on;
            if (L.beep < 0) on = 1;
            else {
                s_beep_t += INV;
                if (s_beep_t >= L.beep) s_beep_t = 0;
                on = s_beep_t < 0.07f ? 1 : 0;
            }
            s_beep_on += (on - s_beep_on) * 0.01f;
            s_beep_ph += 2100 * INV;
            if (s_beep_ph >= 1) s_beep_ph -= 1;
            s += sinf(s_beep_ph * TAU) * 0.14f * s_beep_on;
        } else s_beep_on = 0, s_beep_t = 0;
        s *= vol * 1.5f;
        // the speaker: no DC, and a limiter that turns down rather than clips
        const float a = 0.985f;
        float y1 = a * (s_hp1y + s - s_hp1x);
        s_hp1x = s, s_hp1y = y1;
        float ax = fabsf(y1) * s_lim;
        if (ax > 0.6f) s_lim = 0.6f / fabsf(y1);
        else s_lim += (1 - s_lim) * 0.0002f;
        float o = y1 * s_lim;
        o = o > 0.65f ? 0.65f : o < -0.65f ? -0.65f : o;
        out[i] = (int16_t)(o * 32000);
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
void set(const Live &l) { memcpy((void *)&s_live, &l, sizeof l); }
void post(Ev e, float k)
{
    uint32_t i = s_qw % 16;
    s_q[i] = e;
    s_qs[i] = k;
    s_qw++;
}

}  // namespace sound
