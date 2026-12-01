// What both chips do with their console, written once so they cannot drift apart: one frame and its
// sound, the console as regions (for copying it across), and the hash that proves they are in step.
#pragma once
#include "gbcore.h"
#include "gl.h"
#include "follower.h"

// One frame with these buttons, then its sound (out may be a scratch buffer: the CYD throws it away,
// but it must render it all the same, because rendering moves the sound chip's status register).
static inline unsigned gl_step(const gbcore_t *core, uint8_t buttons, bool draw, uint32_t *aacc, int16_t *out)
{
    core->set_buttons(buttons);
    core->run_frame(draw);
    unsigned n = gl_audio_samples(aacc);
    gbcore_apu_render(out, n);
    return n;
}

// The console in the order it crosses the link: the core's struct (and Color WRAM / VRAM), the sound
// chip, the cartridge RAM.
static inline int gl_regions(const gbcore_t *core, uint8_t *ram, uint32_t ram_size, GlRegionW *out, int max)
{
    gbcore_region_t r[GBCORE_MAX_REGIONS];
    int n = core->regions(r);
    if (n + 2 > max) return -1;
    for (int i = 0; i < n; i++) { out[i].p = r[i].p; out[i].n = r[i].n; }
    out[n].p = gbcore_apu_ctx();
    out[n].n = gbcore_apu_ctx_size();
    n++;
    if (ram_size) { out[n].p = ram; out[n].n = ram_size; n++; }
    return n;
}

static inline uint32_t gl_hash(const gbcore_t *core, const uint8_t *ram, uint32_t ram_size)
{
    uint32_t h = core->hash(2166136261u);
    h = gbcore_hash(h, gbcore_apu_ctx(), gbcore_apu_ctx_size());
    if (ram_size) h = gbcore_hash(h, ram, ram_size);
    return h ? h : 1;
}

// gb_init() trusts four header bytes completely. Correct what a real console would not care about.
static inline void gl_header_fix(const uint8_t *rom, uint32_t size, gbcore_cart_t *c)
{
    c->hdr_type = rom[0x147] == 0xFF ? 0x03 : rom[0x147];   // HuC1 runs as MBC1+RAM+battery
    uint8_t want = 0;
    while (want < 8 && (32u * 1024u << want) < size) want++;
    c->hdr_rom = rom[0x148];
    if (c->hdr_rom > 8 || (32u * 1024u << c->hdr_rom) < size) c->hdr_rom = want;
    c->hdr_ram = rom[0x149] > 5 ? 3 : rom[0x149];
    uint8_t x = 0;
    for (int i = 0x134; i <= 0x14C; i++) {
        uint8_t b = rom[i];
        if (i == 0x147) b = c->hdr_type;
        if (i == 0x148) b = c->hdr_rom;
        if (i == 0x149) b = c->hdr_ram;
        x = (uint8_t)(x - b - 1);
    }
    c->hdr_sum = x;   // a stale checksum (prototypes, translations, homebrew) still boots
}

// Cartridge RAM by header (MBC2 has 512 half-bytes inside the controller).
static inline uint32_t gl_ram_bytes(uint8_t type, uint8_t code)
{
    if (type == 0x05 || type == 0x06) return 512;
    static const uint32_t sizes[6] = {0, 0x800, 0x2000, 0x8000, 0x20000, 0x10000};
    return code < 6 ? sizes[code] : 0x8000;
}
