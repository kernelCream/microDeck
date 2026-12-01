// PC check: render the theme to a WAV (16 kHz mono) to listen to
#include "../../cardputer/main/music.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
int main(int argc, char **argv)
{
    float secs = argc > 2 ? atof(argv[2]) : 60;
    int n = (int)(secs * 16000);
    FILE *f = fopen(argc > 1 ? argv[1] : "song.wav", "wb");
    uint32_t data = n * 2, riff = 36 + data, sr = 16000, br = 32000, fmt = 16;
    uint16_t pcm = 1, ch = 1, ba = 2, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
    fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
    music::start(0);
    float peak = 0;
    for (int i = 0; i < n; i++) {
        float s = music::sample() * 0.9f * 0.6f * 9000;
        if (s > peak) peak = s;
        int16_t v = (int16_t)(s > 32000 ? 32000 : s < -32000 ? -32000 : s);
        fwrite(&v, 2, 1, f);
    }
    fclose(f);
    printf("peak %.0f of 32000\n", peak);
}
