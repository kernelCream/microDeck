#include "emu.h"
#include "gbcore.h"
#include "audio.h"
#include "lcd.h"
#include "cyd.h"
#include "leader.h"
#include "console.h"
#include "settings.h"
#include "palettes.h"
#include "board.h"
#include "hw.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const char *TAG = "emu";

namespace emu {

static const uint32_t STATE_MAGIC = 0x53444247;   // "GBDS"
static const uint32_t STATE_VERSION = 1;

struct StateHeader {
    uint32_t magic, version, core, core_size, ram_size, apu_size;
    uint32_t play_s, serial;
    uint16_t tw, th;
};

static uint16_t *s_fb;                 // the one frame buffer: the core writes it, the panel reads it
static TaskHandle_t s_emu_task, s_disp_task;
static volatile bool s_open, s_pause_req, s_fast, s_disp_busy;
static volatile uint32_t s_pause_ack;   // bumped by the core's task each time it sees a pause request
static volatile uint8_t s_buttons;
// The CYD runs the same console in lockstep (GBDuo 2): it gets each frame's buttons before this side
// runs the frame, and shows the picture; this side keeps the card, the keys and the sound.
static GlLeader *s_link;
static volatile bool s_linked;    // the CYD follows (the picture is there)
static volatile bool s_lost;      // it stopped answering mid-game
static volatile bool s_mirror;    // the Cardputer's GAME page wants the picture too
static volatile uint32_t s_frame; // frames run this session (the link's clock)
static uint32_t s_rom_crc;
static uint16_t s_session;
static GlHelloR s_hello;
static gbcore_cart_t s_cart;
static constexpr int MAX_LEAD = 6;   // frames the CYD may fall behind before this side waits for it
static const gbcore_t *s_core;
static const uint8_t *s_rom;
static uint8_t *s_ram;
static uint32_t s_ram_size;
static RomInfo s_info;
static char s_path[300], s_base[200];
static int16_t s_audio[1200];
static uint32_t s_aacc;
static uint32_t s_play_base, s_play_t0;   // seconds before this session, session start (ms)
static volatile uint32_t s_frames, s_shown;
static Stats s_stats;
static uint32_t s_stat_t, s_stat_frames, s_stat_shown;
// battery save bookkeeping (UI task)
static bool s_pending;
static uint32_t s_last_write, s_first_pending;

// ---- paths ----------------------------------------------------------------------------------------
static void save_path(char *out, size_t n, const char *ext) { snprintf(out, n, DIR_SAVES "/%s.%s", s_base, ext); }

// ---- the core's CPU -------------------------------------------------------------------------------
static void emu_task(void *)
{
    int skip_run = 0;
    bool skip_next = false;
    for (;;) {
        if (!s_open || s_pause_req) {
            s_pause_ack++;
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
            continue;
        }
        const bool fast = s_fast;
        const bool linked = s_linked;
        const uint8_t buttons = s_buttons;
        const uint32_t f = s_frame + 1;
        // the CYD gets the buttons first: it runs the same frame while this side does
        if (linked) s_link->input(f, buttons);
        // A picture here only when this screen shows the game (no CYD, or the GAME page).
        bool draw;
        if (linked && !s_mirror) draw = false;
        else if (fast) draw = (f & 3) == 0;
        else draw = !skip_next;
        if (draw && s_disp_busy) draw = false;   // the panel is still sending the last one: don't tear it
        // one frame and its sound (548-549 samples: the same count the CYD's sound chip runs)
        const unsigned n = gl_step(s_core, buttons, draw, &s_aacc, s_audio);
        s_frame = f;
        s_frames++;
        if (draw) {
            s_disp_busy = true;
            xTaskNotifyGive(s_disp_task);
        }
        if (linked && f % GL_HASH_EVERY == 0) s_link->own_hash(f, gl_hash(s_core, s_ram, s_ram_size));
        int64_t waited = 0;
        if (!fast) waited = audio::write(s_audio, n, true);
        // Auto frame skip: a write that did not have to wait means the ring is running low, so the
        // core is behind real time: leave the next picture out (at most two in a row).
        if (g_set.frameskip == 0 && !fast) {
            if (waited < 2000 && skip_run < 2) { skip_next = true; skip_run++; }
            else { skip_next = false; skip_run = 0; }
        } else {
            skip_next = false;
            skip_run = 0;
        }
        // Keep the CYD close behind; one that stops answering is let go (the UI picks it up again).
        if (linked && !s_link->wait_turn(f, MAX_LEAD, 400)) {
            s_linked = false;
            s_lost = true;
        }
    }
}

static volatile int s_mx, s_my, s_mw, s_mh;   // where the GAME page shows the picture

static void disp_task(void *)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (s_open) {
            if (s_mirror) lcd::present_box(s_fb, s_mx, s_my, s_mw, s_mh);
            else if (!s_linked) lcd::present(s_fb, g_set.scale);
            s_shown++;
        }
        s_disp_busy = false;
    }
}

// ---- the link to the CYD ----------------------------------------------------------------------------
static void link_write(const uint8_t *p, int n) { cyd::write(p, n); }
static uint32_t link_ms() { return hw::millis(); }
static void link_idle(int ms) { vTaskDelay(pdMS_TO_TICKS(ms < 1 ? 1 : ms)); }

static int link_regions(GlRegion *r)
{
    GlRegionW w[8];
    int n = gl_regions(s_core, s_ram, s_ram_size, w, 8);
    for (int i = 0; i < n; i++) { r[i].p = w[i].p; r[i].n = w[i].n; }
    return n;
}

static GlCfg cfg_now(bool paused)
{
    GlCfg c = {};
    c.scale = g_set.scale;   // the same order: smooth, sharp, 1.5x, full
    c.rot = g_set.cyd_rot;
    c.bright = g_set.cyd_bright;
    c.paused = paused;
    memcpy(c.pal, gbcore_dmg_pal, sizeof c.pal);
    return c;
}

bool attach(GlLeader::progress_fn progress, void *user, char *err, size_t errn)
{
    err[0] = 0;
    if (!s_open || !cyd::uart_ready()) return false;
    const bool was = s_pause_req;
    pause();
    s_linked = false;
    s_lost = false;
    bool ok = false;
    do {
        if (!s_link->hello(600, &s_hello)) { snprintf(err, errn, "The second screen does not answer"); break; }
        if (s_hello.version != GL_VERSION) { snprintf(err, errn, "The CYD has another version of GBDuo 2"); break; }
        int have = s_link->rom_query(s_info.size, s_rom_crc, 1500);
        if (have < 0) { snprintf(err, errn, "The second screen stopped answering"); break; }
        if (!have) {
            if (s_info.size > (uint32_t)s_hello.cache_kb * 1024u) {
                snprintf(err, errn, "%u KB is more than the CYD holds (%u KB)", (unsigned)(s_info.size / 1024), (unsigned)s_hello.cache_kb);
                break;
            }
            if (!s_link->send_rom(s_rom, s_info.size, s_rom_crc, progress, user)) {
                snprintf(err, errn, "Sending the cartridge to the CYD failed");
                break;
            }
        }
        GlOpen o = {};
        o.session = ++s_session ? s_session : ++s_session;
        o.cgb_core = s_core == &gbcore_cgb;
        o.hdr_type = s_cart.hdr_type; o.hdr_rom = s_cart.hdr_rom; o.hdr_ram = s_cart.hdr_ram; o.hdr_sum = s_cart.hdr_sum;
        o.scale = g_set.scale;
        o.rot = g_set.cyd_rot;
        o.bright = g_set.cyd_bright;
        o.rom_size = s_info.size;
        o.rom_crc = s_rom_crc;
        o.ram_size = s_ram_size;
        gbcore_region_t cr[GBCORE_MAX_REGIONS];
        s_core->regions(cr);
        o.core_struct = cr[0].n;
        o.apu_size = gbcore_apu_ctx_size();
        memcpy(o.pal, gbcore_dmg_pal, sizeof o.pal);
        int r = s_link->open(o, 3000);
        if (r) {
            snprintf(err, errn, r == 3 ? "The CYD's emulator is another build: flash both" :
                                r == 4 ? "The CYD has no room for this cartridge's RAM" : "The CYD could not start the cartridge (%d)", r);
            break;
        }
        GlRegion rg[8];
        int n = link_regions(rg);
        if (!s_link->push_state(s_frame, s_aacc, rg, n)) { snprintf(err, errn, "Copying the console to the CYD failed"); break; }
        s_link->cfg(cfg_now(was));
        ok = true;
    } while (0);
    s_linked = ok;
    ESP_LOGI(TAG, "second screen %s%s%s", ok ? "follows" : "not used", ok ? "" : ": ", ok ? "" : err);
    if (!was) resume();
    return ok;
}

bool resync()
{
    if (!s_open) return false;
    const bool was = s_pause_req;
    pause();
    GlRegion rg[8];
    int n = link_regions(rg);
    bool ok = s_link->push_state(s_frame, s_aacc, rg, n);
    if (ok) s_link->cfg(cfg_now(was));
    if (!was) resume();
    if (!ok) {
        char err[96];
        ok = attach(nullptr, nullptr, err, sizeof err);
    }
    s_linked = ok;
    s_lost = !ok;
    ESP_LOGW(TAG, "second screen out of step at frame %u: %s", (unsigned)s_frame, ok ? "copied again" : "lost");
    return ok;
}

void detach()
{
    if (s_linked || s_lost) s_link->close();
    s_linked = false;
    s_lost = false;
}

bool linked() { return s_linked; }
int peek(uint16_t a) { return s_open && s_core ? s_core->peek(a) : -1; }
bool lost() { return s_lost; }
bool need_sync() { return s_linked && s_link->desync(); }
bool cyd_answers() { return s_link->hello(80, nullptr); }
void send_cfg(bool paused) { if (s_linked) s_link->cfg(cfg_now(paused)); }

void set_mirror(bool on, int x, int y, int w, int h)
{
    s_mx = x; s_my = y; s_mw = w; s_mh = h;
    s_mirror = on;
}

LinkStats link_stats()
{
    LinkStats st = {};
    st.linked = s_linked;
    if (!s_linked) return st;
    GlDone d = s_link->last();
    st.cyd_fps = d.fps10 / 10.0f;
    st.cyd_shown = d.shown10 / 10.0f;
    st.frame_ms = d.frame_ms;
    st.lead = (int)(s_frame - s_link->done());
    st.resyncs = s_link->resyncs;
    st.resends = s_link->resends;
    st.panel_mhz = s_hello.panel_mhz;
    return st;
}

void init()
{
    s_fb = (uint16_t *)heap_caps_calloc(GB_W * GB_H, 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    gbcore_fb = s_fb;
    static GlLeader leader(GlIO{link_write, link_ms, link_idle});
    s_link = &leader;
    cyd::set_leader(s_link);
    xTaskCreatePinnedToCore(disp_task, "disp", 4096, nullptr, 18, &s_disp_task, 0);
    xTaskCreatePinnedToCore(emu_task, "emu", 6144, nullptr, 20, &s_emu_task, 1);
}

// ---- pause ----------------------------------------------------------------------------------------
void pause()
{
    uint32_t seen = s_pause_ack;
    s_pause_req = true;
    xTaskNotifyGive(s_emu_task);
    // The ack only moves at the top of the core's loop, between two frames.
    while (s_open && s_pause_ack == seen) vTaskDelay(1);
    while (s_disp_busy) vTaskDelay(1);
}

void resume()
{
    s_pause_req = false;
    xTaskNotifyGive(s_emu_task);
}

bool paused() { return s_pause_req; }
bool running() { return s_open; }

void set_buttons(uint8_t b) { s_buttons = b; }
void set_fast(bool on) { s_fast = on; }
bool output_cyd() { return s_linked; }

// ---- battery RAM ----------------------------------------------------------------------------------
static void rtc_footer(uint8_t out[48])
{
    uint8_t r[10];
    s_core->get_rtc(r);
    memset(out, 0, 48);
    for (int i = 0; i < 10; i++) out[i * 4] = r[i];   // VBA-M / mGBA layout: ten LE words + time
}

static void sav_load()
{
    if (!s_ram_size) return;
    char p[300];
    save_path(p, sizeof p, "sav");
    FILE *f = fopen(p, "rb");
    if (!f) {
        // A save next to the ROM (another emulator's) is used once, then lives in the saves folder.
        snprintf(p, sizeof p, "%s", s_path);
        char *d = strrchr(p, '.');
        if (d) strcpy(d, ".sav");
        f = fopen(p, "rb");
        if (f) ESP_LOGI(TAG, "using the save next to the ROM: %s", p);
    }
    if (!f) return;
    size_t got = fread(s_ram, 1, s_ram_size, f);
    uint8_t foot[48];
    if (got == s_ram_size && library::has_rtc(s_info.type) && fread(foot, 1, 48, f) >= 40) {
        uint8_t r[10];
        for (int i = 0; i < 10; i++) r[i] = foot[i * 4];
        s_core->set_rtc(r);
    }
    fclose(f);
    ESP_LOGI(TAG, "battery save loaded (%u of %u B)", (unsigned)got, (unsigned)s_ram_size);
}

static bool sav_write()
{
    if (!s_ram_size || !s_open) return true;
    char p[300], t[300];
    save_path(p, sizeof p, "sav");
    save_path(t, sizeof t, "sa~");
    FILE *f = fopen(t, "wb");
    if (!f) return false;
    bool ok = fwrite(s_ram, 1, s_ram_size, f) == s_ram_size;
    if (ok && library::has_rtc(s_info.type)) {
        uint8_t foot[48];
        rtc_footer(foot);
        ok = fwrite(foot, 1, 48, f) == 48;
    }
    ok = fclose(f) == 0 && ok;
    if (ok) {
        remove(p);
        ok = rename(t, p) == 0;
    }
    if (!ok) remove(t);
    return ok;
}

static void time_write()
{
    char p[300];
    save_path(p, sizeof p, "time");
    FILE *f = fopen(p, "w");
    if (f) {
        fprintf(f, "%u\n", (unsigned)play_seconds());
        fclose(f);
    }
}

void autosave_tick(bool force)
{
    if (!s_open) return;
    uint32_t now = hw::millis();
    if (gbcore_ram_dirty) {
        gbcore_ram_dirty = false;
        if (!s_pending) s_first_pending = now;
        s_pending = true;
        s_last_write = now;
    }
    if (!s_pending) return;
    // Wait for the game to finish writing (1.5 s of quiet), but never sit on changes for over 30 s.
    if (force || now - s_last_write > 1500 || now - s_first_pending > 30000) {
        s_pending = false;
        if (sav_write()) ESP_LOGI(TAG, "battery save written");
        else ESP_LOGW(TAG, "battery save failed");
        time_write();
    }
}

// ---- cartridge ------------------------------------------------------------------------------------
void apply_palette()
{
    if (s_open && !is_cgb()) pal_apply(g_set.palette, s_info.title_hash, gbcore_dmg_pal);
    send_cfg(s_pause_req);
}

static void play_load()
{
    char p[300];
    save_path(p, sizeof p, "time");
    s_play_base = 0;
    FILE *f = fopen(p, "r");
    if (f) {
        unsigned v = 0;
        if (fscanf(f, "%u", &v) == 1) s_play_base = v;
        fclose(f);
    }
    s_play_t0 = hw::millis();
}

uint32_t play_seconds() { return s_open ? s_play_base + (hw::millis() - s_play_t0) / 1000 : 0; }

bool start(const char *path, romstore::progress_fn progress, void *user, char *err, size_t errn)
{
    stop();
    err[0] = 0;
    if (!library::read_info(path, &s_info)) { snprintf(err, errn, "Cannot read the cartridge header"); return false; }
    if (!library::supported(s_info.type)) {
        snprintf(err, errn, "%s cartridges are not supported", library::cart_name(s_info.type));
        return false;
    }
    snprintf(s_path, sizeof s_path, "%s", path);
    library::base_name(path, s_base, sizeof s_base);
    s_rom = romstore::map(path, progress, user);
    if (!s_rom) { snprintf(err, errn, "%s", romstore::error()); return false; }

    gbcore_cart_t &c = s_cart;
    c = {};
    c.rom = s_rom;
    c.rom_size = s_info.size;
    gl_header_fix(s_rom, s_info.size, &c);
    s_rom_crc = romstore::crc();   // checked over the whole cartridge as it was mapped
    s_ram_size = library::ram_bytes(c.hdr_type, c.hdr_ram);
    if (s_ram_size) {
        s_ram = (uint8_t *)heap_caps_calloc(1, s_ram_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!s_ram) {
            romstore::unmap();
            snprintf(err, errn, "No memory for %u KB of cartridge RAM", (unsigned)(s_ram_size / 1024));
            return false;
        }
        memset(s_ram, 0xFF, s_ram_size);
    }
    c.ram = s_ram;
    c.ram_size = s_ram_size;
    s_core = (s_info.cgb & 0x80) ? &gbcore_cgb : &gbcore_dmg;
    int e = s_core->open(&c);
    if (e) {
        free(s_ram);
        s_ram = nullptr;
        romstore::unmap();
        snprintf(err, errn, e < 0 ? "Out of memory for the console" : "The core refused this cartridge (%d)", e);
        return false;
    }
    sav_load();
    gbcore_ram_dirty = false;
    s_pending = false;
    pal_apply(g_set.palette, s_info.title_hash, gbcore_dmg_pal);
    memset(s_fb, 0, GB_W * GB_H * 2);
    play_load();
    s_frames = s_shown = 0;
    s_stat_t = hw::millis();
    s_stat_frames = s_stat_shown = 0;
    s_aacc = 0;
    s_frame = 0;
    s_linked = s_lost = s_mirror = false;
    s_fast = false;
    s_buttons = 0;
    s_pause_req = true;
    s_open = true;
    ESP_LOGI(TAG, "'%s' on %s: %u KB ROM, %u B RAM, free heap %u (largest %u)", s_info.title, s_core->name,
             (unsigned)(s_info.size / 1024), (unsigned)s_ram_size, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    return true;
}

void stop()
{
    if (!s_open) return;
    pause();
    detach();
    autosave_tick(true);
    if (s_ram_size) sav_write();
    time_write();
    s_open = false;
    s_core->close();
    free(s_ram);
    s_ram = nullptr;
    s_ram_size = 0;
    romstore::unmap();
}

void reset()
{
    if (!s_open) return;
    bool was = s_pause_req;
    pause();
    s_core->reset();
    if (s_linked) resync();   // the console jumped: the CYD gets it again
    if (!was) resume();
}

// ---- save states ----------------------------------------------------------------------------------
static void state_path(int slot, char *out, size_t n)
{
    char ext[8];
    snprintf(ext, sizeof ext, "st%d", slot + 1);
    save_path(out, n, ext);
}

// One row of the 80x72 thumbnail (the picture halved, 2x2 averaged), so a save needs no big buffer:
// with the CYD linked, the largest free block can be smaller than the whole thumbnail (11.5 KB).
static void make_thumb_row(int y, uint16_t *t)
{
    auto sw = [](uint16_t v) { return (uint16_t)(v >> 8 | v << 8); };
    for (int x = 0; x < THUMB_W; x++) {
        const uint16_t *p = s_fb + (y * 2) * GB_W + x * 2;
        uint32_t r = 0, g = 0, b = 0;
        const uint16_t q[4] = {sw(p[0]), sw(p[1]), sw(p[GB_W]), sw(p[GB_W + 1])};
        for (uint16_t v : q) { r += v >> 11; g += (v >> 5) & 63; b += v & 31; }
        t[x] = sw((uint16_t)((r / 4) << 11 | (g / 4) << 5 | (b / 4)));
    }
}

int newest_slot()
{
    int best = -1;
    uint32_t serial = 0;
    for (int i = 0; i < SLOTS; i++) {
        SlotInfo si = slot_info(i);
        if (si.used && si.serial >= serial) { serial = si.serial; best = i; }
    }
    return best;
}

static bool read_header(FILE *f, StateHeader *h)
{
    return fread(h, 1, sizeof *h, f) == sizeof *h && h->magic == STATE_MAGIC && h->version == STATE_VERSION;
}

SlotInfo slot_info(int slot)
{
    SlotInfo si = {};
    if (!s_open) return si;
    char p[300];
    state_path(slot, p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return si;
    StateHeader h;
    if (read_header(f, &h)) {
        si.used = true;
        si.play_s = h.play_s;
        si.serial = h.serial;
    }
    fclose(f);
    return si;
}

bool slot_thumb_rows(int slot, int y0, int rows, uint16_t *out)
{
    char p[300];
    state_path(slot, p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    StateHeader h;
    bool ok = read_header(f, &h) && h.tw == THUMB_W && y0 >= 0 && y0 + rows <= THUMB_H &&
              fseek(f, sizeof h + y0 * THUMB_W * 2, SEEK_SET) == 0 &&
              fread(out, 2, (size_t)rows * THUMB_W, f) == (size_t)rows * THUMB_W;
    fclose(f);
    return ok;
}

bool state_save(int slot)
{
    if (!s_open) return false;
    bool was = s_pause_req;
    pause();
    uint32_t serial = 0;
    for (int i = 0; i < SLOTS; i++) {
        SlotInfo si = slot_info(i);
        if (si.used && si.serial > serial) serial = si.serial;
    }
    char p[300], t[300];
    state_path(slot, p, sizeof p);
    snprintf(t, sizeof t, "%s~", p);
    bool ok = false;
    const char *step = "open";
    FILE *f = fopen(t, "wb");
    if (f) {
        StateHeader h = {STATE_MAGIC, STATE_VERSION, (uint32_t)(s_core == &gbcore_cgb), s_core->state_size(), s_ram_size,
                         0, play_seconds(), serial + 1, THUMB_W, THUMB_H};
        uint8_t rtc[10];
        s_core->get_rtc(rtc);
        ok = fwrite(&h, 1, sizeof h, f) == sizeof h;
        step = "thumbnail";
        uint16_t row[THUMB_W];
        for (int y = 0; ok && y < THUMB_H; y++) {
            make_thumb_row(y, row);
            ok = fwrite(row, 2, THUMB_W, f) == THUMB_W;
        }
        if (ok) { step = "console"; ok = s_core->state_write(f); }
        if (ok) { step = "sound"; ok = gbcore_apu_write_state(f); }
        if (ok) { step = "cartridge RAM"; ok = !s_ram_size || fwrite(s_ram, 1, s_ram_size, f) == s_ram_size; }
        if (ok) { step = "clock"; ok = fwrite(rtc, 1, 10, f) == 10; }
        if (ok) step = "close";
        ok = fclose(f) == 0 && ok;
        if (ok) {
            step = "rename";
            remove(p);
            ok = rename(t, p) == 0;
        }
        if (!ok) remove(t);
    }
    if (!ok)
        ESP_LOGW(TAG, "state %d: %s failed (%s), free heap %u, largest %u", slot + 1, step, p,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    if (!was) resume();
    ESP_LOGI(TAG, "state %d %s", slot + 1, ok ? "saved" : "FAILED");
    return ok;
}

bool state_load(int slot)
{
    if (!s_open) return false;
    char p[300];
    state_path(slot, p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    StateHeader h;
    if (!read_header(f, &h) || h.core != (uint32_t)(s_core == &gbcore_cgb) || h.core_size != s_core->state_size() ||
        h.ram_size != s_ram_size) {
        fclose(f);
        ESP_LOGW(TAG, "state %d does not fit this build or cartridge", slot + 1);
        return false;
    }
    bool was = s_pause_req;
    pause();
    // Read straight into the live console (a second one would not fit in RAM); a short file
    // restarts the cartridge from its battery save instead of leaving half a state.
    fseek(f, sizeof h + THUMB_W * THUMB_H * 2, SEEK_SET);
    bool ok = s_core->state_read(f) && gbcore_apu_read_state(f) &&
              (!s_ram_size || fread(s_ram, 1, s_ram_size, f) == s_ram_size);
    uint8_t rtc[10];
    if (ok && fread(rtc, 1, 10, f) == 10) s_core->set_rtc(rtc);
    fclose(f);
    if (!ok) {
        ESP_LOGW(TAG, "state %d short: restarting the cartridge", slot + 1);
        s_core->reset();
        sav_load();
    }
    gbcore_ram_dirty = true;   // the loaded battery RAM is the save now
    if (s_linked) resync();
    if (!was) resume();
    return ok;
}

// ---- info -----------------------------------------------------------------------------------------
const RomInfo &info() { return s_info; }
const char *rom_path() { return s_path; }
const char *base() { return s_base; }
const char *core_name() { return s_core ? s_core->name : ""; }
bool is_cgb() { return s_core == &gbcore_cgb; }
uint32_t ram_size() { return s_ram_size; }
const uint16_t *frame() { return s_fb; }

Stats stats()
{
    uint32_t now = hw::millis();
    uint32_t dt = now - s_stat_t;
    if (dt >= 1000) {
        uint32_t f = s_frames, sh = s_shown;
        s_stats.fps = (f - s_stat_frames) * 1000.0f / dt;
        s_stats.shown = (sh - s_stat_shown) * 1000.0f / dt;
        s_stats.speed = (int)(s_stats.fps * 100 / 59.73f + 0.5f);
        s_stat_frames = f;
        s_stat_shown = sh;
        s_stat_t = now;
    }
    if (s_pause_req) { s_stats.fps = 0; s_stats.speed = 0; s_stats.shown = 0; }
    s_stats.frames = s_frames;
    s_stats.errors = gbcore_errors;
    s_stats.fast = s_fast;
    s_stats.double_speed = s_core && s_open && s_core->double_speed();
    return s_stats;
}

}  // namespace emu
