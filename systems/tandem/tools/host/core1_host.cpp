// Core 1 on the PC: shared/io_service over a folder, with pretend sensors, joined to Core 2 by a wire that can be bad.
#include "host.h"
#include "io_service.h"
#include "core1.h"
#include "port.h"
#include "os.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <errno.h>
#include <math.h>
#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include <sys/statvfs.h>
#include <thread>
#include <time.h>
#include <unistd.h>

namespace host {
uint16_t shown[320 * 240];
static uint16_t s_low[bus::LW * bus::LH];
static double s_loss;
static std::atomic<bool> s_cut{false};
static int s_light[2] = {75, 70};
static std::atomic<uint64_t> s_held{0};

struct Wire {
    std::mutex mx;
    std::condition_variable cv;
    std::deque<uint8_t> q;
    unsigned seed = 1;
    void put(const uint8_t *p, size_t n)
    {
        if (s_cut) return;
        std::lock_guard<std::mutex> lk(mx);
        for (size_t i = 0; i < n; i++) {
            const double r = s_loss > 0 ? rand_r(&seed) / (double)RAND_MAX : 1;
            if (r < s_loss / 2) continue;                                   // dropped
            q.push_back(r < s_loss ? (uint8_t)(p[i] ^ 1 << (rand_r(&seed) & 7)) : p[i]);   // or damaged
        }
        cv.notify_all();
    }
    int get(uint8_t *p, size_t n, int ms)
    {
        std::unique_lock<std::mutex> lk(mx);
        if (q.empty()) cv.wait_for(lk, std::chrono::milliseconds(ms));
        size_t k = 0;
        while (k < n && !q.empty()) p[k++] = q.front(), q.pop_front();
        return (int)k;
    }
} up, down;

struct Core2Port : c1::Port {
    void write(const uint8_t *p, size_t n) override { down.put(p, n); }
    int read(uint8_t *p, size_t n, int ms) override { return up.get(p, n, ms); }
};

std::atomic<bool> s_laid{false};   // the script or a test holds the deck like this, mg
std::atomic<int16_t> s_lay[3];
struct PcBoard : Board {
    IoService *io = nullptr;
    std::atomic<int> want{0};
    int mon_ch = 0, mon_snap = 256;
    std::atomic<bool> mon{false};
    uint32_t seen = 0;
    bool pcm_on = false;
    uint32_t pcm_t0 = 0, pcm_got = 0;
    int rate = 32000;
    uint32_t ms() override { return os::millis(); }
    void send(const uint8_t *p, size_t n) override { up.put(p, n); }
    void draw(const uint8_t *p, size_t n, bool *good) override
    {
        *good = bus::decode(p, n, [](int x, int y, int k, const uint8_t *px, uint16_t c) {
            for (int i = 0; i < k; i++) s_low[y * bus::LW + x + i] = px ? (uint16_t)(px[i * 2] | px[i * 2 + 1] << 8) : c;
        });
    }
    void light(int p) override { s_light[1] = p; }
    void volume(int) override {}
    void tone(int, int) override {}
    int pcm_open(int r) override { rate = r; pcm_on = true; pcm_got = 0; pcm_t0 = ms(); return 0; }
    void pcm(const int16_t *, size_t n) override { pcm_got += (uint32_t)n; }
    uint32_t pcm_played() override { const uint32_t t = (uint32_t)((uint64_t)(ms() - pcm_t0) * (uint32_t)rate / 1000); return t < pcm_got ? t : pcm_got; }
    uint32_t pcm_room() override { return 8192; }
    void pcm_close(bool) override { pcm_on = false; }
    void sense(int w) override { want = w; }
    int monitor(bool on, int ch, int snap) override { mon = on, mon_ch = ch, mon_snap = snap; return 0; }
    void status(bus::Status *s) override
    {
        s->batt_pct = 87, s->batt_mv = 4050, s->cpu = 6, s->free_ram = 178000, s->up_s = ms() / 1000;
        s->mon_seen = seen, s->mon_ch = (uint8_t)mon_ch, s->flags = mon ? bus::F_MON : 0;
        strcpy(s->fw, "pc");
    }
    int mount() override { return port::sd_mount() ? 0 : -ENODEV; }
    int umount() override { port::sd_unmount(); return 0; }
    const char *card() override { return port::sd_dir(); }
    int statfs(uint64_t *t, uint64_t *f) override { *t = 31914983424ull, *f = 30601641984ull; return 0; }
    int groove(bool on) override;
    void groove_in(uint8_t type, const uint8_t *p, size_t n) override;
    std::vector<uint8_t> i2c() override { return {0x18, 0x34, 0x68}; }
    void power(bool) override {}
    void clock(uint32_t, const char *) override {}
};
static PcBoard s_board;
static IoService *s_io;

__attribute__((weak)) int groove_run(bool) { return -ENOSYS; }
__attribute__((weak)) void groove_msg(uint8_t, const uint8_t *, size_t) {}
int PcBoard::groove(bool on) { return groove_run(on); }
void PcBoard::groove_in(uint8_t t, const uint8_t *p, size_t n) { groove_msg(t, p, n); }
void groove_out(uint8_t t, const void *p, size_t n) { s_io->send(bus::T_GROOVE, &t, 1, p, n); }

static std::string nmea(const std::string &body)
{
    uint8_t c = 0;
    for (char k : body) c ^= (uint8_t)k;
    char t[8];
    snprintf(t, sizeof t, "*%02X\r\n", c);
    return "$" + body + t;
}
// a walk round a park, with satellites
static void gps_second(int s)
{
    const double a = s * 0.02, la = 51.5073 + 0.0011 * sin(a), lo = 0.1657 + 0.0016 * cos(a);
    static double wla, wlo;   // GPS_AT=lat,lon: there instead
    static const bool moved = getenv("GPS_AT") && sscanf(getenv("GPS_AT"), "%lf,%lf", &wla, &wlo) == 2;
    const time_t t = time(nullptr);
    struct tm tm;
    gmtime_r(&t, &tm);
    char b[160], hms[16], dm[16];
    strftime(hms, sizeof hms, "%H%M%S.00", &tm), strftime(dm, sizeof dm, "%d%m%y", &tm);
    const double pa = moved ? wla + la - 51.5073 : la, po = moved ? wlo - (lo - 0.1657) : -lo;
    const int da = (int)fabs(pa), dn = (int)fabs(po);
    const double lam = (fabs(pa) - da) * 60, lom = (fabs(po) - dn) * 60;
    std::string o;
    snprintf(b, sizeof b, "GNRMC,%s,A,%02d%08.5f,N,%03d%08.5f,W,%.2f,%.1f,%s,,,A", hms, da, lam, dn, lom, 2.7 + 0.4 * sin(a * 7), fmod(450 - a * 57.3 + 180, 360), dm);
    o += nmea(b);
    snprintf(b, sizeof b, "GNGGA,%s,%02d%08.5f,N,%03d%08.5f,W,1,11,0.9,%.1f,M,47.0,M,,", hms, da, lam, dn, lom, 24 + 2 * sin(a * 3));
    o += nmea(b);
    o += nmea("GNGSA,A,3,02,05,12,15,25,29,,,,,,,1.6,0.9,1.3,1");
    o += nmea("GNGSA,A,3,03,08,13,22,,,,,,,,,1.6,0.9,1.3,3");
    o += nmea("GPGSV,2,1,08,02,64,087,43,05,31,218,38,12,48,291,41,15,22,143,33");
    o += nmea("GPGSV,2,2,08,25,71,190,45,29,17,040,29,31,08,320,18,18,05,110,");
    o += nmea("GAGSV,1,1,04,03,55,060,40,08,34,300,36,13,20,240,31,22,41,170,37");
    uint8_t h[6] = {1, 0, 0xC2, 1, 0, 1};
    s_io->send(bus::T_GPS, h, 6, o.data(), o.size());
}
static void air_frame(int i)
{
    static const char *const N[] = {"Harbour House", "CoffeeBar Guest", "printer-setup", ""};
    const int k = i % 4;
    uint8_t f[160] = {};
    size_t n = 0;
    const uint8_t bss[6] = {0x9C, 0x05, 0xD6, 0x10, 0x20, (uint8_t)(0x30 + k)};
    const bool probe = i % 9 == 4, data = i % 9 == 7;
    f[0] = data ? 0x88 : probe ? 0x40 : 0x80, f[1] = data ? 0x42 : 0;
    memset(f + 4, 0xFF, 6);
    uint8_t sta[6] = {0xDA, 0xA1, 0x19, 0x33, 0x44, 0x55};
    if (data) memcpy(f + 4, sta, 6);
    memcpy(f + 10, probe ? sta : bss, 6), memcpy(f + 16, probe ? f + 4 : bss, 6);
    f[22] = (uint8_t)(i << 4), f[23] = (uint8_t)(i >> 4);
    n = 24;
    if (data) { n += 2 + 8 + 60; }
    else {
        if (!probe) { n += 8; f[n++] = 100; f[n++] = 0; f[n++] = k == 1 ? 0x01 : 0x11; f[n++] = 0; }
        const char *s = probe ? "HomeNet" : N[k];
        f[n++] = 0, f[n++] = (uint8_t)strlen(s);
        memcpy(f + n, s, strlen(s)), n += strlen(s);
        const uint8_t rates[] = {1, 8, 0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24, 3, 1, (uint8_t)(k == 3 ? 4 : 1 + k * 5)};
        memcpy(f + n, rates, sizeof rates), n += sizeof rates;
        if (!probe && k != 1) { const uint8_t rsn[] = {48, 20, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 2, 0, 0}; memcpy(f + n, rsn, sizeof rsn), n += sizeof rsn; }
    }
    const uint32_t us = os::millis() * 1000;
    uint8_t h[9] = {(uint8_t)us, (uint8_t)(us >> 8), (uint8_t)(us >> 16), (uint8_t)(us >> 24), (uint8_t)(int8_t)(-45 - k * 9 - i % 5), (uint8_t)(s_board.mon_ch ? s_board.mon_ch : 1 + i / 20 % 13), 2, (uint8_t)n, (uint8_t)(n >> 8)};
    s_io->send(bus::T_AIR, h, 9, f, n);
    s_board.seen++;
}

void key(int raw, bool d) { if (d) s_held |= 1ull << raw; else s_held &= ~(1ull << raw); }
const uint16_t *lower() { return s_low; }
int light_top() { return s_light[0]; }
int light_lower() { return s_light[1]; }
void lay(int x, int y, int z) { s_lay[0] = (int16_t)x, s_lay[1] = (int16_t)y, s_lay[2] = (int16_t)z, s_laid = true; }
void cut_wire(bool on) { s_cut = on; }

void core1_start(double loss)
{
    s_loss = loss;
    s_io = new IoService(&s_board);
    s_board.io = s_io;
    std::thread([] { uint8_t b[700]; for (;;) { const int k = down.get(b, sizeof b, 15); if (k > 0) s_io->feed(b, (size_t)k); else s_io->idle(); } }).detach();
    std::thread([] {
        uint64_t was = 0;
        for (int i = 0;; i++) {
            const uint64_t h = s_held;
            if (h != was) s_io->keys(was = h);
            s_io->poll();
            if (i % 200 == 0 && s_board.want & bus::S_GPS) gps_second(i / 200);
            if (i % 8 == 0 && s_board.want & bus::S_IMU) {
                const double t = i * 0.005;
                int16_t v[6] = {(int16_t)(180 * sin(t)), (int16_t)(120 * cos(t * 0.7)), 980, 3, -2, 1};
                if (s_laid) for (int k = 0; k < 3; k++) v[k] = s_lay[k];
                const uint32_t m = os::millis();
                s_io->send(bus::T_IMU, &m, 4, v, 12);
            }
            if (i % 10 == 0 && s_board.mon) air_frame(i / 10);
            usleep(5000);
        }
    }).detach();
    static Core2Port port;
    c1::attach(&port);
}
}  // namespace host

// ---------------------------------------------------------------- Core 2's screen
namespace disp {
static uint16_t s_back[320 * 240];
uint16_t *back() { return s_back; }
void flip(int y0, int y1) { memcpy(host::shown + y0 * 320, s_back + y0 * 320, (size_t)(y1 - y0) * 640); }
void show(const uint16_t *px, int y0, int y1, const uint16_t *) { memcpy(host::shown + y0 * 320, px + y0 * 320, (size_t)(y1 - y0) * 640); }
void let_go(const uint16_t *) {}
void light(int top, int low) { host::s_light[0] = top; c1::light(low); }
void lower(const uint16_t *px) { c1::blit_frame(px); }
static int s_vcom = 61;
int vcom() { return s_vcom; }
void vcom(int v) { if (v) s_vcom = v; }
std::string about() { return "a window"; }
}

// ---------------------------------------------------------------- a PNG, stored without packing
namespace host {
static uint32_t crc(const std::string &s)
{
    uint32_t c = ~0u;
    for (uint8_t b : s) { c ^= b; for (int i = 0; i < 8; i++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1))); }
    return ~c;
}
bool png(const std::string &path, const uint16_t *px, int w, int h, int k)
{
    std::string d;
    for (int y = 0; y < h * k; y++) {
        d += '\0';
        for (int x = 0; x < w * k; x++) { const uint16_t c = px[y / k * w + x / k]; d += (char)((c >> 11) * 255 / 31), d += (char)((c >> 5 & 63) * 255 / 63), d += (char)((c & 31) * 255 / 31); }
    }
    std::string z = "\x78\x01", o = "\x89PNG\r\n\x1a\n";
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < d.size(); i += 65535) {
        const size_t n = std::min<size_t>(65535, d.size() - i);
        const char hd[5] = {(char)(i + n == d.size()), (char)n, (char)(n >> 8), (char)~n, (char)(~n >> 8)};
        z.append(hd, 5), z.append(d, i, n);
    }
    for (uint8_t c : d) { a = (a + c) % 65521; b = (b + a) % 65521; }
    auto be = [](std::string &s, uint32_t v) { for (int i = 24; i >= 0; i -= 8) s += (char)(v >> i); };
    be(z, b << 16 | a);
    auto chunk = [&](const char *t, const std::string &body) { be(o, (uint32_t)body.size()); const std::string x = t + body; o += x; be(o, crc(x)); };
    std::string hd;
    be(hd, (uint32_t)(w * k)), be(hd, (uint32_t)(h * k));
    hd += "\x08\x02", hd += std::string(3, '\0');
    chunk("IHDR", hd), chunk("IDAT", z), chunk("IEND", "");
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return false;
    fwrite(o.data(), 1, o.size(), f);
    fclose(f);
    return true;
}
}
