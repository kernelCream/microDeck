// The PC side of the port layer: real directories under $TANDEM_ROOT, the PC's clock, /dev/urandom.
#include "port.h"
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/statvfs.h>
#include <sys/stat.h>
#include <malloc.h>
#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <string>

namespace port {

static std::string g_root, g_sd;
static bool g_sd_mounted = true;
static uint64_t g_t0;

static uint64_t mono_us()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

struct Boot {
    Boot()
    {
        g_t0 = mono_us();
        const char *r = getenv("TANDEM_ROOT");
        g_root = r ? r : "./build/root/fs";
        g_sd = g_root + "/../sd";
        mkdir(g_root.c_str(), 0755);
        mkdir(g_sd.c_str(), 0755);
    }
} s_boot;

struct ThreadArg { void (*fn)(void *); void *arg; };
static void *tramp(void *p)
{
    ThreadArg a = *(ThreadArg *)p;
    delete (ThreadArg *)p;
    a.fn(a.arg);
    return nullptr;
}

void *thread_start(void (*fn)(void *), void *arg, size_t stack, const char *name)
{
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    // The PC gets a generous stack; the device sizes are checked on the device.
    pthread_attr_setstacksize(&at, stack < 256 * 1024 ? 256 * 1024 : stack);
    pthread_t t;
    auto *a = new ThreadArg{fn, arg};
    if (pthread_create(&t, &at, tramp, a)) { delete a; return nullptr; }
    pthread_attr_destroy(&at);
    (void)name;
    return (void *)(uintptr_t)(t ? t : 1);
}

uint64_t micros() { return mono_us() - g_t0; }
uint64_t thread_cpu_us(void *) { return 0; }
uint32_t thread_stack_free(void *) { return 0; }
void yield_ms(uint32_t ms) { usleep(ms * 1000); }
// counted, so that windows run the PC out of memory where they would run Core 2 out of it
static std::atomic<size_t> g_big{0};
void *big_alloc(size_t n) { if (g_big + n > 5400000) return nullptr; void *p = calloc(1, n); g_big += malloc_usable_size(p); return p; }
void big_free(void *p) { if (p) g_big -= malloc_usable_size(p); free(p); }
void *fast_alloc(size_t n) { return big_alloc(n); }
size_t mem_free() { return 5400000 - std::min<size_t>(g_big, 5400000); }

const char *root_dir() { return g_root.c_str(); }
const char *sd_dir() { return g_sd_mounted ? g_sd.c_str() : nullptr; }
bool sd_mount() { g_sd_mounted = true; return true; }
bool sd_unmount() { g_sd_mounted = false; return true; }
bool fs_info(const char *dir, FsInfo *fi)
{
    struct statvfs s;
    if (statvfs(dir, &s)) return false;
    // pretend sizes like the device so df output looks the same as on the Cardputer
    bool sd = g_sd_mounted && !strcmp(dir, g_sd.c_str());
    fi->total = sd ? 32ull << 30 : 4800ull * 1024;
    uint64_t freeb = (uint64_t)s.f_bavail * s.f_frsize;
    fi->used = sd ? 1ull << 20 : 300ull * 1024;
    (void)freeb;
    fi->type = sd ? "vfat" : "littlefs";
    fi->dev = sd ? "/dev/mmcblk0p1" : "/dev/mtdblock3";
    return true;
}

MemInfo mem() { const size_t w = (size_t)((micros() / 200000 * 7919) % 90000); return {8650000, mem_free() - std::min(w, mem_free()), 0, 4100000, 337000, 148000 - w / 8}; }
ChipInfo chip()
{
    ChipInfo c;
    c.model = "ESP32-S3";
    c.cores = 2;
    c.mhz = 240;
    c.revision = 2;
    c.flash = 8 << 20;
    uint8_t m[6] = {0x34, 0x85, 0x18, 0x01, 0x02, 0x03};
    memcpy(c.mac, m, 6);
    c.features = "wifi bgn fpu aes sha rsa hmac ds";
    return c;
}
float temperature_c() { return 41.5f; }
int battery_pct() { return 87; }
float battery_volts() { return 4.05f; }
static int g_bl = 75;
int backlight() { return g_bl; }
void set_backlight(int p) { g_bl = p; }
std::string board() { return "microDeck (PC)"; }
uint32_t boot_ms() { return 0; }
std::string reset_reason() { return "power-on"; }
void reboot() { fprintf(stderr, "\n[host] reboot requested\n"); _exit(0); }
void poweroff() { fprintf(stderr, "\n[host] poweroff requested\n"); _exit(0); }
void random_bytes(void *buf, size_t n)
{
    FILE *f = fopen("/dev/urandom", "rb");
    if (f) { fread(buf, 1, n, f); fclose(f); }
}
std::vector<Task> tasks(uint64_t *total)
{
    *total = micros() * 2;
    const uint64_t t = micros();
    return {{"IDLE0", 'R', 0, 800, 0, t * 7 / 10}, {"IDLE1", 'R', 0, 800, 1, t * 5 / 10},
            {"tiT", 'S', 18, 1800, -1, t / 100}, {"wifi", 'S', 23, 2400, 0, t / 40}, {"core1-link", 'S', 12, 2100, 1, t / 14}, {"desktop", 'S', 6, 5200, 1, t / 20},
            {"xray", 'R', 3, 9000, -1, t / 3}, {"core1", 'S', 5, 2800, -1, t / 300}, {"NetworkManager", 'S', 4, 3000, -1, t / 900}, {"esp_timer", 'S', 22, 2900, 0, t / 180},
            {"sys_evt", 'S', 20, 1200, 0, t / 2000}, {"reaper", 'S', 8, 1500, -1, 40}, {"ipc0", 'S', 24, 500, 0, 90}, {"ipc1", 'S', 24, 500, 1, 90}, {"terminal", 'S', 3, 8000, -1, t / 250}};
}
std::vector<Span> memory_map()   // the pretend one: rubbish, words, and pictures 320, 40 and 100 wide among them
{
    constexpr size_t N = 2 << 20;
    static uint16_t *m;
    if (!m) {
        uint16_t *p = (uint16_t *)calloc(N, 1);
        uint32_t r = 1;
        for (size_t i = 0; i < 60000; i++) r = r * 1664525 + 1013904223, p[i] = (uint16_t)(r >> 13);
        auto pic = [&](size_t at, int w, int h, int hue) { for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { const int a = 31 * x / w, b = 63 * y / h, d = (x - w / 2) * (x - w / 2) + (y - h / 2) * (y - h / 2) < h * h / 9; p[at + (size_t)(y * w + x)] = (uint16_t)(d ? 0xFFE0 - hue : a << 11 | b << 5 | (31 - a)); } };
        pic(100037, 320, 240, 0), pic(300011, 100, 90, 900), pic(420000, 40, 40, 77), pic(600123, 320, 216, 3000);
        const char *w = "The quick brown fox jumps over the lazy dog. ";
        for (size_t i = 0; i < 80000; i++) ((char *)(p + 760000))[i] = w[i % 45];
        m = p;
    }
    return {{"Big memory", (const uint8_t *)m, N}, {"Quick memory", (const uint8_t *)m + 180000, 300000}, {"Program", (const uint8_t *)m + 560000, 400000}};
}

static void (*g_sink)(const char *, size_t);
void console_write(const char *s, size_t n) { fwrite(s, 1, n, stdout); fflush(stdout); }
std::string console_info() { return "host stdout"; }
static std::string g_font = "4x8";
bool set_font(const char *n) { g_font = n; return true; }
std::string font_name() { return g_font; }

static std::map<std::string, std::string> g_set;
static std::mutex g_smx;
std::string setting(const char *k, const char *def)
{
    std::lock_guard<std::mutex> lk(g_smx);
    auto it = g_set.find(k);
    return it == g_set.end() ? def : it->second;
}
void set_setting(const char *k, const std::string &v)
{
    std::lock_guard<std::mutex> lk(g_smx);
    g_set[k] = v;
}

size_t image_size()
{
    struct stat st;
    return stat("/proc/self/exe", &st) ? 0 : (size_t)st.st_size;
}
long image_read(size_t off, void *buf, size_t n)
{
    FILE *f = fopen("/proc/self/exe", "rb");
    if (!f) return -5;
    fseek(f, (long)off, SEEK_SET);
    long k = (long)fread(buf, 1, n, f);
    fclose(f);
    return k;
}
std::vector<Part> partitions()
{
    return {{"nvs", 1, 2, 0x9000, 0x6000}, {"phy_init", 1, 1, 0xf000, 0x1000}, {"factory", 0, 0, 0x10000, 0x300000},
            {"rootfs", 1, 0x83, 0x310000, 0x4f0000}};
}

std::vector<int> i2c_scan() { return {0x18, 0x34}; }
int gpio_read(int) { return 0; }
int gpio_write(int, int) { return 0; }
void beep(int, int, int) {}

}  // namespace port
