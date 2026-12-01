// renders the music and every effect to out/umbra.wav, and reports the peak level and cost
#include "sound.h"
#include "game.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>
#include <vector>
int main()
{
    sound::start();
    std::vector<int16_t> all;
    int16_t buf[128];
    auto run = [&](float secs) { int n = (int)(secs * 32000 / 128); for (int i = 0; i < n; i++) { sound::render_host(buf, 128); all.insert(all.end(), buf, buf + 128); } };
    clock_t c0 = clock();
    for (int song = 0; song < 6; song++) {
        sound::set_song(song); sound::set_world(0); run(6);
        sound::set_world(1); sound::play(game::SFX_PHASE_IN); run(6);
        sound::set_world(0); sound::play(game::SFX_PHASE_OUT); run(1);
    }
    sound::set_song(-1); run(0.5f);
    for (int id = 0; id < game::SFX_COUNT; id++) { sound::play(id); run(0.9f); }
    double secs = all.size() / 32000.0, cpu = (double)(clock() - c0) / CLOCKS_PER_SEC;
    int peak = 0, clip = 0;
    for (int16_t s : all) { if (abs(s) > peak) peak = abs(s); if (abs(s) > 29500) clip++; }
    printf("%.1f s of sound in %.2f s of PC time (%.1f%% of real time), peak %d, near-clip samples %d\n", secs, cpu, cpu / secs * 100, peak, clip);
    FILE *f = fopen("out/umbra.wav", "wb");
    uint32_t n = all.size() * 2, sr = 32000, br = 64000, sz = 36 + n, fmt = 16;
    uint16_t pcm = 1, ch = 1, ba = 2, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&sz, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
    fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&n, 4, 1, f); fwrite(all.data(), 2, all.size(), f); fclose(f);
}
