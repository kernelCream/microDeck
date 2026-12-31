// Core 1, as Core 2 sees it: the keyboard, the card, the speaker, the battery, the Grove port, the motion sensor and a
// second radio, all at the other end of the link (shared/bus.h). core1.cpp speaks the protocol.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <functional>
#include <string>
#include <vector>

namespace c1 {

struct Status {
    bool online = false;
    int batt_pct = -1, batt_mv = 0;
    bool charging = false, card = false;
    uint32_t free_ram = 0, up_s = 0;
    int cpu = 0;                          // percent
    uint32_t bad = 0, resent = 0, rx = 0, tx = 0;   // the link's frames and bytes
    std::string version;
};
Status status();
void start();                             // the link's thread
void on_status(std::function<void()> fn); // online, battery or card changed

// the screen below and its light
void blit_frame(const uint16_t *px);      // 240 x 135; sends what changed
bool blit_lost();                         // some of it never got there: call blit_frame again
void light(int pct);
void panel_rate(int refresh, int hz);      // Core 1's panel, for trying things out: its register C6h, and the light's pulses a second

// sound
void volume(int pct);
void tone(int hz, int ms);
bool pcm_open(int rate);                  // 16-bit mono; false when Groove has the speaker
long pcm_write(const int16_t *s, size_t n);   // waits for room; samples taken, -1 when closed
int pcm_queued();                         // samples sent and not heard yet: a game keeps this short, so that it sounds when it happens
void pcm_close(bool drain = true);

// the Grove port's GPS (raw NMEA) and the motion sensor
using Bytes = std::function<void(const uint8_t *, size_t)>;
int gps_open(Bytes fn);                   // several may listen; returns a handle
void gps_close(int h);
struct GpsPort { bool locked; int pin, baud; uint32_t bytes; };
GpsPort gps_port();
struct Imu { float a[3], g[3]; uint32_t at; };
int imu_open(std::function<void(const Imu &)> fn);
void imu_close(int h);

// the second radio, listening (mon0): 802.11 frames as they are in the air
struct Air { uint32_t us; int8_t rssi; uint8_t channel, rate; uint16_t len; const uint8_t *data; uint16_t cap; };
int mon_open(std::function<void(const Air &)> fn, int channel, int snap = 256);   // channel 0: hop
void mon_channel(int channel);
void mon_close();
struct MonStat { bool on; int channel; uint32_t seen, sent, dropped; };
MonStat mon_stat();

// Groove's engine (shared/groove): its own frames, both ways
void groove_send(uint8_t type, const void *p, size_t n);
int groove_listen(std::function<void(uint8_t, const uint8_t *, size_t)> fn);    // starts it; nullptr: stop it. 0 or -errno

// files on the card; the kernel mounts it at /mnt/sd
bool card_mount();
bool card_unmount();
bool card_info(uint64_t *total, uint64_t *freeb);
int rpc(uint8_t op, const void *req, size_t n, std::string *reply, int timeout_ms = 3000);   // 0 or -errno

std::vector<int> i2c_scan();

// Looking on: the frames that pass, both ways, while somebody watches (X-Ray)
struct Passed { uint32_t us; uint16_t len; uint8_t type; bool up, spoilt; uint8_t head[10], crc[2]; };   // len: all of it; head: how it begins
void watch(bool on);
int passed(Passed *out, int max);         // those since the last time, the oldest first
void spoil_next();                        // the next request leaves with one bit turned over: Core 1's check finds it, and it's asked again

void power_off();                         // both cores
void restart();

// for the link's driver (device) or the pretend one (PC)
struct Port {
    virtual ~Port() {}
    virtual void write(const uint8_t *p, size_t n) = 0;
    virtual int read(uint8_t *p, size_t n, int wait_ms) = 0;
};
void attach(Port *p);

}  // namespace c1
