// Host half of one core, compiled twice: gb_dmg.c (Peanut-GB) and gb_cgb.c (Walnut-CGB, CORE_CGB=1).
// Everything here runs from IRAM (linker.lf): the ROM, RAM and scanline callbacks are called millions
// of times a second, and the interpreter itself is too big for the instruction cache to keep warm.
#include "gbcore.h"
#include "minigb_apu.h"
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"

#define ENABLE_LCD 1
#define ENABLE_SOUND 1

extern struct minigb_apu_ctx gbcore_apu;
static uint8_t audio_read(const uint16_t addr) { return minigb_apu_audio_read(&gbcore_apu, addr); }
static void audio_write(const uint16_t addr, const uint8_t val) { minigb_apu_audio_write(&gbcore_apu, addr, val); }

#if CORE_CGB
#define WALNUT_GB_HIGH_LCD_ACCURACY 1
#define WALNUT_GB_12_COLOUR 1
#define WALNUT_FULL_GBC_SUPPORT 1
#define WALNUT_GB_RGB565_BIGENDIAN 1
// Peanut-GB defines the same global names: rename this copy's.
#define __gb_draw_line           wgb_draw_line
#define __gb_execute_cb          wgb_execute_cb
#define __gb_read                wgb_read
#define __gb_read16              wgb_read16
#define __gb_read32              wgb_read32
#define __gb_step_cpu_x          wgb_step_cpu_x
#define __gb_write               wgb_write
#define __gb_write16             wgb_write16
#define __gb_write32             wgb_write32
#define gb_colour_hash           wgb_colour_hash
#define gb_get_rom_name          wgb_get_rom_name
#define gb_get_save_size         wgb_get_save_size
#define gb_get_save_size_s       wgb_get_save_size_s
#define gb_init                  wgb_init
#define gb_init_lcd              wgb_init_lcd
#define gb_init_serial           wgb_init_serial
#define gb_reset                 wgb_reset
#define gb_run_frame             wgb_run_frame
#define gb_run_frame_dualfetch   wgb_run_frame_dualfetch
#define gb_set_bootrom           wgb_set_bootrom
#define gb_set_rtc               wgb_set_rtc
#define gb_tick_rtc              wgb_tick_rtc
#include "walnut_cgb.h"
#define CORE_NAME "Walnut-CGB"
#define CORE_SYM gbcore_cgb
#else
#define PEANUT_GB_HIGH_LCD_ACCURACY 1
#define PEANUT_GB_12_COLOUR 1
#include "peanut_gb.h"
#define CORE_NAME "Peanut-GB"
#define CORE_SYM gbcore_dmg
#endif

static struct gb_s *G;
static const uint8_t *s_rom;
static uint32_t s_rom_size;
static uint8_t *s_ram;
static uint32_t s_ram_size;
static uint8_t s_hdr[4];   // corrected type, rom, ram, checksum: served only while gb_init runs

// ---- cartridge ----------------------------------------------------------------------------------
static uint8_t rom_read(struct gb_s *gb, const uint_fast32_t addr)
{
    (void)gb;
    return addr < s_rom_size ? s_rom[addr] : 0xFF;
}

static uint8_t rom_read_init(struct gb_s *gb, const uint_fast32_t addr)
{
    switch (addr) {
        case 0x147: return s_hdr[0];
        case 0x148: return s_hdr[1];
        case 0x149: return s_hdr[2];
        case 0x14D: return s_hdr[3];
        default: return rom_read(gb, addr);
    }
}

#if CORE_CGB
// Byte loads: Xtensa faults on unaligned 16/32-bit loads, and Walnut asks for odd addresses.
static uint16_t rom_read16(struct gb_s *gb, const uint_fast32_t addr)
{
    if (addr + 1 < s_rom_size) return (uint16_t)(s_rom[addr] | s_rom[addr + 1] << 8);
    return (uint16_t)(gb->gb_rom_read(gb, addr) | gb->gb_rom_read(gb, addr + 1) << 8);
}
static uint32_t rom_read32(struct gb_s *gb, const uint_fast32_t addr)
{
    return (uint32_t)rom_read16(gb, addr) | (uint32_t)rom_read16(gb, addr + 2) << 16;
}
#endif

static uint8_t cart_ram_read(struct gb_s *gb, const uint_fast32_t addr)
{
    (void)gb;
    return addr < s_ram_size ? s_ram[addr] : 0xFF;
}

static void cart_ram_write(struct gb_s *gb, const uint_fast32_t addr, const uint8_t val)
{
    (void)gb;
    if (addr < s_ram_size && s_ram[addr] != val) {
        s_ram[addr] = val;
        gbcore_ram_dirty = true;
    }
}

static void core_error(struct gb_s *gb, const enum gb_error_e err, const uint16_t addr)
{
    (void)gb; (void)err; (void)addr;
    gbcore_errors++;
}

// ---- picture ------------------------------------------------------------------------------------
static void lcd_line(struct gb_s *gb, const uint8_t *px, const uint_fast8_t line)
{
    uint16_t *d = gbcore_fb + (unsigned)line * GB_W;
#if CORE_CGB
    const uint16_t *pal = gb->cgb.fixPalette;
    for (int x = 0; x < GB_W; x++) d[x] = pal[px[x] & 0x3F];
#else
    (void)gb;
    // 12-colour mode: bits 5-4 say which palette made the pixel (OBJ0 00, OBJ1 01, BG 10).
    for (int x = 0; x < GB_W; x++) d[x] = gbcore_dmg_pal[((px[x] >> 4) & 3) * 4 + (px[x] & 3)];
#endif
    if (gbcore_line_cb) gbcore_line_cb(line);
}

// ---- the interface ------------------------------------------------------------------------------
static void core_close(void)
{
    if (!G) return;
#if CORE_CGB
    free(G->wram);
    free(G->vram);
#endif
    free(G);
    G = NULL;
}

static int core_open(const gbcore_cart_t *c)
{
    core_close();
    G = (struct gb_s *)heap_caps_calloc(1, sizeof *G, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!G) return -1;
#if CORE_CGB
    G->wram = (uint8_t *)heap_caps_calloc(1, WRAM_SIZE, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    G->vram = (uint8_t *)heap_caps_calloc(1, VRAM_SIZE, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!G->wram || !G->vram) { core_close(); return -1; }
#endif
    s_rom = c->rom;
    s_rom_size = c->rom_size;
    s_ram = c->ram;
    s_ram_size = c->ram_size;
    s_hdr[0] = c->hdr_type; s_hdr[1] = c->hdr_rom; s_hdr[2] = c->hdr_ram; s_hdr[3] = c->hdr_sum;
    gbcore_errors = 0;
    gbcore_apu_reset();
#if CORE_CGB
    enum gb_init_error_e e = gb_init(G, rom_read_init, rom_read16, rom_read32, cart_ram_read, cart_ram_write, core_error, NULL);
#else
    enum gb_init_error_e e = gb_init(G, rom_read_init, cart_ram_read, cart_ram_write, core_error, NULL);
#endif
    if (e != GB_INIT_NO_ERROR) { core_close(); return (int)e; }
    G->gb_rom_read = rom_read;   // the header is decided: the game reads its real one from here on
    gb_init_lcd(G, lcd_line);
    G->direct.frame_skip = 1;    // run_frame says per frame whether it is drawn
    G->direct.joypad = 0xFF;
    return 0;
}

static void core_run_frame(bool draw)
{
    if (!G) return;
    // The core draws a frame while frame_skip_count is set; it flips the count at VBlank, where the
    // frame ends, so setting it here decides this frame alone.
    G->display.frame_skip_count = draw;
#if CORE_CGB
    gb_run_frame_dualfetch(G);
#else
    gb_run_frame(G);
#endif
}

static void core_set_buttons(uint8_t m)
{
    if (!G) return;
    uint8_t j = 0xFF;
    if (m & GBB_A) j &= ~JOYPAD_A;
    if (m & GBB_B) j &= ~JOYPAD_B;
    if (m & GBB_SELECT) j &= ~JOYPAD_SELECT;
    if (m & GBB_START) j &= ~JOYPAD_START;
    if (m & GBB_RIGHT) j &= ~JOYPAD_RIGHT;
    if (m & GBB_LEFT) j &= ~JOYPAD_LEFT;
    if (m & GBB_UP) j &= ~JOYPAD_UP;
    if (m & GBB_DOWN) j &= ~JOYPAD_DOWN;
    // Left+Right or Up+Down together crash some games: a real D-pad cannot do it.
    if ((j & (JOYPAD_LEFT | JOYPAD_RIGHT)) == 0) j |= JOYPAD_LEFT | JOYPAD_RIGHT;
    if ((j & (JOYPAD_UP | JOYPAD_DOWN)) == 0) j |= JOYPAD_UP | JOYPAD_DOWN;
    G->direct.joypad = j;
}

static void core_reset(void)
{
    if (!G) return;
    gb_reset(G);
    gbcore_apu_reset();
    G->direct.frame_skip = 1;
    G->direct.joypad = 0xFF;
}

static void core_tick_rtc(void)
{
#if CORE_CGB
    if (G && G->mbc == 3) gb_tick_rtc(G);
#endif
}

static void core_get_rtc(uint8_t out[10])
{
    if (!G) { memset(out, 0, 10); return; }
    memcpy(out, G->rtc_real.bytes, 5);
    memcpy(out + 5, G->rtc_latched.bytes, 5);
}

static void core_set_rtc(const uint8_t in[10])
{
    if (!G) return;
    memcpy(G->rtc_real.bytes, in, 5);
    memcpy(G->rtc_latched.bytes, in + 5, 5);
}

static uint32_t core_state_size(void)
{
    uint32_t n = sizeof(struct gb_s);
#if CORE_CGB
    n += WRAM_SIZE + VRAM_SIZE;
#endif
    return n;
}

static bool core_state_write(FILE *f)
{
    if (!G) return false;
    bool ok = fwrite(G, 1, sizeof *G, f) == sizeof *G;
#if CORE_CGB
    ok = ok && fwrite(G->wram, 1, WRAM_SIZE, f) == WRAM_SIZE && fwrite(G->vram, 1, VRAM_SIZE, f) == VRAM_SIZE;
#endif
    return ok;
}

// The pointers inside the live console. Whatever overwrites the struct (a save state, the other chip's
// copy), these come back from the live session, never from the copy.
static struct {
    uint8_t (*rom)(struct gb_s *, const uint_fast32_t);
    uint8_t (*crr)(struct gb_s *, const uint_fast32_t);
    void (*crw)(struct gb_s *, const uint_fast32_t, const uint8_t);
    void (*err)(struct gb_s *, const enum gb_error_e, const uint16_t);
    void (*stx)(struct gb_s *, const uint8_t);
    enum gb_serial_rx_ret_e (*srx)(struct gb_s *, uint8_t *);
    uint8_t (*boot)(struct gb_s *, const uint_fast16_t);
    void (*line)(struct gb_s *, const uint8_t *, const uint_fast8_t);
#if CORE_CGB
    uint16_t (*r16)(struct gb_s *, const uint_fast32_t);
    uint32_t (*r32)(struct gb_s *, const uint_fast32_t);
    uint8_t *wram, *vram;
#endif
} s_keep;

static void core_keep_ptrs(void)
{
    if (!G) return;
    struct gb_s *g = G;
    s_keep.rom = g->gb_rom_read; s_keep.crr = g->gb_cart_ram_read; s_keep.crw = g->gb_cart_ram_write;
    s_keep.err = g->gb_error; s_keep.stx = g->gb_serial_tx; s_keep.srx = g->gb_serial_rx;
    s_keep.boot = g->gb_bootrom_read; s_keep.line = g->display.lcd_draw_line;
#if CORE_CGB
    s_keep.r16 = g->gb_rom_read_16bit; s_keep.r32 = g->gb_rom_read_32bit;
    s_keep.wram = g->wram; s_keep.vram = g->vram;
#endif
}

static void core_restore_ptrs(void)
{
    if (!G) return;
    struct gb_s *g = G;
#if CORE_CGB
    g->wram = s_keep.wram; g->vram = s_keep.vram;
    g->gb_rom_read_16bit = s_keep.r16; g->gb_rom_read_32bit = s_keep.r32;
#endif
    g->gb_rom_read = s_keep.rom; g->gb_cart_ram_read = s_keep.crr; g->gb_cart_ram_write = s_keep.crw;
    g->gb_error = s_keep.err; g->gb_serial_tx = s_keep.stx; g->gb_serial_rx = s_keep.srx;
    g->gb_bootrom_read = s_keep.boot; g->display.lcd_draw_line = s_keep.line;
    g->direct.priv = NULL;
    g->direct.frame_skip = 1;
}

static int core_regions(gbcore_region_t out[GBCORE_MAX_REGIONS])
{
    if (!G) return 0;
    int n = 0;
    out[n].p = G; out[n].n = sizeof *G; n++;
#if CORE_CGB
    out[n].p = G->wram; out[n].n = WRAM_SIZE; n++;
    out[n].p = G->vram; out[n].n = VRAM_SIZE; n++;
#endif
    return n;
}

static uint32_t core_hash(uint32_t h)
{
    if (!G) return h;
    struct gb_s *g = G;
    h = gbcore_hash(h, &g->cpu_reg, sizeof g->cpu_reg);
    h = gbcore_hash(h, &g->counter, sizeof g->counter);
    h = gbcore_hash(h, g->wram, WRAM_SIZE);
    h = gbcore_hash(h, g->vram, VRAM_SIZE);
    h = gbcore_hash(h, g->oam, OAM_SIZE);
    h = gbcore_hash(h, g->hram_io, HRAM_IO_SIZE);
    uint8_t banks[6] = {(uint8_t)g->selected_rom_bank, (uint8_t)(g->selected_rom_bank >> 8), g->cart_ram_bank,
                        g->enable_cart_ram, g->cart_mode_select, (uint8_t)(g->gb_halt | g->gb_ime << 1)};
    h = gbcore_hash(h, banks, sizeof banks);
#if CORE_CGB
    h = gbcore_hash(h, g->cgb.fixPalette, sizeof g->cgb.fixPalette);
    uint8_t c[4] = {g->cgb.doubleSpeed, g->cgb.wramBank, g->cgb.vramBank, g->cgb.dmaActive};
    h = gbcore_hash(h, c, sizeof c);
#endif
    return h;
}

static int core_peek(uint16_t a)
{
    if (!G) return -1;
    if (a >= 0xE000 && a < 0xFE00) a -= 0x2000;   // echo RAM
    if (a >= 0xC000 && a < 0xE000) {
#if CORE_CGB
        if (G->cgb.cgbMode && a >= 0xD000) return G->wram[a - G->cgb.wramBankOffset];
#endif
        return G->wram[a - 0xC000];
    }
    if (a >= 0xFF80 && a < 0xFFFF) return G->hram_io[a - 0xFF00];
    if (a >= 0xA000 && a < 0xC000 && s_ram_size) {
        uint32_t o = (uint32_t)(a - 0xA000) + (uint32_t)G->cart_ram_bank * 0x2000u;
        return o < s_ram_size ? s_ram[o] : -1;
    }
    return -1;
}

// Straight into the live console.
static bool core_state_read(FILE *f)
{
    if (!G) return false;
    core_keep_ptrs();
    bool ok = fread(G, 1, sizeof *G, f) == sizeof *G;
#if CORE_CGB
    G->wram = s_keep.wram; G->vram = s_keep.vram;
    ok = ok && fread(G->wram, 1, WRAM_SIZE, f) == WRAM_SIZE && fread(G->vram, 1, VRAM_SIZE, f) == VRAM_SIZE;
#endif
    core_restore_ptrs();
    G->direct.joypad = 0xFF;
    return ok;
}

static uint8_t core_mbc(void) { return G ? G->mbc : 0; }

static bool core_cgb_mode(void)
{
#if CORE_CGB
    return G && G->cgb.cgbMode;
#else
    return false;
#endif
}

static bool core_double_speed(void)
{
#if CORE_CGB
    return G && G->cgb.doubleSpeed;
#else
    return false;
#endif
}

const gbcore_t CORE_SYM = {
    .name = CORE_NAME,
    .open = core_open,
    .close = core_close,
    .run_frame = core_run_frame,
    .set_buttons = core_set_buttons,
    .reset = core_reset,
    .tick_rtc = core_tick_rtc,
    .get_rtc = core_get_rtc,
    .set_rtc = core_set_rtc,
    .state_write = core_state_write,
    .state_read = core_state_read,
    .state_size = core_state_size,
    .mbc = core_mbc,
    .cgb_mode = core_cgb_mode,
    .double_speed = core_double_speed,
    .regions = core_regions,
    .keep_ptrs = core_keep_ptrs,
    .restore_ptrs = core_restore_ptrs,
    .hash = core_hash,
    .peek = core_peek,
};
