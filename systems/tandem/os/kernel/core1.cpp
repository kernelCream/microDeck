// Core 2's end of the link to Core 1.
#include "core1.h"
#include "vfs.h"
#include "bus.h"
#include "os.h"
#include "port.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <map>
#include <mutex>

namespace wm { void input_key(int raw, bool down); void input_keys_lost(); void refresh(); }

namespace c1 {
using namespace bus;

static Port *s_port;
static std::mutex s_tx, s_rpc, s_mx, s_cb;
static std::condition_variable s_cv;
static uint8_t *s_txbuf, s_seq;
static Status s_st;
static bus::Status s_raw;
static std::atomic<uint32_t> s_heard{0}, s_resent{0}, s_rx{0}, s_tx_n{0}, s_bad{0};
static std::atomic<bool> s_online{false};
constexpr uint32_t QUIET = 2500;   // ms without a word from Core 1, and it's gone
static std::function<void()> s_on_status;
static uint16_t s_id;
static bool s_waiting, s_have;
static int32_t s_res;
static std::string s_rep;
// keys
static uint64_t s_held;
static uint8_t s_count;
static bool s_keys_known;
// the lower screen
static uint8_t s_blit_sent, s_blit_ok;
static struct { uint8_t y, rows; } s_piece[8];   // what the ones on their way hold, by number
static bool s_stale[LH];                         // rows that may not have arrived
static uint32_t s_blit_at;
static void stale(uint8_t no) { for (int y = s_piece[no & 7].y; y < s_piece[no & 7].y + s_piece[no & 7].rows; y++) s_stale[y] = true; }
static void stale_all_sent() { while (s_blit_ok != s_blit_sent) stale(++s_blit_ok); }
// sound
static uint32_t s_pcm_sent, s_pcm_played, s_pcm_room;
static bool s_pcm;
// what Core 1 should be doing, told again when it comes back
static int s_light = 70, s_volume = 60, s_sense, s_mon_ch, s_mon_snap;
static bool s_mon, s_groove;
static std::map<int, Bytes> s_gps;
static std::map<int, std::function<void(const Imu &)>> s_imu;
static std::function<void(const Air &)> s_air;
static std::function<void(uint8_t, const uint8_t *, size_t)> s_groove_fn;
static GpsPort s_gport;
static int s_handle = 1;
// who looks on: the last frames that passed
static std::mutex s_pass;
static Passed *s_seen;
static uint32_t s_seen_n, s_seen_got;
constexpr uint32_t SEEN = 128;
static std::atomic<bool> s_watch{false}, s_spoil{false};
static void pass(const uint8_t *hd, const uint8_t *body, size_t n, const uint8_t *crc, bool up, bool spoilt)   // hd: type, seq, length
{
    Passed p = {(uint32_t)os::micros(), (uint16_t)(n + 8), hd[0], up, spoilt, {0xA5, 0x54, hd[0], hd[1], (uint8_t)n, (uint8_t)(n >> 8)}, {crc[0], crc[1]}};
    memcpy(p.head + 6, body, n < 4 ? n : 4);
    std::lock_guard<std::mutex> lk(s_pass);
    if (s_seen) s_seen[s_seen_n++ % SEEN] = p;
}
void watch(bool on)
{
    std::lock_guard<std::mutex> lk(s_pass);
    if (on && !s_seen) s_seen = (Passed *)port::big_alloc(SEEN * sizeof(Passed)), s_seen_n = s_seen_got = 0;
    if (!on && s_seen) port::big_free(s_seen), s_seen = nullptr;
    s_watch = on;
}
int passed(Passed *out, int max)
{
    std::lock_guard<std::mutex> lk(s_pass);
    if (!s_seen) return 0;
    if (s_seen_n - s_seen_got > SEEN) s_seen_got = s_seen_n - SEEN;
    int n = 0;
    while (n < max && s_seen_got != s_seen_n) out[n++] = s_seen[s_seen_got++ % SEEN];
    return n;
}
void spoil_next() { s_spoil = true; }

static void send(uint8_t type, const void *p, size_t n, const void *p2 = nullptr, size_t n2 = 0)
{
    if (!s_port || n + n2 > MAXP) return;
    std::lock_guard<std::mutex> lk(s_tx);
    if (n) memcpy(s_txbuf + 6, p, n);
    if (n2) memcpy(s_txbuf + 6 + n, p2, n2);
    const size_t l = seal(s_txbuf, type, s_seq++, n + n2);
    const bool spoilt = type == T_REQ && s_spoil.exchange(false);
    if (spoilt) s_txbuf[l - 3] ^= 0x10;
    if (s_watch) pass(s_txbuf + 2, s_txbuf + 6, n + n2, s_txbuf + l - 2, false, spoilt);
    s_port->write(s_txbuf, l);
    s_tx_n += (uint32_t)l;
}
static void send8(uint8_t type, int v) { const uint8_t b = (uint8_t)v; send(type, &b, 1); }

int rpc(uint8_t op, const void *req, size_t n, std::string *reply, int timeout_ms)
{
    if (!s_port || !s_online) return -EIO;
    std::lock_guard<std::mutex> one(s_rpc);
    uint8_t h[3];
    {
        std::lock_guard<std::mutex> lk(s_mx);
        s_id++;
        s_waiting = true, s_have = false;
        h[0] = (uint8_t)s_id, h[1] = (uint8_t)(s_id >> 8), h[2] = op;
    }
    const uint32_t t0 = os::millis();
    int wait = 70;   // asking again costs little: Core 1 answers twice, it doesn't do it twice
    for (;;) {
        send(T_REQ, h, 3, req, n);
        std::unique_lock<std::mutex> lk(s_mx);
        s_cv.wait_for(lk, std::chrono::milliseconds(wait), [] { return s_have; });
        if (s_have) {
            s_waiting = false;
            if (reply) reply->swap(s_rep);
            return s_res;
        }
        // Core 1 says something every second, whatever it's busy with. Quiet for longer, it isn't there: the thread that finds
        // that out may be the one waiting here.
        const uint32_t now = os::millis();
        if (now - t0 > (uint32_t)timeout_ms || !s_online || (now - t0 > QUIET && !within(now, s_heard, QUIET))) { s_waiting = false; return -ETIMEDOUT; }
        s_resent++;
        if (wait < 250) wait += 60;
    }
}

static void tell_all()   // Core 1 has just come up, or come back
{
    const uint8_t mon[4] = {s_mon, (uint8_t)s_mon_ch, (uint8_t)s_mon_snap, (uint8_t)(s_mon_snap >> 8)};
    send8(T_LIGHT, s_light), send8(T_VOLUME, s_volume), send8(T_SENSE, s_sense);
    if (s_mon) send(T_MON, mon, 4);
    std::lock_guard<std::mutex> lk(s_mx);
    for (bool &b : s_stale) b = true;
    s_blit_ok = s_blit_sent;
    s_keys_known = false;
}

static void frame(uint8_t type, const uint8_t *p, size_t n)
{
    auto u32 = [&](size_t i) { return (uint32_t)(p[i] | p[i + 1] << 8 | p[i + 2] << 16 | (uint32_t)p[i + 3] << 24); };
    s_heard = os::millis();
    switch (type) {
        case T_REP: {
            if (n < 6) return;
            std::lock_guard<std::mutex> lk(s_mx);
            if (!s_waiting || (p[0] | p[1] << 8) != s_id) return;
            s_res = (int32_t)u32(2);
            s_rep.assign((const char *)p + 6, n - 6);
            s_have = true, s_waiting = false;
            s_cv.notify_all();
            break;
        }
        case T_KEYS: {
            if (n < 17) return;
            uint64_t held;
            memcpy(&held, p, 8);
            const uint8_t count = p[8];
            const int fresh = s_keys_known ? (uint8_t)(count - s_count) : 0;
            if (fresh && fresh <= 8)
                for (int i = 8 - fresh; i < 8; i++) {
                    const int raw = p[9 + i] & 0x7F;
                    const bool down = p[9 + i] & 0x80;
                    s_held = down ? s_held | 1ull << raw : s_held & ~(1ull << raw);
                    wm::input_key(raw, down);
                }
            for (int i = 0; i < 61; i++)   // whatever the history didn't explain
                if ((held ^ s_held) >> i & 1) wm::input_key(i, held >> i & 1);
            s_held = held, s_count = count, s_keys_known = true;
            break;
        }
        case T_STATUS: {
            if (n < sizeof(bus::Status)) return;
            bool changed;
            {
                std::lock_guard<std::mutex> lk(s_mx);
                bus::Status s;
                memcpy(&s, p, sizeof s);
                changed = s.batt_pct != s_raw.batt_pct || s.flags != s_raw.flags || !s_st.online;
                s_raw = s;
            }
            if (changed) { std::lock_guard<std::mutex> lk(s_cb); if (s_on_status) s_on_status(); }
            break;
        }
        case T_BLIT_OK: {
            if (n < 2) return;
            std::lock_guard<std::mutex> lk(s_mx);
            if ((uint8_t)(p[0] - s_blit_ok - 1) >= (uint8_t)(s_blit_sent - s_blit_ok)) return;   // an old one
            while (s_blit_ok != (uint8_t)(p[0] - 1)) stale(++s_blit_ok);                          // these never got there
            s_blit_ok = p[0];
            if (!p[1]) stale(p[0]);
            s_blit_at = os::millis();
            s_cv.notify_all();
            break;
        }
        case T_PCM_AT: {
            if (n < 8) return;
            std::lock_guard<std::mutex> lk(s_mx);
            s_pcm_played = u32(0), s_pcm_room = u32(4);
            s_cv.notify_all();
            break;
        }
        case T_GPS: {
            if (n < 6) return;
            std::lock_guard<std::mutex> lk(s_cb);
            s_gport = {p[5] != 0, p[0], (int)u32(1), s_gport.bytes + (uint32_t)(n - 6)};
            for (auto &f : s_gps) f.second(p + 6, n - 6);
            break;
        }
        case T_IMU: {
            if (n < 16) return;
            int16_t v[6];
            memcpy(v, p + 4, 12);
            Imu m;
            m.at = u32(0);
            for (int i = 0; i < 3; i++) m.a[i] = v[i] / 1000.0f, m.g[i] = v[3 + i] / 10.0f;
            std::lock_guard<std::mutex> lk(s_cb);
            for (auto &f : s_imu) f.second(m);
            break;
        }
        case T_AIR: {
            if (n < 9) return;
            Air a = {u32(0), (int8_t)p[4], p[5], p[6], (uint16_t)(p[7] | p[8] << 8), p + 9, (uint16_t)(n - 9)};
            std::lock_guard<std::mutex> lk(s_cb);
            if (s_air) s_air(a);
            break;
        }
        case T_GROOVE: {
            if (!n) return;
            std::lock_guard<std::mutex> lk(s_cb);
            if (s_groove_fn) s_groove_fn(p[0], p + 1, n - 1);
            break;
        }
        case T_REDRAW: { std::lock_guard<std::mutex> lk(s_mx); for (bool &b : s_stale) b = true; break; }
        case T_LOG: os::dmesg_log(("core1: " + std::string((const char *)p, n)).c_str()); break;
        default: break;
    }
}

// the hello and the card are requests, and the thread below is what reads the answers: they need one of their own
static uint64_t s_space[2];
static std::atomic<bool> s_space_want{false};
static void greeter(void *)
{
    bool was = false;
    uint32_t told_t = 0, told_at = 0, space_at = 0;
    std::string told_tz;
    for (;;) {
        const uint32_t now = os::millis();
        send(T_PING, &now, 4);
        const bool on = s_heard && within(now, s_heard, QUIET);
        if (on != was) {
            was = on;
            s_online = on;
            if (on) {
                const uint8_t b = VERSION;
                std::string r;
                const int k = rpc(OP_HELLO, &b, 1, &r);
                if (k < 0) { s_online = was = false; port::yield_ms(300); continue; }
                if (r.empty() || r[0] != VERSION) os::dmesg_log("core1: Core 1 runs another version: update both cores");
                tell_all();
                told_tz.clear();
                if (s_groove) { const uint32_t one = 1; rpc(OP_GROOVE, &one, 4, nullptr); }
                os::dmesg_log("core1: the link is up");
                // Both chips' clocks run on through a restart, and through Power off. If this one's hasn't, the other's may have.
                uint32_t t = 0;
                if (time(nullptr) < 1700000000 && rpc(OP_CLOCK, nullptr, 0, &r) == 0 && r.size() >= 4 && (memcpy(&t, r.data(), 4), t > 1700000000)) {
                    const struct timeval v = {(time_t)t, 0};
                    if (settimeofday(&v, nullptr) == 0) os::dmesg_log("core1: the time is from Core 1's clock"), wm::refresh();
                }
            } else { os::dmesg_log("core1: Core 1 stopped answering"); wm::input_keys_lost(); }
            std::lock_guard<std::mutex> lk(s_cb);
            if (s_on_status) s_on_status();
        }
        // Core 1 dates the card's files: it's told the time and the zone, and again whenever either is set
        const uint32_t t = (uint32_t)time(nullptr);
        const char *z = getenv("TZ");
        const std::string tz = z ? z : "UTC0";
        if (on && t > 1700000000 && (tz != told_tz || abs((int)(t - told_t) - (int)((now - told_at) / 1000)) > 3) &&
            rpc(OP_CLOCK, (std::string((const char *)&t, 4) + tz).data(), 4 + tz.size(), nullptr) == 0)
            told_t = t, told_at = now, told_tz = tz;
        if (on && s_space_want && (!space_at || now - space_at > 30000)) {
            const bool card = status().card;
            std::string r;
            if (!card || rpc(OP_STATFS, nullptr, 0, &r, 9000) != 0 || r.size() < 16) r.assign(16, 0);
            std::lock_guard<std::mutex> lk(s_mx);
            memcpy(s_space, r.data(), 16);
            space_at = card ? os::millis() | 1 : 0, s_space_want = false;
        }
        vfs::settle(false);
        port::yield_ms(on ? 500 : 150);
    }
}

static void reader(void *)
{
    uint8_t *rb = (uint8_t *)port::big_alloc(MAXP + 8), b[512];
    Reader in(rb);
    for (;;) {
        const auto got = [](uint8_t t, uint8_t seq, const uint8_t *d, size_t l) {
            if (s_watch) { const uint8_t h[2] = {t, seq}; pass(h, d, l, d + l, true, false); }
            frame(t, d, l);
        };
        const int k = s_port->read(b, sizeof b, in.n ? 15 : 100);
        if (k <= 0) { if (in.n) in.idle(got); continue; }
        s_rx += (uint32_t)k;
        in.feed(b, (size_t)k, got);
        s_bad = in.bad;
    }
}

void attach(Port *p) { s_port = p; }
void start()
{
    if (!s_port) return;
    s_txbuf = (uint8_t *)port::big_alloc(MAXP + 8);
    port::random_bytes(&s_id, sizeof s_id);   // or a restarted Core 2 could be given an old answer
    port::thread_start(reader, nullptr, 6 * 1024, "core1-link");
    port::thread_start(greeter, nullptr, 5 * 1024, "core1");
}
void on_status(std::function<void()> fn) { std::lock_guard<std::mutex> lk(s_cb); s_on_status = std::move(fn); }

Status status()
{
    std::lock_guard<std::mutex> lk(s_mx);
    s_st.online = s_online;
    s_st.batt_pct = s_raw.batt_pct == 255 || !s_raw.version ? -1 : s_raw.batt_pct;
    s_st.batt_mv = s_raw.batt_mv;
    s_st.charging = s_raw.flags & F_CHARGING, s_st.card = s_online && (s_raw.flags & F_CARD);
    s_st.free_ram = s_raw.free_ram, s_st.up_s = s_raw.up_s, s_st.cpu = s_raw.cpu;
    s_st.bad = s_bad, s_st.resent = s_resent, s_st.rx = s_rx, s_st.tx = s_tx_n;
    s_st.version.assign(s_raw.fw, strnlen(s_raw.fw, sizeof s_raw.fw));
    return s_st;
}

// ---------------------------------------------------------------- the screen below
void light(int pct) { s_light = pct; send8(T_LIGHT, pct); }
void panel_rate(int refresh, int hz) { const uint8_t b[4] = {(uint8_t)s_light, (uint8_t)refresh, (uint8_t)hz, (uint8_t)(hz >> 8)}; send(T_LIGHT, b, 4); }

void blit_frame(const uint16_t *px)   // the shell's thread only
{
    static uint16_t *was;
    static uint8_t *buf;
    static bool whole[LH];
    if (!was) was = (uint16_t *)port::big_alloc(LW * LH * 2), buf = (uint8_t *)port::big_alloc(BLIT_MAX + 1);
    if (!s_online) return;   // tell_all() asks for everything when it's back
    {
        std::lock_guard<std::mutex> lk(s_mx);
        for (int y = 0; y < LH; y++) whole[y] = whole[y] || s_stale[y], s_stale[y] = false;
    }
    int y = 0;
    for (size_t n; s_online && (n = encode(px, was, whole, &y, buf + 1, BLIT_MAX));) {
        {
            std::unique_lock<std::mutex> lk(s_mx);
            if (!s_cv.wait_for(lk, std::chrono::milliseconds(150), [] { return (uint8_t)(s_blit_sent - s_blit_ok) < BLIT_AHEAD; })) stale_all_sent();
            buf[0] = ++s_blit_sent;
            s_piece[s_blit_sent & 7] = {buf[1], buf[2]};
            s_blit_at = os::millis();
        }
        send(T_BLIT, buf, n + 1);
    }
}
bool blit_lost()
{
    std::lock_guard<std::mutex> lk(s_mx);
    if (s_blit_ok != s_blit_sent && os::millis() - s_blit_at > 150) stale_all_sent();
    for (bool b : s_stale) if (b) return s_online;
    return false;
}

// ---------------------------------------------------------------- sound
void volume(int pct) { s_volume = pct; send8(T_VOLUME, pct); }
void tone(int hz, int ms) { const uint16_t a[2] = {(uint16_t)hz, (uint16_t)ms}; send(T_TONE, a, 4); }
bool pcm_open(int rate)
{
    const uint32_t r = (uint32_t)rate;
    std::string rep;
    if (rpc(OP_PCM_OPEN, &r, 4, &rep) != 0 || rep.size() < 4) return false;
    std::lock_guard<std::mutex> lk(s_mx);
    s_pcm_sent = s_pcm_played = 0;
    memcpy(&s_pcm_room, rep.data(), 4);
    return s_pcm = true;
}
long pcm_write(const int16_t *s, size_t n)
{
    size_t done = 0;
    while (done < n) {
        std::unique_lock<std::mutex> lk(s_mx);
        if (!s_pcm || !s_online) return -1;
        const int32_t room = (int32_t)(s_pcm_room - (s_pcm_sent - s_pcm_played));
        if (room < 256) { s_cv.wait_for(lk, std::chrono::milliseconds(60)); if (os::fatal_pending()) return (long)done; continue; }
        size_t k = std::min<size_t>(std::min<size_t>(n - done, (size_t)room), 1024);
        const uint32_t pos = s_pcm_sent;
        s_pcm_sent += (uint32_t)k;
        lk.unlock();
        send(T_PCM, &pos, 4, s + done, k * 2);
        done += k;
    }
    return (long)done;
}
int pcm_queued() { std::lock_guard<std::mutex> lk(s_mx); return s_pcm ? std::max(0, (int)(s_pcm_sent - s_pcm_played)) : 0; }
void pcm_close(bool drain)
{
    if (drain)
        for (int i = 0; i < 100; i++) {
            { std::lock_guard<std::mutex> lk(s_mx); if (!s_pcm || (int32_t)(s_pcm_sent - s_pcm_played) <= 0) break; }
            port::yield_ms(20);
        }
    { std::lock_guard<std::mutex> lk(s_mx); s_pcm = false; }
    const uint32_t d = drain;
    rpc(OP_PCM_CLOSE, &d, 4, nullptr);
}

// ---------------------------------------------------------------- sensors and the second radio
static void sense() { s_sense = (s_gps.empty() ? 0 : S_GPS) | (s_imu.empty() ? 0 : S_IMU); send8(T_SENSE, s_sense); }
int gps_open(Bytes fn) { std::lock_guard<std::mutex> lk(s_cb); s_gps[s_handle] = std::move(fn); sense(); return s_handle++; }
void gps_close(int h) { std::lock_guard<std::mutex> lk(s_cb); s_gps.erase(h); if (s_gps.empty()) s_gport.locked = false; sense(); }
GpsPort gps_port() { std::lock_guard<std::mutex> lk(s_cb); return s_gport; }
int imu_open(std::function<void(const Imu &)> fn) { std::lock_guard<std::mutex> lk(s_cb); s_imu[s_handle] = std::move(fn); sense(); return s_handle++; }
void imu_close(int h) { std::lock_guard<std::mutex> lk(s_cb); s_imu.erase(h); sense(); }

static void mon_tell() { const uint8_t m[4] = {s_mon, (uint8_t)s_mon_ch, (uint8_t)s_mon_snap, (uint8_t)(s_mon_snap >> 8)}; send(T_MON, m, 4); }
int mon_open(std::function<void(const Air &)> fn, int ch, int snap)
{
    if (!s_online) return -ENODEV;
    std::lock_guard<std::mutex> lk(s_cb);
    if (s_air) return -EBUSY;
    s_air = std::move(fn);
    s_mon = true, s_mon_ch = ch, s_mon_snap = snap;
    mon_tell();
    return 0;
}
void mon_channel(int ch) { s_mon_ch = ch; mon_tell(); }
void mon_close() { std::lock_guard<std::mutex> lk(s_cb); s_air = nullptr; s_mon = false; mon_tell(); }
MonStat mon_stat() { std::lock_guard<std::mutex> lk(s_mx); return {s_mon, s_raw.mon_ch, s_raw.mon_seen, s_raw.mon_seen - s_raw.mon_drop, s_raw.mon_drop}; }

// ---------------------------------------------------------------- Groove
void groove_send(uint8_t type, const void *p, size_t n) { send(T_GROOVE, &type, 1, p, n); }
int groove_listen(std::function<void(uint8_t, const uint8_t *, size_t)> fn)
{
    const uint32_t on = fn != nullptr;
    { std::lock_guard<std::mutex> lk(s_cb); s_groove_fn = std::move(fn); s_groove = on; }
    return rpc(OP_GROOVE, &on, 4, nullptr);
}

// ---------------------------------------------------------------- the card
static bool card_now(bool in) { std::lock_guard<std::mutex> lk(s_mx); s_raw.flags = (uint8_t)(in ? s_raw.flags | F_CARD : s_raw.flags & ~F_CARD); return true; }   // (its next word on it is up to a second away)
bool card_mount() { return rpc(OP_MOUNT, nullptr, 0, nullptr, 6000) == 0 && card_now(true); }
bool card_unmount() { return rpc(OP_UMOUNT, nullptr, 0, nullptr) == 0 && card_now(false); }
// Counting a big card's free space can take seconds, and it changes slowly: the thread above asks now and then, and
// everybody reads what it knows. 0 total: not yet.
bool card_info(uint64_t *total, uint64_t *freeb)
{
    s_space_want = true;
    std::lock_guard<std::mutex> lk(s_mx);
    *total = s_space[0], *freeb = s_space[1];
    return s_online && s_space[0];
}

std::vector<int> i2c_scan()
{
    std::string r;
    std::vector<int> v;
    if (rpc(OP_I2C, nullptr, 0, &r) > 0) for (char c : r) v.push_back((uint8_t)c);
    return v;
}
void power_off() { rpc(OP_POWER_OFF, nullptr, 0, nullptr, 800); port::poweroff(); }
void restart() { rpc(OP_RESTART, nullptr, 0, nullptr, 800); port::reboot(); }

}  // namespace c1
