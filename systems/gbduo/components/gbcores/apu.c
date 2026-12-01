// Sound shared by both cores: one minigb_apu context, rendered as mono for the Cardputer's one speaker.
#include "gbcore.h"
#include "minigb_apu.h"

struct minigb_apu_ctx gbcore_apu;
uint16_t *gbcore_fb;
uint16_t gbcore_dmg_pal[12];
volatile bool gbcore_ram_dirty;
volatile uint32_t gbcore_errors;

void gbcore_apu_reset(void) { minigb_apu_audio_init(&gbcore_apu); }

void gbcore_apu_render(int16_t *mono, unsigned n) { minigb_apu_audio_callback_mono(&gbcore_apu, mono, n); }

bool gbcore_apu_write_state(FILE *f) { return fwrite(&gbcore_apu, 1, sizeof gbcore_apu, f) == sizeof gbcore_apu; }

bool gbcore_apu_read_state(FILE *f) { return fread(&gbcore_apu, 1, sizeof gbcore_apu, f) == sizeof gbcore_apu; }
