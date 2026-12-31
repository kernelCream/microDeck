// What the kernel needs from the platform. port_esp.cpp implements it on Core 2,
// host/port_host.cpp on a PC.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

namespace port {

// Threads. fn runs on a new thread with the given stack; the handle is opaque.
void *thread_start(void (*fn)(void *), void *arg, size_t stack, const char *name);
uint64_t micros();
uint64_t thread_cpu_us(void *handle);      // CPU time a thread has used, 0 if unknown
uint32_t thread_stack_free(void *handle);  // bytes never touched (high-water mark)
void yield_ms(uint32_t ms);
void *big_alloc(size_t n);                 // screens and other large buffers (PSRAM on the device), zeroed
void big_free(void *p);
void *fast_alloc(size_t n);                // the same, in the chip's own quick memory while it has enough to spare; big_free frees it

// Storage: the real directories behind the root filesystem and the SD card.
const char *root_dir();          // "/lfs" on the device
const char *sd_dir();            // "/sd", or nullptr when no card is mounted
bool sd_mount();
bool sd_unmount();
struct FsInfo { uint64_t total = 0, used = 0; const char *type = ""; const char *dev = ""; };
bool fs_info(const char *real_dir, FsInfo *fi);

// System facts, all measured.
struct MemInfo { size_t total = 0, free = 0, min_free = 0, largest = 0; size_t fast_total = 0, fast_free = 0; };   // fast: the chip's own part of it
MemInfo mem();
size_t mem_free();               // the free part alone, quickly
struct ChipInfo { std::string model; int cores = 1; int mhz = 0; int revision = 0; uint32_t flash = 0;
                  uint8_t mac[6] = {0}; std::string features; };
ChipInfo chip();
float temperature_c();           // internal sensor, NAN if none
int battery_pct();               // -1 when unknown
float battery_volts();
int backlight();                 // 0..100
void set_backlight(int pct);
std::string board();             // "microDeck Core 2"
uint32_t boot_ms();              // when this boot started (millis)
std::string reset_reason();
void reboot();
void poweroff();
void random_bytes(void *buf, size_t n);   // hardware RNG

// Kernel threads, for ps/top: name, state char, priority, stack free, core, cpu time.
struct Task { std::string name; char state; int prio; uint32_t stack_free; int core; uint64_t run_us; uintptr_t stack = 0; };   // stack: where it begins
std::vector<Task> tasks(uint64_t *total_us);

// Memory as it is, for looking at (X-Ray): where each kind lies, readable from p to p + n while the system runs.
struct Span { const char *name; const uint8_t *p; size_t n; };
std::vector<Span> memory_map();

// The console before there is a desktop: the USB serial port.
void console_write(const char *s, size_t n);
std::string console_info();      // what is connected, for `tty`/`setfont`
bool set_font(const char *name);  // "4x6", "5x8", "6x10"; resizes the terminal
std::string font_name();

// Persistent key/value settings (NVS on the device).
std::string setting(const char *key, const char *def = "");
void set_setting(const char *key, const std::string &val);

// The running firmware image (/usr/bin/tandem) and the flash partition table (/proc/mtd).
size_t image_size();
long image_read(size_t off, void *buf, size_t n);
struct Part { std::string name; int type, subtype; uint32_t offset, size; };
std::vector<Part> partitions();

// Hardware tools.
std::vector<int> i2c_scan();     // addresses that ACK on the internal bus
int gpio_read(int pin);
int gpio_write(int pin, int level);   // -errno when the pin is reserved
void beep(int hz, int ms, int vol);   // the speaker; vol 0..100

}  // namespace port
