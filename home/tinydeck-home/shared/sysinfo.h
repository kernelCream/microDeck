// System: everything each chip can tell about itself, as it crosses the link (both are 32-bit
// little-endian GCC builds, so the structs have the same layout on both), and the last two minutes
// of it that both screens draw.
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdio.h>

enum : uint8_t { CHIP_CP = 0, CHIP_CYD = 1 };
// L_SYS / L_YSYS: what follows the kind byte (PARTS: u8 first, u8 total, SysPart...; TASKS: u8 n, SysTask...)
enum : uint8_t { SYS_K_STATIC = 0, SYS_K_PARTS = 1, SYS_K_DYN = 2, SYS_K_TASKS = 3 };
enum : uint8_t { FEAT_WIFI = 1, FEAT_BT = 2, FEAT_BLE = 4, FEAT_PSRAM = 8, FEAT_EMB_FLASH = 16, FEAT_802154 = 32 };
enum : uint8_t { PF_RUNNING = 1, PF_BOOT = 2, PF_APP = 4 };

// what does not change (sent every few seconds)
struct SysStatic {
    char model[16];           // "ESP32-S3"
    char board[24];           // "M5Stack Cardputer ADV"
    uint8_t rev_major, rev_minor, cores, features;
    uint8_t mac[6];
    uint8_t reset_reason, flash_mode;     // esp_reset_reason_t; 0 QIO 1 QOUT 2 DIO 3 DOUT
    uint16_t cpu_mhz, apb_mhz, xtal_mhz, flash_mhz;
    uint32_t flash_size, flash_id, psram_size;
    uint32_t ram_total;       // the internal heap when empty
    uint32_t app_size;        // the running firmware's size
    uint32_t display_hz;      // the display's SPI clock
    uint16_t display_w, display_h;
    char sdk[32];             // "ESP-IDF v5.5" / "Arduino 2.0.17 / IDF 4.4"
    char built[20];           // "Nov 25 2026 18:02"
    char app[24];             // the firmware's name
};
struct SysPart {              // one partition of the flash
    char name[12];
    uint8_t type, subtype, flags, pad;
    uint32_t off, size;
    char app[16];             // the project name of the firmware in it (app partitions)
};
// what does change (once a second)
struct SysDyn {
    uint8_t cpu[2];           // % per core (255: unknown)
    int16_t temp_c10;         // inside the chip, 0.1 C (-1000: none)
    uint32_t uptime_s;
    uint32_t heap_free, heap_min, heap_largest, heap_total;
    uint32_t dma_free, dma_total;
    uint32_t rtc_free, rtc_total;
    uint32_t psram_free;
    uint16_t fps, frame_us;   // the screen: frames a second, time to draw one (CPU: neither chip has a GPU)
    uint32_t link_rx, link_tx;    // bytes a second on the link to the other chip
    uint16_t link_frames, link_errors;   // frames a second received, checksum failures so far
    uint16_t tasks;           // FreeRTOS tasks
    uint16_t batt_mv;         // the battery (Cardputer), 0 none
    int8_t batt_pct;
    uint8_t charging;
    uint16_t light;           // the light sensor (CYD's LDR), 0..4095 (0xFFFF: none)
    int8_t rssi;              // Wi-Fi, 0: not connected
    uint8_t radio;            // what the radio does: 0 off 1 station 2 scanning 3 monitor 4 Bluetooth
    int16_t accel[3];         // the accelerometer, mg (Cardputer), 0x7FFF: none
    uint32_t sd_total_mb, sd_free_mb;   // the SD card (Cardputer), 0: none
    uint8_t sd_type, pad[3];  // 0 none 1 SD 2 SDHC/SDXC
    uint32_t link_baud;       // the link's line speed now (2 or 5 Mbaud; was a reserved word: same size)
};
struct SysTask {
    char name[12];
    uint8_t cpu;              // % of one core over the last second (255: unknown)
    uint8_t core;             // 0, 1, 2 = either
    uint8_t prio, state;      // eRunning.. eDeleted
    uint16_t stack_free;      // bytes never used
    uint16_t pad;
};
enum { SYS_TASKS_MAX = 20, SYS_PARTS_MAX = 14, SYS_HIST = 120 };

// both chips, and their last two minutes (one sample a second)
struct SysBoard {
    SysStatic st[2];
    SysPart parts[2][SYS_PARTS_MAX];
    int nparts[2];
    SysDyn dyn[2];
    SysTask tasks[2][SYS_TASKS_MAX];
    int ntasks[2];
    bool have_st[2], have_dyn[2];
    // history, oldest first
    uint8_t h_cpu[2][2][SYS_HIST];
    uint16_t h_heap[2][SYS_HIST];       // KB free
    int16_t h_temp[2][SYS_HIST];        // 0.1 C
    uint16_t h_fps[2][SYS_HIST];
    uint16_t h_link[2][SYS_HIST];       // bytes a second / 16
    uint16_t h_batt[SYS_HIST];          // mV
    uint16_t h_light[SYS_HIST];
    int hn[2];
    void add(int chip, const SysDyn &d)
    {
        dyn[chip] = d;
        have_dyn[chip] = true;
        auto push8 = [](uint8_t *a, uint8_t v) { memmove(a, a + 1, SYS_HIST - 1); a[SYS_HIST - 1] = v; };
        auto push16 = [](uint16_t *a, uint16_t v) { memmove(a, a + 1, (SYS_HIST - 1) * 2); a[SYS_HIST - 1] = v; };
        auto pushs = [](int16_t *a, int16_t v) { memmove(a, a + 1, (SYS_HIST - 1) * 2); a[SYS_HIST - 1] = v; };
        push8(h_cpu[chip][0], d.cpu[0] > 100 ? 0 : d.cpu[0]);
        push8(h_cpu[chip][1], d.cpu[1] > 100 ? 0 : d.cpu[1]);
        push16(h_heap[chip], (uint16_t)(d.heap_free / 1024));
        pushs(h_temp[chip], d.temp_c10);
        push16(h_fps[chip], d.fps);
        uint32_t l = (d.link_rx + d.link_tx) / 16;
        push16(h_link[chip], (uint16_t)(l > 65535 ? 65535 : l));
        if (chip == CHIP_CP) push16(h_batt, d.batt_mv);
        if (chip == CHIP_CYD) push16(h_light, d.light == 0xFFFF ? 0 : d.light);
        if (hn[chip] < SYS_HIST) hn[chip]++;
    }
};

// the tabs of the System tool
enum { SYS_OVERVIEW, SYS_CPU, SYS_MEMORY, SYS_STORAGE, SYS_SENSORS, SYS_CHIP, SYS_TABS };
static const char *const SYS_TAB_NAME[SYS_TABS] = {"Overview", "CPU", "RAM", "Flash", "Sensors", "Chip"};
static const char *const SYS_TAB_SHORT[SYS_TABS] = {"All", "CPU", "RAM", "Flash", "Sensor", "Chip"};

// ---- words for numbers
static inline const char *flash_maker(uint32_t jedec)
{
    switch ((jedec >> 16) & 0xFF) {
        case 0xEF: return "Winbond";
        case 0xC8: return "GigaDevice";
        case 0x20: return "XMC";
        case 0x68: return "Boya";
        case 0x5E: return "Zbit";
        case 0xA1: return "Fudan";
        case 0x0B: return "XTX";
        case 0x1C: return "EON";
        case 0x9D: return "ISSI";
        case 0xC2: return "Macronix";
        case 0x85: return "Puya";
        case 0x46: return "Xinyuan";
        default: return "unknown";
    }
}
static inline const char *reset_name(uint8_t r)
{
    static const char *const N[] = {"unknown", "power on", "external pin", "software", "crash", "interrupt watchdog", "task watchdog",
                                    "other watchdog", "deep sleep", "brownout", "SDIO", "USB", "JTAG", "eFuse", "power glitch", "CPU lockup"};
    return r < sizeof N / sizeof N[0] ? N[r] : "unknown";
}
static inline const char *flash_mode_name(uint8_t m)
{
    static const char *const N[] = {"QIO", "QOUT", "DIO", "DOUT", "fast read", "slow read"};
    return m < 6 ? N[m] : "?";
}
static inline const char *part_type_name(uint8_t type, uint8_t sub)
{
    if (type == 0) return sub == 0 ? "factory app" : sub >= 0x10 && sub < 0x20 ? "app slot" : sub == 0x20 ? "test app" : "app";
    switch (sub) {
        case 0x00: return "OTA data";
        case 0x01: return "PHY";
        case 0x02: return "NVS";
        case 0x03: return "core dump";
        case 0x04: return "NVS keys";
        case 0x05: return "eFuse";
        case 0x80: return "ESPHTTPD";
        case 0x81: return "FAT";
        case 0x82: return "SPIFFS";
        case 0x83: return "LittleFS";
        default: return "data";
    }
}
static inline const char *radio_name(uint8_t r)
{
    static const char *const N[] = {"off", "Wi-Fi", "scanning", "monitor", "Bluetooth"};
    return r < 5 ? N[r] : "?";
}
static inline const char *task_state_name(uint8_t s)
{
    static const char *const N[] = {"run", "ready", "wait", "stop", "gone", "?"};
    return s < 6 ? N[s] : "?";
}
// "512 KB", "1.6 MB", "16 MB"
static inline void fmt_bytes(char *b, int n, uint32_t v)
{
    if (v >= 10u * 1024 * 1024) snprintf(b, n, "%u MB", (unsigned)(v >> 20));
    else if (v >= 1024u * 1024) snprintf(b, n, "%.1f MB", v / 1048576.0);
    else if (v >= 10 * 1024) snprintf(b, n, "%u KB", (unsigned)(v >> 10));
    else if (v >= 1024) snprintf(b, n, "%.1f KB", v / 1024.0);
    else snprintf(b, n, "%u B", (unsigned)v);
}
static inline void fmt_uptime(char *b, int n, uint32_t s)
{
    if (s >= 86400) snprintf(b, n, "%ud %uh", (unsigned)(s / 86400), (unsigned)(s / 3600 % 24));
    else if (s >= 3600) snprintf(b, n, "%uh %02um", (unsigned)(s / 3600), (unsigned)(s / 60 % 60));
    else snprintf(b, n, "%um %02us", (unsigned)(s / 60), (unsigned)(s % 60));
}

// a L_SYS / L_YSYS message into the board (chip: who sent it)
static inline void sys_receive(SysBoard &b, int chip, const uint8_t *p, int len)
{
    if (len < 1 || chip < 0 || chip > 1) return;
    uint8_t kind = p[0];
    p++; len--;
    if (kind == SYS_K_STATIC && len >= (int)sizeof(SysStatic)) { memcpy(&b.st[chip], p, sizeof(SysStatic)); b.have_st[chip] = true; }
    else if (kind == SYS_K_PARTS && len >= 2) {
        int first = p[0], total = p[1], n = (len - 2) / (int)sizeof(SysPart);
        for (int i = 0; i < n && first + i < SYS_PARTS_MAX; i++) memcpy(&b.parts[chip][first + i], p + 2 + i * sizeof(SysPart), sizeof(SysPart));
        b.nparts[chip] = total < SYS_PARTS_MAX ? total : SYS_PARTS_MAX;
    } else if (kind == SYS_K_DYN && len >= (int)sizeof(SysDyn)) {
        SysDyn d;
        memcpy(&d, p, sizeof d);
        b.add(chip, d);
    } else if (kind == SYS_K_TASKS && len >= 1) {
        int n = p[0];
        if (n > SYS_TASKS_MAX) n = SYS_TASKS_MAX;
        if (len < 1 + n * (int)sizeof(SysTask)) n = (len - 1) / (int)sizeof(SysTask);
        memcpy(b.tasks[chip], p + 1, n * sizeof(SysTask));
        b.ntasks[chip] = n;
    }
}
// all of it as messages (send: one message of the link's type)
template <typename F>
static inline void sys_pack(const SysBoard &b, int chip, bool with_static, F send)
{
    static uint8_t m[1 + 2 + 12 * sizeof(SysPart)];
    if (with_static) {
        m[0] = SYS_K_STATIC;
        memcpy(m + 1, &b.st[chip], sizeof(SysStatic));
        send(m, 1 + (int)sizeof(SysStatic));
        for (int first = 0; first < b.nparts[chip]; first += 12) {
            int n = b.nparts[chip] - first < 12 ? b.nparts[chip] - first : 12;
            m[0] = SYS_K_PARTS; m[1] = (uint8_t)first; m[2] = (uint8_t)b.nparts[chip];
            memcpy(m + 3, &b.parts[chip][first], n * sizeof(SysPart));
            send(m, 3 + n * (int)sizeof(SysPart));
        }
    }
    m[0] = SYS_K_DYN;
    memcpy(m + 1, &b.dyn[chip], sizeof(SysDyn));
    send(m, 1 + (int)sizeof(SysDyn));
    m[0] = SYS_K_TASKS;
    m[1] = (uint8_t)b.ntasks[chip];
    memcpy(m + 2, b.tasks[chip], b.ntasks[chip] * sizeof(SysTask));
    send(m, 2 + b.ntasks[chip] * (int)sizeof(SysTask));
}
