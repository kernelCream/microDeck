// One interface over the two vendored cores: Peanut-GB (Game Boy) and Walnut-CGB (Game Boy Color).
// Both are compiled from gbcore.inc, once each (gb_dmg.c, gb_cgb.c), and placed in IRAM by linker.lf.
// The host owns the ROM (mapped from flash), the battery RAM and the frame buffer; a core owns its console.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GB_W 160
#define GB_H 144

// Buttons, active high (the cores' own joypad byte is active low).
enum {
    GBB_A = 0x01, GBB_B = 0x02, GBB_SELECT = 0x04, GBB_START = 0x08,
    GBB_RIGHT = 0x10, GBB_LEFT = 0x20, GBB_UP = 0x40, GBB_DOWN = 0x80,
};

typedef struct {
    const uint8_t *rom;
    uint32_t rom_size;
    // Header bytes as the core's gb_init() should see them (the host corrects bad headers).
    uint8_t hdr_type, hdr_rom, hdr_ram, hdr_sum;
    uint8_t *ram;          // battery RAM, host-allocated, gbcore_ram_size() bytes
    uint32_t ram_size;
} gbcore_cart_t;

typedef struct {
    const char *name;
    // 0 = running; >0 = the core's gb_init error; -1 = out of memory.
    int (*open)(const gbcore_cart_t *cart);
    void (*close)(void);
    void (*run_frame)(bool draw);
    void (*set_buttons)(uint8_t gbb_mask);
    void (*reset)(void);
    void (*tick_rtc)(void);            // once per real second (the DMG core ticks its own)
    void (*get_rtc)(uint8_t out[10]);  // real[5], latched[5]
    void (*set_rtc)(const uint8_t in[10]);
    bool (*state_write)(FILE *f);
    bool (*state_read)(FILE *f);
    uint32_t (*state_size)(void);
    uint8_t (*mbc)(void);
    bool (*cgb_mode)(void);
    bool (*double_speed)(void);
} gbcore_t;

extern const gbcore_t gbcore_dmg;
extern const gbcore_t gbcore_cgb;

// Where a drawn frame goes: 160x144 RGB565 in the panels' byte order. Set before run_frame.
extern uint16_t *gbcore_fb;
// The DMG core's colours: OBJ0 0-3, OBJ1 4-7, BG 8-11 (already in panel byte order).
extern uint16_t gbcore_dmg_pal[12];
// Set by the cores whenever the game writes battery RAM.
extern volatile bool gbcore_ram_dirty;
// Count of invalid opcodes / reads the running game caused.
extern volatile uint32_t gbcore_errors;

// Sound (minigb_apu, shared by both cores).
void gbcore_apu_reset(void);
void gbcore_apu_render(int16_t *mono, unsigned n);
bool gbcore_apu_write_state(FILE *f);
bool gbcore_apu_read_state(FILE *f);

#define GBCORE_SAMPLE_RATE 32768

#ifdef __cplusplus
}
#endif
