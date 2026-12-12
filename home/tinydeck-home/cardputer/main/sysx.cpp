// System: the Cardputer's side of the story. What the chip is, how its flash is laid out, its memory,
// its tasks, its sensors, and the link; gathered once a second while the System tool is open, and
// sent to the CYD (which sends its own back).
#include "app.h"
#include "hw.h"
#include "imu.h"
#include "sdcard.h"
#include "sysinfo.h"
#include "esp_chip_info.h"
#include "esp_mac.h"
#include "esp_flash.h"
#include "esp_partition.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_image_format.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_idf_version.h"
#include "esp_private/esp_clk.h"
#include "soc/rtc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>
#include <algorithm>

SysBoard g_sys;
uint32_t g_ui_frames, g_ui_busy_us;   // counted by the main loop

namespace sysx {

static void collect_static()
{
    SysStatic &s = g_sys.st[CHIP_CP];
    memset(&s, 0, sizeof s);
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    snprintf(s.model, sizeof s.model, "ESP32-S3");
    snprintf(s.board, sizeof s.board, "M5Stack Cardputer ADV");
    s.rev_major = (uint8_t)(ci.revision / 100);
    s.rev_minor = (uint8_t)(ci.revision % 100);
    s.cores = ci.cores;
    s.features = ((ci.features & CHIP_FEATURE_WIFI_BGN) ? FEAT_WIFI : 0) | ((ci.features & CHIP_FEATURE_BLE) ? FEAT_BLE : 0) |
                 ((ci.features & CHIP_FEATURE_BT) ? FEAT_BT : 0) | ((ci.features & CHIP_FEATURE_EMB_FLASH) ? FEAT_EMB_FLASH : 0) |
                 ((ci.features & CHIP_FEATURE_EMB_PSRAM) ? FEAT_PSRAM : 0);
    esp_read_mac(s.mac, ESP_MAC_WIFI_STA);
    s.reset_reason = (uint8_t)esp_reset_reason();
#if CONFIG_ESPTOOLPY_FLASHMODE_QIO
    s.flash_mode = 0;
#elif CONFIG_ESPTOOLPY_FLASHMODE_QOUT
    s.flash_mode = 1;
#elif CONFIG_ESPTOOLPY_FLASHMODE_DIO
    s.flash_mode = 2;
#else
    s.flash_mode = 3;
#endif
    s.cpu_mhz = (uint16_t)(esp_clk_cpu_freq() / 1000000);
    s.apb_mhz = (uint16_t)(esp_clk_apb_freq() / 1000000);
    s.xtal_mhz = (uint16_t)(esp_clk_xtal_freq() / 1000000);
#if CONFIG_ESPTOOLPY_FLASHFREQ_120M
    s.flash_mhz = 120;
#elif CONFIG_ESPTOOLPY_FLASHFREQ_80M
    s.flash_mhz = 80;
#elif CONFIG_ESPTOOLPY_FLASHFREQ_40M
    s.flash_mhz = 40;
#else
    s.flash_mhz = 20;
#endif
    uint32_t sz = 0, id = 0;
    esp_flash_get_size(NULL, &sz);
    esp_flash_read_id(NULL, &id);
    s.flash_size = sz;
    s.flash_id = id;
    s.psram_size = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    s.ram_total = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
    s.display_hz = 40000000;
    s.display_w = 240;
    s.display_h = 135;
    snprintf(s.sdk, sizeof s.sdk, "ESP-IDF %s", esp_get_idf_version());
    const esp_app_desc_t *ad = esp_app_get_description();
    snprintf(s.built, sizeof s.built, "%.6s %.4s %.5s", ad->date, ad->date + 7, ad->time);
    snprintf(s.app, sizeof s.app, "TinyDeck Home");
    // the partitions, and the firmware in each app slot
    const esp_partition_t *run = esp_ota_get_running_partition(), *boot = esp_ota_get_boot_partition();
    int n = 0;
    esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, NULL);
    while (it && n < SYS_PARTS_MAX) {
        const esp_partition_t *p = esp_partition_get(it);
        SysPart &d = g_sys.parts[CHIP_CP][n++];
        memset(&d, 0, sizeof d);
        snprintf(d.name, sizeof d.name, "%s", p->label);
        d.type = (uint8_t)p->type;
        d.subtype = (uint8_t)p->subtype;
        d.off = p->address;
        d.size = p->size;
        if (p == run) d.flags |= PF_RUNNING;
        if (p == boot) d.flags |= PF_BOOT;
        if (p->type == ESP_PARTITION_TYPE_APP) {
            esp_app_desc_t desc;
            if (esp_ota_get_partition_description(p, &desc) == ESP_OK) { d.flags |= PF_APP; snprintf(d.app, sizeof d.app, "%s", desc.project_name); }
            if (p == run) {
                // the running firmware's size
                esp_image_metadata_t md = {};
                esp_partition_pos_t pos = {p->address, p->size};
                if (esp_image_get_metadata(&pos, &md) == ESP_OK) s.app_size = md.image_len;
            }
        }
        it = esp_partition_next(it);
    }
    if (it) esp_partition_iterator_release(it);
    // in flash order
    std::sort(g_sys.parts[CHIP_CP], g_sys.parts[CHIP_CP] + n, [](const SysPart &a, const SysPart &b) { return a.off < b.off; });
    g_sys.nparts[CHIP_CP] = n;
    g_sys.have_st[CHIP_CP] = true;
}

// ---- the tasks: their share of a core over the last second
struct Prev { TaskHandle_t h; uint32_t rt; };
static Prev s_prev[40];
static int s_nprev;
static uint32_t s_prev_total;
static void collect_tasks()
{
    static TaskStatus_t st[40];
    uint32_t total = 0;
    UBaseType_t n = uxTaskGetSystemState(st, 40, &total);
    uint32_t dt = total - s_prev_total;
    SysTask out[40];
    int k = 0;
    for (UBaseType_t i = 0; i < n && k < 40; i++) {
        uint32_t before = st[i].ulRunTimeCounter;
        for (int j = 0; j < s_nprev; j++) if (s_prev[j].h == st[i].xHandle) { before = s_prev[j].rt; break; }
        SysTask &t = out[k++];
        memset(&t, 0, sizeof t);
        snprintf(t.name, sizeof t.name, "%s", st[i].pcTaskName);
        uint32_t d = st[i].ulRunTimeCounter - before;
        t.cpu = (s_prev_total && dt) ? (uint8_t)std::min<uint64_t>(100, (uint64_t)d * 100 / dt) : 255;
        BaseType_t core = xTaskGetCoreID(st[i].xHandle);
        t.core = core == 0 ? 0 : core == 1 ? 1 : 2;
        t.prio = (uint8_t)st[i].uxCurrentPriority;
        t.state = (uint8_t)st[i].eCurrentState;
        t.stack_free = (uint16_t)std::min<uint32_t>(65535, st[i].usStackHighWaterMark);
    }
    s_nprev = 0;
    for (UBaseType_t i = 0; i < n && s_nprev < 40; i++) s_prev[s_nprev++] = {st[i].xHandle, st[i].ulRunTimeCounter};
    s_prev_total = total;
    // the busiest first, the idle tasks last
    std::sort(out, out + k, [](const SysTask &a, const SysTask &b) {
        bool ia = !strncmp(a.name, "IDLE", 4), ib = !strncmp(b.name, "IDLE", 4);
        if (ia != ib) return ib;
        int ca = a.cpu == 255 ? -1 : a.cpu, cb = b.cpu == 255 ? -1 : b.cpu;
        if (ca != cb) return ca > cb;
        return strcmp(a.name, b.name) < 0;
    });
    int m = std::min(k, (int)SYS_TASKS_MAX);
    memcpy(g_sys.tasks[CHIP_CP], out, m * sizeof(SysTask));
    g_sys.ntasks[CHIP_CP] = m;
    g_sys.dyn[CHIP_CP].tasks = (uint16_t)n;
}

static void collect_dyn(float secs)
{
    SysDyn d;
    memset(&d, 0, sizeof d);
    d.cpu[0] = g_st.cp.cpu[0];
    d.cpu[1] = g_st.cp.cpu[1];
    d.temp_c10 = g_st.cp.temp_c10;
    d.uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
    d.heap_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    d.heap_min = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    d.heap_largest = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    d.heap_total = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
    d.dma_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_DMA);
    d.dma_total = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_DMA);
    d.rtc_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_RTCRAM);
    d.rtc_total = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_RTCRAM);
    d.psram_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    // the screen: frames, and the time the CPU spends drawing one
    uint32_t f = g_ui_frames, b = g_ui_busy_us;
    g_ui_frames = 0;
    g_ui_busy_us = 0;
    d.fps = (uint16_t)(f / secs + 0.5f);
    d.frame_us = f ? (uint16_t)std::min<uint32_t>(65535, b / f) : 0;
    // the link
    static uint32_t prx, ptx, pfr;
    uint32_t rx, tx, fr, err;
    lnk::stats(&rx, &tx, &fr, &err);
    d.link_rx = (uint32_t)((rx - prx) / secs);
    d.link_tx = (uint32_t)((tx - ptx) / secs);
    d.link_frames = (uint16_t)((fr - pfr) / secs);
    d.link_baud = lnk::baud();
    d.link_errors = (uint16_t)std::min<uint32_t>(65535, err);
    prx = rx; ptx = tx; pfr = fr;
    d.tasks = g_sys.dyn[CHIP_CP].tasks;
    // power
    float v = hw::battery_volts();
    d.batt_mv = v > 0 ? (uint16_t)(v * 1000) : 0;
    d.batt_pct = (int8_t)hw::battery_pct();
    d.charging = g_st.charging;
    d.light = 0xFFFF;
    d.rssi = g_st.wifi == 2 ? g_st.rssi : 0;
    d.radio = g_st.wifi ? 1 : 0;
    // motion
    float ax, ay, az;
    if (imu::ok() && imu::read(&ax, &ay, &az)) { d.accel[0] = (int16_t)(ax * 1000); d.accel[1] = (int16_t)(ay * 1000); d.accel[2] = (int16_t)(az * 1000); }
    else d.accel[0] = d.accel[1] = d.accel[2] = 0x7FFF;
    // the card
    uint64_t tot = 0, fre = 0;
    int ty = 0;
    if (sdcard::info(&tot, &fre, &ty)) { d.sd_total_mb = (uint32_t)(tot >> 20); d.sd_free_mb = (uint32_t)(fre >> 20); d.sd_type = (uint8_t)ty; }
    g_sys.add(CHIP_CP, d);
}

// while the System tool is open: once a second, and everything every few seconds
static float s_t = 1, s_static_t = 0;
void reset() { s_t = 0.05f; s_static_t = 0; }
void tick(float dt)
{
    static bool imu_tried;
    if (!imu_tried) { imu_tried = true; if (!imu::ok()) imu::init(); }
    s_t -= dt;
    s_static_t -= dt;
    if (s_t > 0) return;
    float secs = 1.0f - s_t;
    if (secs < 0.2f) secs = 1;
    s_t = 1;
    bool all = s_static_t <= 0;
    if (all || !g_sys.have_st[CHIP_CP]) { collect_static(); s_static_t = 5; }
    collect_tasks();
    collect_dyn(secs);
    sys_pack(g_sys, CHIP_CP, all, [](const uint8_t *m, int n) { lnk::send(L_SYS, m, n); });
}
}  // namespace sysx
