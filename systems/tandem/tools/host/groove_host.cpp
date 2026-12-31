// Groove's engine on the PC: its audio thread keeps real time. GROOVE_WAV=file.wav keeps what it plays, to listen to.
#include "../../shared/groove/engine.h"
#include "../../shared/groove/plat.h"
#include "../../shared/groove/service.h"
#include <atomic>
#include <chrono>
#include <errno.h>
#include <random>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <thread>

namespace plat {
uint32_t millis() { return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
uint32_t random() { static std::mt19937 r(getenv("GROOVE_SEED") ? (uint32_t)atoi(getenv("GROOVE_SEED")) : std::random_device{}()); return r(); }
void *fast_alloc(size_t n) { return calloc(1, n); }
void fast_free(void *p) { free(p); }
}

namespace host {
void groove_out(uint8_t t, const void *p, size_t n);
static std::atomic<bool> s_run{false};
static std::thread s_audio, s_ctl;
static FILE *s_wav;
static uint32_t s_n;

static void wav_head()
{
    uint8_t h[44] = {'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,0,0,0,0,0,0,0,0,2,0,16,0,'d','a','t','a'};
    const uint32_t a = s_n * 2 + 36, r = SAMPLE_RATE, b = r * 2, d = s_n * 2;
    memcpy(h + 4, &a, 4), memcpy(h + 24, &r, 4), memcpy(h + 28, &b, 4), memcpy(h + 40, &d, 4);
    fseek(s_wav, 0, SEEK_SET), fwrite(h, 1, 44, s_wav), fseek(s_wav, 0, SEEK_END);
}

int groove_run(bool on)
{
    if (on == s_run) return 0;
    if (on) {
        if (!groove::open(groove_out)) return -ENOMEM;
        if (const char *f = getenv("GROOVE_WAV")) if ((s_wav = fopen(f, "wb"))) s_n = 0, wav_head();
        s_run = true;
        s_audio = std::thread([] {
            auto t = std::chrono::steady_clock::now();
            int16_t b[64];
            while (s_run) {
                engine::block(b, 64);
                if (s_wav) fwrite(b, 2, 64, s_wav), s_n += 64;
                t += std::chrono::microseconds(64 * 1000000 / SAMPLE_RATE);
                std::this_thread::sleep_until(t);
            }
        });
        s_ctl = std::thread([] { while (s_run) { groove::tick(); std::this_thread::sleep_for(std::chrono::milliseconds(5)); } });
        return 0;
    }
    s_run = false;
    s_audio.join(), s_ctl.join();
    groove::close();
    if (s_wav) wav_head(), fclose(s_wav), s_wav = nullptr;
    return 0;
}
void groove_msg(uint8_t t, const uint8_t *p, size_t n) { groove::message(t, p, n); }
}
