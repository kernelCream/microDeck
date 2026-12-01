// Key clicks and small cues, mixed on core 1 (the audio task always runs, so a click costs nothing
// on the UI side).
#include "app.h"
#include "audio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>

namespace sound {
namespace {
constexpr float SR = 32000;
volatile float s_click;
struct Voice { volatile float hz, t, vol, ph; };
Voice s_v[3];
uint32_t s_rng = 1;

void task(void *)
{
    static int16_t buf[64];
    for (;;) {
        float vol = g_prefs.volume / 100.0f;
        for (int i = 0; i < 64; i++) {
            float s = 0;
            if (s_click > 0.0005f) {
                s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
                s += ((int32_t)s_rng / 2147483648.0f) * s_click * 0.35f;
                s_click *= 0.93f;
            }
            for (auto &v : s_v) {
                if (v.t <= 0) continue;
                v.t -= 1 / SR;
                v.ph += v.hz / SR;
                if (v.ph > 1) v.ph -= 1;
                float env = fminf(1, v.t * 60);
                s += sinf(v.ph * 6.2832f) * v.vol * env * 0.4f;
            }
            float o = s * vol;
            o = o > 0.9f ? 0.9f : o < -0.9f ? -0.9f : o;
            buf[i] = (int16_t)(o * 30000);
        }
        audio::write(buf, 64, true);
    }
}
}  // namespace

void start() { xTaskCreatePinnedToCore(task, "sound", 3072, nullptr, 20, nullptr, 1); }
void click() { s_click = 1; }
void beep(float hz, float secs, float vol)
{
    for (auto &v : s_v)
        if (v.t <= 0) { v.ph = 0; v.hz = hz; v.vol = vol; v.t = secs; return; }
    s_v[0].hz = hz, s_v[0].vol = vol, s_v[0].t = secs;
}
void chime(int kind)
{
    switch (kind) {
        case 0: beep(880, 0.06f, 0.3f); break;
        case 1: beep(660, 0.05f, 0.25f); break;
        case 2: beep(1046, 0.08f, 0.35f); beep(1568, 0.14f, 0.3f); break;
        default: beep(220, 0.2f, 0.4f); break;
    }
}
}  // namespace sound
