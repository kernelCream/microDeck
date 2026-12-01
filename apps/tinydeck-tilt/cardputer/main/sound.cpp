#include "sound.h"
#include "audio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <math.h>
#include <string.h>

namespace sound {
static const int SR = 16000;
struct Voice { float f, f_end, t, dur, amp, ph; uint8_t wave; bool on; };   // wave 0 sine 1 square 2 tri 3 noise 4 pluck
static Voice V[8];
static SemaphoreHandle_t s_mux;
static volatile float s_roll_amp, s_roll_tone;
static volatile int s_vol = 7;
static uint32_t s_seed = 1;

static inline float noise() { s_seed ^= s_seed << 13; s_seed ^= s_seed >> 17; s_seed ^= s_seed << 5; return (int32_t)s_seed / 2147483648.0f; }

static void play(float f, float f_end, float dur, float amp, uint8_t wave, float delay = 0)
{
    xSemaphoreTake(s_mux, portMAX_DELAY);
    int best = 0;
    for (int i = 0; i < 8; i++) { if (!V[i].on) { best = i; break; } if (V[i].t / V[i].dur > V[best].t / V[best].dur) best = i; }
    V[best] = {f, f_end, -delay, dur, amp, 0, wave, true};
    xSemaphoreGive(s_mux);
}

static void task(void *)
{
    static int16_t buf[256];
    float lp = 0, lp2 = 0, roll_a = 0;
    for (;;) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        for (int n = 0; n < 256; n++) {
            float out = 0;
            // the roll: filtered noise, a soft rumble under it
            roll_a += (s_roll_amp - roll_a) * 0.002f;
            float nz = noise();
            float k = 0.02f + s_roll_tone * 0.25f;
            lp += (nz - lp) * k;
            lp2 += (lp - lp2) * k;
            out += lp2 * roll_a * 2.2f;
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
    audio::init(SR);
    audio::set_volume(s_vol);
    xTaskCreatePinnedToCore(task, "sound", 4096, nullptr, 9, nullptr, 0);
}
void volume(int v) { s_vol = v; audio::set_volume(v); }
void roll(float speed, int surface, bool on)
{
    float a = on ? fminf(1.0f, speed / 380) : 0;
    if (surface == 1) a *= 0.35f;          // ice: almost silent, a hiss
    if (surface == 2) a *= 1.4f;           // sand: a crunch
    s_roll_amp = a * a * 0.9f;
    s_roll_tone = fminf(1, speed / 420) * (surface == 1 ? 1.6f : surface == 2 ? 0.5f : 1);
}
void hit(int s) { float k = s / 255.0f; play(900 + 900 * k, 500, 0.05f, 0.25f + 0.5f * k, 4); }
void gem() { play(1318, 1318, 0.09f, 0.45f, 0); play(1760, 1760, 0.12f, 0.4f, 0, 0.06f); play(2637, 2637, 0.2f, 0.3f, 0, 0.12f); }
void bump() { play(520, 180, 0.18f, 0.6f, 0); play(1040, 400, 0.08f, 0.25f, 2); }
void fall() { play(700, 90, 0.55f, 0.5f, 2); play(0, 0, 0.35f, 0.15f, 3, 0.35f); }
void portal() { play(300, 1600, 0.3f, 0.35f, 0); play(450, 2400, 0.3f, 0.2f, 2, 0.03f); }
void gate() { play(140, 90, 0.2f, 0.6f, 1); play(0, 0, 0.12f, 0.2f, 3); }
void goal_open() { static const float N[4] = {523, 659, 784, 1046}; for (int i = 0; i < 4; i++) play(N[i], N[i], 0.18f, 0.35f, 2, i * 0.08f); }
void win(int stars)
{
    static const float N[6] = {523, 659, 784, 1046, 1318, 1568};
    for (int i = 0; i < 6; i++) play(N[i], N[i], 0.22f, 0.35f, i % 2 ? 2 : 0, i * 0.1f);
    for (int i = 0; i < stars; i++) play(2093, 2093, 0.25f, 0.3f, 0, 0.8f + i * 0.3f);
}
void tick(bool last) { play(last ? 1320 : 880, last ? 1320 : 880, last ? 0.3f : 0.12f, 0.4f, 1); }
void click() { play(1500, 1200, 0.025f, 0.2f, 4); }
}  // namespace sound
