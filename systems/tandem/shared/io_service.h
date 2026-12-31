// Core 1's whole job, apart from the hardware itself: answers Core 2's requests, sends keys, status and sensors. The
// firmware gives it a Board over the real chips (cardputer/main), the PC one over a folder and the keyboard (tools/host).
#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
#include "bus.h"

struct Board {
    virtual ~Board() {}
    virtual uint32_t ms() = 0;
    virtual void send(const uint8_t *p, size_t n) = 0;            // the wire; called with a lock held
    virtual void draw(const uint8_t *piece, size_t n, bool *good) = 0;
    virtual void light(int pct) = 0;
    virtual void panel_rate(int refresh, int hz) {}   // see lcd.cpp
    virtual void volume(int pct) = 0;
    virtual void tone(int hz, int ms) = 0;
    virtual int pcm_open(int rate) = 0;                           // 0 or -errno
    virtual void pcm(const int16_t *s, size_t n) = 0;             // into the speaker's buffer
    virtual uint32_t pcm_played() = 0;
    virtual uint32_t pcm_room() = 0;                              // samples it holds
    virtual void pcm_close(bool drain) = 0;
    virtual void sense(int what) = 0;                             // S_GPS | S_IMU
    virtual int monitor(bool on, int channel, int snap) = 0;
    virtual void status(bus::Status *s) = 0;
    virtual int mount() = 0;
    virtual int umount() = 0;
    virtual const char *card() = 0;                               // the card's folder, nullptr when there's none
    virtual int statfs(uint64_t *total, uint64_t *freeb) = 0;
    virtual int groove(bool on) = 0;
    virtual void groove_in(uint8_t type, const uint8_t *p, size_t n) = 0;
    virtual std::vector<uint8_t> i2c() = 0;
    virtual void power(bool off) = 0;                             // soon: the answer goes first
    virtual void clock(uint32_t t, const char *tz) = 0;
};

struct IoService {
    explicit IoService(Board *b);
    void feed(const uint8_t *p, size_t n);    // bytes off the wire
    void idle();                              // none for 10 ms or so
    void keys(uint64_t held);                 // the keys that are down now (bit 60: G0)
    void poll();                              // every 10 ms or so
    void send(uint8_t type, const void *p, size_t n, const void *p2 = nullptr, size_t n2 = 0);
    bool online() const { return online_; }   // Core 2 has been heard lately
    void card_gone();                         // it was pulled out: every open file is gone
    uint32_t bad() const { return in_.bad; }

private:
    struct File { int fd = -1; uint8_t gen = 0; uint32_t pos = 0; };
    Board *b_;
    std::mutex tx_;
    uint8_t txbuf_[bus::MAXP + 8] = {}, rxbuf_[bus::MAXP + 8] = {}, seq_ = 0;
    bus::Reader in_;
    std::atomic<bool> online_{false};
    std::atomic<uint32_t> heard_{0};
    uint32_t status_at_ = 0, keys_at_ = 0, pcm_at_ = 0;
    uint64_t held_ = 0;
    uint8_t count_ = 0, hist_[8] = {};
    std::string rep_;                         // the last answer, for when it's asked again
    uint16_t rep_id_ = 0;
    int32_t rep_res_ = 0;
    bool have_rep_ = false, pcm_ = false;
    uint32_t pcm_pos_ = 0, last_played_ = 0;
    static constexpr int FILES = 10;
    File f_[FILES];
    void frame(uint8_t type, const uint8_t *p, size_t n);
    int32_t request(uint8_t op, const uint8_t *p, size_t n);
    void send_keys();
    std::string path(const uint8_t *p, size_t n);
    File *file(int h);
};
