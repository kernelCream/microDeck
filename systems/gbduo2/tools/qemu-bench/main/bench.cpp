// What one emulated frame costs the CYD's ESP32, in instructions: under QEMU with -icount shift=0 one
// instruction is one virtual nanosecond, so esp_timer microseconds read as thousands of instructions.
#include "gbcore.h"
#include "scaler.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define ROM(sym) extern const uint8_t sym##_start[] asm("_binary_" #sym "_start"); extern const uint8_t sym##_end[] asm("_binary_" #sym "_end");
ROM(ucity_gbc) ROM(cpu_instrs_gb) ROM(cgb_acid2_gbc) ROM(dmg_acid2_gb) ROM(libbet_gb)

static uint16_t fb[GB_W * GB_H];
extern "C" void app_main(void);
static int16_t snd[600];

static void hdr(const uint8_t *rom, uint32_t size, gbcore_cart_t *c)
{
    c->hdr_type = rom[0x147];
    c->hdr_rom = rom[0x148];
    c->hdr_ram = rom[0x149];
    uint8_t x = 0;
    for (int i = 0x134; i <= 0x14C; i++) x = (uint8_t)(x - rom[i] - 1);
    c->hdr_sum = x;
}

// The CYD's scaler (shared/video/scaler.h), every mode, a whole frame into one band buffer row at a time.
static scaler::Plan plans[scaler::MODES];
static scaler::Rows rows;
static uint16_t outrow[320];
static int64_t scale_frame(int mode)
{
    int64_t t0 = esp_timer_get_time();
    rows.reset();
    for (int y = 0; y < plans[mode].oh; y++) scaler::row(plans[mode], rows, fb, y, outrow, false);
    return esp_timer_get_time() - t0;
}

static void run(const char *name, const uint8_t *rom, const uint8_t *end, bool cgb)
{
    uint32_t size = end - rom;
    gbcore_cart_t c = {0};
    c.rom = rom;
    c.rom_size = size;
    hdr(rom, size, &c);
    static uint8_t ram[32768];
    c.ram = ram;
    c.ram_size = sizeof ram;
    const gbcore_t *core = cgb ? &gbcore_cgb : &gbcore_dmg;
    int e = core->open(&c);
    if (e) { printf("@@ %s open failed %d\n", name, e); return; }
    gbcore_fb = fb;
    for (int i = 0; i < 12; i++) gbcore_dmg_pal[i] = (uint16_t)(0x1111 * (i & 3));
    // past the title screens: Start, then A, now and then
    int64_t t_emu = 0, t_apu = 0, t_scale = 0, t_hash = 0, t_mode[scaler::MODES] = {0};
    const int WARM = 120, N = 120;
    uint32_t h = 0;
    for (int f = 0; f < WARM + N; f++) {
        uint8_t b = (f % 60) < 4 ? GBB_START : (f % 60) > 30 && (f % 60) < 34 ? GBB_A : 0;
        core->set_buttons(b);
        int64_t t0 = esp_timer_get_time();
        core->run_frame(true);
        int64_t t1 = esp_timer_get_time();
        gbcore_apu_render(snd, 549);
        int64_t t2 = esp_timer_get_time();
        int64_t sc = scale_frame(f % scaler::MODES);
        int64_t t3 = esp_timer_get_time();
        h = core->hash(2166136261u);
        int64_t t4 = esp_timer_get_time();
        if (f >= WARM) { t_emu += t1 - t0; t_apu += t2 - t1; t_mode[f % scaler::MODES] += sc; t_hash += t4 - t3; }
    }
    const int M = N / scaler::MODES;
    printf("@@ %-12s %s 2x=%d  k-instr/frame: core %lld  apu %lld  hash %lld | scale smooth %lld sharp %lld 1.5x %lld full %lld (hash %08x)\n",
           name, core->name, core->double_speed(), t_emu / N, t_apu / N, t_hash / N, t_mode[0] / M, t_mode[1] / M,
           t_mode[2] / M, t_mode[3] / M, (unsigned)h);
    core->close();
}

void app_main(void)
{
    for (int m = 0; m < scaler::MODES; m++) scaler::make(plans[m], m);
    printf("@@ free %u largest %u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    run("ucity", ucity_gbc_start, ucity_gbc_end, true);
    run("libbet", libbet_gb_start, libbet_gb_end, false);
    printf("@@END\n");
}
