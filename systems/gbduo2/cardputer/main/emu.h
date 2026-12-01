// One cartridge session: the ROM mapped from flash, battery RAM, the core on its own CPU, sound,
// battery saves, save states and the frame handed to the Cardputer's panel.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "library.h"
#include "romstore.h"
#include "leader.h"

namespace emu {

struct Stats {
    float fps;          // emulated frames per second
    float shown;        // frames drawn on the panel per second
    int speed;          // percent of real time
    uint32_t frames;
    uint32_t errors;
    bool fast;
    bool double_speed;
};

struct SlotInfo {
    bool used;
    uint32_t play_s;    // play time when it was saved
    uint32_t serial;    // higher = newer
};

void init();   // tasks + frame buffer, once at boot
bool start(const char *path, romstore::progress_fn progress, void *user, char *err, size_t errn);
void stop();
bool running();

void pause();     // returns once the core has stopped between two frames
void resume();
bool paused();

void set_buttons(uint8_t gbb);
void set_fast(bool on);
bool output_cyd();   // the picture is on the CYD (it runs the game in step with this side)

// The CYD as the game's screen (GBDuo 2). attach() sends it the cartridge (the first time), starts the
// same console there and copies this one across; from then on only buttons go over. resync() copies the
// console again (after a load, a reset, or when the two were seen to differ).
bool attach(GlLeader::progress_fn progress, void *user, char *err, size_t errn);
bool resync();
void detach();
bool linked();
bool lost();          // it stopped answering mid-game
bool need_sync();     // the two consoles differ, or the CYD restarted
bool cyd_answers();   // a quick hello (while the game runs on here alone)
void send_cfg(bool paused);
void set_mirror(bool on, int x = 0, int y = 0, int w = 0, int h = 0);   // the picture on this screen too

struct LinkStats {
    bool linked;
    float cyd_fps, cyd_shown;   // frames run / shown on the CYD per second
    int frame_ms, lead, panel_mhz;
    uint32_t resyncs, resends;
};
LinkStats link_stats();
int peek(uint16_t addr);   // a byte of the game's RAM (watch.cpp), -1 where there is none
void reset();
void apply_palette();
void autosave_tick(bool force);   // from the UI task, every half second or so

bool state_save(int slot);
bool state_load(int slot);
SlotInfo slot_info(int slot);
bool slot_thumb_rows(int slot, int y0, int rows, uint16_t *out);   // 80x72 thumbnail rows
int newest_slot();

const RomInfo &info();
const char *rom_path();
const char *base();
const char *core_name();
bool is_cgb();
uint32_t ram_size();
uint32_t play_seconds();
Stats stats();
const uint16_t *frame();   // the last picture (160x144, panel byte order)

constexpr int THUMB_W = 80, THUMB_H = 72, SLOTS = 4;

}  // namespace emu
