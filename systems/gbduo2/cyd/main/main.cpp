// GBDuo 2, the CYD: the game itself. The Cardputer sends the cartridge (kept in flash), a copy of its
// console and then each frame's buttons; this side runs the same Game Boy frame for frame and draws it.
//
//   core 1   the emulator, alone: a frame as soon as its buttons are here, its sound (thrown away, but the
//            sound chip must run the same on both chips), a hash every 32 frames
//   core 0   the UART (game link + panel link + touch), the display task (scaling + DMA, video.cpp)
//
// Outside a game the CYD is the Cardputer's remote panel (A5 6B, as cyd-mirror was): the library
// screens are drawn by the Cardputer through it.
//
// The CYD-S3 (CONFIG_IDF_TARGET_ESP32S3): the link on its UART connector (IO43 / IO44, either way round,
// as TinyDeck Home finds it: NVS "cyds3"/"swap"), the panel link's commands taken as this IPS panel needs
// them (on_panel), cartridges in Home's "gbcart" partition (4 MB), and cartridge RAM in PSRAM past what
// fits inside (no 64 KB limit).
#include "sdkconfig.h"
#include "ili9341.h"
#include "video.h"
#include "cartstore.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "touch.h"
#include "selftest.h"
#include "gbcore.h"
#include "follower.h"
#include "console.h"
#include "driver/uart.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_private/periph_ctrl.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdlib.h>

static const uart_port_t PORT = UART_NUM_0;   // P1: RXD <- Cardputer G3, TXD -> G4
static inline uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

// ================================================================ the link
#if CONFIG_IDF_TARGET_ESP32S3
// The UART connector's two data pins, either way round: the way that worked last time (Home keeps it), then,
// while nothing comes, the other way every 1.5 s; the way that works is kept.
static bool s_swapped, s_heard, s_saved;
static int s_baud = 5000000, s_tries;   // the CYD-S3's link speed; after both ways round, both at 2 Mbaud (an older Core 1 half)
static uint32_t s_pins_at;
// for the USB log: what the link brought, and what went wrong with it
static QueueHandle_t s_uart_q;
static volatile uint32_t s_rx_bytes, s_ok_gl, s_ok_panel, s_bad, s_ev_ovf, s_ev_full, s_ev_frame, s_ev_other, s_gap_max_us, s_touch_max_us;
static void link_pins()
{
    uart_set_pin(PORT, s_swapped ? 44 : 43, s_swapped ? 43 : 44, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);   // TX, RX
    s_pins_at = ms();
}
static void link_heard()
{
    s_heard = true;
    if (s_saved) return;
    s_saved = true;
    nvs_handle_t h;
    if (nvs_open("cyds3", NVS_READWRITE, &h) != ESP_OK) return;
    uint8_t was = 0;
    if (nvs_get_u8(h, "swap", &was) != ESP_OK || was != (uint8_t)s_swapped) {
        nvs_set_u8(h, "swap", (uint8_t)s_swapped);
        nvs_commit(h);
    }
    nvs_close(h);
}
static void link_try_other()
{
    if (s_heard || ms() - s_pins_at < 1500) return;
    s_swapped = !s_swapped;
    s_baud = (++s_tries & 2) ? 2000000 : 5000000;
    uart_set_baudrate(PORT, s_baud);
    link_pins();
}
#endif

static void link_init()
{
#ifdef GBD_SELFTEST
    return;   // the link is a loopback (selftest.cpp); UART0 is QEMU's console
#endif
    if (uart_is_driver_installed(PORT)) uart_driver_delete(PORT);
    periph_module_reset(PERIPH_UART0_MODULE);
    periph_module_enable(PERIPH_UART0_MODULE);
    uart_config_t uc = {};
#if CONFIG_IDF_TARGET_ESP32S3
    uc.baud_rate = s_baud;
#else
    uc.baud_rate = GL_BAUD;
#endif
    uc.data_bits = UART_DATA_8_BITS;
    uc.parity = UART_PARITY_DISABLE;
    uc.stop_bits = UART_STOP_BITS_1;
    uc.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uc.source_clk = UART_SCLK_APB;
    // 8 KB in: two windows of a cartridge while flash is busy; the ISR is in IRAM, so bytes keep coming
#if CONFIG_IDF_TARGET_ESP32S3
    uart_driver_install(PORT, 8192, 2048, 32, &s_uart_q, ESP_INTR_FLAG_IRAM);   // (its events: the USB log counts errors)
#else
    uart_driver_install(PORT, 8192, 2048, 0, nullptr, ESP_INTR_FLAG_IRAM);
#endif
    uart_param_config(PORT, &uc);
#if CONFIG_IDF_TARGET_ESP32S3
    nvs_handle_t h;
    uint8_t sw = 0;
    if (nvs_open("cyds3", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "swap", &sw); nvs_close(h); }
    s_swapped = sw != 0;   // (Home's "swap": RX IO43, TX IO44)
    link_pins();
#else
    uart_set_pin(PORT, 1, 3, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
#endif
    uart_set_rx_full_threshold(PORT, 64);
    uart_set_rx_timeout(PORT, 4);
}

static void link_write(const uint8_t *p, int n)
{
#ifdef GBD_SELFTEST
    selftest::to_leader(p, n);
#else
    uart_write_bytes(PORT, p, n);
#endif
}

static void panel_send(uint8_t type, const void *p, int n)
{
    uint8_t b[7 + 16];
    if (n > 16) return;
    link_write(b, gl_frame(b, 0x6B, type, p, n));
}

// ================================================================ TinyDeck Home
// As an SD app (run from Home's "sd" slot): "!TDHOME!" from the Cardputer sends this chip back to Home,
// and three crashes in a row do too, so it never gets stuck here. Flashed on its own: nothing to do.
static const esp_partition_t *home_partition()
{
    const esp_partition_t *h = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    return h && h != esp_ota_get_running_partition() ? h : nullptr;
}

static void home_feed(uint8_t c)
{
    static const char M[] = "!TDHOME!";
    static uint8_t k = 0;
    if (c == (uint8_t)M[k]) {
        if (++k < 8) return;
        k = 0;
        if (const esp_partition_t *h = home_partition()) {
            esp_ota_set_boot_partition(h);
            vTaskDelay(pdMS_TO_TICKS(20));
            esp_restart();
        }
    } else k = c == '!' ? 1 : 0;
}

RTC_NOINIT_ATTR static uint32_t s_magic, s_streak;

static void crash_guard()
{
    if (s_magic != 0x6BD02u) { s_magic = 0x6BD02u; s_streak = 0; }
    esp_reset_reason_t why = esp_reset_reason();
    bool crashed = why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT;
    s_streak = crashed ? s_streak + 1 : 0;
    if (s_streak >= 3) {
        s_streak = 0;
        if (const esp_partition_t *h = home_partition()) { esp_ota_set_boot_partition(h); esp_restart(); }
    }
}

// ================================================================ the console
static const gbcore_t *s_core;
static uint8_t *s_ram;
static uint32_t s_ram_size;
static uint32_t s_aacc;
static int16_t s_snd[600];
static TaskHandle_t s_emu;
static volatile bool s_pause_req = true;
static volatile uint32_t s_pause_ack;
static volatile uint32_t s_boot_id;
static GlFollower *F;

static void emu_pause()
{
    uint32_t seen = s_pause_ack;
    s_pause_req = true;
    xTaskNotifyGive(s_emu);
    while (s_pause_ack == seen) vTaskDelay(1);
}

static void emu_resume()
{
    s_pause_req = false;
    xTaskNotifyGive(s_emu);
}

static void session_close()
{
    emu_pause();
    video::stop();
    if (s_core) s_core->close();
    s_core = nullptr;
    free(s_ram);
    s_ram = nullptr;
    s_ram_size = 0;
    cartstore::unmap();
}

// ---- the follower's hooks (all on the reader task) ----
static uint32_t s_rom_total;
static void (*s_busy)(int);

static GlFollowerHooks hooks()
{
    GlFollowerHooks h = {};
    h.write = link_write;
    h.ms = ms;
    h.hello = [](GlHelloR *r) {
        r->panel_mhz = (uint8_t)(lcd::write_hz() / 1000000);
        r->cache_kb = (uint16_t)(cartstore::capacity() / 1024);
        r->boot_id = s_boot_id;
        r->free_kb = (uint16_t)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024);
    };
    h.rom_have = [](uint32_t size, uint32_t crc) { return (int)cartstore::have(size, crc); };
    h.rom_begin = [](uint32_t size, uint32_t crc, void (*busy)(int)) {
        if (s_core) session_close();
        s_rom_total = size;
        s_busy = busy;
        video::progress(0);
        // erasing is the first tenth of the bar
        return cartstore::begin(size, crc, [](int pct) { s_busy(pct); video::progress(pct / 10); });
    };
    h.rom_write = [](uint32_t off, const uint8_t *p, uint32_t n) {
        static uint32_t last;
        if (ms() - last > 100 && s_rom_total) {
            last = ms();
            video::progress(10 + (int)((uint64_t)off * 90 / s_rom_total));
        }
        return cartstore::write(off, p, n);
    };
    h.rom_end = [](uint32_t size, uint32_t crc) {
        bool ok = cartstore::end(size, crc);
        video::progress(-1);
        return ok;
    };
    h.open = [](const GlOpen &o) -> int {
        if (s_core) session_close();
        const uint8_t *rom = cartstore::map(o.rom_size, o.rom_crc);
        if (!rom) return 1;   // the cartridge is not here
        s_ram_size = o.ram_size;
        if (s_ram_size) {
            s_ram = (uint8_t *)heap_caps_malloc(s_ram_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#if CONFIG_IDF_TARGET_ESP32S3
            if (!s_ram) s_ram = (uint8_t *)heap_caps_malloc(s_ram_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);   // (big ones: µCity's 128 KB)
#endif
            if (!s_ram) { cartstore::unmap(); s_ram_size = 0; return 4; }
            memset(s_ram, 0xFF, s_ram_size);
        }
        gbcore_cart_t c = {};
        c.rom = rom;
        c.rom_size = o.rom_size;
        c.hdr_type = o.hdr_type; c.hdr_rom = o.hdr_rom; c.hdr_ram = o.hdr_ram; c.hdr_sum = o.hdr_sum;
        c.ram = s_ram;
        c.ram_size = s_ram_size;
        const gbcore_t *core = o.cgb_core ? &gbcore_cgb : &gbcore_dmg;
        if (core->open(&c)) { free(s_ram); s_ram = nullptr; s_ram_size = 0; cartstore::unmap(); return 2; }
        gbcore_region_t r[GBCORE_MAX_REGIONS];
        core->regions(r);
        if (r[0].n != o.core_struct || gbcore_apu_ctx_size() != o.apu_size) {   // not the same build of the cores
            core->close();
            free(s_ram); s_ram = nullptr; s_ram_size = 0;
            cartstore::unmap();
            return 3;
        }
        s_core = core;
        memcpy(gbcore_dmg_pal, o.pal, sizeof gbcore_dmg_pal);
        lcd::backlight(o.bright);
        video::start(o.scale, o.rot);
        return 0;   // paused until the console arrives
    };
    h.close = [] { session_close(); };
    h.state_begin = [](uint32_t total, GlRegionW *out, int max) -> int {
        emu_pause();
        if (!s_core) return -1;
        s_core->keep_ptrs();
        int n = gl_regions(s_core, s_ram, s_ram_size, out, max);
        uint32_t sum = 0;
        for (int i = 0; i < n; i++) sum += out[i].n;
        return sum == total ? n : -1;
    };
    h.state_end = [](bool ok, uint32_t frame, uint32_t aacc) {
        (void)frame;
        if (!s_core) return;
        s_core->restore_ptrs();
        if (ok) {
            s_aacc = aacc;
            emu_resume();
        }
    };
    h.cfg = [](const GlCfg &c) {
        memcpy(gbcore_dmg_pal, c.pal, sizeof gbcore_dmg_pal);
        video::set_mode(c.scale);
        video::set_rotation(c.rot);
        video::set_dim(c.paused);
        lcd::backlight(c.bright);
    };
    return h;
}

// ---- core 1 ----
static volatile uint32_t s_log_fps10, s_log_shown10, s_log_frame_us;   // (the USB log)
static void emu_task(void *)
{
    uint32_t hframe = 0, hash = 0, t_stat = ms(), n_run = 0, n_drawn = 0, shown0 = 0;
    uint16_t fps10 = 0, shown10 = 0;
    int skip_run = 0;
    for (;;) {
        if (s_pause_req || !s_core || !F->running()) {
            if (s_pause_req) s_pause_ack++;
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5));
            continue;
        }
        uint32_t f;
        uint8_t b;
        if (!F->take(&f, &b)) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2));
            continue;
        }
        // Behind (more frames' buttons already here): leave pictures out to catch up, two at most in a row.
        int pend = F->pending();
        int buf = -1;
        if (pend == 0 || skip_run >= 2) buf = video::begin_frame();
        skip_run = buf >= 0 ? 0 : skip_run + 1;
        int64_t t0 = esp_timer_get_time();
        gl_step(s_core, b, buf >= 0, &s_aacc, s_snd);
        video::end_frame(buf);
        uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
        n_run++;
        n_drawn += buf >= 0;
        if (f % GL_HASH_EVERY == 0) {
            hframe = f;
            hash = gl_hash(s_core, s_ram, s_ram_size);
        }
        uint32_t now = ms();
        if (now - t_stat >= 1000) {
            uint32_t sh = video::shown();
            fps10 = (uint16_t)(n_run * 10000 / (now - t_stat));
            shown10 = (uint16_t)((sh - shown0) * 10000 / (now - t_stat));
            shown0 = sh;
            n_run = n_drawn = 0;
            t_stat = now;
        }
        s_log_fps10 = fps10, s_log_shown10 = shown10, s_log_frame_us = us;
        GlDone d = {};
        d.done = f;
        d.hframe = hframe;
        d.hash = hash;
        d.fps10 = fps10;
        d.shown10 = shown10;
        d.frame_ms = (uint8_t)(us / 1000 > 255 ? 255 : us / 1000);
        F->report(d);
    }
}

// ================================================================ the panel link (outside a game)
enum : uint8_t { L_HELLO = 0x10, L_SEQ = 0x11, L_RLE16 = 0x13, L_REPEAT = 0x14, L_BL = 0x15 };
enum : uint8_t { C_HELLO = 0x90, C_TOUCH = 0x91, C_ERR = 0x92 };

static void link_error()
{
    static uint32_t last;
    if (ms() - last < 250) return;
    last = ms();
    panel_send(C_ERR, nullptr, 0);
}

static void on_panel(uint8_t type, const uint8_t *p, int len)
{
    if (type == L_HELLO) {
        // The Cardputer is in its library: whatever game was on is over.
        if (s_core || video::active()) session_close();
        // 4th byte: 3 = GBDuo 2 (the game runs here, in lockstep); 2 was GBDuo's game stream
        const uint8_t hello[4] = {1, 1, 1, 3};
        panel_send(C_HELLO, hello, 4);
        return;
    }
    if (video::active()) return;   // a game owns the panel
    video::lock();
    switch (type) {
        case L_SEQ:
            for (int i = 0; i < len;) {
                uint8_t h = p[i++];
                int n = (h & 0x7F) + 1;
                if (i + n > len) { link_error(); break; }
#if CONFIG_IDF_TARGET_ESP32S3
                // The Cardputer's LovyanGFX sets the panel up as a classic CYD's: a reset, its power, VCOM
                // and gamma values, no inversion. This IPS glass keeps its own (set at start, ili9341.cpp):
                // only drawing goes through. Data goes with the command before it.
                static bool pass = true;
                static uint8_t last;
                if (h & 0x80) {
                    if (pass && last == 0x36) {   // MADCTL: as this panel takes it
                        uint8_t v = lcd::link_madctl(p[i]);
                        lcd::link_data(&v, 1);
                        if (n > 1) lcd::link_data(p + i + 1, n - 1);
                    } else if (pass) lcd::link_data(p + i, n);
                } else
                    for (int k = 0; k < n; k++) {
                        uint8_t c = p[i + k];
                        last = c;
                        switch (c) {
                            case 0x2A: case 0x2B: case 0x2C: case 0x3C: case 0x36: case 0x3A: case 0x28: case 0x29: case 0x13: case 0x00:
                                pass = true;
                                lcd::link_cmd(c);
                                break;
                            case 0x20: case 0x21:   // inversion: an IPS panel shows colours the other way round
                                pass = true;
                                lcd::link_cmd(c ^ 1);
                                break;
                            default: pass = false; break;   // reset, sleep, power, VCOM, gamma, frame rate...: dropped
                        }
                    }
#else
                if (h & 0x80) lcd::link_data(p + i, n);
                else for (int k = 0; k < n; k++) lcd::link_cmd(p[i + k]);
#endif
                i += n;
            }
            break;
        case L_RLE16:
            for (int i = 0; i < len;) {
                uint8_t t = p[i++];
                int n = (t & 0x7F) + 1;
                if (t & 0x80) {
                    if (i + 2 > len) { link_error(); break; }
                    lcd::link_repeat(p + i, 2, (uint32_t)n);
                    i += 2;
                } else {
                    if (i + n * 2 > len) { link_error(); break; }
                    lcd::link_data(p + i, n * 2);
                    i += n * 2;
                }
            }
            break;
        case L_REPEAT:
            if (len >= 9) {
                uint8_t pat[4] = {p[1], p[2], p[3], p[4]};
                uint32_t n = p[5] | p[6] << 8 | p[7] << 16 | (uint32_t)p[8] << 24;
                lcd::link_repeat(pat, p[0] / 8, n);
            }
            break;
        case L_BL:
            if (len >= 1) lcd::backlight(p[0] * 100 / 255);
            break;
        default: break;
    }
    video::unlock();
}

// ================================================================ core 0: the reader
static void reader_task(void *)
{
    static GlParser ps;
    static uint8_t rx[512];
    for (;;) {
#ifdef GBD_SELFTEST
        int n = selftest::read(rx, sizeof rx, 1);
#else
        int n = uart_read_bytes(PORT, rx, sizeof rx, 1);
#endif
        for (int i = 0; i < n; i++) {
            home_feed(rx[i]);
            uint8_t type;
            const uint8_t *p;
            int len;
            int r = ps.feed(rx[i], &type, &p, &len);
#if CONFIG_IDF_TARGET_ESP32S3
            if ((r == GL_SYNC1 || r == 0x6B) && !s_heard) link_heard();   // a whole frame: the pins are the right way round
#endif
#if CONFIG_IDF_TARGET_ESP32S3
            if (r == GL_SYNC1) s_ok_gl++;
            else if (r == 0x6B) s_ok_panel++;
            else if (r == -1) s_bad++;
#endif
            if (r == GL_SYNC1) {
                F->on_frame(type, p, len);
                if (type == GL_INPUT) xTaskNotifyGive(s_emu);
            } else if (r == 0x6B) on_panel(type, p, len);
            else if (r == -1 && ps.sync1 == 0x6B) link_error();   // a broken panel frame: the Cardputer redraws
        }
        F->tick();
#if CONFIG_IDF_TARGET_ESP32S3
        link_try_other();
        s_rx_bytes += n > 0 ? n : 0;
        uart_event_t ev;
        while (s_uart_q && xQueueReceive(s_uart_q, &ev, 0)) {
            if (ev.type == UART_FIFO_OVF) s_ev_ovf++;
            else if (ev.type == UART_BUFFER_FULL) s_ev_full++;
            else if (ev.type == UART_FRAME_ERR || ev.type == UART_PARITY_ERR) s_ev_frame++;
            else if (ev.type != UART_DATA) s_ev_other++;
        }
        static int64_t last_read;
        int64_t now_us = esp_timer_get_time();
        if (last_read && now_us - last_read > s_gap_max_us) s_gap_max_us = (uint32_t)(now_us - last_read);
        last_read = now_us;
#endif
#ifndef GBD_SELFTEST
        uint8_t t[7];
#if CONFIG_IDF_TARGET_ESP32S3
        int64_t t0 = esp_timer_get_time();
#endif
        if (touch::poll(t)) panel_send(C_TOUCH, t, 7);
#if CONFIG_IDF_TARGET_ESP32S3
        uint32_t tu = (uint32_t)(esp_timer_get_time() - t0);
        if (tu > s_touch_max_us) s_touch_max_us = tu;
#endif
#endif
    }
}

#if CONFIG_IDF_TARGET_ESP32S3
// ================================================================ the board's own USB (the CYD-S3): a log, and checks
//   L   how the game and the picture go (also every 5 s)
//   R   the panel's memory read back: "READ\n", then 240 rows of 320 pixels, 3 bytes each as the panel hands them
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
static void usb_task(void *)
{
    usb_serial_jtag_driver_config_t uc = {};
    uc.rx_buffer_size = 256;
    uc.tx_buffer_size = 4096;
    if (usb_serial_jtag_driver_install(&uc) != ESP_OK) vTaskDelete(nullptr);
    usb_serial_jtag_vfs_use_driver();
    uint32_t last = ms();
    char line[320];
    for (;;) {
        uint8_t c;
        int n = usb_serial_jtag_read_bytes(&c, 1, pdMS_TO_TICKS(100));
        bool log = ms() - last >= 5000 || (n == 1 && c == 'L');
        if (log) {
            last = ms();
            video::stats(line, sizeof line);
            printf("%s\ngame: %s, %u.%u fps run, %u.%u shown, %u us a frame, link %s (RX IO%d), cartridges %u KB in %s, heap %u KB inside, %u KB PSRAM\n", line,
                   s_core ? "on" : "none", (unsigned)(s_log_fps10 / 10), (unsigned)(s_log_fps10 % 10), (unsigned)(s_log_shown10 / 10),
                   (unsigned)(s_log_shown10 % 10), (unsigned)s_log_frame_us, s_heard ? "heard" : "silent", s_swapped ? 43 : 44,
                   (unsigned)(cartstore::capacity() / 1024), cartstore::where(), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                   (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
            printf("link: %u bytes in, frames %u game + %u panel ok, %u bad; UART overflow %u, buffer full %u, framing %u, other %u; longest without reading %u us, touch %u us\n",
                   (unsigned)s_rx_bytes, (unsigned)s_ok_gl, (unsigned)s_ok_panel, (unsigned)s_bad, (unsigned)s_ev_ovf, (unsigned)s_ev_full,
                   (unsigned)s_ev_frame, (unsigned)s_ev_other, (unsigned)s_gap_max_us, (unsigned)s_touch_max_us);
            s_gap_max_us = s_touch_max_us = 0;
            fflush(stdout);
        }
        if (n == 1 && c == 'R') {
            static uint8_t row[lcd::W * 3];
            video::lock();
            printf("READ\n");
            fflush(stdout);
            for (int y = 0; y < lcd::H; y++) {
                if (!lcd::read_row(y, row)) memset(row, 0, sizeof row);
                for (int off = 0; off < (int)sizeof row;) {
                    int k = usb_serial_jtag_write_bytes(row + off, sizeof row - off, pdMS_TO_TICKS(500));
                    if (k <= 0) break;
                    off += k;
                }
            }
            video::unlock();
        }
    }
}
#endif

extern "C" void app_main()
{
    // Home's bootloader has rollback on: an app it has just switched to runs once on trial and is
    // dropped (back to Home) at the next reset unless it says it works. Say so before anything else.
    esp_ota_mark_app_valid_cancel_rollback();
    crash_guard();
    s_boot_id = esp_random() | 1;
    if (nvs_flash_init() != ESP_OK) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    ESP_LOGI("gbd", "start (reset reason %d, crash streak %u)", (int)esp_reset_reason(), (unsigned)s_streak);
    link_init();
    ESP_LOGI("gbd", "link up");
    lcd::init();
    lcd::backlight(70);
    ESP_LOGI("gbd", "panel up, %u MHz", (unsigned)(lcd::write_hz() / 1000000));
    touch::init();
    ESP_LOGI("gbd", "touch up");
#if CONFIG_IDF_TARGET_ESP32S3
    cartstore::init("gbcart", nullptr);      // Home's "gbcart" partition, all of it (4 MB)
#else
    cartstore::init("romcache", "gbcart");   // after this app in Home's "sd" slot, on into "gbcart"
#endif
    video::init();
    ESP_LOGI("gbd", "video up");
    static GlFollower follower(hooks());
    F = &follower;
#ifdef GBD_SELFTEST
    selftest::init();
    selftest::start();
#endif
    xTaskCreatePinnedToCore(emu_task, "emu", 6144, nullptr, 20, &s_emu, 1);
    xTaskCreatePinnedToCore(reader_task, "link", 6144, nullptr, 18, nullptr, 0);
#if CONFIG_IDF_TARGET_ESP32S3
    xTaskCreatePinnedToCore(usb_task, "usb", 4096, nullptr, 2, nullptr, 0);
#endif
}
