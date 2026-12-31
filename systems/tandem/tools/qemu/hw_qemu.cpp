// Core 1 in Espressif's emulator: no keyboard, screen, sensors or radio there, so these say nothing. The link, the
// sound engine, the GPS reader, the tasks and the memory are the real ones.
#include "hw.h"
#include <string.h>
#include "bus.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include <errno.h>
#include <stdio.h>

namespace hw {
uint32_t millis() { return (uint32_t)(esp_timer_get_time() / 1000); }
void init() {}
i2c_master_dev_handle_t i2c(uint8_t) { return nullptr; }
std::vector<uint8_t> i2c_scan() { return {}; }
void keys(const std::function<void(uint64_t)> &)
{
    static uint32_t at;
    if (millis() - at < 1000) return;
    at = millis();
    printf("free %u largest %u least %u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}
bool g0() { return false; }
float battery_volts() { return 4; }
int battery_pct() { return 80; }
bool usb() { return true; }
bool imu_init() { return false; }
bool imu_read(int16_t *, int16_t *) { return false; }
void sleep_parts() {}
}
namespace lcd {
// (no panel here: after 12 seconds it pretends that it went off, once)
bool tend(char *said, size_t n) { static bool done; if (done || hw::millis() < 12000) return false; done = true; strlcpy(said, "the panel had gone off (pretended)", n); return true; }
void report(char *said, size_t n) { strlcpy(said, "no panel", n); }
void init() {}
bool draw(const uint8_t *p, size_t n) { return bus::decode(p, n, [](int, int, int, const uint8_t *, uint16_t) {}); }
void message(const char *a, const char *b) { printf("screen: %s, %s\n", a, b); }
void light(int) {}
void rate(int, int) {}
void follow() {}
void off() {}
}
namespace sd {
int mount() { return -ENODEV; }
int umount() { return -EINVAL; }
bool mounted() { return false; }
bool still_there() { return false; }
int info(uint64_t *, uint64_t *) { return -ENODEV; }
}
namespace radio {
void init(std::function<void(const Frame &, const uint8_t *)>) {}
int monitor(bool on, int, int) { return on ? -EIO : 0; }
void tick() {}
void stat(uint32_t *a, uint32_t *b, int *c) { *a = *b = 0, *c = 0; }
bool on() { return false; }
}
