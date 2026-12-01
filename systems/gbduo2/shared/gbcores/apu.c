// Sound shared by both cores: one minigb_apu context, rendered as mono for the Cardputer's one speaker.
#include "gbcore.h"
#include "minigb_apu.h"

struct minigb_apu_ctx gbcore_apu;
uint16_t *gbcore_fb;
uint16_t gbcore_dmg_pal[12];
volatile bool gbcore_ram_dirty;
volatile uint32_t gbcore_errors;
void (*gbcore_line_cb)(int line);

void gbcore_apu_reset(void) { minigb_apu_audio_init(&gbcore_apu); }

void gbcore_apu_render(int16_t *mono, unsigned n) { minigb_apu_audio_callback_mono(&gbcore_apu, mono, n); }

bool gbcore_apu_write_state(FILE *f) { return fwrite(&gbcore_apu, 1, sizeof gbcore_apu, f) == sizeof gbcore_apu; }

bool gbcore_apu_read_state(FILE *f) { return fread(&gbcore_apu, 1, sizeof gbcore_apu, f) == sizeof gbcore_apu; }

void *gbcore_apu_ctx(void) { return &gbcore_apu; }

uint32_t gbcore_apu_ctx_size(void) { return sizeof gbcore_apu; }

uint32_t gbcore_hash(uint32_t h, const void *p, uint32_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    if (((uintptr_t)b & 3) == 0) {
        const uint32_t *w = (const uint32_t *)b;
        for (; n >= 4; n -= 4) h = (h ^ *w++) * 16777619u;
        b = (const uint8_t *)w;
    }
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}
