// The kernel's platform (os/kernel/port.h) on Core 2.
#include "port.h"
#include "vfs.h"
#include "board.h"
#include "os.h"
#include "wm.h"
#include "driver/gpio.h"
#include "driver/temperature_sensor.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_image_format.h"
#include "esp_littlefs.h"
#include "esp_mac.h"
#include "esp_mmu_map.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <algorithm>
#include <math.h>
#include <mutex>
#include <string.h>
#include <sys/stat.h>

namespace dev {
static const esp_partition_t *s_root;
static const char *s_dir = "/lfs";
bool installed() { return s_root && !strcmp(s_root->label, "rootfs"); }
bool mount_root()
{
    // Its own partition; or, tried out from microDeck Home, a folder of the one Home's apps share. Deck Link's chats are
    // in that one: it's only ever formatted when nothing was ever written to it.
    s_root = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "rootfs");
    if (!s_root) s_root = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (!s_root) return false;
    esp_vfs_littlefs_conf_t c = {};
    c.base_path = "/lfs";
    c.partition = s_root;
    bool blank = true;
    if (!installed()) {
        uint32_t b[64];
        for (size_t o = 0; blank && o < 8192; o += sizeof b) {
            if (esp_partition_read(s_root, o, b, sizeof b) != ESP_OK) return false;
            for (uint32_t v : b) blank = blank && v == ~0u;
        }
    }
    c.format_if_mount_failed = blank;
    if (esp_vfs_littlefs_register(&c) != ESP_OK) return false;
    if (!installed()) { s_dir = "/lfs/tandem"; mkdir(s_dir, 0777); }
    return true;
}
uint8_t nvs_u8(const char *key, uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open("cyds3", NVS_READONLY, &h) != ESP_OK) return v;
    uint8_t got;
    if (nvs_get_u8(h, key, &got) == ESP_OK) v = got;
    nvs_close(h);
    return v;
}
void set_nvs_u8(const char *key, uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open("cyds3", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, v), nvs_commit(h);
    nvs_close(h);
}
}

namespace port {
// ---------------------------------------------------------------- threads
// Stacks are in PSRAM: there's room for real ones, and the program runs from there too, so nothing stops while flash is
// written. A task can't free the stack it stands on: a finished one waits for "reaper".
struct Start { void (*fn)(void *); void *arg; };
static QueueHandle_t s_dead;
static void entry(void *p)
{
    const Start s = *(Start *)p;
    delete (Start *)p;
    s.fn(s.arg);
    TaskHandle_t me = xTaskGetCurrentTaskHandle();
    xQueueSend(s_dead, &me, portMAX_DELAY);
    for (;;) vTaskSuspend(nullptr);
}
static void reaper(void *) { for (TaskHandle_t h;;) if (xQueueReceive(s_dead, &h, portMAX_DELAY)) vTaskDeleteWithCaps(h); }

void *thread_start(void (*fn)(void *), void *arg, size_t stack, const char *name)
{
    static std::once_flag once;
    std::call_once(once, [] { s_dead = xQueueCreate(24, sizeof(TaskHandle_t)); xTaskCreate(reaper, "reaper", 2560, nullptr, 8, nullptr); });
    // what must not wait: the link; then what's seen; then what's asked for, all alike
    static const struct { const char *name; int prio, core; } P[] = {{"core1-link", 12, 1}, {"desktop", 6, 1}, {"core1", 5, tskNO_AFFINITY},
        // Rally: the car and the sound before the picture, which two threads draw, one on each processor
        {"rally-car", 5, 0}, {"rally-sound", 5, 1}, {"rally-draw", 3, 0}, {"rally", 3, 1},
        // X-Ray's fractal: one on each processor, and neither in the way of what's seen
        {"xray-cpu0", 2, 0}, {"xray-cpu1", 2, 1}, {"NetworkManager", 4, tskNO_AFFINITY}};
    int prio = 3, core = tskNO_AFFINITY;
    for (auto &p : P) if (!strcmp(p.name, name)) prio = p.prio, core = p.core;
    auto *s = new Start{fn, arg};
    TaskHandle_t h = nullptr;
    if (xTaskCreatePinnedToCoreWithCaps(entry, name, (uint32_t)stack + 6 * 1024, s, (UBaseType_t)prio, &h, core, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) { delete s; return nullptr; }
    return h;
}
uint64_t micros() { return (uint64_t)esp_timer_get_time(); }
void yield_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1)); }
uint64_t thread_cpu_us(void *h)
{
    TaskStatus_t st;
    vTaskGetInfo((TaskHandle_t)h, &st, pdFALSE, eRunning);
    return (uint64_t)st.ulRunTimeCounter;
}
uint32_t thread_stack_free(void *h) { return (uint32_t)uxTaskGetStackHighWaterMark((TaskHandle_t)h); }
void *big_alloc(size_t n) { return heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
void big_free(void *p) { heap_caps_free(p); }
void *fast_alloc(size_t n)
{
    // Wi-Fi, the links and small tasks need some of what's left. Wi-Fi takes its buffers when it starts: until then theirs too.
    constexpr uint32_t IN = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    wifi_mode_t m;
    const size_t keep = esp_wifi_get_mode(&m) == ESP_OK ? 28 * 1024 : 96 * 1024;
    if (heap_caps_get_free_size(IN) > n + keep && heap_caps_get_largest_free_block(IN) > n + 8 * 1024)
        if (void *p = heap_caps_calloc(1, n, IN)) return p;
    return big_alloc(n);
}

// ---------------------------------------------------------------- storage
const char *root_dir() { return dev::s_dir; }
const char *sd_dir() { return c1::status().card ? "/sd" : nullptr; }
bool sd_mount() { return c1::card_mount(); }
bool sd_unmount() { return c1::card_unmount(); }
bool fs_info(const char *dir, FsInfo *f)
{
    if (!strncmp(dir, "/lfs", 4)) {
        // counting walks through the whole file system: not for every frame somebody draws
        static std::mutex mx;
        static size_t total, used;
        static uint64_t at;
        std::lock_guard<std::mutex> lk(mx);
        if (!at || micros() - at > 3000000) {
            if (!dev::s_root || esp_littlefs_partition_info(dev::s_root, &total, &used) != ESP_OK) return false;
            at = micros();
        }
        f->total = total, f->used = used, f->type = "littlefs", f->dev = "/dev/mtdblock4";
        return true;
    }
    uint64_t total = 0, freeb = 0;
    f->type = "vfat", f->dev = "/dev/mmcblk0p1";
    if (!c1::card_info(&total, &freeb)) return false;
    f->total = total, f->used = total - freeb;
    return true;
}

// ---------------------------------------------------------------- facts
constexpr uint32_t ALL = MALLOC_CAP_8BIT, FAST = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
size_t mem_free() { return heap_caps_get_free_size(MALLOC_CAP_SPIRAM); }
MemInfo mem()
{
    MemInfo m;
    m.total = heap_caps_get_total_size(ALL), m.free = heap_caps_get_free_size(ALL), m.min_free = heap_caps_get_minimum_free_size(ALL);
    m.largest = heap_caps_get_largest_free_block(ALL);
    m.fast_total = heap_caps_get_total_size(FAST), m.fast_free = heap_caps_get_free_size(FAST);
    return m;
}
ChipInfo chip()
{
    ChipInfo c;
    esp_chip_info_t i;
    esp_chip_info(&i);
    c.model = "ESP32-S3", c.cores = i.cores, c.revision = i.revision, c.mhz = 240;
    esp_flash_get_size(nullptr, &c.flash);
    esp_efuse_mac_get_default(c.mac);
    c.features = "wifi bgn ble5 fpu aes sha rsa hmac ds psram usb-otg";
    return c;
}
float temperature_c()
{
#ifdef TANDEM_QEMU
    return NAN;   // it has no such sensor, and waiting for one never ends
#endif
    static temperature_sensor_handle_t t;
    static std::mutex mx;
    std::lock_guard<std::mutex> lk(mx);
    if (!t) {
        temperature_sensor_config_t c = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
        if (temperature_sensor_install(&c, &t) != ESP_OK) { t = nullptr; return NAN; }
        temperature_sensor_enable(t);
    }
    float v;
    return temperature_sensor_get_celsius(t, &v) == ESP_OK ? v : NAN;
}
int battery_pct() { return c1::status().batt_pct; }
float battery_volts() { return (float)c1::status().batt_mv / 1000; }
int backlight() { return cfg::num("display.top", 75); }
void set_backlight(int pct) { cfg::set("display.top", pct); wm::refresh(); }
std::string board() { return "microDeck"; }
uint32_t boot_ms() { return 0; }
std::string reset_reason()
{
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "power-on";
        case ESP_RST_SW: return "restart";
        case ESP_RST_PANIC: return "kernel panic";
        case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "watchdog";
        case ESP_RST_BROWNOUT: return "brownout";
        case ESP_RST_USB: return "USB";
        default: return "unknown";
    }
}
// Both need a stack inside the chip: the PSRAM goes away under them.
static void going(void *off)
{
    vTaskDelay(pdMS_TO_TICKS(250));
    if (off) {
        panel::off();
        esp_wifi_stop();
        wire::sleep_until_heard();
    }
    wire::quiet();
    esp_restart();
}
void reboot() { cfg::flush(); vfs::settle(true); xTaskCreate(going, "restart", 4096, nullptr, 20, nullptr); vTaskDelay(portMAX_DELAY); }
void poweroff() { cfg::flush(); vfs::settle(true); xTaskCreate(going, "poweroff", 4096, (void *)1, 20, nullptr); vTaskDelay(portMAX_DELAY); }
void random_bytes(void *b, size_t n) { esp_fill_random(b, n); }

std::vector<Task> tasks(uint64_t *total_us)
{
    std::vector<Task> v;
    std::vector<TaskStatus_t> st(uxTaskGetNumberOfTasks() + 4);
    configRUN_TIME_COUNTER_TYPE total = 0;
    st.resize(uxTaskGetSystemState(st.data(), (UBaseType_t)st.size(), &total));
    *total_us = (uint64_t)total;
    for (auto &s : st) {
        Task t;
        t.name = s.pcTaskName;
        t.state = s.eCurrentState == eRunning || s.eCurrentState == eReady ? 'R' : s.eCurrentState == eBlocked ? 'S' : s.eCurrentState == eSuspended ? 'T' : 'Z';
        t.prio = (int)s.uxCurrentPriority, t.stack_free = (uint32_t)s.usStackHighWaterMark;
        const BaseType_t core = s.xCoreID;
        t.core = core == tskNO_AFFINITY ? -1 : (int)core;
        t.run_us = (uint64_t)s.ulRunTimeCounter, t.stack = (uintptr_t)s.pxStackBase;
        v.push_back(t);
    }
    return v;
}

extern "C" { extern uint8_t _data_start, _rodata_reserved_start, _rodata_reserved_end; }
std::vector<Span> memory_map()   // main asks first: looking up where addresses lead stops the cache, which a stack in PSRAM can't stand
{
    // PSRAM: the longest stretch of the outside memory's addresses that lead to it (the program lies there too, copied at the start)
    static const uint8_t *big;
    static size_t bign;
    if (!bign) {
        constexpr uintptr_t PAGE = 64 * 1024, LO = 0x3C000000, HI = 0x3E000000;
        uintptr_t from = 0;
        for (uintptr_t a = LO; a <= HI; a += PAGE) {
            esp_paddr_t pa;
            mmu_target_t t;
            const bool in = a < HI && esp_mmu_vaddr_to_paddr((void *)a, &pa, &t) == ESP_OK && t == MMU_TARGET_PSRAM0;
            if (in && !from) from = a;
            if (!in && from) { if (a - from > bign) big = (const uint8_t *)from, bign = a - from; from = 0; }
        }
    }
    constexpr uintptr_t FAST_END = 0x3FCF0000;   // above it is the data cache
    std::vector<Span> v;
    if (bign) v.push_back({"Big memory", big, bign});
    v.push_back({"Quick memory", &_data_start, FAST_END - (uintptr_t)&_data_start});
    v.push_back({"Program", &_rodata_reserved_start, (size_t)(&_rodata_reserved_end - &_rodata_reserved_start)});
    return v;
}

void console_write(const char *s, size_t n)
{
    usb::write(s, n);
}
std::string console_info() { return "USB serial"; }
bool set_font(const char *) { return false; }
std::string font_name() { return "6x13"; }

// ---------------------------------------------------------------- settings
static std::mutex s_nvs;
std::string setting(const char *key, const char *def)
{
    std::lock_guard<std::mutex> lk(s_nvs);
    nvs_handle_t h;
    if (nvs_open("tandem", NVS_READONLY, &h) != ESP_OK) return def;
    size_t n = 0;
    std::string v = def;
    if (nvs_get_str(h, key, nullptr, &n) == ESP_OK && n) { v.resize(n); nvs_get_str(h, key, &v[0], &n); v.resize(n - 1); }
    nvs_close(h);
    return v;
}
void set_setting(const char *key, const std::string &val)
{
    std::lock_guard<std::mutex> lk(s_nvs);
    nvs_handle_t h;
    if (nvs_open("tandem", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, key, val.c_str()), nvs_commit(h);
    nvs_close(h);
}

// ---------------------------------------------------------------- the program and the flash
size_t image_size()   // main asks first: looking at an image maps flash, which a stack in PSRAM can't stand
{
    static size_t n;
    if (!n) {
        const esp_partition_t *p = esp_ota_get_running_partition();
        const esp_partition_pos_t at = {p->address, p->size};
        esp_image_metadata_t m = {};
        n = esp_image_get_metadata(&at, &m) == ESP_OK ? m.image_len : p->size;
    }
    return n;
}
long image_read(size_t off, void *b, size_t n)
{
    const size_t all = image_size();
    if (off >= all) return 0;
    n = std::min(n, all - off);
    return esp_partition_read(esp_ota_get_running_partition(), off, b, n) == ESP_OK ? (long)n : -EIO;
}
std::vector<Part> partitions()
{
    std::vector<Part> v;
    for (auto it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr); it; it = esp_partition_next(it)) {
        const esp_partition_t *p = esp_partition_get(it);
        v.push_back({p->label, (int)p->type, (int)p->subtype, p->address, p->size});
    }
    std::sort(v.begin(), v.end(), [](const Part &a, const Part &b) { return a.offset < b.offset; });
    return v;
}

// ---------------------------------------------------------------- hardware
std::vector<int> i2c_scan() { return c1::i2c_scan(); }
static bool spare(int pin) { return pin == 2 || pin == 3 || pin == 14 || pin == 21; }   // the rest is wired to something
int gpio_read(int pin)
{
    if (!spare(pin)) return -EBUSY;
    gpio_set_direction((gpio_num_t)pin, GPIO_MODE_INPUT);
    return gpio_get_level((gpio_num_t)pin);
}
int gpio_write(int pin, int level)
{
    if (!spare(pin)) return -EBUSY;
    gpio_set_direction((gpio_num_t)pin, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)pin, (uint32_t)level);
    return 0;
}
void beep(int hz, int ms, int) { c1::tone(hz, ms); yield_ms((uint32_t)ms); }
}  // namespace port
