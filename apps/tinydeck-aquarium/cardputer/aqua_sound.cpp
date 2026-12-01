// The aquarium's sound, all made here: a water bed, the filter's hum, bubbles leaving the air stone
// (in time with the ones on screen), plops of food, gulps at the surface, a knock on the glass.
#include "aqua_sound.h"
#include "audio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <string.h>

namespace aqsnd {
namespace {

constexpr float SR = 32000, INV = 1 / SR;
uint32_t rng = 0x8F1BBCDC;
inline float noise() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (int32_t)rng * (1.0f / 2147483648.0f); }
float SIN[1025];
inline float fs(float ph) { ph -= (int)ph; if (ph < 0) ph += 1; float x = ph * 1024; int i = (int)x; return SIN[i] + (SIN[i + 1] - SIN[i]) * (x - i); }

struct Voice { int kind; float t, dur, ph, f0, f1, vol; bool on; };
Voice V[12];
struct Req { uint8_t kind; float a, b; };
Req Q[32];
volatile int qr, qw;

float lp1, lp2, bp_lo, bp_band, trickle_env;
float hum_ph, mod_ph;
volatile float s_level = 1;

void start_voice(const Req &r)
{
    int best = 0;
    float oldest = -1;
    for (int i = 0; i < 12; i++) {
        if (!V[i].on) { best = i; oldest = 1e9f; break; }
        if (V[i].t / V[i].dur > oldest) { oldest = V[i].t / V[i].dur; best = i; }
    }
    Voice &v = V[best];
    memset(&v, 0, sizeof v);
    v.on = true; v.kind = r.kind; v.vol = r.a;
    switch (r.kind) {
        case BUBBLE: v.dur = 0.05f + r.b * 0.03f; v.f0 = 500 + r.b * 500; v.f1 = v.f0 * 2.4f; break;
        case POP: v.dur = 0.012f; break;
        case PLOP: v.dur = 0.09f; v.f0 = 260 + r.b * 120; v.f1 = 900; break;
        case GULP: v.dur = 0.16f; v.f0 = 300; v.f1 = 800; break;
        case KNOCK: v.dur = 0.12f; v.f0 = 140; v.f1 = 90; break;
        case CLICK: v.dur = 0.02f; v.f0 = 1800; v.f1 = 1800; break;
    }
}

float voice(Voice &v)
{
    float u = v.t / v.dur, x = 0;
    switch (v.kind) {
        case BUBBLE: {   // a rising "bloop"
            float f = v.f0 + (v.f1 - v.f0) * u * u;
            v.ph += f * INV;
            x = fs(v.ph) * sinf(u * 3.14159f) * 0.5f;
            break;
        }
        case POP: x = noise() * (1 - u) * 0.6f; break;
        case PLOP: {
            float f = v.f0 + (v.f1 - v.f0) * u;
            v.ph += f * INV;
            x = fs(v.ph) * (1 - u) * (1 - u) * 0.6f + noise() * (1 - u) * 0.15f;
            break;
        }
        case GULP: {
            float f = v.f0 + (v.f1 - v.f0) * sinf(u * 3.14159f);
            v.ph += f * INV;
            x = fs(v.ph) * sinf(u * 3.14159f) * 0.45f + noise() * (u < 0.3f ? 0.2f : 0) * (1 - u);
            break;
        }
        case KNOCK: {
            v.ph += (v.f0 + (v.f1 - v.f0) * u) * INV;
            x = fs(v.ph) * expf(-u * 6) * 0.9f + noise() * expf(-u * 30) * 0.3f;
            break;
        }
        case CLICK: v.ph += v.f0 * INV; x = fs(v.ph) * (1 - u) * 0.25f; break;
    }
    v.t += INV;
    if (v.t >= v.dur) v.on = false;
    return x * v.vol;
}

void render(int16_t *out, int n)
{
    while (qr != qw) { start_voice(Q[qr]); qr = (qr + 1) & 31; }
    float lvl = s_level;
    for (int i = 0; i < n; i++) {
        // the water: deep, slowly breathing noise, and a faint trickle on top
        float w = noise();
        lp1 += (w - lp1) * 0.035f;
        lp2 += (lp1 - lp2) * 0.035f;
        mod_ph += 0.11f * INV;
        float breathe = 0.7f + 0.3f * fs(mod_ph) * fs(mod_ph * 0.37f + 0.2f);
        bp_lo += (w - bp_lo) * 0.35f;
        float hi = w - bp_lo;
        trickle_env += ((noise() > 0.9993f ? 1.0f : 0.0f) - trickle_env) * 0.0015f;
        float bed = lp2 * 3.2f * breathe + hi * 0.05f * (0.3f + trickle_env * 6);
        hum_ph += 100 * INV;
        float hum = fs(hum_ph) * 0.012f + fs(hum_ph * 0.5f) * 0.01f;
        float fx = 0;
        for (auto &v : V) if (v.on) fx += voice(v);
        float x = (bed * 0.35f + hum + fx * 0.6f) * lvl;
        x = x / (1 + fabsf(x) * 0.5f);
        out[i] = (int16_t)(fmaxf(-1, fminf(1, x)) * 28000);
    }
}

void task(void *)
{
    static int16_t buf[128];
    for (;;) {
        render(buf, 128);
        audio::write(buf, 128);
    }
}

}  // namespace

void start()
{
    for (int i = 0; i <= 1024; i++) SIN[i] = sinf(i * 6.2831853f / 1024);
    audio::init((int)SR);
    xTaskCreatePinnedToCore(task, "aqsnd", 4096, nullptr, 20, nullptr, 0);
}

void play(Kind k, float vol, float var)
{
    int w = qw, nw = (w + 1) & 31;
    if (nw == qr) return;
    Q[w] = {(uint8_t)k, vol, var};
    qw = nw;
}

void level(float v) { s_level = v; }

}  // namespace aqsnd
