// System: the CYD's side of the story (Arduino 2 on ESP-IDF 4.4). Its core loads are measured with
// idle hooks (this core has no FreeRTOS run-time stats), its tasks found by name.
#include <Arduino.h>
#include "sysinfo.h"
#include "link.h"
#include "radio.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_partition.h"
#include "esp_ota_ops.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_freertos_hooks.h"
#include "esp_image_format.h"
#include "esp_app_format.h"
#ifdef CYD_C5
#define CYD_BOARD_NAME "CYD-C5 (NiceMCU C5 2.8 IPS)"
#elif defined(CYD_S3)
#define CYD_BOARD_NAME "CYD-S3 (ESP32-S3 2.8 IPS)"
#else
#define CYD_BOARD_NAME "CYD ESP32-2432S028"
#endif
#include <algorithm>

SysBoard g_sysb;
uint32_t g_cyd_rx, g_cyd_tx, g_cyd_frames_in, g_cyd_link_errors;   // counted by main.cpp
uint32_t g_cyd_baud = 2000000;   // the link's speed now (main.cpp)
uint32_t g_cyd_ui_frames, g_cyd_ui_busy_us;
uint32_t g_display_hz;   // set by main.cpp once the display's speed is chosen
void radio_send(uint8_t type, const void *p, int n);

// ---- the cores' idle time: the idle task calls these in a tight loop while there is nothing to do
static volatile int64_t s_idle_us[2], s_last_call[2];
static bool idle_hook(int core)
{
    int64_t now = esp_timer_get_time();
    int64_t d = now - s_last_call[core];
    if (d > 0 && d < 300) s_idle_us[core] += d;   // a short gap: still idle (a long one: something else ran)
    s_last_call[core] = now;
    return false;
}
static bool idle0() { return idle_hook(0); }
static bool idle1() { return idle_hook(1); }

static void collect_static()
{
    SysStatic &s = g_sysb.st[CHIP_CYD];
    memset(&s, 0, sizeof s);
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    snprintf(s.model, sizeof s.model, "%s", ESP.getChipModel());
    snprintf(s.board, sizeof s.board, "%s", CYD_BOARD_NAME);
    s.rev_major = (uint8_t)(ci.revision);
    s.rev_minor = 0;
    s.cores = ci.cores;
    s.features = ((ci.features & CHIP_FEATURE_WIFI_BGN) ? FEAT_WIFI : 0) | ((ci.features & CHIP_FEATURE_BLE) ? FEAT_BLE : 0) |
                 ((ci.features & CHIP_FEATURE_BT) ? FEAT_BT : 0) | ((ci.features & CHIP_FEATURE_EMB_FLASH) ? FEAT_EMB_FLASH : 0);
#ifdef CHIP_FEATURE_IEEE802154
    if (ci.features & CHIP_FEATURE_IEEE802154) s.features |= FEAT_802154;
#endif
    if (ESP.getPsramSize()) s.features |= FEAT_PSRAM;
    uint64_t mac = ESP.getEfuseMac();
    for (int i = 0; i < 6; i++) s.mac[i] = (uint8_t)(mac >> (8 * i));
    s.reset_reason = (uint8_t)esp_reset_reason();
    FlashMode_t fm = ESP.getFlashChipMode();
    s.flash_mode = fm == FM_QIO ? 0 : fm == FM_QOUT ? 1 : fm == FM_DIO ? 2 : fm == FM_DOUT ? 3 : fm == FM_FAST_READ ? 4 : 5;
    s.cpu_mhz = (uint16_t)getCpuFrequencyMhz();
    s.apb_mhz = (uint16_t)(getApbFrequency() / 1000000);
    s.xtal_mhz = (uint16_t)getXtalFrequencyMhz();
    s.flash_mhz = (uint16_t)(ESP.getFlashChipSpeed() / 1000000);
    uint32_t id = 0;
    esp_flash_read_id(NULL, &id);
    s.flash_id = id;
    s.flash_size = ESP.getFlashChipSize();
    s.psram_size = ESP.getPsramSize();
    s.ram_total = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
    s.app_size = ESP.getSketchSize();
    s.display_hz = g_display_hz;
    s.display_w = 320;
    s.display_h = 240;
#ifdef ARDUINO_COMPAT
    snprintf(s.sdk, sizeof s.sdk, "ESP-IDF %s", ESP.getSdkVersion() + (ESP.getSdkVersion()[0] == 'v' ? 1 : 0));
#else
    snprintf(s.sdk, sizeof s.sdk, "Arduino %d.%d.%d / IDF %s", ESP_ARDUINO_VERSION_MAJOR, ESP_ARDUINO_VERSION_MINOR, ESP_ARDUINO_VERSION_PATCH,
             ESP.getSdkVersion() + (ESP.getSdkVersion()[0] == 'v' ? 1 : 0));
#endif
    // "v4.4.7-dirty" -> the version only
    char *dash = strchr(s.sdk + 7, '-');
    if (dash) *dash = 0;
    snprintf(s.built, sizeof s.built, "%.6s %.4s %.5s", __DATE__, __DATE__ + 7, __TIME__);
    snprintf(s.app, sizeof s.app, "TinyDeck Home");
    const esp_partition_t *run = esp_ota_get_running_partition(), *boot = esp_ota_get_boot_partition();
    int n = 0;
    esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, NULL);
    while (it && n < SYS_PARTS_MAX) {
        const esp_partition_t *p = esp_partition_get(it);
        SysPart &d = g_sysb.parts[CHIP_CYD][n++];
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
        }
        it = esp_partition_next(it);
    }
    if (it) esp_partition_iterator_release(it);
    std::sort(g_sysb.parts[CHIP_CYD], g_sysb.parts[CHIP_CYD] + n, [](const SysPart &a, const SysPart &b) { return a.off < b.off; });
    g_sysb.nparts[CHIP_CYD] = n;
    g_sysb.have_st[CHIP_CYD] = true;
}

// the tasks it has, by name (no run-time counters here: their stacks and priorities)
static void collect_tasks(const uint8_t *core_load)
{
    static const char *const NAMES[] = {"loopTask", "IDLE0", "IDLE1", "esp_timer", "ipc0", "ipc1", "Tmr Svc", "sys_evt", "arduino_events",
                                        "tiT", "wifi", "btController", "BTC_TASK", "BTU_TASK", "hciT", "btuT", "async_tcp", "touch"};
    int k = 0;
    SysTask *out = g_sysb.tasks[CHIP_CYD];
    for (const char *nm : NAMES) {
        TaskHandle_t h = xTaskGetHandle(nm);
        if (!h || k >= SYS_TASKS_MAX) continue;
        SysTask &t = out[k++];
        memset(&t, 0, sizeof t);
        snprintf(t.name, sizeof t.name, "%s", nm);
        t.cpu = 255;
        if (!strcmp(nm, "IDLE0")) t.cpu = 100 - core_load[0];
        if (!strcmp(nm, "IDLE1")) t.cpu = 100 - core_load[1];
#ifdef CYD_C5
        if (!strcmp(nm, "loopTask")) t.cpu = core_load[0];   // one core here
#else
        if (!strcmp(nm, "loopTask")) t.cpu = core_load[1];   // nearly all of core 1's work
#endif
        BaseType_t core = xTaskGetAffinity(h);
        t.core = core == 0 ? 0 : core == 1 ? 1 : 2;
        t.prio = (uint8_t)uxTaskPriorityGet(h);
        t.state = (uint8_t)eTaskGetState(h);
        t.stack_free = (uint16_t)std::min<uint32_t>(65535, uxTaskGetStackHighWaterMark(h));
    }
    std::sort(out, out + k, [](const SysTask &a, const SysTask &b) {
        bool ia = !strncmp(a.name, "IDLE", 4), ib = !strncmp(b.name, "IDLE", 4);
        if (ia != ib) return ib;
        int ca = a.cpu == 255 ? -1 : a.cpu, cb = b.cpu == 255 ? -1 : b.cpu;
        if (ca != cb) return ca > cb;
        return strcmp(a.name, b.name) < 0;
    });
    g_sysb.ntasks[CHIP_CYD] = k;
}

static void collect_dyn(float secs, uint8_t *load)
{
    SysDyn d;
    memset(&d, 0, sizeof d);
    // the cores: the share of the second their idle task did not get
    static int64_t prev[2];
    int ncores = g_sysb.have_st[CHIP_CYD] && g_sysb.st[CHIP_CYD].cores ? g_sysb.st[CHIP_CYD].cores : 2;
    load[1] = 0;
    for (int c = 0; c < ncores && c < 2; c++) {
        int64_t idle = s_idle_us[c] - prev[c];
        prev[c] = s_idle_us[c];
        int busy = 100 - (int)(idle / (secs * 10000.0f));
        load[c] = (uint8_t)(busy < 0 ? 0 : busy > 100 ? 100 : busy);
        d.cpu[c] = load[c];
    }
    if (ncores < 2) d.cpu[1] = 0;   // the C5: one core
    d.temp_c10 = (int16_t)(temperatureRead() * 10);
    d.uptime_s = millis() / 1000;
    d.heap_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    d.heap_min = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    d.heap_largest = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    d.heap_total = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
    d.dma_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_DMA);
    d.dma_total = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_DMA);
    d.rtc_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_RTCRAM);
    d.rtc_total = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_RTCRAM);
    d.psram_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    uint32_t f = g_cyd_ui_frames, b = g_cyd_ui_busy_us;
    g_cyd_ui_frames = 0;
    g_cyd_ui_busy_us = 0;
    d.fps = (uint16_t)(f / secs + 0.5f);
    d.frame_us = f ? (uint16_t)std::min<uint32_t>(65535, b / f) : 0;
    static uint32_t prx, ptx, pfr;
    d.link_rx = (uint32_t)((g_cyd_rx - prx) / secs);
    d.link_tx = (uint32_t)((g_cyd_tx - ptx) / secs);
    d.link_frames = (uint16_t)((g_cyd_frames_in - pfr) / secs);
    d.link_baud = g_cyd_baud;
    d.link_errors = (uint16_t)std::min<uint32_t>(65535, g_cyd_link_errors);
    prx = g_cyd_rx; ptx = g_cyd_tx; pfr = g_cyd_frames_in;
    d.tasks = (uint16_t)uxTaskGetNumberOfTasks();
    d.batt_mv = 0;
    d.batt_pct = -1;
#if defined(CYD_C5) || defined(CYD_S3)
    d.light = 0;   // no light sensor on this board
#else
    d.light = (uint16_t)analogRead(34);   // the LDR on the back: more light, a lower reading
#endif
    uint8_t rm = radio_mode();
    d.radio = rm == RC_WIFI_SCAN ? 2 : rm == RC_WIFI_MON ? 3 : rm == RC_BT_SCAN ? 4 : 0;
    d.accel[0] = d.accel[1] = d.accel[2] = 0x7FFF;
    g_sysb.add(CHIP_CYD, d);
}

void sys_cyd_start()
{
    esp_register_freertos_idle_hook_for_cpu(idle0, 0);
#if CONFIG_FREERTOS_NUMBER_OF_CORES > 1 || (defined(portNUM_PROCESSORS) && portNUM_PROCESSORS > 1)
    esp_register_freertos_idle_hook_for_cpu(idle1, 1);
#else
    (void)idle1;
#endif
#if !defined(CYD_C5) && !defined(CYD_S3)
    analogSetPinAttenuation(34, ADC_11db);
#endif
}
// while the System page shows: once a second, everything every few seconds
void sys_cyd_tick(bool active)
{
    static uint32_t last = 0, last_static = 0;
    static bool was = false;
    uint32_t now = millis();
    if (!active) { was = false; return; }
    if (!was) { was = true; last = now - 2000; last_static = 0; }
    if (now - last < 1000) return;
    float secs = (now - last) / 1000.0f;
    if (secs > 3) secs = 1;
    last = now;
    bool all = !last_static || now - last_static > 5000;
    if (all) { collect_static(); last_static = now; }
    uint8_t load[2];
    collect_dyn(secs, load);
    collect_tasks(load);
    sys_pack(g_sysb, CHIP_CYD, all, [](const uint8_t *m, int n) { radio_send(L_YSYS, m, n); });
}
