// The kernel's platform layer on the Cardputer ADV (ESP32-S3, ESP-IDF 5.5).
#include "port.h"
#include "board.h"
#include "hw.h"
#include "lcd.h"
#include "audio.h"
#include "sdcard.h"
#include "console.h"
#include "os.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_heap_caps.h"
#include "esp_sleep.h"
#include "esp_partition.h"
#include "esp_ota_ops.h"
#include "esp_image_format.h"
#include "esp_littlefs.h"
#include "nvs.h"
#include "driver/temperature_sensor.h"
#include "driver/gpio.h"
#include <string.h>
#include <math.h>
#include <mutex>
#include <algorithm>

namespace port {

// ---------------------------------------------------------------- threads
struct Tramp { void (*fn)(void *); void *arg; };
static void task_entry(void *p)
{
    Tramp t = *(Tramp *)p;
    delete (Tramp *)p;
    t.fn(t.arg);
    vTaskDelete(nullptr);
}

void *thread_start(void (*fn)(void *), void *arg, size_t stack, const char *name)
{
    auto *t = new Tramp{fn, arg};
    TaskHandle_t h = nullptr;
    // processes share both cores at one priority, so equal-priority time slicing keeps them all moving
    if (xTaskCreatePinnedToCore(task_entry, name, (uint32_t)stack, t, 2, &h, tskNO_AFFINITY) != pdPASS) {
        delete t;
        return nullptr;
    }
    return h;
}

uint64_t micros() { return (uint64_t)esp_timer_get_time(); }
void yield_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1)); }

uint64_t thread_cpu_us(void *h)
{
    if (!h) return 0;
    TaskStatus_t st;
    vTaskGetInfo((TaskHandle_t)h, &st, pdFALSE, eRunning);
    return (uint64_t)st.ulRunTimeCounter;
}
uint32_t thread_stack_free(void *h) { return h ? (uint32_t)uxTaskGetStackHighWaterMark((TaskHandle_t)h) : 0; }

// ---------------------------------------------------------------- storage
static bool g_root_ok = false;
const char *root_dir() { return "/lfs"; }
const char *sd_dir() { return sdcard::mounted() ? SD_MOUNT : nullptr; }
bool sd_mount() { return sdcard::mount(); }
bool sd_unmount() { return sdcard::unmount(); }

bool fs_info(const char *dir, FsInfo *fi)
{
    if (!strcmp(dir, "/lfs")) {
        size_t total = 0, used = 0;
        if (esp_littlefs_info("rootfs", &total, &used) != ESP_OK) return false;
        fi->total = total;
        fi->used = used;
        fi->type = "littlefs";
        fi->dev = "/dev/mtdblock3";
        return true;
    }
    if (!strcmp(dir, SD_MOUNT)) {
        uint64_t total = 0, freeb = 0;
        if (!sdcard::info(&total, &freeb)) return false;
        fi->total = total;
        fi->used = total - freeb;
        fi->type = "vfat";
        fi->dev = "/dev/mmcblk0p1";
        return true;
    }
    return false;
}

bool mount_root()
{
    esp_vfs_littlefs_conf_t c = {};
    c.base_path = "/lfs";
    c.partition_label = "rootfs";
    c.format_if_mount_failed = true;
    c.dont_mount = false;
    g_root_ok = esp_vfs_littlefs_register(&c) == ESP_OK;
    return g_root_ok;
}

// ---------------------------------------------------------------- facts
MemInfo mem()
{
    MemInfo m;
    m.total = heap_caps_get_total_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    m.free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    m.min_free = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    m.largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return m;
}

ChipInfo chip()
{
    ChipInfo c;
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    c.model = "ESP32-S3";
    c.cores = ci.cores;
    c.revision = ci.revision;
    c.mhz = 240;
    uint32_t sz = 0;
    esp_flash_get_size(nullptr, &sz);
    c.flash = sz;
    esp_efuse_mac_get_default(c.mac);
    c.features = "wifi bgn ble5 fpu aes sha rsa hmac ds usb-otg";
    return c;
}

static temperature_sensor_handle_t g_temp = nullptr;
float temperature_c()
{
    if (!g_temp) {
        temperature_sensor_config_t tc = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
        if (temperature_sensor_install(&tc, &g_temp) != ESP_OK) { g_temp = nullptr; return NAN; }
        temperature_sensor_enable(g_temp);
    }
    float t;
    if (temperature_sensor_get_celsius(g_temp, &t) != ESP_OK) return NAN;
    return t;
}

int battery_pct() { return hw::battery_pct(); }
float battery_volts() { return hw::battery_volts(); }
static int g_bl = 70;
int backlight() { return g_bl; }
void set_backlight(int pct)
{
    g_bl = pct;
    lcd::brightness(pct);
}
std::string board() { return "M5Stack Cardputer ADV"; }
uint32_t boot_ms() { return 0; }
std::string reset_reason()
{
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "power-on";
        case ESP_RST_SW: return "software reset";
        case ESP_RST_PANIC: return "kernel panic";
        case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "watchdog";
        case ESP_RST_DEEPSLEEP: return "wake from deep sleep";
        case ESP_RST_BROWNOUT: return "brownout";
        case ESP_RST_USB: return "USB";
        default: return "unknown";
    }
}
void reboot()
{
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}
void poweroff()
{
    lcd::brightness(0);
    console::set_cyd_brightness(0);
    vTaskDelay(pdMS_TO_TICKS(300));
    // G0 wakes it again
    esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BTN_G0, 0);
    esp_deep_sleep_start();
}
void random_bytes(void *buf, size_t n) { esp_fill_random(buf, n); }

std::vector<Task> tasks(uint64_t *total_us)
{
    std::vector<Task> v;
    UBaseType_t n = uxTaskGetNumberOfTasks() + 4;
    TaskStatus_t *st = (TaskStatus_t *)malloc(sizeof(TaskStatus_t) * n);
    if (!st) { *total_us = 0; return v; }
    configRUN_TIME_COUNTER_TYPE total = 0;
    n = uxTaskGetSystemState(st, n, &total);
    *total_us = (uint64_t)total;
    for (UBaseType_t i = 0; i < n; i++) {
        Task t;
        t.name = st[i].pcTaskName;
        char s = 'S';
        switch (st[i].eCurrentState) {
            case eRunning: s = 'R'; break;
            case eReady: s = 'R'; break;
            case eBlocked: s = 'S'; break;
            case eSuspended: s = 'T'; break;
            default: s = 'Z';
        }
        t.state = s;
        t.prio = (int)st[i].uxCurrentPriority;
        t.stack_free = (uint32_t)st[i].usStackHighWaterMark;
        BaseType_t core = xTaskGetCoreID(st[i].xHandle);
        t.core = core == tskNO_AFFINITY ? -1 : (int)core;
        t.run_us = (uint64_t)st[i].ulRunTimeCounter;
        v.push_back(t);
    }
    free(st);
    return v;
}

void console_write(const char *s, size_t n) { console::write(s, n); }
std::string console_info() { return console::info(); }
bool set_font(const char *name) { return console::set_font(name); }
std::string font_name() { return console::font(); }

// ---------------------------------------------------------------- settings (NVS)
static std::mutex g_nvs;
std::string setting(const char *key, const char *def)
{
    std::lock_guard<std::mutex> lk(g_nvs);
    nvs_handle_t h;
    if (nvs_open("dark116", NVS_READONLY, &h) != ESP_OK) return def;
    size_t len = 0;
    std::string v = def;
    if (nvs_get_str(h, key, nullptr, &len) == ESP_OK && len > 0) {
        v.resize(len);
        nvs_get_str(h, key, &v[0], &len);
        v.resize(len ? len - 1 : 0);
    }
    nvs_close(h);
    return v;
}
void set_setting(const char *key, const std::string &val)
{
    std::lock_guard<std::mutex> lk(g_nvs);
    nvs_handle_t h;
    if (nvs_open("dark116", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, key, val.c_str());
    nvs_commit(h);
    nvs_close(h);
}

// ---------------------------------------------------------------- the running image and the flash map
static size_t g_img_size = 0;
static const esp_partition_t *g_app = nullptr;
size_t image_size()
{
    if (!g_img_size) {
        g_app = esp_ota_get_running_partition();
        if (!g_app) return 0;
        esp_partition_pos_t pos = {g_app->address, g_app->size};
        esp_image_metadata_t md = {};
        if (esp_image_get_metadata(&pos, &md) == ESP_OK) g_img_size = md.image_len;
        else g_img_size = g_app->size;
    }
    return g_img_size;
}
long image_read(size_t off, void *buf, size_t n)
{
    if (!g_app) image_size();
    if (!g_app) return -5;
    if (off >= g_img_size) return 0;
    if (n > g_img_size - off) n = g_img_size - off;
    return esp_partition_read(g_app, off, buf, n) == ESP_OK ? (long)n : -5;
}
std::vector<Part> partitions()
{
    std::vector<Part> v;
    esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
    for (; it; it = esp_partition_next(it)) {
        const esp_partition_t *p = esp_partition_get(it);
        v.push_back({p->label, (int)p->type, (int)p->subtype, p->address, p->size});
    }
    esp_partition_iterator_release(it);
    std::sort(v.begin(), v.end(), [](const Part &a, const Part &b) { return a.offset < b.offset; });
    return v;
}

// ---------------------------------------------------------------- hardware
std::vector<int> i2c_scan()
{
    std::vector<int> v;
    for (int a = 3; a < 0x78; a++)
        if (i2c_master_probe(hw::i2c_bus(), (uint16_t)a, 20) == ESP_OK) v.push_back(a);
    return v;
}

// The Grove port pins (G1, G2) are free for experiments; everything else belongs to the hardware.
static bool free_pin(int pin) { return pin == 1 || pin == 2; }
int gpio_read(int pin)
{
    if (!free_pin(pin)) return -EBUSY;
    gpio_set_direction((gpio_num_t)pin, GPIO_MODE_INPUT);
    return gpio_get_level((gpio_num_t)pin);
}
int gpio_write(int pin, int level)
{
    if (!free_pin(pin)) return -EBUSY;
    gpio_set_direction((gpio_num_t)pin, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)pin, level);
    return 0;
}

static bool g_audio = false;
static std::mutex g_audio_mx;
void beep(int hz, int ms, int vol)
{
    std::lock_guard<std::mutex> lk(g_audio_mx);
    const int rate = 16000;
    if (!g_audio) {
        g_audio = audio::init(rate);
        audio::set_volume(10);
    }
    if (!g_audio) return;
    if (hz < 20) hz = 20;
    if (hz > 8000) hz = 8000;
    vol = vol < 0 ? 0 : vol > 100 ? 100 : vol;
    int16_t buf[256];
    int total = rate * ms / 1000;
    double ph = 0, inc = 2 * M_PI * hz / rate;
    int amp = 12000 * vol / 100;
    for (int done = 0; done < total;) {
        int n = total - done < 256 ? total - done : 256;
        for (int i = 0; i < n; i++, done++) {
            // soft attack/release avoids clicks
            int edge = done < 80 ? done : total - done < 80 ? total - done : 80;
            buf[i] = (int16_t)(sin(ph) * amp * edge / 80);
            ph += inc;
        }
        audio::write(buf, n);
    }
    memset(buf, 0, sizeof buf);
    audio::write(buf, 256);
}

}  // namespace port
