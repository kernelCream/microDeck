// TinyDeck Home on the Cardputer: the services every page uses.
#pragma once
#include <stdint.h>
#include "kbd.h"
#include "gfx.h"
#include "model.h"
#include "link.h"
#include "apps.h"

// ---- a page: what's on both screens right now
struct Page {
    virtual ~Page() {}
    virtual uint8_t page_id() = 0;     // PageId: which view the CYD draws
    virtual int icon() { return -1; }
    virtual uint16_t accent();
    virtual void enter() {}
    virtual void leave() {}
    virtual void key(const kbd::Event &e) {}
    virtual void touch(uint8_t action, uint8_t index) {}
    virtual void tick(float dt) {}
    virtual void draw(Gfx &g) = 0;
    virtual void sync(bool all) {}     // send this page's data to the CYD (all: it asked for everything)
    virtual float sync_every() { return 0.2f; }   // seconds between sync(false) calls (0: every frame, for live readings)
    virtual bool animating() { return false; }
    virtual bool heavy() { return false; }   // needs a lot of memory (Bluetooth, TLS): the screen gives up its full frame
    bool closed = false;
};

namespace nav {
void push(Page *p);    // takes ownership
void pop();            // the top page closes (deleted after its frame)
Page *top();
void replace(Page *p);
}

// ---- status of both chips (filled in by sys.cpp and the link)
extern Status g_st;
namespace sys {
void start();
void sample();         // ~1 Hz: battery, temperature, load, heap, clock
uint16_t accent();     // the system accent colour
}

// ---- the link to the CYD
namespace lnk {
void start();
void send(uint8_t type, const void *p, int n);
void page(uint8_t page, uint8_t sel = 0, uint8_t sub = 0, int16_t arg = 0, const char *title = nullptr);
void toast(int kind, float secs, const char *text);
void menu(const MenuView &m);
void text(const char *lines, int first = 0);
void radio(uint8_t mode, uint8_t lo = 0, uint8_t hi = 0);
bool cyd_alive();
uint32_t baud();       // the link's speed now (5 Mbaud with a CYD-S3 when it holds)
uint8_t cyd_kind();   // CYDK_* (link.h): which CYD is attached, so its own builds of the CYD halves are sent
bool take_req();       // the CYD asked for everything (it restarted)
bool take_launch_ok(int *app);
void stats(uint32_t *rx_bytes, uint32_t *tx_bytes, uint32_t *rx_frames, uint32_t *errors);   // since the start
// messages from the CYD for the pages (polled by the main loop)
struct In { uint8_t type; uint8_t len; uint8_t data[250]; };
bool next(In *m);
}

// ---- System: both chips in detail (sysx.cpp)
#include "sysinfo.h"
extern SysBoard g_sys;
extern uint32_t g_ui_frames, g_ui_busy_us;
namespace sysx {
void reset();          // the System tool opened: everything soon
void tick(float dt);   // while it is open
}

// ---- sound: key clicks and little cues (core 1)
namespace sound {
void start();
void click();
void beep(float hz, float secs, float vol = 0.5f);
void chime(int kind);   // 0 open, 1 back, 2 good, 3 bad
}

// ---- held around flash writes (an app's install), so a frame is never cut in two by one, and with a frame
// drawn between two holds, so the screen keeps moving while flash is written piece by piece (main.cpp)
void ui_flash_hold(bool on);

// ---- the toast on the Cardputer (also shown on the CYD)
void toast(int kind, const char *text, float secs = 2.5f);

// ---- settings kept in flash
struct Prefs {
    uint32_t version;
    uint8_t accent, bright_cp, bright_cyd, volume, click, sleep_min, wifi_auto, tz_idx;
    int16_t tz_min;        // minutes east of UTC
    uint8_t dst, pad[3];
};
extern Prefs g_prefs;
void prefs_load();
void prefs_save();
void apply_prefs();

// pages, created by the home screen
Page *make_home();
void home_send_list();   // the home screen's list to the CYD (it asked, or the card's apps changed)
Page *make_settings();
Page *make_sdapps();
namespace sdapps {
void start();
void rescan();                  // the card's apps, read again
int count();
int generation();               // goes up each time the card is read again
const char *dir_of(int i);      // app i's folder on the card
void describe(int i, HomeApp *h);   // the home screen's row for app i
Page *open(int i);              // copies it into its slots (if it isn't there already) and starts it
bool changed();                 // apps came from the PC since the last look
void from_cyd(const lnk::In &m);   // L_SD_ACK (called by the link's task itself: no wait for the main loop)
}
Page *make_wifi_lab();
Page *make_bluetooth();
Page *make_ir();
Page *make_ssh();
Page *make_level();
Page *make_sysmon();
Page *make_files();
