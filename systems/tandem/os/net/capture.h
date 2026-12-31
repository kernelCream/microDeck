// Capturing: wlan0 (this computer's own traffic and what's broadcast to it) or mon0 (Core 1's radio listening to a
// channel), into a ring in memory; and pcap files, which Wireshark opens. It only ever listens.
#pragma once
#include "dissect.h"
#include <deque>
#include <mutex>

namespace cap {

struct Packet { uint32_t no; uint64_t us; uint16_t len, cap; int8_t rssi; uint8_t channel; bool out; };   // us: since 1970

struct Capture {
    ~Capture();
    int start(const std::string &iface, int snap = 1514, int channel = 0, size_t memory = 1 << 20);   // 0 or -errno
    void stop();
    bool running() const { return on_; }
    void channel(int ch);
    int load(const std::string &path, std::string *err);
    int save(const std::string &path, const pkt::Filter *only = nullptr);     // packets written, or -errno
    void clear();
    uint32_t first() { std::lock_guard<std::mutex> lk(mx_); return base_; }   // packets [first, end) are still here
    uint32_t end() { std::lock_guard<std::mutex> lk(mx_); return base_ + (uint32_t)q_.size(); }
    bool get(uint32_t no, Packet *p, std::vector<uint8_t> *data);
    pkt::Link link = pkt::ETHERNET;
    std::string iface;
    uint64_t bytes = 0;
    uint32_t lost = 0;

private:
    struct Slot { Packet p; uint32_t at; };
    std::mutex mx_;
    std::deque<Slot> q_;
    uint8_t *ring_ = nullptr;
    size_t size_ = 0, head_ = 0;
    uint32_t base_ = 0;
    int snap_ = 1514;
    bool on_ = false;
    void put(Packet p, const uint8_t *a, size_t na);
    bool room(size_t n);
};
std::vector<uint8_t> radiotap(const Packet &p);
std::vector<std::string> interfaces();
}
