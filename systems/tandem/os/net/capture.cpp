#include "capture.h"
#include "core1.h"
#include "net.h"
#include "os.h"
#include "port.h"
#include "vfs.h"
#include <errno.h>
#include <string.h>
#include <sys/time.h>

namespace cap {
static std::mutex s_tap_mx;
static Capture *s_wlan;   // one at a time each, like the radio itself

static uint64_t now_us() { struct timeval tv; gettimeofday(&tv, nullptr); return (uint64_t)tv.tv_sec * 1000000 + (uint64_t)tv.tv_usec; }
std::vector<std::string> interfaces() { return {"wlan0", "mon0"}; }

Capture::~Capture() { stop(); port::big_free(ring_); }

void Capture::clear()
{
    std::lock_guard<std::mutex> lk(mx_);
    q_.clear();
    head_ = 0, base_ = 0, bytes = 0, lost = 0;
}

// makes n bytes at head_ free, forgetting the oldest packets
bool Capture::room(size_t n)
{
    if (n > size_) return false;
    if (head_ + n > size_) {   // it doesn't fit before the end: what's there goes, and we start over
        while (!q_.empty() && q_.front().at >= head_) q_.pop_front(), base_++;
        head_ = 0;
    }
    while (!q_.empty() && q_.front().at >= head_ && q_.front().at < head_ + n) q_.pop_front(), base_++;
    return true;
}
void Capture::put(Packet p, const uint8_t *d, size_t n)
{
    std::lock_guard<std::mutex> lk(mx_);
    if (!ring_ || !room(n)) { lost++; return; }
    memcpy(ring_ + head_, d, n);
    p.cap = (uint16_t)n;
    p.no = base_ + (uint32_t)q_.size();
    q_.push_back({p, (uint32_t)head_});
    head_ += n;
    bytes += p.len;
    if (q_.size() > 8000) q_.pop_front(), base_++;
}
bool Capture::get(uint32_t no, Packet *p, std::vector<uint8_t> *d)
{
    std::lock_guard<std::mutex> lk(mx_);
    if (no < base_ || no - base_ >= q_.size()) return false;
    const Slot &s = q_[no - base_];
    *p = s.p;
    p->no = no;
    if (d) d->assign(ring_ + s.at, ring_ + s.at + s.p.cap);
    return true;
}

int Capture::start(const std::string &i, int snap, int ch, size_t memory)
{
    stop();
    memory = std::min(memory, port::mem_free() / 3);
    if (!ring_) { ring_ = (uint8_t *)port::big_alloc(memory); size_ = ring_ ? memory : 0; }
    if (!ring_) return -ENOMEM;
    if ((i == "mon0") != (link == pkt::WIFI)) clear();
    iface = i, snap_ = snap < 64 ? 64 : snap;
    if (i == "wlan0") {
        std::lock_guard<std::mutex> lk(s_tap_mx);
        if (s_wlan) return -EBUSY;
        link = pkt::ETHERNET;
        s_wlan = this;
        net::tap([this](const uint8_t *p, size_t n, bool out) { put({0, now_us(), (uint16_t)n, 0, 0, 0, out}, p, n < (size_t)snap_ ? n : (size_t)snap_); });
    } else if (i == "mon0") {
        link = pkt::WIFI;
        const int r = c1::mon_open([this](const c1::Air &a) { put({0, now_us(), a.len, 0, a.rssi, a.channel, false}, a.data, a.cap); }, ch, snap_ > 1500 ? 256 : snap_);
        if (r) return r;
    } else return -ENODEV;
    on_ = true;
    return 0;
}
void Capture::stop()
{
    if (!on_) return;
    on_ = false;
    if (link == pkt::ETHERNET) { std::lock_guard<std::mutex> lk(s_tap_mx); net::tap(nullptr); s_wlan = nullptr; }
    else c1::mon_close();
}
void Capture::channel(int ch) { if (on_ && link == pkt::WIFI) c1::mon_channel(ch); }

// signal and channel as Wireshark expects them: a small radiotap header before each 802.11 frame
std::vector<uint8_t> radiotap(const Packet &p)
{
    const uint16_t f = (uint16_t)(p.channel == 14 ? 2484 : 2407 + 5 * p.channel);
    return {0, 0, 13, 0, 0x28, 0, 0, 0, (uint8_t)f, (uint8_t)(f >> 8), 0x80, 0x00, (uint8_t)p.rssi};
}

int Capture::save(const std::string &path, const pkt::Filter *only)
{
    os::FileP f;
    int e = vfs::open(path, os::WR | os::CREAT | os::TRUNC, &f, 0644);
    if (e) return e;
    const bool wifi = link == pkt::WIFI;
    const uint32_t h[6] = {0xA1B2C3D4, 0x00040002, 0, 0, 65535, wifi ? (uint32_t)pkt::WIFI_RADIOTAP : (uint32_t)link};
    std::string buf((const char *)h, 24);
    int n = 0;
    std::vector<uint8_t> d;
    Packet p;
    for (uint32_t i = first(), to = end(); i < to; i++) {
        if (!get(i, &p, &d)) continue;
        if (only && !only->empty()) { pkt::Info k; pkt::dissect(link, d.data(), d.size(), p.len, &k); if (!only->match(k, p.len)) continue; }
        std::vector<uint8_t> rt;
        if (wifi) rt = radiotap(p);
        const uint32_t r[4] = {(uint32_t)(p.us / 1000000), (uint32_t)(p.us % 1000000), (uint32_t)(p.cap + rt.size()), (uint32_t)(p.len + rt.size())};
        buf.append((const char *)r, 16).append((const char *)rt.data(), rt.size()).append((const char *)d.data(), d.size());
        n++;
        if (buf.size() > 8192) { if (f->write(buf.data(), buf.size()) != (long)buf.size()) return -ENOSPC; buf.clear(); }
    }
    if (f->write(buf.data(), buf.size()) != (long)buf.size()) return -ENOSPC;
    return n;
}

int Capture::load(const std::string &path, std::string *err)
{
    stop();
    os::FileP f;
    int e = vfs::open(path, os::RD, &f);
    if (e) { *err = os::errstr(e); return e; }
    if (!ring_) { size_ = std::min<size_t>(1 << 20, port::mem_free() / 3); ring_ = (uint8_t *)port::big_alloc(size_); if (!ring_) { size_ = 0; *err = "not enough memory"; return -ENOMEM; } }
    clear();
    os::Reader r(f);
    auto all = [&](void *b, size_t n) { size_t k = 0; while (k < n) { const long g = r.read((char *)b + k, n - k); if (g <= 0) return false; k += (size_t)g; } return true; };
    uint32_t h[6];
    if (!all(h, 24)) { *err = "it isn't a capture file"; return -EINVAL; }
    const bool nano = h[0] == 0xA1B23C4D || h[0] == 0x4D3CB2A1, swap = h[0] == 0xD4C3B2A1 || h[0] == 0x4D3CB2A1;
    if (h[0] != 0xA1B2C3D4 && !nano && !swap) { *err = h[0] == 0x0A0D0D0A ? "it's a pcapng file; save it as pcap first" : "it isn't a capture file"; return -EINVAL; }
    auto fix = [&](uint32_t v) { return swap ? __builtin_bswap32(v) : v; };
    link = (pkt::Link)fix(h[5]);
    if (link != pkt::ETHERNET && link != pkt::WIFI && link != pkt::WIFI_RADIOTAP) { *err = "that kind of network isn't supported"; return -EINVAL; }
    iface = vfs::basename(path);
    uint32_t q[4];
    std::vector<uint8_t> d;
    int n = 0;
    while (all(q, 16)) {
        const uint32_t cl = fix(q[2]), len = fix(q[3]);
        if (cl > 65535) { *err = "the file is damaged"; return -EINVAL; }
        d.resize(cl);
        if (!all(d.data(), cl)) break;
        put({0, (uint64_t)fix(q[0]) * 1000000 + fix(q[1]) / (nano ? 1000 : 1), (uint16_t)len, 0, 0, 0, false}, d.data(), cl);
        n++;
    }
    return n;
}
}  // namespace cap
