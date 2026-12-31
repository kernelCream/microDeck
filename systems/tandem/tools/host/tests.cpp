// The checks. Each group runs in a process of its own (tests.sh runs them side by side):
//   unit     packets, filters, pcap files, targets, keys, the link's framing and the lower screen's encoding
//   card     files on the card over a wire that damages one byte in 5000
//   wire     Core 1's screen and Groove over the same
//   shell    commands as a user would type them
//   desk     every app opened, every tab of it, light and dark, every window shape
//   nav      from app to app, home and back, closing, the dock, the tour
//   maps     the Maps app: a city drawn, searched, walked; a damaged pack; the app itself (needs a pack: tests.sh)
//   microai  MicroAI: Gemini's stream and Markdown cut anywhere, chats kept, a pretend Gemini that's busy, silent, wrong; the app (tests.sh)
//   academy  the Academy: every course and lesson of a pack, its pictures; damaged packs; progress; the app itself (needs a pack: tests.sh)
//   rally    Rally: every stage driven by the robot; the clock, ghosts and records
//   rallyapp Rally in its window, played with keys and fingers
//   level    Level in its window: the deck laid this way and that
//   xray     X-Ray: its six pages, what Core 1 answers it, a frame spoilt on purpose, the pictures found in memory
//   monkey   random keys and fingers, for SECONDS (20)
#include "util.h"
#include "art.h"
#include "bus.h"
#include "capture.h"
#include "card.h"
#include "core1.h"
#include "dissect.h"
#include "fsops.h"
#include "host.h"
#include "io_service.h"
#include "init.h"
#include "jpeg.h"
#include "keys.h"
#include "os.h"
#include "port.h"
#include "scan.h"
#include "users.h"
#include "vfs.h"
#include "wm.h"
#include "wifi.h"
#include "academy/page.h"
#include "microai/ask.h"
#include "microai/page.h"
#include "cJSON.h"
#include "wifi.h"
#include "maps/draw.h"
#include "maps/find.h"
#include "maps/hike.h"
#include "rally_bot.h"
#include "level/level.h"
#include "fractal.h"
#include "rally/scene.h"
#include "../../shared/groove/groove.h"
#include "../../shared/groove/engine.h"
#include "../../shared/groove/service.h"
#include <arpa/inet.h>
#include <math.h>
#include <random>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#pragma GCC diagnostic ignored "-Wformat-zero-length"   // OK() without a message
static int s_bad, s_n;
static std::mt19937 rng(7);
#define OK(c, ...) do { s_n++; if (!(c)) { s_bad++; printf("  FAILED %s:%d  %s  ", __FILE__, __LINE__, #c); printf("" __VA_ARGS__); printf("\n"); fflush(stdout); } } while (0)
static bool until(int ms, const std::function<bool()> &f) { for (int i = 0; i < ms / 10; i++) { if (f()) return true; usleep(10000); } return f(); }

static size_t procs(std::string *zombies = nullptr)
{
    os::proc_lock();
    const auto v = os::pids();
    if (zombies) for (int p : v) if (os::Proc *q = os::find(p)) if (q->state == os::St::ZOMBIE) *zombies += " " + q->comm;
    os::proc_unlock();
    return v.size();
}

// ---------------------------------------------------------------- unit
static std::string bytes(const char *hex)
{
    std::string o;
    int hi = -1;
    for (; *hex; hex++) {
        const int v = *hex >= '0' && *hex <= '9' ? *hex - '0' : *hex >= 'a' && *hex <= 'f' ? *hex - 'a' + 10 : -1;
        if (v < 0) continue;
        if (hi < 0) hi = v; else o += (char)(hi << 4 | v), hi = -1;
    }
    return o;
}
static uint16_t sum16(const std::string &s) { uint32_t c = 0; for (size_t i = 0; i < s.size(); i += 2) c += (uint32_t)((uint8_t)s[i] << 8 | (i + 1 < s.size() ? (uint8_t)s[i + 1] : 0)); while (c >> 16) c = (c & 0xFFFF) + (c >> 16); return (uint16_t)~c; }
static std::string ip4(int proto, const char *from, const char *to, const std::string &pay)
{
    std::string h = bytes("4500 0000 1234 4000 40 00 0000");
    const size_t l = 20 + pay.size();
    h[2] = (char)(l >> 8), h[3] = (char)l, h[9] = (char)proto;
    const uint32_t a = inet_addr(from), b = inet_addr(to);
    h.append((const char *)&a, 4), h.append((const char *)&b, 4);
    const uint16_t c = sum16(h);
    h[10] = (char)(c >> 8), h[11] = (char)c;
    return bytes("ffffffffffff 24 0a c4 01 02 03 0800") + h + pay;
}
static std::string udp(int sp, int dp, const std::string &d) { std::string h = {(char)(sp >> 8), (char)sp, (char)(dp >> 8), (char)dp, (char)((d.size() + 8) >> 8), (char)(d.size() + 8), 0, 0}; return h + d; }
static std::string tcp(int sp, int dp, int flags, const std::string &d) { std::string h = {(char)(sp >> 8), (char)sp, (char)(dp >> 8), (char)dp, 0, 0, 0, 1, 0, 0, 0, 2, 0x50, (char)flags, 0x20, 0, 0, 0, 0, 0}; return h + d; }

struct Sample { std::string p; pkt::Link link; };
static std::vector<Sample> samples()
{
    std::vector<Sample> v;
    v.push_back({ip4(17, "192.168.1.5", "192.168.1.1", udp(50000, 53, bytes("1a2b 0100 0001 0000 0000 0000 07 6578616d706c65 03 6f7267 00 0001 0001"))), pkt::ETHERNET});
    v.push_back({ip4(17, "192.168.1.1", "192.168.1.5", udp(53, 50000, bytes("1a2b 8180 0001 0001 0000 0000 07 6578616d706c65 03 6f7267 00 0001 0001 c00c 0001 0001 0000 0e10 0004 5db8d822"))), pkt::ETHERNET});
    v.push_back({ip4(6, "10.0.0.2", "93.184.216.34", tcp(51000, 80, 0x18, "GET /index.html HTTP/1.1\r\nHost: example.org\r\n\r\n")), pkt::ETHERNET});
    v.push_back({ip4(6, "10.0.0.2", "10.0.0.9", tcp(51001, 443, 2, "")), pkt::ETHERNET});
    v.push_back({ip4(1, "10.0.0.2", "10.0.0.9", bytes("08 00 0000 0001 0002") + std::string(32, 'a')), pkt::ETHERNET});
    v.push_back({bytes("ffffffffffff 240ac4010203 0806 0001 0800 06 04 0001 240ac4010203 c0a80105 000000000000 c0a80101") + std::string(18, 0), pkt::ETHERNET});
    std::string b = bytes("80 00 0000 ffffffffffff 9c05d6102030 9c05d6102030 1000 0000000000000000 6400 1100 00 04 54657374 01 04 82848b96 03 01 06");
    v.push_back({b, pkt::WIFI});
    v.push_back({bytes("00 00 08 00 00 00 00 00") + b, pkt::WIFI_RADIOTAP});
    std::string dhcp = bytes("01 01 06 00 12345678 0000 0000") + std::string(16, 0) + bytes("240ac4010203") + std::string(202, 0) + bytes("63825363 350101 0c 04 6465636b ff");
    v.push_back({ip4(17, "0.0.0.0", "255.255.255.255", udp(68, 67, dhcp)), pkt::ETHERNET});
    return v;
}
static pkt::Info look(const Sample &s) { pkt::Info i; pkt::dissect(s.link, (const uint8_t *)s.p.data(), s.p.size(), s.p.size(), &i); return i; }

static void t_pictures()
{
    struct To { int rows = 0; uint64_t sum = 0; } to;
    const jpeg::Sink k = {320, 240, &to, [](void *c, int y, const uint8_t *p) { To *t = (To *)c; t->rows += y == t->rows; for (int i = 0; i < 960; i++) t->sum += p[i]; }};
    for (int i = 0; i < PICTURE_N; i++) {
        to = To();
        OK(jpeg::read(PICTURES[i].jpg, PICTURES[i].size, k) && to.rows == 240, "%s: %d rows", PICTURES[i].name, to.rows);
        const int mean = (int)(to.sum / (320 * 240 * 3));
        OK(mean > 30 && mean < 220, "%s: %d on average", PICTURES[i].name, mean);
    }
    // damaged or cut short: false or a wrong picture, never a crash
    std::vector<uint8_t> d(PICTURES[0].jpg, PICTURES[0].jpg + PICTURES[0].size);
    for (size_t n : {(size_t)0, (size_t)3, (size_t)100, (size_t)400, d.size() / 2}) { const std::vector<uint8_t> c(d.begin(), d.begin() + (long)n); OK(!jpeg::read(c.data(), n, k), "%zu bytes are enough", n); }
    uint32_t r = 7;
    for (int i = 0; i < 60; i++) { auto c = d; for (int j = 0; j < 4; j++) r = r * 1664525u + 1013904223u, c[(r >> 8) % (i < 30 ? 700 : c.size())] = (uint8_t)r; jpeg::read(c.data(), c.size(), k); }
    const std::string tz = getenv("TZ") ? getenv("TZ") : "";
    setenv("TZ", "UTC0", 1), tzset();
    OK(wm::clock_text(1800000000 + 6000) == "9:40 AM" && wm::clock_text(1800000000 + 6000, 'd') == "9:40", "%s", wm::clock_text(1800000000 + 6000).c_str());
    OK(wm::clock_text(5) == "--:--");
    OK(wm::day_text(1800006000) == "Friday, January 15" && wm::day_text(1800006000, true) == "Friday, January 15, 2027", "%s", wm::day_text(1800006000, true).c_str());
    cfg::set("clock.24h", 1);
    OK(wm::clock_text(1800006000) == "09:40" && wm::day_text(1800006000) == "Friday, 15 January", "%s", wm::day_text(1800006000).c_str());
    cfg::set("clock.24h", 0);
    setenv("TZ", tz.empty() ? "UTC0" : tz.c_str(), 1), tzset();
}
static void t_packets()
{
    const auto v = samples();
    std::vector<pkt::Info> in;
    for (auto &s : v) in.push_back(look(s));
    OK(in[0].kind == pkt::K_DNS && in[0].info.find("example.org") != std::string::npos, "%s", in[0].info.c_str());
    OK(in[1].kind == pkt::K_DNS && in[1].info.find("93.184.216.34") != std::string::npos, "%s", in[1].info.c_str());
    OK(in[2].kind == pkt::K_HTTP && in[2].info.find("GET /index.html") != std::string::npos, "%s", in[2].info.c_str());
    OK(in[3].kind == pkt::K_TCP && in[3].tflags == 2 && in[3].dport == 443);
    OK(in[4].kind == pkt::K_ICMP && in[4].src == "10.0.0.2");
    OK(in[5].kind == pkt::K_ARP && in[5].info.find("192.168.1.1") != std::string::npos, "%s", in[5].info.c_str());
    OK(in[6].beacon && in[6].ssid == "Test" && in[6].wifi_ch == 6 && in[7].beacon && in[7].ssid == "Test");
    OK(in[8].kind == pkt::K_DHCP, "%s", in[8].info.c_str());

    auto hits = [&](const char *f) { pkt::Filter x; std::string e, r; if (!x.compile(f, &e)) return "error: " + e; for (size_t i = 0; i < v.size(); i++) if (x.match(in[i], v[i].p.size())) r += (char)('0' + i); return r; };
    const std::pair<const char *, const char *> F[] = {
        {"", "012345678"}, {"port 53", "01"}, {"udp", "018"}, {"tcp and not port 80", "3"}, {"host 10.0.0.9", "34"}, {"src host 192.168.1.1", "1"}, {"net 192.168.1.0/24", "015"},
        {"arp or icmp", "45"}, {"dst port 443 or (udp and port 67)", "38"}, {"beacon", "67"}, {"tcp portrange 400-500", "3"}, {"dns", "01"}, {"http", "2"}, {"!(ip or arp)", "67"}, {"ether host 9c:05:d6:10:20:30", "67"}};
    for (auto &f : F) { const std::string h = hits(f.first); OK(h == f.second, "\"%s\" gave %s, not %s", f.first, h.c_str(), f.second); }
    for (const char *f : {"port", "host 1.2.3", "( tcp", "tcp and", "nonsense 5", "tcp )"}) { const std::string h = hits(f); OK(h.compare(0, 6, "error:") == 0, "\"%s\" was taken", f); }

    // whatever is in the air must not trip it: every length of every sample, damaged ones, and noise
    std::vector<pkt::Field> t;
    size_t n = 0;
    for (auto &s : v)
        for (size_t l = 0; l <= s.p.size(); l++) {
            std::vector<uint8_t> d(s.p.begin(), s.p.begin() + (long)l);   // its own block, so that a read past it is caught
            pkt::Info i;
            t.clear();
            pkt::dissect(s.link, d.data(), l, s.p.size(), &i, &t);
            for (auto &f : t) if (f.off < 0 || f.len < 0 || (size_t)(f.off + f.len) > s.p.size()) n++;
        }
    OK(n == 0, "%zu fields point outside their packet", n);
    for (int k = 0; k < 60000; k++) {
        const Sample &s = v[rng() % v.size()];
        std::vector<uint8_t> d(s.p.begin(), s.p.end());
        if (k % 8 == 0) { d.resize(rng() % 300); for (auto &x : d) x = (uint8_t)rng(); }
        else for (int m = 1 + (int)(rng() % 5); m-- && !d.empty();) d[rng() % d.size()] = (uint8_t)rng();
        pkt::Info i;
        t.clear();
        pkt::dissect(k % 3 ? s.link : (const pkt::Link[]){pkt::ETHERNET, pkt::WIFI, pkt::WIFI_RADIOTAP}[rng() % 3], d.data(), d.size(), d.size() + rng() % 50, &i, &t);
    }
}

static void t_pcap()
{
    const auto v = samples();
    std::string f = bytes("d4c3b2a1 0200 0400 00000000 00000000 ffff0000 01000000");
    int n = 0;
    for (auto &s : v) if (s.link == pkt::ETHERNET) {
        const uint32_t h[4] = {1767000000u + (uint32_t)n, 123456, (uint32_t)s.p.size(), (uint32_t)s.p.size()};
        f.append((const char *)h, 16), f += s.p, n++;
    }
    vfs::write_file("/tmp/a.pcap", f);
    cap::Capture c;
    std::string e, back;
    OK(c.load("/tmp/a.pcap", &e) == n, "%s", e.c_str());
    OK((int)(c.end() - c.first()) == n && c.link == pkt::ETHERNET);
    OK(c.save("/tmp/b.pcap") == n);
    vfs::read_file("/tmp/b.pcap", &back);
    OK(back.size() == f.size() && back.substr(24) == f.substr(24), "%zu and %zu bytes", back.size(), f.size());
    pkt::Filter only;
    only.compile("udp", &e);
    OK(c.save("/tmp/c.pcap", &only) == 3);
    for (size_t l : {0, 10, 24, 30, 45, 100}) { vfs::write_file("/tmp/cut.pcap", f.substr(0, l)); cap::Capture d; d.load("/tmp/cut.pcap", &e); }
    std::string junk = f;
    for (int i = 0; i < 300; i++) { junk = f; for (int m = 0; m < 6; m++) junk[24 + rng() % (junk.size() - 24)] = (char)rng(); vfs::write_file("/tmp/cut.pcap", junk); cap::Capture d; d.load("/tmp/cut.pcap", &e); }
}

static void t_targets()
{
    std::pair<uint32_t, uint32_t> t;
    std::string e;
    OK(scan::parse_target("192.168.1.0/24", &t, &e) && t.first == 0xC0A80101 && t.second == 254, "%x %u", t.first, t.second);
    OK(scan::parse_target("10.0.0.5-20", &t, &e) && t.first == 0x0A000005 && t.second == 16);
    OK(scan::parse_target("10.0.0.*", &t, &e) && t.second == 254);
    OK(scan::parse_target("10.0.0.7", &t, &e) && t.second == 1);
    for (const char *s : {"10.0.0.300", "10.0.0.5-2", "10.0.0.0/40"}) OK(!scan::parse_target(s, &t, &e), "%s was taken", s);
    std::vector<uint16_t> p;
    OK(scan::parse_ports("22,80,8000-8003", &p) && p == (std::vector<uint16_t>{22, 80, 8000, 8001, 8002, 8003}));
    OK(scan::parse_ports("-", &p) && p.size() == 65535);
    for (const char *s : {"0-70000", "a", "5-2", ""}) OK(!scan::parse_ports(s, &p), "%s was taken", s);
}

static void t_keys()
{
    Keyboard k;
    std::vector<Key> got;
    k.out = [&](const Key &e) { if (e.down) got.push_back(e); };
    uint32_t t = 1000;
    auto tap = [&](int raw) { k.key(raw, true, t += 30); k.key(raw, false, t += 30); };
    auto chord = [&](int m, int raw) { k.key(m, true, t += 30); tap(raw); k.key(m, false, t += 30); };
    const int FN = 28, SH = 29, CT = 42, OP = 43, AL = 44;
    tap(key_raw('a'));
    OK(got.size() == 1 && got[0].code == 'a' && got[0].ch == 'a' && !got[0].mods);
    got.clear(), chord(SH, key_raw('a'));
    OK(got.size() == 1 && got[0].ch == 'A' && got[0].mods == M_SHIFT);
    got.clear(), chord(FN, key_raw(';'));
    OK(got.size() == 1 && got[0].code == K_UP && !got[0].ch);
    got.clear(), chord(FN, key_raw('`'));
    OK(got.size() == 1 && got[0].code == K_ESC);
    got.clear(), tap(key_raw(';'));
    OK(got.size() == 1 && got[0].ch == ';' && got[0].nav == K_UP);
    got.clear(), chord(CT, key_raw('c'));
    OK(got.size() == 1 && got[0].mods == M_CTRL && key_bytes(got[0], false) == "\x03");
    // tapped first: one key gets it; tapped twice: it stays
    got.clear(), tap(SH), tap(key_raw('b')), tap(key_raw('b'));
    OK(got.size() == 2 && got[0].ch == 'B' && got[1].ch == 'b');
    got.clear(), tap(SH), tap(SH), tap(key_raw('b')), tap(key_raw('c')), tap(SH), tap(key_raw('d'));
    OK(got.size() == 3 && got[0].ch == 'B' && got[1].ch == 'C' && got[2].ch == 'd', "%zu", got.size());
    got.clear(), tap(OP);
    OK(got.size() == 1 && got[0].code == K_OPT_TAP);
    got.clear(), chord(AL, key_raw('2'));
    OK(got.size() == 1 && got[0].mods == M_ALT && got[0].code == '2');
    // held: it repeats, and stops
    got.clear(), k.key(key_raw('x'), true, t += 100);
    for (int i = 0; i < 100; i++) k.tick(t += 10);
    const size_t n = got.size();
    OK(n > 8 && n < 20, "%zu in a second", n);
    k.key(key_raw('x'), false, t += 10);
    for (int i = 0; i < 100; i++) k.tick(t += 10);
    OK(got.size() == n);
    // every printable character has a key, and that key types it
    for (int c = 32; c < 127; c++) {
        const int r = key_raw((char)c);
        OK(r >= 0, "no key types %c", c);
        got.clear();
        if (key_shifted((char)c)) chord(SH, r); else tap(r);
        OK(got.size() == 1 && got[0].ch == c, "%c gives %c", c, got.empty() ? '?' : got[0].ch);
    }
}

static void t_wire()
{
    // frames among noise: all of the whole ones come out, and nothing else
    uint8_t *rb = new uint8_t[bus::MAXP + 8], *b = new uint8_t[bus::MAXP + 8];
    bus::Reader in(rb);
    int sent = 0, got = 0, wrong = 0;
    std::string stream;
    for (int i = 0; i < 400; i++) {
        const size_t n = rng() % 5 ? rng() % 200 : rng() % (bus::MAXP + 1);
        for (size_t j = 0; j < n; j++) b[6 + j] = (uint8_t)(n * 7 + j);
        const size_t l = bus::seal(b, 9, (uint8_t)i, n);
        stream.append((const char *)b, l), sent++;
        if (i % 3 == 0) for (int j = (int)(rng() % 40); j--;) stream += (char)(rng() % 4 ? rng() : 0xA5);
    }
    for (size_t at = 0; at < stream.size();) {
        const size_t k = std::min<size_t>(1 + rng() % 700, stream.size() - at);
        in.feed((const uint8_t *)&stream[at], k, [&](uint8_t t, uint8_t, const uint8_t *p, size_t n) { got++; if (t != 9) wrong++; for (size_t j = 0; j < n; j++) if (p[j] != (uint8_t)(n * 7 + j)) { wrong++; break; } });
        at += k;
    }
    OK(wrong == 0 && got >= sent - 12, "%d of %d, %d wrong", got, sent, wrong);   // noise can pretend to be the start of a long one
    // the lower screen's pieces rebuild the picture
    std::vector<uint16_t> now(bus::LW * bus::LH), was(now.size()), there(now.size());
    size_t total = 0;
    for (int f = 0; f < 60; f++) {
        if (f % 7 == 0) for (auto &p : now) p = (uint16_t)(f * 77);
        for (int r = 0; r < 6; r++) {
            const int x = (int)(rng() % 240), y = (int)(rng() % 135), w = (int)(rng() % 100), h = (int)(rng() % 30), noisy = (int)(rng() % 2);
            const uint16_t c = (uint16_t)rng();
            for (int j = y; j < std::min(135, y + h); j++) for (int i = x; i < std::min(240, x + w); i++) now[(size_t)(j * 240 + i)] = noisy ? (uint16_t)rng() : c;
        }
        int y = 0;
        size_t n;
        bool whole[bus::LH];
        for (bool &w : whole) w = f == 0;
        while ((n = bus::encode(now.data(), was.data(), whole, &y, b, bus::BLIT_MAX))) {
            total += n;
            OK(bus::decode(b, n, [&](int x, int yy, int k, const uint8_t *px, uint16_t c) { for (int i = 0; i < k; i++) there[(size_t)(yy * 240 + x + i)] = px ? (uint16_t)(px[i * 2] | px[i * 2 + 1] << 8) : c; }));
        }
        OK(there == now, "frame %d", f);
    }
    for (int k = 0; k < 20000; k++) {   // damaged ones stay inside the screen
        const size_t n = rng() % 200;
        for (size_t i = 0; i < n; i++) b[i] = (uint8_t)rng();
        std::vector<uint8_t> d(b, b + n);
        bus::decode(d.data(), n, [&](int x, int y, int l, const uint8_t *px, uint16_t) { if (x < 0 || y < 0 || y >= 135 || x + l > 240 || (px && (size_t)(px - d.data()) + (size_t)l * 2 > n)) wrong++; });
    }
    OK(wrong == 0);
    delete[] rb, delete[] b;
}

// ---------------------------------------------------------------- loss
static void t_card()
{
    std::string big(180000, 0), back;
    for (auto &c : big) c = (char)rng();
    OK(card::mkdir("/t") == 0);
    int f = card::open("/t/big.bin", card::WR | card::CREAT | card::TRUNC);
    OK(f >= 0, "%d", f);
    size_t at = 0;
    while (at < big.size()) { const size_t k = std::min<size_t>(1 + rng() % 9000, big.size() - at); const long r = card::write(f, &big[at], k); OK(r == (long)k, "%ld", r); if (r <= 0) break; at += (size_t)r; }
    OK(card::close(f) == 0);
    f = card::open("/t/big.bin", card::RD);
    char b[7000];
    for (long k; (k = card::read(f, b, 1 + rng() % (rng() % 3 ? 200 : sizeof b))) > 0;) back.append(b, (size_t)k);
    OK(back == big, "%zu bytes back", back.size());
    for (int i = 0; i < 40; i++) { const long o = (long)(rng() % big.size()); card::seek(f, o, SEEK_SET); const long k = card::read(f, b, 100); OK(k == std::min<long>(100, (long)big.size() - o) && !memcmp(b, &big[(size_t)o], (size_t)k), "%ld at %ld", k, o); }
    // here and there, then on from there, in pieces of any size
    for (int i = 0; i < 60; i++) {
        long o = (long)(rng() % big.size());
        card::seek(f, o, SEEK_SET);
        for (int j = 0; j < 3; j++) {
            const size_t n = 1 + rng() % (rng() % 2 ? 40 : sizeof b);
            const long k = card::read(f, b, n);
            OK(k == std::min<long>((long)n, (long)big.size() - o) && !memcmp(b, &big[(size_t)o], (size_t)k), "%ld of %zu at %ld", k, n, o);
            o += k;
        }
    }
    // a small read after somebody wrote is not the old text
    int w = card::open("/t/log", card::RD | card::WR | card::CREAT);
    card::write(w, "one two", 7), card::seek(w, 0, SEEK_SET);
    OK(card::read(w, b, 3) == 3);
    int a = card::open("/t/log", card::WR | card::APPEND);
    OK(card::write(a, " three", 6) == 6 && card::close(a) == 0);
    long k = card::read(w, b, 100);
    OK(k == 10 && !memcmp(b, " two three", 10), "%ld", k);
    OK(card::ftruncate(w, 3) == 0); card::seek(w, 0, SEEK_SET);
    OK(card::read(w, b, 100) == 3);
    card::close(w), card::close(f);
    // asked twice is done once: making something that mustn't exist yet still works when the answer was lost
    int bad = 0;
    for (int i = 0; i < 150; i++) { const int h = card::open("/t/n" + std::to_string(i) + ".txt", card::WR | card::CREAT | card::EXCL); if (h < 0) bad++; else card::close(h); }
    OK(bad == 0, "%d couldn't be made", bad);
    std::vector<card::Entry> v;
    OK(card::list("/t", &v) == 0 && v.size() == 152, "%zu", v.size());
    card::Stat st;
    OK(card::stat("/t/big.bin", &st) == 0 && st.size == big.size() && !st.dir);
    OK(card::stat("/t", &st) == 0 && st.dir && card::stat("/t/none", &st) == -ENOENT);
    OK(card::rename("/t/log", "/t/n3.txt") == 0 && card::stat("/t/log", &st) == -ENOENT && card::stat("/t/n3.txt", &st) == 0 && st.size == 3);
    for (auto &e : v) card::unlink("/t/" + e.name);
    OK(card::rmdir("/t") == 0);
    // none left open
    int h[11], n = 0;
    for (int &x : h) { x = card::open("/hello.txt", card::WR | card::CREAT); n += x >= 0; }
    OK(n == 10 && h[10] == -EMFILE, "%d", n);
    for (int x : h) if (x >= 0) card::close(x);
}
static void t_screen()
{
    std::vector<uint16_t> px(240 * 135);
    for (int f = 0; f < 80; f++) {
        for (int r = 0; r < 4; r++) { const int y = (int)(rng() % 130); for (int i = 0; i < 1000; i++) px[(size_t)(y * 240 + i)] = (uint16_t)(rng() % 3 ? f * 99 : rng()); }
        disp::lower(px.data());
    }
    const bool good = until(4000, [&] { if (c1::blit_lost()) disp::lower(px.data()); return !memcmp(host::lower(), px.data(), px.size() * 2); });
    OK(good);
}
static void t_groove()
{
    std::mutex mx;
    int sums = 0, hello = 0, steps = 0;
    OK(c1::groove_listen([&](uint8_t t, const uint8_t *, size_t) { std::lock_guard<std::mutex> lk(mx); sums += t == GV_SUM; hello += t == GV_HELLO; steps += t == GV_PLAY; }) == 0);
    usleep(300000);
    const uint8_t style = 0, go = QM_STUDIO, play = 0;
    c1::groove_send(GV_Q_GO, &go, 1), c1::groove_send(GV_NEWSONG, &style, 1), usleep(200000), c1::groove_send(GV_TRANSPORT, &play, 1);
    sleep(3);
    OK(c1::groove_listen(nullptr) == 0);
    OK(sums >= 2 && hello >= 1 && steps > 8, "%d sums, %d hellos, %d steps", sums, hello, steps);
    // what it played wasn't silence, and wasn't noise at full scale either
    if (const char *w = getenv("GROOVE_WAV")) {
        FILE *f = fopen(w, "rb");
        double e = 0;
        int n = 0, clip = 0;
        int16_t s[512];
        if (f) { fseek(f, 44, SEEK_SET); while (size_t k = fread(s, 2, 512, f)) for (size_t i = 0; i < k; i++) e += (double)s[i] * s[i], n++, clip += abs(s[i]) > 32700; fclose(f); }
        const double rms = n ? sqrt(e / n) : 0;
        OK(rms > 300 && rms < 16000 && clip < n / 200, "rms %.0f, %d of %d at the limit", rms, clip, n);
    }
}

// ---------------------------------------------------------------- shell
static int sh(const std::string &cmd, std::string *out, const char *user = "deck")
{
    auto o = std::make_shared<os::MemFile>();
    o->writable = true, o->oflags = os::RDWR;
    users::User u;
    users::by_name(user, &u);
    const int pid = os::spawn("bash", "bash -c", 48 * 1024, 0, [cmd] {
        std::string c = cmd;
        char a[] = "bash", b[] = "-c", *v[] = {a, b, &c[0], nullptr};
        return os::find_cmd("bash")->fn(3, v);
    }, [&](os::Proc *p) { users::become(p, u, true); p->fd[1] = p->fd[2] = o; p->cwd = u.home; });
    os::WaitResult r;
    while (os::wait(pid, &r) == -EINTR) {}
    if (out) *out = o->data;
    return r.status;
}
static void t_shell()
{
    const struct { const char *cmd, *want; } T[] = {   // want: the whole output, or "~part of it"
        {"echo $((6*7)) ${HOME}", "42 /home/deck\n"},
        {"whoami; hostname", "deck\nmicrodeck\n"},
        {"for i in 1 2 3; do echo -n $i; done; echo", "123\n"},
        {"printf 'b\\na\\nc\\n' | sort | head -2 | tr a-z A-Z", "A\nB\n"},
        {"x=hello; echo ${x^^} ${#x} ${x/l/L}", "HELLO 5 heLlo\n"},
        {"cd /tmp; mkdir -p d/e; echo hi > d/e/f; cp -r d d2; cat d2/e/f; rm -r d d2; ls d 2>/dev/null; echo $?", "~hi\n"},
        {"seq 5 | awk '{s+=$1} END {print s}'", "15\n"},
        {"echo 'one two' | sed 's/two/2/' | grep -c one", "1\n"},
        {"touch /etc/x", "~ermission denied"},
        {"sudo id -u", "0\n"},
        {"cat /etc/shadow", "~ermission denied"},
        {"uname -s; uname -n", "~microdeck"},
        {"cat /proc/cpuinfo | grep -i -c processor", "2\n"},
        {"echo 'it'\"'\"'s' > \"/tmp/it's here\"; cat \"/tmp/it's here\"", "it's\n"},
        {"false || echo no; true && echo yes", "no\nyes\n"},
        {"(sleep 0.2; echo late) & wait; echo done", "~late\ndone\n"},
        {"timeout 1 sleep 5; echo $?", "~124\n"},
        {"ls /mnt/sd | head -20 > /dev/null; echo $?", "0\n"},
        {"echo abc | sha256sum | cut -c1-8", "edeaaff3\n"},
        {"nosuchthing", "~not found"},
        {"nmap --version", "~Tandem"},
        {"nmcli -t radio wifi", "~enabled"},
        {"tcpdump --help", "~tcpdump"},
        {"ps | grep -c bash", "~1"},
        {"f() { local a=$1; echo $((a*2)); }; f 21", "42\n"},
        {"a=(x y z); echo ${a[1]} ${#a[@]}", "y 3\n"},
        {"case foo.txt in *.txt) echo text;; *) echo other;; esac", "text\n"},
        {"echo {1..5} | wc -w", "~5"},
        {"date +%Y | grep -c 20", "1\n"},
        {"df -h /mnt/sd | tail -1", "~/mnt/sd"},
        {"cat <<X\n$((1+1))\nX", "2\n"},
        {"ping -c 1 127.0.0.1 | grep -c '1 received'", "~"},
    };
    std::vector<const char *> cmds;
    for (auto &t : T) {
        std::string o;
        sh(t.cmd, &o);
        const bool good = t.want[0] == '~' ? o.find(t.want + 1) != std::string::npos : o == t.want;
        OK(good, "%s\n    gave: %s", t.cmd, o.c_str());
    }
    // every command survives being asked for help and being given nonsense
    int n = 0;
    for (const os::Cmd *c = os::first_cmd(); c; c = c->next) {
        const std::string nm = c->name;
        if (nm == "reboot" || nm == "poweroff" || nm == "halt" || nm == "shutdown" || nm == "[" || nm == "yes" || nm == "init" || nm == "login" || nm == "exit") continue;
        n++;
        sh("timeout 2 " + nm + " --help < /dev/null", nullptr);
        sh("timeout 2 " + nm + " --no-such-option /nowhere < /dev/null", nullptr);
    }
    OK(n > 150, "%d commands", n);
    // capture through the command line
    std::string o;
    sh("sudo tcpdump -i mon0 -c 10 -w /tmp/air.pcap 2>&1; tcpdump -r /tmp/air.pcap 2>/dev/null | wc -l", &o);
    OK(o.find("10") != std::string::npos, "%s", o.c_str());
    sh("timeout 5 sudo airscan 2>&1 | head -20", &o);
    OK(o.find("Harbour") != std::string::npos, "%s", o.c_str());
    // whole folders
    sh("mkdir -p ~/a/b/c; echo 1 > ~/a/x; echo 22 > ~/a/b/y; echo 333 > ~/a/b/c/z; mkdir ~/to", nullptr);
    users::User u;
    users::by_name("deck", &u);
    const int pid = os::spawn("t", "t", 16384, 0, [] {
        auto j = file_job(FileJob::COPY, {"/home/deck/a"}, "/home/deck/to");
        for (int i = 0; i < 500 && !j->done; i++) os::sleep_ms(10);
        if (!j->done || !j->error().empty()) return 1;
        j = file_job(FileJob::MOVE, {"/home/deck/a"}, "/mnt/sd");
        for (int i = 0; i < 500 && !j->done; i++) os::sleep_ms(10);
        if (!j->done || !j->error().empty()) return 2;
        j = file_job(FileJob::DELETE, {"/home/deck/to/a"});
        for (int i = 0; i < 500 && !j->done; i++) os::sleep_ms(10);
        return !j->done || !j->error().empty() ? 3 : 0;
    }, [&](os::Proc *p) { users::become(p, u, true); });
    os::WaitResult r;
    os::wait(pid, &r);
    OK(r.status == 0, "step %d", r.status);
    sh("cat /mnt/sd/a/b/c/z; ls ~/to | wc -l; ls ~/a 2>&1", &o);
    OK(o.find("333") == 0 && o.find("No such") != std::string::npos, "%s", o.c_str());
}

// ---------------------------------------------------------------- the desktop
// Esc: one press where nothing is typed; while something is, a character when let go, home when held, and always before what's pressed after it
// ---------------------------------------------------------------- python
struct Term {   // a window on the terminal, without the window
    std::mutex mx;
    std::string out;
    os::TtyP tty;
    int pid;
    Term(const char *user = "deck")
    {
        tty = os::tty_new([this](const char *s, size_t n) { std::lock_guard<std::mutex> lk(mx); out.append(s, n); });
        os::tty_set_winsize(30, 100, tty);
        users::User u;
        users::by_name(user, &u);
        pid = os::spawn("bash", "bash", 48 * 1024, 0, [] { char a[] = "bash", *v[] = {a, nullptr}; return os::find_cmd("bash")->fn(1, v); }, [&](os::Proc *p) {
            users::become(p, u, true);
            p->sid = p->pid, p->ctty = tty, p->cwd = u.home, tty->fg = p->pid;
            p->fd[0] = p->fd[1] = p->fd[2] = os::tty_file(tty);
        });
    }
    ~Term() { if (tty) os::tty_hangup(tty); os::WaitResult r; until(3000, [&] { return os::wait(pid, &r, true) != 0; }); }
    void type(const std::string &s) { { std::lock_guard<std::mutex> lk(mx); out.clear(); } os::tty_input(s.data(), s.size(), tty); }
    bool sees(const char *what, int ms = 4000) { return until(ms, [&] { std::lock_guard<std::mutex> lk(mx); return out.find(what) != std::string::npos; }); }
    std::string all() { std::lock_guard<std::mutex> lk(mx); return out; }
};
// ---------------------------------------------------------------- ssh: against real OpenSSH servers (tests.sh starts them)
static std::string ssh_cmd(const std::string &c)   // @P1..9 the servers' ports, @ME who one is there, @D the folder made for them
{
    std::string o;
    const int p = atoi(getenv("SSH_PORT"));
    for (size_t i = 0; i < c.size(); i++) {
        if (c.compare(i, 3, "@ME") == 0) o += getenv("SSH_ME"), i += 2;
        else if (c.compare(i, 2, "@P") == 0) o += std::to_string(p + c[i + 2] - '1'), i += 2;
        else if (c.compare(i, 2, "@D") == 0) o += getenv("SSH_DIR"), i += 1;
        else o += c[i];
    }
    return o;
}
static int comms(const char *n) { int k = 0; os::proc_lock(); for (int p : os::pids()) if (os::Proc *q = os::find(p)) k += q->comm == n && q->state != os::St::ZOMBIE; os::proc_unlock(); return k; }
static void t_ssh()
{
    if (!getenv("SSH_PORT")) { OK(false, "tests.sh starts the servers"); return; }
    std::string o;
    auto run = [&](const std::string &c) { o.clear(); return sh(ssh_cmd(c), &o); };
    auto has = [&](const std::string &t) { return o.find(t) != std::string::npos; };
    run("mkdir -p ~/.ssh; cp /mnt/sd/ssh/ed25519* /mnt/sd/ssh/ecdsa* /mnt/sd/ssh/rsa* /mnt/sd/ssh/pem* /mnt/sd/ssh/stranger* ~/.ssh/; chmod 600 ~/.ssh/*;"
        "printf 'Host pc\n HostName 127.0.0.1\n Port @P1\nHost p2\n Port @P2\nHost p3\n Port @P3\nHost p4\n Port @P4\nHost p5\n Port @P5\nHost p6\n Port @P6\nHost p7\n Port @P7\nHost p8\n Port @P8\n"
        "Host pc p?\n HostName 127.0.0.1\n User @ME\n IdentityFile ~/.ssh/ed25519\n StrictHostKeyChecking accept-new\n' > ~/.ssh/config");
    static const struct { const char *cmd, *want; } T[] = {
        {"ssh pc 'echo hi; exit 7' 2>/dev/null; echo $?", "hi\n7\n"},
        {"ssh pc 'echo hi; echo no >&2' 2>/dev/null", "hi\n"},
        {"ssh pc 'echo hi; echo no >&2' 2>&1 >/dev/null", "no\n"},
        {"seq 5 | ssh pc 'cat | wc -l'", "5\n"},
        {"ssh -n pc 'cat; echo done'", "done\n"},
        {"ssh pc 'kill -9 $$'; echo $?", "137\n"},
        {"ssh pc 'printf \"\\000\\001\\377\"' | od -An -tx1", " 00 01 ff\n"},
        {"ssh pc cat @D/files/big | sha256sum; sha256sum < /mnt/sd/ssh/files/big", "="},
        {"ssh pc sha256sum < /mnt/sd/ssh/files/big; sha256sum < /mnt/sd/ssh/files/big", "="},
        {"ssh ssh://@ME@127.0.0.1:@P1 -i ~/.ssh/rsa echo url", "url\n"},
        {"ssh -p @P1 -l @ME -i ~/.ssh/ecdsa 127.0.0.1 echo ecdsa", "ecdsa\n"},
        {"ssh -p @P1 -l @ME -i ~/.ssh/pem 127.0.0.1 echo pem", "pem\n"},
        // every kind of handshake and cipher, there and back
        {"ssh p2 cat @D/files/big 2>/dev/null | sha256sum; sha256sum < /mnt/sd/ssh/files/big", "="},   // with new keys every 300 KB
        {"ssh p2 sha256sum < /mnt/sd/ssh/files/big; sha256sum < /mnt/sd/ssh/files/big", "="},
        {"ssh p3 cat @D/files/big 2>/dev/null | sha256sum; sha256sum < /mnt/sd/ssh/files/big", "="},
        {"ssh p4 cat @D/files/big 2>/dev/null | sha256sum; sha256sum < /mnt/sd/ssh/files/big", "="},
        {"ssh p5 cat @D/files/big 2>/dev/null | sha256sum; sha256sum < /mnt/sd/ssh/files/big", "="},
        {"ssh p6 cat @D/files/big 2>/dev/null | sha256sum; sha256sum < /mnt/sd/ssh/files/big", "="},
        {"ssh p6 sha256sum < /mnt/sd/ssh/files/big; sha256sum < /mnt/sd/ssh/files/big", "="},
        {"for c in aes128-gcm@openssh.com aes256-gcm@openssh.com aes128-ctr aes192-ctr aes256-ctr chacha20-poly1305@openssh.com; do ssh -v -c $c pc true; done 2>&1 | grep -o 'cipher: [^ ]*' | tr '\\n' ' '", "cipher: aes128-gcm@openssh.com cipher: aes256-gcm@openssh.com cipher: aes128-ctr cipher: aes192-ctr cipher: aes256-ctr cipher: chacha20-poly1305@openssh.com "},
        {"ssh -c rot13 pc true; echo $?", "Unknown cipher type 'rot13'\n255\n"},
        // what goes wrong
        {"ssh -o BatchMode=yes -o IdentitiesOnly=yes -p @P1 -i ~/.ssh/stranger @ME@127.0.0.1 true; echo $?", "~Permission denied (publickey).\n255\n"},
        {"ssh -p 1 127.0.0.1; echo $?", "ssh: connect to host 127.0.0.1 port 1: Connection refused\n255\n"},
        {"ssh -o StrictHostKeyChecking=yes -p @P1 -o UserKnownHostsFile=/tmp/none @ME@127.0.0.1; echo $?", "~Host key verification failed.\n255\n"},
        {"grep ':@P2 ' ~/.ssh/known_hosts | sed 's/:@P2 /:@P1 /' > /tmp/kh; ssh -o UserKnownHostsFile=/tmp/kh pc echo got in; echo $?", "~HAS CHANGED"},
        {"ssh -o UserKnownHostsFile=/tmp/kh pc echo got in 2>/dev/null; echo $?", "255\n"},
        {"ssh-keygen -R '[127.0.0.1]:@P1' -f /tmp/kh >/dev/null; ssh -o UserKnownHostsFile=/tmp/kh pc echo got in 2>/dev/null", "got in\n"},
        // scp and sftp
        {"rm -rf /tmp/w; mkdir /tmp/w; cd /tmp/w; scp -q pc:@D/files/big . && cmp big /mnt/sd/ssh/files/big && echo same", "same\n"},
        {"cd /tmp/w; scp -q big pc:@D/up && cmp /mnt/sd/ssh/up big && echo same", "same\n"},
        {"cd /tmp/w; scp -q big p2:@D/up2 && cmp /mnt/sd/ssh/up2 big && echo same", "same\n"},
        {"cd /tmp/w; scp -qr pc:@D/files . ; cat files/deep/er/it 'files/two words.txt'; wc -c < files/empty", "deep\na b\n0\n"},
        {"cd /tmp/w; scp -qr files pc:@D/back; sums() { (cd $1; find . -type f | sort | xargs -d '\\n' sha256sum); }; sums files > /tmp/s1; sums /mnt/sd/ssh/back > /tmp/s2; wc -l < /tmp/s1; cmp /tmp/s1 /tmp/s2 && echo same", "5\nsame\n"},
        {"cd /tmp/w; mkdir g; scp -q 'pc:@D/files/*o*' g; ls g", "two words.txt\n"},
        {"cd /tmp/w; scp pc:@D/files/none . ; echo $?", "~No such file or directory\n1\n"},
        {"cd /tmp/w; scp pc:@D/files . ; echo $?", "~not a regular file\n1\n"},
        {"cd /tmp/w; printf 'cd @D/files\nget \"two words.txt\" tw\nmkdir new\nput tw new/x\nrename new/x new/y\nls new\nrm new/y\nrmdir new\nbye\n' | sftp pc | tail -2; cat tw", "~a b\n"},
        {"cd /tmp/w; printf 'cd /nowhere\nls\n' > b; sftp -b b pc; echo $?", "~No such file"},
        // -L: a way through to a third place
        {"cd /tmp/w; echo secret page > page; (timeout 6 python -m http.server @P9 -b 127.0.0.1 2>/dev/null) & sleep 1; timeout 4 ssh -N -L 18080:127.0.0.1:@P9 pc & sleep 1.5; curl -s http://127.0.0.1:18080/page; curl -s http://127.0.0.1:18080/big | cmp - /tmp/w/big && echo same; wait", "~secret page\nsame\n"},
        {"(for i in 1 2 3; do ssh pc \"sleep .3; echo $i\" & done; wait) | sort | tr -d '\\n'", "123"},   // side by side
        {"timeout 2 ssh pc sleep 30; echo $?", "~124\n"},
        {"ssh p6 'echo in; sleep 1; kill -9 $PPID; sleep 5'; echo $?", "~255\n"},   // the server goes away in the middle
    };
    for (auto &t : T) {
        run(t.cmd);
        const std::string want = ssh_cmd(t.want);
        bool ok = want[0] == '~' ? has(want.substr(1)) : o == want;
        if (want == "=") { const size_t n = o.find('\n'); ok = n != std::string::npos && n > 5 && o.substr(0, n + 1) == o.substr(n + 1); }   // two lines that must be the same
        OK(ok, "%s\n    gave: %s", ssh_cmd(t.cmd).c_str(), o.substr(0, 600).c_str());
    }
    OK(until(4000, [&] { return !comms("ssh") && !comms("scp"); }), "%d still run", comms("ssh"));
    // ssh-copy-id writes into the home folder there: only if that's the one made for this
    run("ssh pc 'echo $HOME'");
    const bool own = o == ssh_cmd("@D/home\n");
    OK(own, "the server's home is %s", o.c_str());
    if (own) {
        run("ssh-copy-id -i ~/.ssh/ed25519 pc; ssh-copy-id -i ~/.ssh/ed25519 pc; cut -d' ' -f1,2 /mnt/sd/ssh/home/.ssh/authorized_keys | diff - <(cut -d' ' -f1,2 ~/.ssh/ed25519.pub) && echo same");
        OK(has("Your key is on") && has("has your key already") && has("same\n"), "%s", o.c_str());
    }
    {   // a shell in a window
        Term t;
        OK(t.sees("$ "), "%s", t.all().c_str());
        t.type(ssh_cmd("ssh -p @P1 -i ~/.ssh/ed25519_p -o UserKnownHostsFile=/tmp/kh2 @ME@127.0.0.1\r"));
        OK(t.sees("(yes/no/[fingerprint])? "), "%s", t.all().c_str());
        t.type("maybe\r"); OK(t.sees("Please type"), "%s", t.all().c_str());
        t.type("yes\r"); OK(t.sees("Enter passphrase for key"), "%s", t.all().c_str());
        t.type("wrong\r"); usleep(500000);
        t.type("secret 1\r"); OK(t.sees("$ ", 8000) && t.all().find("secret") == std::string::npos, "%s", t.all().c_str());
        t.type("PS1='there> '; stty size; echo $TERM\r"); OK(t.sees("xterm-256color") && t.sees("there> "), "%s", t.all().c_str());
        os::tty_set_winsize(20, 53, t.tty); usleep(300000);
        t.type("stty size\r"); OK(t.sees("20 53"), "%s", t.all().c_str());
        t.type("sleep 60\r"); usleep(300000); t.type("\x03"); OK(t.sees("^C") && t.sees("there> "), "^C goes there: %s", t.all().c_str());
        t.type("yes\r"); usleep(500000); t.type("\x03"); usleep(500000); t.type("echo sti''ll\r"); OK(t.sees("still", 6000), "a flood, stopped");
        t.type("exit 3\r"); OK(t.sees("Connection to 127.0.0.1 closed.") && t.sees("$ "), "%s", t.all().c_str());
        t.type("ssh pc\r"); usleep(900000); t.type("\r"); usleep(200000); t.type("~."); OK(t.sees("Connection to 127.0.0.1 closed.") && t.sees("$ "), "%s", t.all().c_str());
        t.type("ssh pc\r"); usleep(900000);
    }
    OK(until(4000, [&] { return !comms("ssh"); }), "the window's gone, ssh isn't");
    if (getenv("SSH_ASKS")) {
        Term t;
        t.sees("$ ");
        t.type("ssh ada@p7\r"); OK(t.sees("ada@127.0.0.1's password: ", 8000), "%s", t.all().c_str());
        t.type("no\r"); OK(t.sees("Permission denied, please try again.") && t.sees("password: "), "%s", t.all().c_str());
        t.type("Pa ss\xc3\xa9\r"); OK(t.sees("welcome to the server", 8000) && t.sees("$ ") && t.all().find("Pa ss") == std::string::npos, "%s", t.all().c_str());
        t.type("ssh ada@p8\r"); OK(t.sees("(ada@127.0.0.1) Password: ", 8000), "%s", t.all().c_str());
        t.type("pw\r"); OK(t.sees("Code: "), "%s", t.all().c_str());
        t.type("123456\r"); OK(t.sees("welcome to the server", 8000), "%s", t.all().c_str());
    }
}

static int pythons() { int n = 0; os::proc_lock(); for (int p : os::pids()) if (os::Proc *q = os::find(p)) n += q->comm == "python" && q->state != os::St::ZOMBIE; os::proc_unlock(); return n; }
static void t_python()
{
    const size_t room = port::mem_free();
    // the same scripts ran in CPython: both must have said the same (tests.sh)
    std::vector<std::string> names;
    vfs::list("/mnt/sd/py", names);
    std::vector<std::string> bad;
    int scripts = 0, lines = 0;
    std::vector<std::string> todo;
    for (auto &n : names) if (n.size() > 3 && n.substr(n.size() - 3) == ".py") todo.push_back(n);
    for (size_t at = 0; at < todo.size(); at += 2) {   // two at a time: that's the memory there is
        const size_t end = std::min(at + 2, todo.size());
        std::string cmd;
        for (size_t i = at; i < end; i++) cmd += "(mkdir -p /tmp/py-" + todo[i] + "; cd /tmp/py-" + todo[i] + "; python /mnt/sd/py/" + todo[i] + " one 'two 2' >/mnt/sd/py/" + todo[i] + ".got 2>/mnt/sd/py/" + todo[i] + ".err; echo \"[$?]\" >>/mnt/sd/py/" + todo[i] + ".got) & ";
        sh(cmd + "wait", nullptr);
        for (size_t i = at; i < end; i++) {
            const std::string n = todo[i];
            std::string got, want, line;
            vfs::read_file("/mnt/sd/py/" + n + ".got", &got), vfs::read_file("/mnt/sd/py/" + n + ".want", &want);
            auto cut = [](const std::string &t) { std::vector<std::string> v; size_t p = 0, e; while ((e = t.find('\n', p)) != std::string::npos) v.push_back(t.substr(p, e - p)), p = e + 1; return v; };
            const auto a = cut(got), b = cut(want);
            scripts++, lines += (int)b.size();
            if (b.size() < 5) bad.push_back(n + ": CPython's answer is missing");
            for (size_t k = 0; k < std::max(a.size(), b.size()); k++) if ((k < a.size() ? a[k] : "") != (k < b.size() ? b[k] : "")) { bad.push_back(n + " line " + std::to_string(k + 1) + "\n    here   " + (k < a.size() ? a[k] : "") + "\n    there  " + (k < b.size() ? b[k] : "")); break; }
        }
    }
    OK(scripts >= 6, "%d", scripts);
    for (auto &b : bad) OK(false, "%s", b.c_str());
    printf("python: %d scripts, %d lines as CPython has them\n", scripts, lines);

    const struct { const char *cmd, *want; } T[] = {
        {"python -c 'print(6*7)'", "42\n"},
        {"echo 'print(1+1)' | python", "2\n"},
        {"echo 'x=1' | python - a b; echo $?", "0\n"},
        {"python -c 'import sys; print(sys.argv)' a 'b c'", "['-c', 'a', 'b c']\n"},
        {"python -c 'import sys; sys.exit(3)'; echo $?", "3\n"},
        {"python -c 'import sys; sys.exit(\"no\")'; echo $?", "no\n1\n"},
        {"python -c '1/0' 2>&1 | tail -1", "ZeroDivisionError: division by zero\n"},
        {"python -c '1/0' 2>/dev/null; echo $?", "1\n"},
        {"python nosuch.py; echo $?", "~can't open file 'nosuch.py': [Errno 2] No such file or directory\n2\n"},
        {"python -c 'for i in range(100000): print(i)' 2>/dev/null | head -1", "0\n"},
        {"seq 3 | python -c 'import sys; print(sum(int(x) for x in sys.stdin))'", "6\n"},
        {"printf 'a\\nb\\n' | python -c 'print(input(), input(\"? \"))'", "? a b\n"},
        {"python -c 'input()' < /dev/null 2>&1 | tail -1", "EOFError: \n"},
        {"printf '#!/usr/bin/env python3\\nprint(\"ran\")\\n' > /tmp/x.py; chmod +x /tmp/x.py; /tmp/x.py; cd /tmp; ./x.py", "ran\nran\n"},
        {"mkdir -p ~/python; echo 'A = 5' > ~/python/mine.py; cd /tmp; python -c 'import mine; print(mine.A)'", "5\n"},
        {"mkdir -p /tmp/k; cd /tmp/k; echo 'import other; print(other.B, __name__)' > a.py; echo 'B = 6' > other.py; cd /; python /tmp/k/a.py", "6 __main__\n"},
        {"timeout 1 python -c 'while True: pass'; echo $?", "~124\n"},
        {"timeout 1 python -c 'import time; time.sleep(9)'; echo $?", "~124\n"},
        {"python -c 'x = []\nwhile True: x.append(bytearray(50000))' 2>&1 | tail -1 | cut -c1-11", "MemoryError\n"},
        {"python -c 'def f(): f()\nf()' 2>&1 | tail -1 | cut -c1-14", "RecursionError\n"},
        {"timeout 1 python -c 'import re; re.match(\"(a*)*b\", \"a\" * 200)'; echo $?", "~124\n"},   // it would take for ever
        {"python -V", "~Python 3"},
        {"python -m platform > /dev/null; echo $?", "0\n"},
        {"python -c 'import os; os.kill(os.getpid(), 9)'; echo $?", "~137\n"},
        {"python -c 'open(\"/etc/shadow\")' 2>&1 | tail -1", "PermissionError: [Errno 13] Permission denied: '/etc/shadow'\n"},
        {"python -c 'import deck, _tandem; print(deck.battery() is not None)'", "~True"},
    };
    for (auto &t : T) {
        std::string o;
        sh(t.cmd, &o);
        OK(t.want[0] == '~' ? o.find(t.want + 1) != std::string::npos : o == t.want, "%s\n    gave: %s", t.cmd, o.c_str());
    }
    {   // SnakeByte's lessons: they run here, and their own checks agree
        std::string o;
        sh("python -c 'import sys; sys.path.insert(0, \"/mnt/sd\"); import snakebyte_check' 2>&1", &o);
        OK(o.find(" steps, 0 bad\n") != std::string::npos && o.find("checked 1") == 0, "%s", o.c_str());
    }
    OK(until(3000, [&] { return !pythons(); }), "%d still run", pythons());

    {   // the prompt
        Term t;
        OK(t.sees("$ "), "%s", t.all().c_str());
        // a command that fills the row exactly: on to the next row first, and only then is the rest cleared
        t.type(": " + std::string(80, 'x')); t.sees("xxxx", 500); usleep(200000);   // "deck@microdeck:~$ " is 18, the window 100
        OK(t.all().find("x \r\033[J") != std::string::npos, "%s", t.all().c_str());
        t.type("\x15"); usleep(100000);
        t.type("python\r"); OK(t.sees(">>> "), "%s", t.all().c_str());
        t.type("2**70\r"); OK(t.sees("1180591620717411303424\r\n>>> "), "%s", t.all().c_str());
        t.type("for i in range(3):\r"); OK(t.sees("... "), "%s", t.all().c_str());
        t.type("print('n', i)\r\r"); OK(t.sees("n 2\r\n>>> ") || t.sees("n 2", 500), "%s", t.all().c_str());
        t.type("\r"); t.sees(">>> ");
        t.type("1/0\r"); OK(t.sees("ZeroDivisionError") && t.sees(">>> "), "%s", t.all().c_str());
        t.type("while True: pass\r\r"); usleep(400000);
        t.type("\x03"); OK(t.sees("KeyboardInterrupt") && t.sees(">>> "), "Ctrl+C in a loop: %s", t.all().c_str());
        t.type("import time; time.sleep(60)\r"); usleep(400000);
        t.type("\x03"); OK(t.sees("KeyboardInterrupt") && t.sees(">>> "), "Ctrl+C asleep: %s", t.all().c_str());
        t.type("import subprocess; subprocess.run(['sleep', '60'])\r"); usleep(600000);
        t.type("\x03"); OK(t.sees("KeyboardInterrupt") && t.sees(">>> "), "Ctrl+C in a program: %s", t.all().c_str());
        t.type("prnt\r"); OK(t.sees("isn't defined") && t.sees("know that name") && t.sees(">>> "), "in plain words: %s", t.all().c_str());
        t.type("import deck; deck.key(.2), deck.key()\r"); usleep(500000);
        t.type("\x1b[A"); OK(t.sees("(None, 'UP')"), "%s", t.all().c_str());
        t.type("deck.key()\r"); usleep(300000);
        t.type("\x03"); OK(t.sees("KeyboardInterrupt") && t.sees(">>> "), "Ctrl+C in key(): %s", t.all().c_str());
        t.type("half a li\x03"); OK(t.sees(">>> "), "%s", t.all().c_str());
        t.type("x = input('name? ')\r"); OK(t.sees("name? "), "%s", t.all().c_str());
        t.type("Ada\r"); OK(t.sees(">>> "), "%s", t.all().c_str());
        t.type("x[::-1]\r"); OK(t.sees("'adA'"), "%s", t.all().c_str());
        t.type("impor\t"); OK(t.sees("import"), "Tab: %s", t.all().c_str());
        t.type("\x03"); t.sees(">>> ");
        t.type("\x1b[A\x1b[A\x03"); OK(t.sees(">>> "));
        t.type("\x04"); OK(t.sees("$ "), "Ctrl+D: %s", t.all().c_str());
        t.type("learn 5.1\r"); OK(t.sees("5.1  for loops") && t.sees("Enter runs it"), "%s", t.all().c_str());
        t.type("\r"); OK(t.sees("E 69"), "%s", t.all().c_str());
        t.type("\r"); OK(t.sees("Try it:") && t.sees(">>> "), "%s", t.all().c_str());
        t.type("for i in range(1, 11):\rprint(i)\r\r"); OK(t.sees("Right.") && t.sees("range(3, 8)"), "%s", t.all().c_str());
        t.type("21"); OK(t.sees("2 isn't it") && t.sees("Done") && t.sees("Adding things up"), "%s", t.all().c_str());
        t.type("\x1b"); OK(t.sees("5  Loops              1 of 4"), "%s", t.all().c_str());
        t.type("99\r"); OK(t.sees("no 99"), "%s", t.all().c_str());
        t.type("q\r"); OK(t.sees("$ "), "%s", t.all().c_str());
        t.type("stty -a | grep -c ' -\\?icanon'; echo back\r"); OK(t.sees("back\r\n"), "%s", t.all().c_str());
        OK(until(2000, [] { return !pythons(); }));
        t.type("python -c \"input('go? ')\"\r"); OK(t.sees("go? "), "%s", t.all().c_str()); usleep(200000);
        t.type("\x03"); OK(t.sees("KeyboardInterrupt") && t.sees("$ "), "Ctrl+C in input(): %s", t.all().c_str());
        t.type("echo $?\r"); OK(t.sees("130"), "%s", t.all().c_str());
        t.type("python\r"); OK(t.sees(">>> "));
        t.type("exit()\r"); OK(t.sees("$ "), "exit(): %s", t.all().c_str());
        t.type("python -c 'import time\nfor i in range(99): print(i, flush=True); time.sleep(.1)'\r"); OK(t.sees("3\r\n"), "%s", t.all().c_str());
        t.type("\x1a"); OK(t.sees("Stopped"), "Ctrl+Z: %s", t.all().c_str());
        t.type("kill -9 %1; echo ok\r"); OK(t.sees("ok"));
        OK(until(3000, [] { return !pythons(); }), "%d after kill -9 of one that's stopped", pythons());
        t.type("python\r"); OK(t.sees(">>> "));
    }   // and the window closes with python in it
    OK(until(4000, [] { return !pythons(); }), "%d outlive their window", pythons());
    {   // killed from elsewhere while it waits at the prompt; and two at once that know nothing of each other
        Term a, b;
        a.sees("$ "), b.sees("$ ");
        a.type("python\r"), b.type("python\r");
        OK(a.sees(">>> ") && b.sees(">>> "));
        a.type("who = 'a'\r"), b.type("who = 'b'\r"), a.sees(">>> "), b.sees(">>> ");
        a.type("who * 3\r"), b.type("who * 3\r");
        OK(a.sees("'aaa'") && b.sees("'bbb'"), "%s %s", a.all().c_str(), b.all().c_str());
        OK(pythons() == 2);
        std::string o;
        sh("killall python; sleep .3", &o);
        OK(until(2000, [] { return !pythons(); }) && a.sees("$ ") && b.sees("$ "), "%d after killall: %s", pythons(), o.c_str());
    }
    OK(until(3000, [&] { return port::mem_free() + 60000 > room; }), "it kept %zu KB", (room - port::mem_free()) / 1024);
}

static void t_esc()
{
    Keyboard k;
    std::string got;
    k.typing = true, k.esc_hold = 1000;
    k.out = [&](const Key &e) { if (e.code == K_ESC_LONG) got += "HOME"; else if (e.mods) got += "<" + std::to_string(e.mods) + (e.ch ? e.ch : (char)e.code) + ">"; else if (e.code == K_ESC) got += "ESC"; else if (e.ch) got += e.ch; };
    uint32_t t = 5000;
    auto wait = [&](int ms) { for (int i = 0; i < ms / 10; i++) k.tick(t += 10); };
    const int ES = 0, A = key_raw('a'), B_ = key_raw('b');
    k.key(ES, true, t), wait(60);
    OK(got.empty(), "%s", got.c_str());
    k.key(ES, false, t), wait(60);
    OK(got == "`", "[%s]", got.c_str());
    got.clear();                                            // typed fast, one key over the other
    k.key(ES, true, t), wait(20), k.key(B_, true, t), wait(20), k.key(ES, false, t), wait(20), k.key(B_, false, t);
    OK(got == "`b", "[%s]", got.c_str());
    got.clear();
    k.key(ES, true, t), wait(900);
    OK(got.empty() && k.home_progress(t) > 50 && k.home_progress(t) < 100, "[%s] %d", got.c_str(), k.home_progress(t));
    wait(300);
    OK(got == "HOME", "[%s]", got.c_str());
    wait(1500), k.key(ES, false, t), wait(100);
    OK(got == "HOME", "[%s]", got.c_str());                 // once, and nothing after it
    got.clear();                                            // a modifier after it doesn't change it
    k.key(ES, true, t), wait(30), k.key(42, true, t), wait(30), k.key(ES, false, t), wait(30), k.key(42, false, t), wait(30);
    OK(got.substr(0, 1) == "`" && got.find("HOME") == std::string::npos, "[%s]", got.c_str());
    got.clear(), k.clear_latch();                           // with Fn it's Esc for the program, at once, however long
    k.key(28, true, t), wait(30), k.key(ES, true, t);
    OK(got == "ESC", "[%s]", got.c_str());
    wait(1400), k.key(ES, false, t), k.key(28, false, t), wait(30);
    OK(got == "ESC", "[%s]", got.c_str());
    got.clear();                                            // nor with another key down
    k.key(A, true, t), wait(30), k.key(ES, true, t), wait(1500), k.key(ES, false, t), k.key(A, false, t), wait(30);
    OK(got.find("HOME") == std::string::npos, "[%s]", got.c_str());
    got.clear(), k.typing = false;                          // nothing typed: at once, and only once
    k.key(ES, true, t);
    OK(got == "`", "[%s]", got.c_str());
    wait(1500), k.key(ES, false, t);
    OK(got == "`" && !k.home_progress(t), "[%s]", got.c_str());
}

static void down(int r) { host::key(r, true); usleep(12000); }
static void up(int r) { host::key(r, false); usleep(12000); }
static void tap(int r) { down(r), up(r); }
static void chord(int m, int r) { down(m), tap(r), up(m); }
static int colours() { std::vector<bool> c(65536); int n = 0; for (int i = 24 * 320; i < 240 * 320; i++) if (!c[host::shown[i]]) c[host::shown[i]] = true, n++; return n; }
static void t_nav()
{
    OK(until(4000, [] { return colours() > 5; }));
    // from app to app, home and back, and closing: the keys a hand finds without looking
    {
        const int OP = 43, AL = 44, EN = 41, DEL = 13, SP = 55, ES = 0;
        auto on = [](const char *app) { for (auto &w : wm::windows()) if (w.focused) return w.app == app; return !*app; };
        auto n = [] { return wm::windows().size(); };
        auto title = [](const char *t) { for (auto &w : wm::windows()) if (w.focused && w.title == t) return true; return false; };
        for (int how = 0; how < 2; how++) {   // paused in Monitor, a window still closes
            const int pid = wm::launch("monitor", "", true); OK(until(3000, [&] { return on("monitor"); }));
            usleep(200000); os::kill(pid, os::sig::STOP); usleep(300000);
            if (how) { for (auto &w : wm::windows()) if (w.pid == pid) wm::close_window(w.id); } else chord(AL, DEL);
            OK(until(3000, [&] { for (auto &w : wm::windows()) if (w.pid == pid) return false; return true; }), "a paused window doesn't close (%d)", how);
        }
        wm::launch("files", "", true); OK(until(3000, [&] { return on("files"); }));
        wm::launch("gps", "", true); OK(until(3000, [&] { return on("gps"); }));
        wm::launch("help", "", true); OK(until(3000, [&] { return on("help"); }));
        usleep(300000);
        chord(AL, EN); OK(until(2000, [&] { return on("gps"); }), "Alt+Enter: the one before");
        usleep(300000);
        down(AL), tap(EN), usleep(100000), tap(EN), usleep(100000), up(AL);
        OK(until(2000, [&] { return on("files"); }), "Alt+Enter twice: the one before that");
        usleep(300000);
        tap(ES);
        OK(until(1000, [&] { return on(""); }) && n() == 3, "Esc: home, all of them still open (%zu)", n());
        usleep(500000);
        const uint16_t lit = host::shown[213 * 320 + 108];   // beside its icon
        tap(54), usleep(300000);
        OK(host::shown[213 * 320 + 108] != lit, "the dock shows no highlight on Files, just left");
        usleep(300000), tap(ES), tap(55), usleep(300000);
        OK(on("") && n() == 3, "Esc and Space at home change nothing");
        // while something is typed a tap is for the app, and it has to be held
        wm::launch("terminal", "", true); OK(until(3000, [&] { return on("terminal"); }));
        usleep(900000), tap(ES), usleep(300000);
        OK(on("terminal"), "a tap of Esc in the terminal isn't home");
        down(ES), usleep(900000), up(ES);
        OK(until(1000, [&] { return on(""); }) && n() == 4, "held Esc: home (%zu)", n());
        for (auto &w : wm::windows()) if (w.app == "terminal") wm::close_window(w.id);
        OK(until(2500, [&] { return n() == 3; }));
        // from the menu too, and from a page inside an app; Del goes back a page
        tap(OP), usleep(300000), tap(ES), usleep(300000);
        OK(on(""), "Esc in the menu");
        wm::launch("settings", "look"); OK(until(3000, [&] { return title("Look"); }));
        usleep(300000), tap(DEL);
        OK(until(1500, [&] { return title("Settings"); }), "Del: back");
        wm::launch("settings", "look"); OK(until(3000, [&] { return title("Look"); }));
        usleep(300000), tap(ES);
        OK(until(1000, [&] { return on(""); }), "Esc: home from a page");
        for (auto &w : wm::windows()) if (w.app == "settings") wm::close_window(w.id);
        OK(until(2500, [&] { return n() == 3; }));
        for (auto &w : wm::windows()) if (w.app == "files") wm::focus_window(w.id);
        until(1500, [&] { return on("files"); }), usleep(300000);
        for (int r : {key_raw('q'), key_raw('d'), key_raw('w'), 41, 14, 55}) chord(OP, r), usleep(150000);   // they were second ways to do a thing
        tap(60), usleep(300000);
        OK(on("files") && n() == 3, "a shortcut that was taken out still does something");
        chord(OP, DEL), usleep(300000);
        OK(on("files") && n() == 3, "Opt+Del still closes");
        chord(AL, DEL);
        OK(until(2500, [&] { return n() == 2 && !on("files"); }), "Alt+Del closes (%zu left)", n());
        // among the open ones it closes the one that's chosen, and Del alone only leaves
        usleep(300000);
        down(AL), tap(EN), usleep(300000), tap(DEL), usleep(100000);
        OK(until(2500, [&] { return n() == 1; }), "Alt+Del among the open apps (%zu left)", n());
        up(AL), usleep(400000);
        OK(n() == 1);
        // asked for twice, there's still one of it: closed is closed
        for (const char *id : {"terminal", "files"}) {
            const size_t had = n();
            for (int i = 0; i < 3; i++) wm::launch(id), usleep(500000), wm::go_home(), usleep(300000);
            wm::launch(id), usleep(400000);
            OK(on(id) && n() == had + 1, "%s: %zu windows", id, n() - had);
            chord(AL, DEL);
            OK(until(2500, [&] { return n() == had; }), "%s is still open", id);
        }
        for (auto &w : wm::windows()) wm::close_window(w.id);
        OK(until(3000, [] { return wm::windows().empty(); }));
        // opened by a finger from the dock: Ctrl+C works in it, and it can be ended by a signal
        usleep(400000);
        wm::input_touch(true, 88, 213), usleep(60000), wm::input_touch(false, 88, 213);
        OK(until(3000, [&] { return on("terminal"); }), "the first in the dock");
        usleep(900000);
        for (char ch : std::string("sleep 60")) { if (ch == ' ') tap(SP); else tap(key_raw(ch)); }
        tap(EN);
        auto running = [](const char *c) { bool r = false; os::proc_lock(); for (int p : os::pids()) if (os::Proc *q = os::find(p)) r = r || q->comm == c; os::proc_unlock(); return r; };
        OK(until(3000, [&] { return running("sleep"); }));
        for (char ch : std::string("typed")) tap(key_raw(ch));     // echoed while a program runs
        chord(42, key_raw('c'));
        OK(until(2000, [&] { return !running("sleep"); }), "Ctrl+C");
        for (char ch : std::string("cat")) tap(key_raw(ch));
        tap(EN);
        OK(until(2000, [&] { return running("cat"); }));
        for (int i = 0; i < 3; i++) { for (char ch : std::string("echo")) tap(key_raw(ch)); tap(EN); }
        chord(42, key_raw('d'));
        OK(until(2000, [&] { return !running("cat"); }), "Ctrl+D");
        for (auto &w : wm::windows()) os::kill(w.pid, os::sig::TERM);
        OK(until(3000, [] { return wm::windows().empty(); }), "kill");
        // its first button: all the apps, and the first of those
        usleep(300000);
        wm::input_touch(true, 41, 213), usleep(60000), wm::input_touch(false, 41, 213), usleep(400000);
        wm::input_touch(true, 40, 90), usleep(60000), wm::input_touch(false, 40, 90);
        OK(until(3000, [&] { return on("terminal"); }), "all the apps, from the dock");
        usleep(500000);
        // the screensaver: Core 1 dark, Core 2 black with a clock; what wakes them does nothing else
        cfg::set("display.saver", 1);
        OK(until(5000, [] { return host::light_lower() == 0; }) && host::light_top() > 0, "no screensaver: %d %d", host::light_top(), host::light_lower());
        usleep(400000);
        int black = 0;
        for (int i = 0; i < 320 * 240; i++) black += !host::shown[i];
        OK(black > 320 * 240 * 8 / 10 && black < 320 * 240 - 500, "the screensaver: %d black pixels", black);
        chord(AL, DEL), usleep(400000);
        OK(host::light_lower() > 0 && n() == 1, "it didn't wake, or the key did something");
        cfg::set("display.saver", 0), usleep(2300000), tap(55), usleep(200000);   // (it may have come on again before that was read)
        chord(AL, DEL);
        OK(until(2500, [&] { return n() == 0; }));
        // the dock: what's in the settings, empty places and unknown names and doubles left out
        const std::string was = cfg::get("dock");
        cfg::set("dock", "maps - nothing files maps groove");
        const auto d = wm::dock();
        std::string ids;
        for (auto *a : d) ids += (a ? a->id : "-") + std::string(" ");
        OK(ids.find("maps") == 0 && ids.find("maps", 1) == std::string::npos && ids.find("nothing") == std::string::npos && ids.find("groove") != std::string::npos, "%s", ids.c_str());
        cfg::set("dock", was);
        // the tour: every page, by its own keys, then out
        wm::open_tour(), usleep(900000);
        tap(EN), usleep(300000), tap(EN), usleep(300000);
        for (int r : {54, 54, 53}) tap(r), usleep(80000);          // the third page wants the arrows, Enter, and Del
        tap(EN), usleep(150000), tap(DEL), usleep(400000);
        for (int i = 0; i < 10; i++) tap(EN), usleep(150000);
        OK(wm::launch("help", "", true) > 0 && until(3000, [&] { return on("help"); }), "after the tour");
        for (auto &w : wm::windows()) wm::close_window(w.id);
        until(3000, [] { return wm::windows().empty(); });
    }
}
// what the keys do at the edges: the dock's ends, an app's first page, a question over a text
static void t_edges()
{
    OK(until(4000, [] { return colours() > 5; }));
    const int AL = 44, EN = 41, DEL = 13;
    auto on = [](const char *app) { for (auto &w : wm::windows()) if (w.focused) return w.app == app; return !*app; };
    auto n = [] { return wm::windows().size(); };
    // the dock goes round and round, one step a tap, and goes on while the key is held
    {
        const int L = 52, R = 54, DOWN = 53;
        auto pic = [] { uint32_t h = 5381; for (int i = 150 * 320; i < 240 * 320; i++) h = h * 33 ^ host::shown[i]; return h; };
        wm::go_home(), usleep(400000), tap(L), usleep(250000);
        const int all = (int)wm::dock().size() + 1;
        const uint32_t at = pic();
        std::vector<uint32_t> seen = {at};
        for (int i = 1; i < all; i++) { tap(R), usleep(150000); seen.push_back(pic()); }
        for (int i = 1; i < all; i++) OK(seen[(size_t)i] != at, "back at the start after %d of %d", i, all);
        tap(R), usleep(150000); OK(pic() == at, "to the right it doesn't come round");
        for (int i = 0; i < all; i++) { tap(L), usleep(150000); OK(pic() == seen[(size_t)(all - 1 - i)], "to the left, %d", i); }
        int moves = 0; uint32_t was = pic(), now, longest = 0, last;
        down(R), usleep(450000), last = os::millis();
        for (const uint32_t t = os::millis(); (now = os::millis()) - t < 2000; usleep(3000)) if (const uint32_t q = pic(); q != was) was = q, moves++, longest = std::max(longest, now - last), last = now;
        up(R), usleep(200000);
        OK(moves > 24 && longest < 200, "held for 2 s it went %d places, once waiting %u ms", moves, (unsigned)longest);
        // Del, again and again, ends at home from every app but those that are for writing
        for (auto *a : wm::apps()) {
            const std::string id = a->id;
            if (id == "terminal" || id == "editor") continue;
            wm::launch(id, "", true); OK(until(3000, [&] { return on(id.c_str()); })); usleep(500000);
            int k = 0;
            for (; k < 8 && !on(""); k++) tap(DEL), usleep(250000);
            OK(on(""), "%s: %d times Del isn't home", id.c_str(), k);
            OK(n() == 1, "%s was closed", id.c_str());
            for (auto &w : wm::windows()) wm::close_window(w.id);
            until(3000, [] { return wm::windows().empty(); });
        }
        wm::launch("settings", "look"), until(3000, [&] { return on("settings"); }), usleep(400000);
        down(DEL), usleep(1500000), up(DEL), usleep(200000);
        OK(on("settings"), "holding Del went past the first page");
        for (auto &w : wm::windows()) wm::close_window(w.id);
        until(3000, [] { return wm::windows().empty(); });
        // leaving a text that isn't saved: the plain arrow keys choose, Enter takes it
        auto editor = [&] { wm::launch("editor", "", true); OK(until(3000, [&] { return on("editor"); })); usleep(300000); tap(key_raw('h')), tap(key_raw('i')), usleep(100000), chord(AL, DEL), usleep(300000); };
        editor(); OK(on("editor"), "it closed without asking");
        tap(DOWN), usleep(80000), tap(DOWN), usleep(80000), tap(EN), usleep(400000);
        OK(on("editor"), "Keep writing");
        chord(AL, DEL), usleep(300000), tap(DEL), usleep(300000);
        OK(on("editor"), "Del leaves the question");
        chord(AL, DEL), usleep(300000), chord(28, DOWN), usleep(80000), tap(EN);
        OK(until(2000, [&] { return n() == 0; }), "Fn and the arrow, Don't save");
        editor(); tap(DOWN), usleep(80000), tap(EN);
        OK(until(2000, [&] { return n() == 0; }), "the arrow, Don't save");
        for (auto &w : wm::windows()) wm::close_window(w.id);
    }
}
// ---------------------------------------------------------------- the Editor: running what's written, its terminal, names, errors
static void t_editor()
{
    const size_t room = port::mem_free();
    const auto name = [] { for (auto &w : wm::windows()) if (w.app == "editor") return w.title; return std::string(); };
    const auto type = [](const std::string &t) { for (char c : t) { const int r = key_raw(c); if (key_shifted(c)) chord(29, r); else tap(r); } };
    const auto with = [](int m, int raw) { host::key(m, true), usleep(20000), tap(raw), host::key(m, false), usleep(150000); };
    const int CT = 42, OP = 43, AL = 44, FN = 28, EN = 41, TAB = 14, BK = 13;
    const auto ctrl = [&](char c) { with(CT, key_raw(c)); };
    const auto alt = [&](char c) { with(AL, key_raw(c)); };
    const auto file = [](const std::string &f) { std::string t; vfs::read_file("/home/deck/" + f, &t); return t; };
    const auto put = [](const std::string &f, const std::string &t) { sh("cat > " + util::shell_quote(f) + " << 'EOF'\n" + t + "EOF", nullptr); };
    const auto is = [&](const std::string &f, const std::string &t, int ms = 5000) { return until(ms, [&] { return file(f) == t; }); };
    const auto open = [&](const std::string &f) {
        for (auto &w : wm::windows()) wm::close_window(w.id);
        until(3000, [] { return wm::windows().empty(); });
        wm::launch("editor", f.empty() ? "" : "/home/deck/" + f, true);
        until(3000, [&] { return !name().empty(); }), usleep(400000);
    };
    sh("rm -rf /home/deck/*", nullptr);

    // a new file: a block is indented by itself, Del takes a step back; run, it's named first
    open("");
    type("for i in range(3):  # three"), tap(EN), type("with open('o', 'a') as f:"), tap(EN), type("f.write(str(i))"), tap(EN), tap(BK), tap(BK), type("d = {'a': 1}"), tap(EN), type("x = 'a:"), tap(EN), tap(BK), usleep(50000);
    ctrl('z'), ctrl('z'), ctrl('z'), ctrl('z');
    ctrl('s'), usleep(300000), tap(EN), usleep(300000);      // as notes.txt: nothing runs that
    const std::string first = file("notes.txt");
    OK(first.find("for i in range(3):  # three\n    with open('o', 'a') as f:\n        f.write(str(i))") == 0, "[%s]", first.c_str());
    ctrl('r'), usleep(900000);
    OK(!pythons() && file("o").empty());
    put("a.py", "for i in range(3):\n    open('o', 'a').write(str(i))\n");
    open("a.py"), ctrl('r');
    OK(is("o", "012"), "[%s]", file("o").c_str());
    until(3000, [] { return !pythons(); }), usleep(700000);
    // the keys are the text's again
    with(FN, 53), with(FN, 53), with(FN, 53), type("open('p', 'w').write('q')"), ctrl('r');
    OK(is("p", "q"), "[%s] [%s]", file("a.py").c_str(), file("p").c_str());
    OK(file("a.py") == "for i in range(3):\n    open('o', 'a').write(str(i))\nopen('p', 'w').write('q')", "[%s]", file("a.py").c_str());

    // an error: the cursor is at its line
    put("bad.py", "a = 1\ndef f():\n    return a / 0\n\nf()\n");
    open("bad.py"), ctrl('r'), usleep(500000);
    until(4000, [] { return !pythons(); }), usleep(900000);
    type("1"), ctrl('s'), usleep(200000);
    OK(file("bad.py") == "a = 1\ndef f():\n    return a / 01\n\nf()\n", "[%s]", file("bad.py").c_str());
    {
        Term t;
        t.sees("$ "), t.type("python -c '1'; python ~/bad.py\r"), t.sees("Traceback"), usleep(400000);
        std::lock_guard<std::recursive_mutex> lk(t.tty->outmx);
        OK(t.tty->trouble.type == "SyntaxError" || t.tty->trouble.type == "ZeroDivisionError", "%s", t.tty->trouble.type.c_str());
        OK(t.tty->trouble.line == 3 && !t.tty->trouble.help.empty(), "%d", t.tty->trouble.line);
    }

    // input(): the answer goes to the script, what comes after it to the text
    put("in.py", "x = input('? ')\nopen('got', 'w').write(x)\n");
    open("in.py"), ctrl('r');
    OK(until(3000, [] { return pythons() == 1; })); usleep(500000);
    type("Ada 1"), tap(EN);
    OK(is("got", "Ada 1"), "[%s]", file("got").c_str());
    usleep(900000), type("# "), ctrl('s'), usleep(200000);
    OK(file("in.py").compare(0, 4, "# x ") == 0, "[%s]", file("in.py").c_str());

    // one that never ends: run again stops it first; Ctrl C stops it; the button too; closing the window as well
    put("loop.py", "with open('n', 'a') as f: f.write('.')\nwhile True: pass\n");
    open("loop.py"), ctrl('r');
    OK(until(4000, [&] { return file("n") == "."; })); usleep(300000);
    alt('1'), ctrl('r');
    OK(until(5000, [&] { return file("n") == ".."; }), "%s", file("n").c_str());
    usleep(300000);
    OK(pythons() == 1, "%d", pythons());
    ctrl('c');
    OK(until(3000, [] { return !pythons(); }), "Ctrl C"); usleep(700000);
    ctrl('r');
    OK(until(4000, [&] { return file("n") == "..." && pythons() == 1; })); usleep(300000);
    wm::input_touch(true, 226, 39), usleep(60000), wm::input_touch(false, 226, 39);
    OK(until(3000, [] { return !pythons(); }), "the button"); usleep(700000);
    // something of one's own runs in there: it isn't typed at
    alt('2'), type("cat > c"), tap(EN), usleep(400000), alt('1'), ctrl('r'), usleep(1000000);
    OK(!pythons() && file("c").empty() && file("n") == "...", "[%s]", file("c").c_str());
    ctrl('c'), usleep(300000);                               // (the terminal came up: this ends cat)
    // the shell left: the terminal is gone, and comes anew
    type("exit"), tap(EN), usleep(1200000), type("#"), ctrl('s'), usleep(200000);
    OK(file("loop.py").find('#') != std::string::npos, "[%s]", file("loop.py").c_str());
    ctrl('r');
    OK(until(5000, [&] { return pythons() == 1; }), "after exit");
    open("a.py");                                            // closes that one
    OK(until(4000, [] { return !pythons(); }), "it outlives its window");

    // other folders, odd names, shell scripts, a script by its first line
    sh("mkdir -p \"/home/deck/my stuff\"", nullptr);
    put("my stuff/-it's.py", "import helper, os\nopen(os.getcwd() + '/out', 'w').write(helper.X + __file__)\n"), put("my stuff/helper.py", "X = 'y'\n");
    open("my stuff/-it's.py"), alt('2'), type("cd /"), tap(EN), usleep(200000), type("half a li"), alt('1'), ctrl('r');
    OK(is("my stuff/out", "y./-it's.py"), "[%s]", file("my stuff/out").c_str());
    put("s.sh", "echo $((6 * 7)) > sh.out\nexit 3\n"), open("s.sh"), ctrl('r');
    OK(is("sh.out", "42\n"), "[%s]", file("sh.out").c_str());
    put("tool", "#!/usr/bin/env python3\nopen('tool.out', 'w').write('t')\n"), open("tool"), ctrl('r');
    OK(is("tool.out", "t"));

    // names by Tab: one that fits, several, a module's, one's own
    put("t.py", ""), open("t.py");
    type("impo"), tap(TAB), type(" tim"), tap(TAB), usleep(100000);
    type("\b\b\b\b\b"), type("time"), tap(EN), type("time.sleep_u"), tap(TAB), type("(1)"), tap(EN), type("my_long_name = 1"), tap(EN), type("my_"), tap(TAB), tap(EN), type("time.st"), tap(TAB), tap(TAB), tap(TAB), type("("), tap(EN), type("if 1:"), tap(EN), tap(TAB), type("x"), ctrl('s'), usleep(200000);
    const std::string t = file("t.py");
    OK(t.find("import") == 0 && t.find("time.sleep_us(1)\nmy_long_name = 1\nmy_long_name\ntime.strptime(\nif 1:\n        x") != std::string::npos, "[%s]", t.c_str());

    // a picture; a tap goes on
    put("d.py", "from snakebyte import *\nscr.fill(rgb(200, 100, 48))\nscr.show()\nopen('drawn', 'w').write('1')\n"), open("d.py"), ctrl('r');
    const auto dots = [] { int n = 0; for (int i = 24 * 320; i < 240 * 320; i++) n += host::shown[i] == rgb(200, 100, 48); return n; };
    OK(until(4000, [&] { return dots() > 30000; }), "%d dots", dots());
    with(OP, 52), usleep(500000);                            // half the screen: all of it, smaller
    OK(dots() > 8000 && dots() < 16000, "%d dots", dots());
    with(OP, 39), usleep(500000);
    OK(file("drawn").empty());
    wm::input_touch(true, 160, 150), usleep(60000), wm::input_touch(false, 160, 150);
    OK(is("drawn", "1")); usleep(500000);
    OK(dots() == 0, "%d dots left", dots());

    // a script that fails with no Python in it: the cursor stays, whatever failed before in this terminal
    put("e.sh", "# one\n# two\n# three\nexit 4\n"), open("e.sh"), alt('2'), usleep(500000), type("echo 1/0 > e.sh.py; python e.sh.py"), tap(EN), usleep(900000), alt('1'), ctrl('r'), usleep(1200000), type("x"), ctrl('s'), usleep(200000);
    OK(file("e.sh") == "x# one\n# two\n# three\nexit 4\n", "[%s]", file("e.sh").c_str());

    // pasting: Opt V in the terminal, Ctrl V in the text
    put("v.py", "\n"), open("v.py"), wm::clip_set("echo pasted > v.out"), alt('2'), usleep(500000), with(OP, key_raw('v')), tap(EN);
    OK(is("v.out", "pasted\n"), "[%s]", file("v.out").c_str());
    alt('1'), ctrl('v'), ctrl('s'), usleep(200000);
    OK(file("v.py") == "echo pasted > v.out\n", "[%s]", file("v.py").c_str());
    // Opt B: the terminal on Core 1's screen, all of the top one for the text; Ctrl R and Alt 2 use it there, Alt 2 again leaves it
    {
        const auto lit = [](uint16_t c) { int n = 0; for (int i = 0; i < 240 * 135; i++) n += host::lower()[i] == c; return n; };
        const uint16_t paper = hex(0x0F1424);
        const std::string dark = cfg::get("look.dark", "1");
        cfg::set("look.dark", "1");
        put("low.py", "import os\nc = os.get_terminal_size()\nopen('low', 'a').write('%d %d,' % (c.columns, c.lines))\n");
        open("low.py");
        OK(lit(paper) < 3000, "a terminal at the bottom from the start: %d", lit(paper));
        ctrl('r');
        OK(until(5000, [&] { return !file("low").empty(); })); usleep(900000);
        const std::string top = file("low");
        with(OP, key_raw('b'));
        OK(until(2000, [&] { return lit(paper) > 15000; }), "%d", lit(paper));
        ctrl('r');
        OK(until(5000, [&] { return file("low").size() > top.size(); })); usleep(900000);
        OK(file("low") == top + "39 11,", "[%s]", file("low").c_str());   // 6 x 10 in what's under the line at the top
        type("#"), alt('2'), type("echo down > low2"), tap(EN);
        OK(is("low2", "down\n"), "[%s]", file("low2").c_str());
        host::key(FN, true), usleep(700000);                 // Fn held: it isn't covered
        OK(lit(paper) > 15000, "%d with Fn held", lit(paper));
        host::key(FN, false), usleep(100000);
        alt('2'), type("!"), ctrl('s'), usleep(200000);
        OK(file("low.py").compare(0, 2, "#!") == 0 && lit(paper) > 15000, "[%s]", file("low.py").c_str());
        with(OP, key_raw('b'));
        OK(until(2000, [&] { return lit(paper) < 3000; }), "the keys don't come back: %d", lit(paper));
        // opened there, its place stays when the shell ends; turned back, it goes away: it wasn't on top
        open("low.py"), with(OP, key_raw('b')), usleep(500000), type("?"), ctrl('s'), usleep(200000);
        OK(lit(paper) > 15000 && file("low.py")[0] == '?', "%d [%s]", lit(paper), file("low.py").c_str());
        alt('2'), type("exit"), tap(EN);
        OK(until(3000, [&] { return lit(paper) < 3000; }), "after exit: %d", lit(paper));
        alt('2');
        OK(until(3000, [&] { return lit(paper) > 15000; }), "again: %d", lit(paper));
        alt('1'), with(OP, key_raw('b')), usleep(300000), type("+"), ctrl('s'), usleep(200000);
        OK(lit(paper) < 3000 && file("low.py").compare(0, 2, "?+") == 0, "%d [%s]", lit(paper), file("low.py").c_str());
        cfg::set("look.dark", dark);
        open("v.py"), alt('2'), usleep(500000), alt('1');
    }
    // hidden, the shell goes on
    alt('2'), type("sleep 1; echo x > late"), tap(EN), alt('2'), type("z");
    OK(is("late", "x\n") && file("v.py").find('z') == std::string::npos);
    for (auto &w : wm::windows()) wm::close_window(w.id);
    usleep(400000), tap(53), usleep(80000), tap(EN);         // Don't save
    OK(until(4000, [] { return wm::windows().empty(); }));
    OK(until(3000, [&] { return port::mem_free() + 100000 > room; }), "it kept %zu KB", (room - port::mem_free()) / 1024);
}
static void t_desk()
{
    OK(until(4000, [] { return colours() > 5; }));
    for (int light = 0; light < 2; light++) {
        cfg::set("look.dark", light ? "0" : "1");
        for (auto *a : wm::apps()) {
            const int pid = wm::launch(a->id, "", true);
            OK(pid > 0, "%s: %d", a->id, pid);
            OK(until(3000, [&] { for (auto &w : wm::windows()) if (w.pid == pid && w.focused) return true; return false; }), "%s has no window", a->id);
            usleep(250000);
            OK(colours() > 3, "%s shows nothing", a->id);
            for (int i = 0; i < 5; i++) chord(44, key_raw((char)('1' + i))), usleep(60000);
            if (!light) for (int s : {39, 53, 52, 54, 53, 39}) chord(43, s), usleep(50000);   // Opt and arrows: snap and float
            chord(44, 13);   // Alt+Del, in every app there is
            const auto shut = [&] { for (auto &w : wm::windows()) if (w.pid == pid) return false; return true; };
            const uint32_t t0 = os::millis();
            const bool gone = until(2500, shut), late = !gone && until(12000, shut);   // slow, or stuck?
            OK(gone, "%s doesn't close%s, %u ms", a->id, late ? " in time" : " at all", (unsigned)(os::millis() - t0));
            if (!gone) os::kill(pid, os::sig::KILL);
        }
    }
    // a terminal's shell goes with its window
    const size_t before = procs();
    const int pid = wm::launch("terminal", "", true);
    usleep(600000);
    OK(procs() >= before + 2);
    for (auto &w : wm::windows()) if (w.pid == pid) wm::close_window(w.id);
    OK(until(4000, [&] { return procs() <= before; }), "%zu processes, %zu before", procs(), before);
    std::string left;
    procs(&left);
    OK(left.empty(), "left over:%s", left.c_str());
    // apps from the command line: by name, by file, and only for the desktop's own user
    auto run = [](const char *cmd) { std::string o; sh(cmd, &o); return o; };
    auto shown = [](const char *app, const char *title) { return until(3000, [&] { for (auto &w : wm::windows()) if (w.app == app && w.title.find(title) != std::string::npos) return true; return false; }); };
    OK(run("mkdir -p ~/docs; echo hi > ~/docs/a.txt; cd ~/docs; open a.txt; files .; monitor") == "", "%s", run("open ~/docs/a.txt").c_str());
    OK(shown("editor", "a.txt")); OK(shown("files", "docs")); OK(shown("monitor", ""));
    {   // a folder whose name alone is too long for the bar
        const std::string l(70, 'w');
        run(("mkdir -p ~/" + l + "/" + l + "; files ~/" + l + "/" + l).c_str());
        OK(shown("files", l.substr(0, 20).c_str()));
        usleep(500000);
        OK(shown("files", l.substr(0, 20).c_str()), "Files is gone");
    }
    OK(run("open /nothing 2>&1").find("does not exist") != std::string::npos);
    OK(run("notify-send Hello 'from the shell'") == "" && !wm::notes().empty() && wm::notes().back().text == "from the shell");
    OK(run("sudo useradd -m guest; sudo su guest -c 'terminal id' 2>&1").find("cannot open display") != std::string::npos, "%s", run("sudo su guest -c 'terminal id' 2>&1").c_str());
    for (auto &w : wm::windows()) wm::close_window(w.id);
    until(3000, [] { return wm::windows().empty(); });
    // Core 1 unplugged and back; and in the middle of a request that may take long
    host::cut_wire(true);
    {
        const uint32_t t = os::millis();
        OK(c1::rpc(bus::OP_STATFS, nullptr, 0, nullptr, 9000) < 0 && os::millis() - t < 3500, "%u ms", (unsigned)(os::millis() - t));
    }
    OK(until(5000, [] { return !c1::status().online; }));
    usleep(300000);
    host::cut_wire(false);
    OK(until(5000, [] { return c1::status().online; }));
}
// ---------------------------------------------------------------- maps
static double seconds() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }
static int kinds(const std::vector<Color> &p) { std::vector<bool> c(65536); int n = 0; for (Color x : p) if (!c[x]) c[x] = true, n++; return n; }
static int draw(maps::Painter &pt, maps::Pack &pk, maps::Tiles &ts, std::vector<Color> &px, int w, int h, const maps::View &v)   // rounds it took
{
    for (int i = 1; i < 60; i++) {
        pt.paint(px.data(), w, h, v, pk, ts);
        if (pt.need.empty()) return i;
        for (auto &n : pt.need) if (!ts.load(n.li, n.tx, n.ty)) return -1;
    }
    return 60;
}
static void t_hike()
{
    using namespace maps;
    // an out-and-back shaped L, 2 km, walked with a GPS that wanders; then a loop; then off the trail
    std::normal_distribution<double> wander(0, 4);
    const double x0 = x_of(-84.37), y0 = y_of(33.78), m = metres(y0);
    auto make = [&](bool loop) {
        Trail t;
        const std::vector<std::pair<double, double>> c = loop ? std::vector<std::pair<double, double>>{{0, 0}, {500, 0}, {500, 500}, {0, 500}, {0, 0}} : std::vector<std::pair<double, double>>{{0, 0}, {900, 100}, {1000, 1100}};
        float cum = 0;
        for (size_t i = 0; i + 1 < c.size(); i++) for (int k = i ? 1 : 0; k <= 20; k++) {
            const double x = c[i].first + (c[i + 1].first - c[i].first) * k / 20, y = c[i].second + (c[i + 1].second - c[i].second) * k / 20;
            const size_t n = t.pt.size();
            t.pt.push_back((uint32_t)(x0 + x / m)), t.pt.push_back((uint32_t)(y0 + y / m));
            if (n) cum += (float)(hypot((double)t.pt[n] - t.pt[n - 2], (double)t.pt[n + 1] - t.pt[n - 1]) * m);
            t.cum.push_back(cum);
        }
        t.e.len_m = (uint32_t)cum, t.e.est_min = 30, t.e.flags = loop ? TF_LOOP : 0;
        return t;
    };
    for (int loop = 0; loop < 2; loop++) {
        const Trail t = make(loop);
        Hike h;
        uint32_t now = 1000;
        h.begin(&t, now);
        float d = 0, back = 0, was = 0;
        size_t i = 0;
        while (h.state == Hike::ON && d < t.total() + 60) {
            while (i + 2 < t.cum.size() && t.cum[i + 1] < d) i++;
            const float u = std::min(1.0f, (d - t.cum[i]) / (t.cum[i + 1] - t.cum[i]));
            h.fix(now += 1000, t.pt[i * 2] + ((double)t.pt[i * 2 + 2] - t.pt[i * 2]) * u + wander(rng) / m, t.pt[i * 2 + 1] + ((double)t.pt[i * 2 + 3] - t.pt[i * 2 + 1]) * u + wander(rng) / m, 5, 5, true, 300 + d / 20);
            back = std::max(back, was - h.along), was = h.along;
            OK(!h.lost, "lost at %.0f m, %.0f off", d, h.off);
            d += 1.4f;
        }
        OK(h.state == Hike::DONE && h.whole, "it ends (%.0f of %.0f m)", h.along, t.total());
        OK(d > t.total() * 0.9f, "not too soon: %.0f of %.0f", d, t.total());
        OK(fabsf(h.walked - t.total()) < t.total() * 0.12f, "walked %.0f of %.0f", h.walked, t.total());
        OK(back < 40, "it went back %.0f m", back);
        OK(h.up > t.total() / 20 * 0.7f && h.up < t.total() / 20 * 1.2f, "climbed %.0f", h.up);
    }
    const Trail t = make(false);
    Hike h;
    h.begin(&t, 0);
    for (int i = 1; i < 60; i++) h.fix((uint32_t)i * 1000, x0 + 300 / m, y0 - 400 / m, 5, 4, false, 0);
    OK(h.state == Hike::ON && h.lost && !h.reached && h.off > 300, "%.0f off", h.off);
}
static void t_maps()
{
    using namespace maps;
    OK(fabs(lat_of(y_of(33.749)) - 33.749) < 1e-7 && fabs(lon_of(x_of(-84.388)) + 84.388) < 1e-9);
    OK(fabs(hypot(x_of(-84.0) - x_of(-84.01), 0) * metres(y_of(33.75)) - 925.6) < 3, "%f", hypot(x_of(-84.0) - x_of(-84.01), 0) * metres(y_of(33.75)));
    t_hike();
    std::vector<std::string> n;
    if (vfs::list("/mnt/sd/maps", n) || n.empty()) { printf("  FAILED no pack to draw (MAPS=folder)\n"); s_bad++; return; }
    const std::string dir = "/mnt/sd/maps/" + n[0];
    Pack pk;
    OK(pk.open(dir), "%s", dir.c_str());
    if (!pk.ok()) return;
    const int W = 448, H = 344;
    std::vector<Color> px((size_t)(W * H));
    Painter pt;
    Tiles ts;
    ts.use(&pk);
    double worst = 0;
    for (int night = 0; night < 2; night++)
        for (float z = 9; z <= 19; z += 0.5f) {
            pt.night = night;
            const View v = {(double)pk.hdr.cx, (double)pk.hdr.cy, z};
            const int r = draw(pt, pk, ts, px, W, H, v);
            OK(r > 0 && r < 5, "zoom %.1f: %d rounds", z, r);
            OK(kinds(px) > 60, "zoom %.1f: %d colours", z, kinds(px));
            const double t0 = seconds();
            pt.paint(px.data(), W, H, v, pk, ts);
            worst = std::max(worst, seconds() - t0);
            OK(ts.bytes() <= ts.budget, "%zu", ts.bytes());
        }
    printf("  the slowest view: %.1f ms here; %d tiles, %zu KB\n", worst * 1000, ts.count(), ts.bytes() / 1024);
    // the edges of the map, and far outside it
    for (double x : {(double)pk.hdr.x0, (double)pk.hdr.x1, 0.0, WORLD - 1}) for (float z : {7.0f, 13.0f, 19.5f}) OK(draw(pt, pk, ts, px, W, H, {x, (double)pk.hdr.y0, z}) > 0);
    // a cache too small for one view: it may never finish, it mustn't break
    { Tiles few; few.budget = 6000; few.use(&pk); draw(pt, pk, few, px, W, H, {(double)pk.hdr.cx, (double)pk.hdr.cy, 14}); OK(few.bytes() <= 30000, "%zu", few.bytes()); }
    std::string street, area;
    draw(pt, pk, ts, px, W, H, {(double)pk.hdr.cx, (double)pk.hdr.cy, 16}), pt.names(pk, ts, &street, &area);
    OK(!street.empty() && !area.empty(), "[%s] [%s]", street.c_str(), area.c_str());
    // looking things up
    auto go = [] { return false; };
    auto find = [&](const char *q) { return find_places(dir, q, pk.hdr.cx, pk.hdr.cy, 24, go); };
    for (auto *q : {"piedmont park", "PIEDMONT par", "park piedmont"}) { const auto r = find(q); OK(!r.empty() && r[0].name == "Piedmont Park", "%s: %s", q, r.empty() ? "nothing" : r[0].name.c_str()); }
    OK(find("zzxqj").empty() && find("").empty() && find("  ' ").empty() && find("the").size() > 0);
    { const auto r = find("p"); OK(r.size() == 24, "%zu", r.size()); }
    OK(find_places(dir, "peachtree", 0, 0, 24, [] { return true; }).empty());
    { const auto r = find("hartsfield"); OK(!r.empty() && r[0].metres > 5000 && r[0].metres < 25000, "%zu", r.size()); }
    // trails, when the pack has them
    Trails tr;
    if (tr.open(dir)) {
        const auto v = tr.near(pk.hdr.cx, pk.hdr.cy, false, 30, go);
        OK(v.size() > 5);
        for (size_t i = 0; i < v.size(); i++) {
            Trail t;
            OK(tr.read(v[i].id, t, true) && t.name == v[i].name && t.cum.size() * 2 == t.pt.size() && t.pt.size() > 3, "%s", v[i].name.c_str());
            OK(!i || v[i].metres >= v[i - 1].metres);
            OK(fabsf(t.total() - (float)t.e.len_m) < 60 + (float)t.e.len_m * 0.15f, "%s: %.0f and %u m", t.name.c_str(), t.total(), (unsigned)t.e.len_m);
        }
        Trail t;
        OK(!tr.read(tr.count, t, true) && !tr.read(NO_TRAIL, t, true));
        printf("  %u trails and camps\n", (unsigned)tr.count);
    } else printf("  (this pack has no trails)\n");
    // damaged packs: whatever comes out, nothing breaks
    const std::string bad = "/home/" + std::string(users::DEFAULT_USER) + "/bad";
    vfs::mkdir(bad, 0755);
    for (auto *f : {"map.tdm", "words.idx", "names.dat", "trails.dat"}) {
        std::string a;
        os::FileP in;
        vfs::Stat st;
        if (vfs::stat(dir + "/" + f, &st) || vfs::open(dir + "/" + f, os::RD, &in)) continue;
        a.resize((size_t)std::min<long>((long)st.size, 3000000));
        size_t k = 0;
        while (k < a.size()) { const long r = in->read(&a[k], a.size() - k); if (r <= 0) break; k += (size_t)r; }
        a.resize(k);
        for (int i = 0; i < (int)(a.size() / 60) + 20; i++) a[(f[0] == 'm' ? 200 : 0) + rng() % (a.size() - 200)] = (char)rng();
        OK(!vfs::write_file(bad + "/" + f, a));
    }
    Pack bp;
    if (bp.open(bad)) {
        Tiles bt;
        bt.budget = 300000, bt.use(&bp);
        for (int i = 0; i < 60; i++) {
            const View v = {(double)bp.hdr.cx + (double)(int)(rng() % 4000000) - 2000000, (double)bp.hdr.cy + (double)(int)(rng() % 4000000) - 2000000, 9 + (float)(rng() % 100) / 10};
            pt.paint(px.data(), W, H, v, bp, bt);
            for (auto &q : pt.need) bt.load(q.li, q.tx, q.ty);
            pt.paint(px.data(), W, H, v, bp, bt), pt.names(bp, bt, &street, &area);
        }
    } else OK(false, "the header wasn't touched");
    for (auto *q : {"piedmont", "a", "river", "st"}) find_places(bad, q, pk.hdr.cx, pk.hdr.cy, 24, go);
    if (tr.open(bad)) for (uint32_t i = 0; i < std::min<uint32_t>(tr.count, 200); i++) { Trail t; tr.read(i, t, true); }
    // the app, by finger and key
    usleep(300000);
    const size_t room = port::mem_free();
    const int pid = wm::launch("maps", "", true);
    OK(pid > 0);
    OK(until(6000, [] { return colours() > 60; }), "%d colours", colours());
    const uint32_t t0 = os::millis();
    while (os::millis() - t0 < 14000) {
        const int k = (int)(rng() % 12), x = (int)(rng() % 320), y = 24 + (int)(rng() % 216);
        if (k < 4) { const int dx = (int)(rng() % 25) - 12, dy = (int)(rng() % 25) - 12, two = k == 0; for (int i = 0; i < 9; i++) { const int a = std::max(0, std::min(319, x + dx * i)), b = std::max(30, std::min(234, y + dy * i)); if (two) wm::input_touch(true, a, b, 160, 120); else wm::input_touch(true, a, b); usleep(12000); } wm::input_touch(false, x, y); }
        else if (k < 6) wm::input_touch(true, x, y), usleep(rng() % 3 ? 40000 : 600000), wm::input_touch(false, x, y);
        else { const char *K = "==--[ \\`ab1.,;/"; tap(k < 8 ? key_raw(K[rng() % strlen(K)]) : (const int[]){39, 53, 52, 54, 41, 0, 14, 13}[rng() % 8]); }
        usleep(rng() % 60000);
    }
    bool up_ = false;
    for (auto &w : wm::windows()) up_ = up_ || w.app == "maps";
    if (!up_) OK(wm::launch("maps", "", true) > 0);
    usleep(500000);
    for (auto &w : wm::windows()) wm::close_window(w.id);
    OK(until(5000, [] { return wm::windows().empty(); }), "it doesn't close");
    OK(until(3000, [] { std::string z; os::proc_lock(); int m = 0; for (int p : os::pids()) if (os::Proc *q = os::find(p)) m += q->comm.find("maps") == 0; os::proc_unlock(); return !m; }), "its helpers stay behind");
    OK(until(2000, [&] { return port::mem_free() + 20000 > room; }), "it kept %zu KB", (room - port::mem_free()) / 1024);
}
// ---------------------------------------------------------------- rally
static void t_rally()
{
    using namespace rally;
    // the race alone: each stage from the line to the flag
    g_trial.pilot = robot;
    {
        auto rc = std::make_unique<Race>();
        Chart chart;
        rc->dir = "/tmp";
        OK(stage_open());
        {   // from one stage to the next, nothing of the one before is left in the picture
            OK(render_open());
            std::vector<Color> a(320 * 216), b(320 * 216);
            auto picture = [&](std::vector<Color> &px, float s) {
                const RoadPt p = g_stage.at(s), q = g_stage.at(s + 2);
                CarView v = {};
                v.pos = P3(p.x, p.h + 0.45f, p.z), v.f = pnorm(P3(q.x - p.x, q.h - p.h, q.z - p.z)), v.r = pnorm(pcross(P3(0, 1, 0), v.f)), v.u = pcross(v.f, v.r);
                CamState cs;
                const int n = render_setup(make_camera(v, 0, cs, 0.05f, 0), &v, nullptr, 0.05f, 320, 216);
                for (int i = 0; i < 4; i++) render_part(i);
                render_finish();
                for (int i = 0; i < n; i++) render_band(i, i & 1, px.data(), 320);
                return n;
            };
            OK(g_stage.build(2) && picture(a, 60) == 18 && g_stage.build(3) && picture(a, 60) == 18);
            render_stage_changed(), picture(b, 60);
            OK(a == b, "the stage before shows");
            render_close();
        }
        int drawn = 0;
        rc->built = [&] { chart.draw(); drawn++; };
        auto finish = [&] {
            float slow = 0;
            for (int i = 0; i < 700 * 50 && rc->now().phase != P_FINISHED; i++) {
                rc->work(), rc->advance(0.02f);
                const Now n = rc->now();
                slow = n.phase == P_RACE && fabsf(n.car.speed) < 1 ? slow + 0.02f : 0;
                if (slow > 3) rc->back_on_road(), slow = 0;   // stuck: what a player does
            }
            for (int i = 0; i < 400; i++) rc->advance(0.02f); return rc->now(); };
        for (int i = 0; i < NSTAGES; i++) {
            rc->load(i), rc->work();
            Now n = rc->now();
            OK(n.phase == P_READY && n.stage == i && drawn == i + 1 && !n.ghost);
            const float x = n.car.pos.x, z = n.car.pos.z;
            for (int k = 0; k < 250; k++) rc->advance(0.02f);
            n = rc->now();
            OK(hypotf(n.car.pos.x - x, n.car.pos.z - z) < 0.3f && fabsf(n.car.w[0].omega) < 0.5f, "%s: it moves on the line: %.2f m, wheel %.1f", STAGES[i].name, hypotf(n.car.pos.x - x, n.car.pos.z - z), n.car.w[0].omega);
            rc->go(), rc->work();
            OK(rc->now().phase == P_COUNTDOWN && rc->now().car.damage == 0, "%s: damage %.2f", STAGES[i].name, rc->now().car.damage);
            n = finish();
            OK(n.phase == P_FINISHED && n.best && n.finish > 60, "%s: phase %d, %.1f s", STAGES[i].name, n.phase, n.finish);
            OK(n.split[0] > 0 && n.split[1] > n.split[0] && n.finish > n.split[1], "%s: %.1f %.1f %.1f", STAGES[i].name, n.split[0], n.split[1], n.finish);
            OK(medal_for(i, n.finish) >= MD_BRONZE, "%s: no medal for %.1f s", STAGES[i].name, n.finish);
            OK(fabsf(n.car.speed) < 0.5f, "%s: still rolling, %.1f m/s", STAGES[i].name, n.car.speed);
            printf("  %-18s %s %s, %d resets\n", STAGES[i].name, clock_text(n.finish).c_str(), medal_name(medal_for(i, n.finish)), (int)n.penalty / 5);
        }
        // the ghost is there next time, and drives the same run
        const float best = rc->record(0).t;
        rc->load(0), rc->work(), rc->go(), rc->work();
        float far = 0;
        for (int i = 0; i < 50 * 40; i++) { rc->advance(0.02f); const Now n = rc->now(); if (n.phase == P_RACE && n.ghost) far = fmaxf(far, hypotf(n.ghost_at.x - n.car.pos.x, n.ghost_at.z - n.car.pos.z)); }
        OK(rc->now().ghost && far < 60, "ghost %d, %.1f m away", rc->now().ghost, far);
        // pausing stops the clock, going back costs
        const float t = rc->now().t;
        rc->pause(true), rc->work();
        for (int i = 0; i < 50; i++) rc->advance(0.02f);
        OK(rc->now().t == t && rc->now().paused);
        rc->pause(false), rc->back_on_road(), rc->work(), rc->advance(0.02f);
        OK(rc->now().penalty >= RESET_COSTS && rc->now().resets > 0 && fabsf(rc->now().across) < 1.5f, "%.1f", rc->now().across);
        // a damaged ghost is no ghost
        auto haunted = [&] { rc->load(0), rc->work(), rc->go(), rc->work(); for (int i = 0; i < 200; i++) rc->advance(0.02f); return rc->now().phase == P_RACE && rc->now().ghost; };
        std::string g;
        OK(!vfs::read_file(rc->ghost_file(0), &g) && g.size() > 500, "%zu", g.size());
        for (size_t cut : {(size_t)0, (size_t)3, g.size() / 2}) {
            vfs::write_file(rc->ghost_file(0), g.substr(0, cut));
            OK(!haunted(), "%zu bytes", cut);
        }
        const std::string whole = g;
        for (char &c : g) c = (char)rng();
        vfs::write_file(rc->ghost_file(0), g);
        OK(!haunted() && rc->record(0).t == best);
        vfs::write_file(rc->ghost_file(0), whole);
        OK(haunted());
        // every sample the engine makes is heard as one: no silence while revving
        Synth *y = synth_new();
        int16_t b[160];
        long sum = 0;
        for (int i = 0; i < 100; i++) { synth_block(y, rc->now(), false, b, 160); for (int16_t s : b) sum += abs(s); }
        OK(sum > 16000, "%ld", sum);
        synth_free(y);
        g_stage.release(), stage_close();
    }
}
static void t_rallyapp()   // a stage from the list to the results
{
    using namespace rally;
    g_trial = {robot, 1};
    auto title = [](const char *t) { for (auto &w : wm::windows()) if (w.app == std::string("rally") && w.title.find(t) != std::string::npos) return true; return false; };
    for (auto &w : wm::windows()) wm::close_window(w.id);
    const size_t before = procs();
    for (int turn = 0; turn < 3; turn++) {   // closed and opened at once, in the middle of a drive
        const int pid = wm::launch("rally", "", true);
        OK(pid > 0 && until(4000, [&] { return title("Rally"); }), "%d", pid);
        usleep(400000);
        tap(41);
        OK(until(3000, [&] { return title(STAGES[0].name); }), "turn %d", turn);
        usleep(400000);
        tap(41);
        usleep(turn == 2 ? 4500000 : 700000);
        if (turn < 2) for (auto &w : wm::windows()) wm::close_window(w.id);
    }
    {   // a second one says it can't, closes at once, and the first goes on
        const int pid = wm::launch("rally", "", true);
        usleep(2000000);
        const int n = colours();
        OK(n > 5 && n < 150, "%d colours", n);
        for (auto &w : wm::windows()) if (w.pid == pid) wm::close_window(w.id);
        OK(until(1500, [&] { for (auto &w : wm::windows()) if (w.pid == pid) return false; return true; }));
        usleep(400000);
        tap(41);   // "Go on": it paused
        usleep(500000);
    }
    OK(colours() > 200, "%d", colours());
    wm::input_touch(true, 300, 200), usleep(400000), wm::input_touch(false, 300, 200);
    wm::input_touch(true, 296, 46), usleep(60000), wm::input_touch(false, 296, 46);   // pause
    usleep(500000);
    std::vector<Color> still(host::shown + 100 * 320, host::shown + 220 * 320);
    usleep(400000);
    OK(!memcmp(still.data(), host::shown + 100 * 320, still.size() * sizeof(Color)), "paused, and it still moves");
    tap(13);   // Del: on it goes
    usleep(700000);
    OK(memcmp(still.data(), host::shown + 100 * 320, still.size() * sizeof(Color)), "it doesn't go on");
    g_trial.hurry = 25;
    OK(until(25000, [] { return !cfg::get("rally.best.1", "").empty(); }), "never finished");
    g_trial = {};
    for (auto &w : wm::windows()) wm::close_window(w.id);
    OK(until(4000, [&] { return procs() <= before; }), "%zu processes, %zu before", procs(), before);
}

// ---------------------------------------------------------------- the level
static Level lies(float x, float y, float z, Level l = {})   // held like that for two seconds, mg
{
    static uint32_t t = 1000;
    const float a[3] = {x / 1000, y / 1000, z / 1000};
    for (int i = 0; i < 100; i++) l.feed(a, t += 20);
    return l;
}
static void t_level()
{
    auto near = [](float a, float b) { return fabsf(a - b) < 0.05f; };
    Level l;
    OK(!l.have);
    // the sensor's x is to the left, its y towards you: what's raised reads less than nothing on it
    l = lies(0, 0, 1000); OK(!l.edge && near(l.x, 0) && near(l.y, 0));
    l = lies(-87.2f, 0, 996.2f); OK(near(l.x, 5) && near(l.y, 0), "right side raised 5: %.2f %.2f", l.x, l.y);
    l = lies(0, -87.2f, 996.2f); OK(near(l.x, 0) && near(l.y, 5), "far side raised 5: %.2f %.2f", l.x, l.y);
    l = lies(87.2f, 173.6f, 981); OK(near(l.x, -5) && near(l.y, -10), "%.2f %.2f", l.x, l.y);
    l = lies(-89.8f, 0, 1026); OK(near(l.x, 5), "a sensor that reads 3%% too much: %.2f", l.x);
    // on each of its edges, level and 3 degrees off, its right end raised as you see it
    for (int q = 0; q < 4; q++) for (float d : {0.0f, 3.0f, -3.0f, 40.0f}) {
        const float t = (q * 90 + d) * 0.0174533f;
        l = lies(-1000 * sinf(t), -1000 * cosf(t), 20);
        OK(l.edge && l.quarter == q && near(l.e, d), "edge %d, %.0f: %d %.2f", q, d, l.quarter, l.e);
    }
    // it doesn't flicker between the two ways, nor between two edges
    l = lies(0, -810, 586); OK(!l.edge);
    l = lies(0, -1000, 0); OK(l.edge);
    l = lies(0, -810, 586, l); OK(l.edge, "back too soon");
    l = lies(0, -700, 714, l); OK(!l.edge);
    l = lies(-1000 * sinf(0.82f), -1000 * cosf(0.82f), 0, lies(0, -1000, 0)); OK(l.quarter == 0 && l.e > 46, "%d %.1f", l.quarter, l.e);
    l = lies(-1000 * sinf(0.9f), -1000 * cosf(0.9f), 0, l); OK(l.quarter == 1 && l.e < 0, "%d %.1f", l.quarter, l.e);
    // nonsense changes nothing; a hand is followed within a fifth of a second, a sensor's noise isn't seen
    l = lies(0, 0, 1000);
    for (float v : {0.0f, NAN, 9000.0f}) { const float a[3] = {v, v, v}; l.feed(a, 9000000); }
    OK(near(l.x, 0) && !l.edge);
    l = {};
    uint32_t t = 0;
    const float flat[3] = {0, 0, 1}, up[3] = {-0.1736f, 0, 0.9848f};
    l.feed(flat, t += 20);
    for (int i = 0; i < 10; i++) l.feed(up, t += 20);
    OK(l.x > 9, "%.1f of 10 after 0.2 s", l.x);
    Shown s;
    int changes = 0;
    float was = 0, worst = 0;
    l = lies(0, 0, 1000);
    for (int i = 0; i < 1000; i++) {
        const float a[3] = {((float)(rng() % 41) - 20) / 10000, ((float)(rng() % 41) - 20) / 10000, 1};   // 2 mg each way
        l.feed(a, 5000000 + (uint32_t)i * 20), worst = fmaxf(worst, fabsf(l.x));
        if (s(l.x) != was) was = s.v, changes++;
    }
    OK(worst < 0.1f && changes < 20, "%.3f, %d changes in 20 s", worst, changes);
}
static void t_levelapp()
{
    auto at = [](int x, int y) { return host::shown[y * 320 + x]; };
    const Color blue = th.accent;
    auto seen = [&](Color c, int *mx, int *my) { long n = 0, sx = 0, sy = 0; for (int y = 26; y < 192; y++) for (int x = 0; x < 180; x++) if (at(x, y) == c) n++, sx += x, sy += y; if (n) *mx = (int)(sx / n), *my = (int)(sy / n); return n; };
    int x0 = 0, y0 = 0, x = 0, y = 0;
    host::lay(0, 0, 1000);
    OK(wm::launch("level", "", true) > 0);
    OK(until(4000, [&] { return seen(th.good, &x0, &y0) > 300; }), "flat, and it isn't green");
    usleep(500000), seen(th.good, &x0, &y0);
    host::lay(-120, 0, 993);
    OK(until(2000, [&] { return seen(blue, &x, &y) > 300 && x > x0 + 20 && abs(y - y0) < 3; }), "right raised: the bubble goes right, %d %d from %d %d", x, y, x0, y0);
    host::lay(0, -120, 993);
    OK(until(2000, [&] { return seen(blue, &x, &y) > 300 && y < y0 - 20 && abs(x - x0) < 3; }), "far side raised: the bubble goes up, %d %d from %d %d", x, y, x0, y0);
    // zero, kept for the next time
    usleep(600000), tap(41);
    OK(until(1500, [&] { return seen(th.good, &x, &y) > 300; }) && abs(cfg::num("level.y", 0) - 690) < 15, "%d", cfg::num("level.y", 0));
    for (auto &w : wm::windows()) wm::close_window(w.id);
    OK(until(3000, [] { return wm::windows().empty(); }));
    wm::launch("level", "", true);
    OK(until(4000, [&] { return seen(th.good, &x, &y) > 300; }), "the zero is forgotten");
    usleep(400000), tap(41);   // (a key in the very moment the window comes up can still be the desktop's)
    OK(until(1500, [&] { return seen(blue, &x, &y) > 300 && y < y0 - 20; }) && !cfg::num("level.y", 1), "clearing the zero");
    // held: it stays as it was; let go: it doesn't. By key and by finger
    tap(55), usleep(200000), host::lay(0, 0, 1000), usleep(900000);
    OK(seen(blue, &x, &y) > 300 && y < y0 - 20, "it isn't held");
    wm::input_touch(true, 240, 217), usleep(60000), wm::input_touch(false, 240, 217);
    OK(until(2000, [&] { return seen(th.good, &x, &y) > 300; }), "it isn't let go");
    auto land = [&](int y) { return at(20, y) != th.bg; };
    // stood on its edge: land below, nothing above, and the other way about upside down
    host::lay(0, -1000, 0);
    OK(until(2000, [&] { return land(180) && !land(40); }), "on its edge");
    host::lay(0, 1000, 0);
    OK(until(2000, [&] { return !land(180) && land(40); }), "upside down");
    // Core 1 gone: it says so and goes on when it's back
    host::cut_wire(true);
    OK(until(6000, [&] { return !land(40); }), "an old reading stays");
    host::cut_wire(false);
    OK(until(9000, [&] { return land(40); }), "it doesn't come back");
    for (auto &w : wm::windows()) wm::close_window(w.id);
    OK(until(3000, [] { return wm::windows().empty(); }));
}

// ---------------------------------------------------------------- X-Ray
static void t_fractal()   // whole numbers against long double
{
    int wrong = 0, inside = 0, n = 0;
    for (int k = 0; k < 40; k++) {
        const double span = 3.4 / pow(2, k % 10), cx = -0.75 + (double)(rng() % 1000) / 4000, cy = (double)(rng() % 1000) / 2000 - 0.25;
        fractal::Piece p = {(int32_t)((cx - span / 2) * fractal::ONE), (int32_t)(cy * fractal::ONE), (int32_t)(span / 320 * fractal::ONE), 320, 150};
        uint8_t o[320];
        fractal::run(p, o);
        for (int i = 0; i < 320; i++, n++) {
            const long double cr = (long double)(p.x + (int64_t)p.step * i) / fractal::ONE, ci = (long double)p.y / fractal::ONE;
            long double r = 0, m = 0;
            int t = 0;
            for (; t < 150 && r * r + m * m <= 4; t++) { const long double a = r * r - m * m + cr; m = 2 * r * m + ci, r = a; }
            inside += !o[i];
            if (t >= 150 ? o[i] != 0 : !o[i] || (o[i] - 1) / 4 != t * 4 % 255 / 4) wrong++;
        }
    }
    OK(wrong < n / 100 && inside > 300, "%d of %d wrong, %d inside", wrong, n, inside);   // (the edge is a matter of the last bit)
    // its own ends: far outside, and the corners a picture can reach
    for (int x : {-6, -2, 2, 6, 7}) for (int y : {-7, -2, 0, 7}) { fractal::Piece p = {x * fractal::ONE, y * fractal::ONE, 1000, 16, 100}; uint8_t o[16]; fractal::run(p, o); OK(abs(x) + abs(y) < 3 || o[0], "%d %d", x, y); }
}
static void t_xray()
{
    auto at = [](int x, int y) { return host::shown[y * 320 + x]; };
    auto alike = [](const std::vector<uint16_t> &a, const uint16_t *b) { long n = 0; for (size_t i = 0; i < a.size(); i++) n += a[i] != b[i]; return n; };
    auto top = [] { return std::vector<uint16_t>(host::shown, host::shown + 320 * 240); };
    auto low = [] { return std::vector<uint16_t>(host::lower(), host::lower() + 240 * 135); };
    auto chord = [](int m, int k) { host::key(m, true), usleep(20000), tap(k), usleep(20000), host::key(m, false), usleep(60000); };
    auto finger = [](int x, int y) { wm::input_touch(true, x, y), usleep(60000), wm::input_touch(false, x, y), usleep(90000); };
    auto page = [&](int n) { chord(44, n); usleep(500000); };          // Alt 1..6
    // Core 1's new answers, and the frame that's spoilt
    std::string r;
    const uint8_t want[2] = {0, 16};
    OK(c1::rpc(bus::OP_TEST, want, 2, &r) == 2 && r.size() == 4096);
    fractal::Piece p = {-fractal::ONE, fractal::ONE / 5, fractal::ONE / 100, 200, 200};
    uint8_t mine[200];
    fractal::run(p, mine);
    OK(c1::rpc(bus::OP_FRACTAL, &p, sizeof p, &r) == 200 && r.size() == 200 && !memcmp(r.data(), mine, 200), "the chips don't agree");
    p.n = 512, p.most = 2000;
    OK(c1::rpc(bus::OP_FRACTAL, &p, sizeof p, &r) == -EINVAL, "it would keep Core 1 for too long");
    c1::watch(true);
    const uint32_t again = c1::status().resent;
    c1::spoil_next();
    OK(c1::rpc(bus::OP_TEST, want, 2, &r) == 2 && r.size() == 4096 && c1::status().resent == again + 1, "%u", c1::status().resent - again);
    c1::Passed f[128];
    const int n = c1::passed(f, 128);
    int spoilt = 0, whole = 0, answers = 0;
    for (int i = 0; i < n; i++) if (f[i].type == bus::T_REQ && f[i].len == 13) f[i].spoilt ? spoilt++ : whole++; else if (f[i].type == bus::T_REP && f[i].up) answers += f[i].len == 4096 + 6 + 8;
    OK(spoilt == 1 && whole == 1 && answers == 1, "%d %d %d of %d", spoilt, whole, answers, n);
    c1::watch(false);
    OK(c1::passed(f, 128) == 0);

    // every page draws, moves, and has something of its own below
    cfg::set("xray.page", 0);
    OK(wm::launch("xray", "", true) > 0);
    usleep(1500000);
    std::vector<uint16_t> was;
    for (int i = 0; i < 6; i++) {
        page(1 + i);
        auto a = top();
        OK(until(4000, [&] { return alike(a, host::shown) > 60; }), "page %d stands still", i + 1);
        OK(alike(was.empty() ? std::vector<uint16_t>(320 * 240) : was, a.data()) > 5000, "page %d looks like the one before", i + 1);
        OK(cfg::num("xray.page", -1) == i, "page %d: %d", i + 1, cfg::num("xray.page", -1));
        was = a;
        long lit = 0;
        for (int k = 0; k < 240 * 135; k++) lit += host::lower()[k] != host::lower()[0];
        OK(lit > 400, "nothing below on page %d: %ld", i + 1, lit);
        OK(c1::mon_stat().on == (i == 4), "the radio on page %d", i + 1);
        // Opt B: the keys, and back
        auto l = low();
        chord(43, 49), usleep(400000);
        OK(alike(l, host::lower()) > 3000, "Opt B on page %d", i + 1);
        chord(43, 49), usleep(300000);
    }
    // Inside: a tap chooses, a drag turns, a key lights up
    page(1), usleep(2000000);
    auto l = low();
    tap(54), usleep(300000);
    OK(alike(l, host::lower()) > 300, "another part");
    // Link: filling it moves far more than looking at it does
    page(2), usleep(700000);
    auto st = c1::status();
    usleep(1000000);
    const uint32_t calm = c1::status().tx - st.tx;
    tap(55), usleep(200000), st = c1::status(), usleep(1000000);
    const uint32_t full = c1::status().tx - st.tx;
    OK(full > calm * 3 && full > 300000, "%u, then %u", calm, full);
    tap(55), usleep(300000), st = c1::status(), usleep(600000);
    OK(c1::status().tx - st.tx < full / 4, "it doesn't stop");
    const uint32_t re = c1::status().resent;
    tap(41);
    OK(until(3000, [&] { return c1::status().resent > re; }), "Enter spoils one");
    // Memory: Find comes to the two pictures 320 wide and the one 100 wide, each once, lined up
    page(4), usleep(400000);
    tap(41);
    OK(until(4000, [&] { return at(150, 180) == 0xFFE0 && at(4, 60) != 0xFFE0; }), "the first picture: %04x", at(150, 180));
    usleep(900000);
    OK((at(3, 60) & 31) > 20 && at(290, 60) >> 11 > 24, "it isn't lined up: %04x %04x", at(3, 60), at(290, 60));
    tap(41), usleep(2500000);
    int cols = 0;
    for (int x = 1; x < 300; x++) cols += at(x, 150) == 0xFFE0 - 900 && at(x - 1, 150) != 0xFFE0 - 900;
    OK(cols >= 1, "the second one, %d", cols);
    // Air: names below, one channel held
    page(5), usleep(2500000);
    finger(200, 225);
    OK(until(1500, [] { return c1::mon_stat().channel > 1; }), "a tap on a channel");
    // Fractal: raced, then in by a finger
    page(6), usleep(700000);
    auto a = top();
    tap(41), usleep(2500000);
    finger(160, 120), usleep(900000);
    OK(alike(a, host::shown) > 20000, "closer");
    chord(43, 52), usleep(600000);         // half a screen
    for (int i = 0; i < 6; i++) page(1 + i);
    for (int k = 0; k < 150; k++) {        // anything, anywhere
        const uint32_t v = rng();
        if (v % 3 == 0) finger((int)(v >> 8) % 160, 30 + (int)(v >> 16) % 200);
        else if (v % 3 == 1) { static const int K[] = {41, 55, 39, 53, 52, 54, 11, 12, 48}; tap(K[(v >> 8) % 9]); }
        else if (v % 9 == 2) chord(44, 1 + (int)(v >> 8) % 6);
        usleep(4000);
    }
    OK(wm::windows().size() == 1, "%zu", wm::windows().size());
    host::cut_wire(true), usleep(3500000), page(5);
    host::cut_wire(false);
    OK(until(9000, [] { return c1::status().online; }));
    for (auto &w : wm::windows()) wm::close_window(w.id);
    OK(until(3000, [] { return wm::windows().empty(); }));
    OK(until(2000, [] { return !c1::mon_stat().on; }), "the radio stays on");
}

// ---------------------------------------------------------------- the Academy
static std::string sd_file(const std::string &n) { return std::string(getenv("TANDEM_ROOT")) + "/../sd/" + n; }
static std::string slurp(const std::string &p) { std::string o; if (FILE *f = fopen(p.c_str(), "rb")) { char b[65536]; for (size_t k; (k = fread(b, 1, sizeof b, f)) > 0;) o.append(b, k); fclose(f); } return o; }
static void spit(const std::string &p, const std::string &d) { if (FILE *f = fopen(p.c_str(), "wb")) { fwrite(d.data(), 1, d.size(), f); fclose(f); } }
static void t_academy()
{
    using namespace academy;
    const auto on = [] { return false; };
    // words there and back
    OK(utf8("caf\xE9 \x93x\x94 \x96 \x80") == "caf\u00e9 \u201cx\u201d \u2013 \u20ac" && cp1252(utf8("caf\xE9 \x93x\x94 \x96 \x80")) == "caf\xE9 \x93x\x94 \x96 \x80");
    OK(search_key("  \xC9l\xE8ve, C++ &  Stra\xDF" "e \xC6on ") == "eleve c strasse aeon", "%s", search_key("  \xC9l\xE8ve, C++ &  Stra\xDF" "e \xC6on ").c_str());
    // the old Academy's file is read, what isn't ours stays in it, and it reads ours
    Progress g;
    g.read("zoom=90\nbright=80\nlast=12\nb=6 3 0 666 1 05\nb=12 2 0 0 2 \n");
    OK(g.last == 12 && g.clock == 2 && g.of.size() == 2 && g.of[6].chapter == 3 && g.of[6].count() == 2 && g.of[6].is_done(0) && !g.of[6].is_done(1) && g.of[6].is_done(2) && !g.of[6].place);
    g.of[6].place = 4321, g.of[6].set(17, true), g.of[6].set(0, false), g.of[6].set(900, false);
    const std::string text = g.text();
    Progress h;
    h.read(text);
    OK(text.find("zoom=90\nbright=80\n") == 0 && text.find("b=6 3 0 0 1 040002\n") != std::string::npos && h.text() == text && h.of[6].place == 4321 && h.of[6].count() == 2, "%s", text.c_str());
    h.read("b=6 5 0 0 9 07\nat=6 3 4321\nb=-4 1 0 0 1\nb=\nat=9 9 9\n\r\n");
    OK(h.of.size() == 1 && !h.of[6].place && h.of[6].count() == 3, "a place in another lesson");

    Pack p;
    if (!p.open("/mnt/sd/academy")) { printf("  no pack: the rest is left out\n"); return; }
    Subject root, s;
    OK(p.subject(0, &root) && root.subs.size() == 10 && p.field(0) == -1);
    int in = 0;
    for (int i = 0; i < p.subjects; i++) { OK(p.subject(i, &s) && !s.name.empty()); in += (int)s.books.size(); if (i) OK(p.field(i) > 0, "%d %s", i, s.name.c_str()); }
    OK(in > 0 && !p.subject(p.subjects, &s) && !p.subject(-1, &s));
    int lessons = 0;
    for (int i = 0; i < p.books; i++) {
        Book b;
        Brief q;
        OK(p.book(i, &b) && p.brief(i, &q) && b.b.title == q.title && !q.title.empty() && (int)b.ch.size() == q.lessons && b.b.field == q.field);
        for (size_t c = 0; c < b.ch.size(); c++) { PageRef r; OK(p.page((int)b.ch[c].page, &r) && r.book == i && r.chapter == (int)c, "course %d lesson %zu", i, c); lessons++; }
    }
    OK(lessons > 1000);
    // every fourth lesson, at some width and size: heights add up, nothing outside, the places come back
    int pics = 0, seen = 0;
    for (int i = 0; i < p.pages; i += 4) {
        Lesson l, m;
        const int w = i % 3 ? 320 : 160, z = i / 4 % 3;
        OK(l.load(p, i, w, z, i % 8 ? "A course" : "", on) == Lesson::OK, "page %d", i);
        OK(l.title() == p.page_title(i), "%s / %s", l.title().c_str(), p.page_title(i).c_str());
        std::vector<Frag> f;
        int y = 0;
        bool good = true;
        for (int b = 0; b < l.n; b++) {
            f.clear();
            good &= l.b[b].y == y && l.lay(b, &f) == l.b[b].h, y += l.b[b].h;
            for (auto &q : f) good &= q.x >= 0 && q.x + q.w <= w && q.y >= 0 && q.y <= l.b[b].h + 2 && (q.link < 0 || l.links[(size_t)q.link].block == b);
            if (l.b[b].h && l.b[b].kind != KICKER) good &= l.at_byte(l.b[b].off) == b && l.at_y(l.b[b].y) == b;
        }
        OK(good && y == l.height, "page %d", i);
        OK(m.again(l, 320, 1, on) == Lesson::OK && m.n == l.n && m.pics.size() == l.pics.size() && m.links.size() == l.links.size() && m.width == 320);
        for (size_t k = 0; k < m.pics.size(); k += 9) {
            uint8_t *x = p.picture(m.pics[k].ref, m.pics[k].w, m.pics[k].h);
            OK(x, "picture %u", (unsigned)m.pics[k].id); pics++;
            port::big_free(x);
        }
        seen++;
        OK(l.load(p, i, w, z, "", [] { return true; }) == Lesson::STOPPED);
    }
    printf("  %d lessons, %d pictures\n", seen, pics);
    Lesson none;
    OK(none.load(p, p.pages, 320, 1, "", on) == Lesson::GONE && none.load(p, -1, 320, 1, "", on) == Lesson::GONE);
    // looked for
    auto v = p.search("Calculus", 40, on);
    Brief b;
    OK(!v.empty() && v[0].course && p.brief(v[0].id, &b) && b.title == "Calculus", "%zu", v.size());
    v = p.search("vector calc", 40, on);
    OK(!v.empty() && !v[0].course && p.page_title(v[0].id).find("Vector") != std::string::npos);
    OK(p.search("zzzzqq", 40, on).empty() && p.search(" ,. ", 40, on).empty() && p.search("a", 5, on).size() == 5 && p.search("a", 5, [] { return true; }).empty());
    // a drawing: it's the same whichever way it's scrolled to, and says which links are where
    {
        Shelf shelf;
        Page a, c;
        Lesson l;
        const int page = v[0].id;
        l.load(p, page, 320, 1, "x", on);
        const Look k = {th.bg, th.text, th.dim, th.accent, th.sel, th.card, th.line, true};
        std::vector<Color> one(320 * 200), two(320 * 200);
        Gfx ga(one.data(), 320, 200), gc(two.data(), 320, 200);
        const auto settle = [&](Page &q, Gfx &t, int top) { for (int i = 0; i < 20; i++) { t.fill(k.bg); if (q.draw(t, l, {0, 0, 320, 200}, top, k, shelf, -1)) return true; academy::Picture w; while (shelf.next(&w)) { auto m = std::make_shared<Image>(); m->id = w.id, m->w = w.w, m->h = w.h, m->mask = w.mask, m->px = p.picture(w.ref, w.w, w.h); shelf.put(m); } } return false; };
        for (int y = 0; y < l.height; y += 137) OK(settle(a, ga, y));
        for (int y = l.height; y > 0; y -= 211) { settle(c, gc, y), settle(a, ga, y); OK(one == two, "at %d", y); }
        OK(shelf.bytes() <= shelf.budget);
    }
    // damaged: never more than "it can't be read"
    const char *const F[] = {"books.idx", "books.bin", "subjects.idx", "subjects.bin", "pages.idx", "pages.bin", "images.idx", "search.idx", "search.bin", "info.txt"};
    std::vector<std::string> whole;
    for (auto f : F) whole.push_back(slurp(sd_file(std::string("academy/") + f)));
    const std::string part = slurp(sd_file("academy/images0.bin")).substr(0, 1 << 20);
    mkdir(sd_file("hurt").c_str(), 0755);
    spit(sd_file("hurt/images0.bin"), part);
    int opened = 0, read = 0, not_ = 0;
    for (int t = 0; t < 24; t++) {
        for (size_t i = 0; i < whole.size(); i++) {
            std::string d = whole[i];
            const size_t hits = t % 3 == 2 ? d.size() / 40 : t % 3 ? 1 + d.size() / 3000 : 0;
            for (size_t k = 0; k < hits; k++) d[rng() % d.size()] = (char)rng();
            if (t % 3 == 0 && rng() % 2) d.resize(rng() % d.size());
            spit(sd_file(std::string("hurt/") + F[i]), d);
        }
        Pack q;
        if (!q.open("/mnt/sd/hurt")) continue;
        opened++;
        Subject u;
        Book bk;
        Brief br;
        for (int i = -1; i <= q.subjects; i++) q.subject(i, &u), q.field(i);
        for (int i = -1; i <= q.books; i++) q.book(i, &bk), q.brief(i, &br);
        for (int i = 0; i < 40; i++) {
            Lesson l;
            const int e = l.load(q, (int)(rng() % (unsigned)(q.pages + 1)), 320, 1, "x", on);
            if (e) { not_++; continue; }
            read++;
            for (size_t k = 0; k < l.pics.size(); k += 5) port::big_free(q.picture(l.pics[k].ref, l.pics[k].w, l.pics[k].h));
        }
        for (auto w : {"calc", "a", "zebra"}) q.search(w, 40, on);
    }
    printf("  damaged: %d of 24 open, %d lessons read, %d refused\n", opened, read, not_);
    OK(opened > 4 && read > 20 && not_ > 20);
    // lines nobody made: any bytes at all are set without harm
    {
        std::string page = "Any\n";
        for (int i = 0; i < 60000; i++) { const unsigned r = rng(); page += (char)(r % 5 ? r % 7 ? 'a' + r % 26 : ' ' : r % 32); }
        std::string z;   // stored, not squeezed
        for (size_t a = 0; a < page.size(); a += 60000) { const size_t n = std::min<size_t>(60000, page.size() - a); const bool last = a + n == page.size(); z += (char)last, z += (char)n, z += (char)(n >> 8), z += (char)~n, z += (char)(~n >> 8), z += page.substr(a, n); }
        for (size_t i = 0; i < whole.size(); i++) spit(sd_file(std::string("hurt/") + F[i]), whole[i]);
        std::string idx(20, 0);
        const uint32_t n[2] = {(uint32_t)z.size(), (uint32_t)page.size()};
        memcpy(&idx[8], n, 8), idx[18] = idx[19] = (char)0xFF;
        spit(sd_file("hurt/pages.idx"), idx), spit(sd_file("hurt/pages.bin"), z);
        Pack q;
        OK(q.open("/mnt/sd/hurt"));
        for (int w : {100, 160, 320}) { Lesson l; OK(l.load(q, 0, w, w % 3, "x", on) == Lesson::OK && l.height > 1000); Page a; Shelf sh; std::vector<Color> px((size_t)w * 200); Gfx gg(px.data(), w, 200); const Look k = {0, 1, 2, 3, 4, 5, 6, false}; for (int y = -300; y < l.height + 300; y += 190) a.draw(gg, l, {0, 0, w, 200}, y, k, sh, 3); }
    }
    for (auto f : F) unlink(sd_file(std::string("hurt/") + f).c_str());

    // the app itself. Only the title at the top says where it is; the rest is in the file it leaves
    const auto name = [] { for (auto &w : wm::windows()) if (w.app == "academy") return w.title; return std::string(); };
    const auto progress = [] { return slurp(sd_file("academy_progress.txt")); };
    const auto finger = [](int x, int y) { wm::input_touch(true, x, y), usleep(60000), wm::input_touch(false, x, y), usleep(120000); };
    int calc = -1;
    for (int i = 0; i < p.books; i++) if (p.brief(i, &b) && b.title == "Calculus") calc = i;
    const std::string line = os::format("b=%d ", calc);
    spit(sd_file("academy_progress.txt"), "zoom=110\nlast=-1\n");
    OK(wm::launch("academy", "calculus") > 0);
    OK(until(4000, [&] { return !name().empty(); }));
    sleep(1);
    tap(41);
    OK(until(4000, [&] { return name() == "Calculus"; }), "the course: %s", name().c_str());
    usleep(500000), tap(41);
    OK(until(4000, [&] { return progress().find(line + "0 ") != std::string::npos; }), "it begins: %s", progress().c_str());
    OK(progress().find("zoom=110\n") != std::string::npos);
    tap(key_raw('n'));
    OK(until(4000, [&] { return progress().find(line + "1 0 0 2 01") != std::string::npos; }), "the next: %s", progress().c_str());
    usleep(400000);
    for (int i = 0; i < 3; i++) tap(55), usleep(700000);
    OK(wm::windows().size() == 1);
    for (auto &w : wm::windows()) wm::close_window(w.id);
    OK(until(3000, [] { return wm::windows().empty(); }) && until(2000, [&] { return progress().find(os::format("at=%d 1 ", calc)) != std::string::npos; }), "the place: %s", progress().c_str());
    // again: carried on from the first page, with a finger
    wm::launch("academy");
    OK(until(4000, [&] { return name() == "Academy"; }));
    sleep(1);
    finger(160, 150);
    OK(until(4000, [&] { return name() == "Calculus"; }), "carrying on: %s", name().c_str());
    usleep(700000);
    const std::string at = progress().substr(progress().find("at="));
    OK(at.compare(0, at.rfind(' '), os::format("at=%d 1", calc)) == 0 && atoi(at.c_str() + at.rfind(' ')) > 100, "%s", at.c_str());
    // through everything a finger can reach in a lesson and back; it's still there
    finger(302, 45), usleep(300000), tap(13), usleep(300000);
    tap(key_raw('=')), tap(key_raw('=')), tap(key_raw('\\')), usleep(500000);
    OK(cfg::num("academy.text", 1) == 2 && cfg::num("academy.paper", 0) == 1);
    tap(key_raw('c')), usleep(300000), tap(13), usleep(200000);
    for (int i = 0; i < 6; i++) tap(13), usleep(150000);
    OK(until(2000, [&] { return name() == "Academy"; }), "back at the first page: %s", name().c_str());
    OK(until(2000, [] { for (auto &w : wm::windows()) if (w.focused) return false; return true; }) && wm::windows().size() == 1, "and from there Del is home, with it still open");
    wm::launch("academy");
    OK(until(3000, [] { for (auto &w : wm::windows()) if (w.focused) return true; return false; }));
    usleep(500000);
    // words in any order find it too
    tap(key_raw('j')), usleep(100000);
    for (char c : std::string("upiter solar")) tap(key_raw(c));
    usleep(1200000), tap(41);
    OK(until(4000, [&] { return name() == "Solar System"; }), "jupiter solar: %s", name().c_str());
    OK(wm::windows().size() == 1);
    for (auto &w : wm::windows()) wm::close_window(w.id);
    OK(until(3000, [] { return wm::windows().empty(); }));
    size_t n0 = 0;
    OK(until(3000, [&] { std::string z; n0 = procs(&z); os::proc_lock(); bool left = false; for (int q : os::pids()) if (os::Proc *o = os::find(q)) left |= o->comm == "academy-read"; os::proc_unlock(); return !left; }), "its reader stays (%zu)", n0);
}

static bool same(const md::Doc &a, const md::Doc &b)
{
    if (a.out != b.out || a.height != b.height || a.blocks.size() != b.blocks.size() || a.frags.size() != b.frags.size()) return false;
    for (size_t i = 0; i < a.frags.size(); i++) { const md::Frag &p = a.frags[i], &q = b.frags[i]; if (p.x != q.x || p.y != q.y || p.n != q.n || p.off != q.off || p.face != q.face || p.dim != q.dim) return false; }
    return true;
}
static bool whole_letters(const std::string &s)
{
    for (size_t i = 0; i < s.size();) { const uint8_t c = (uint8_t)s[i]; const int n = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 0; if (!n || i + (size_t)n > s.size()) return false; for (int k = 1; k < n; k++) if (((uint8_t)s[i + (size_t)k] & 0xC0) != 0x80) return false; i += (size_t)n; }
    return true;
}
static void t_microai()
{
    // ---- what's sent is JSON whatever was typed
    std::string junk;
    for (int i = 0; i < 4000; i++) junk += (char)(rng() % 255 + 1);
    ai::Setup u;
    u.mind = "I live in \"Lisbon\"\\\n";
    for (const std::string &q : {junk, std::string("a\"b\\c\n\t\x01 \xC3\xA9 \xF0\x9F\x8E\x89 \xED\xA0\x80 \xC0\x80 \xE2\x82")}) {
        const std::string b = ai::body({{true, "one"}, {false, "two"}, {true, q}}, u, 0, 1798594426);
        cJSON *j = cJSON_ParseWithLength(b.data(), b.size());
        OK(j && whole_letters(b));
        const cJSON *m = cJSON_GetObjectItem(j, "messages");
        OK(cJSON_GetArraySize(m) == 4 && !strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(m, 2), "role")->valuestring, "assistant"));
        OK(strstr(cJSON_GetObjectItem(cJSON_GetArrayItem(m, 0), "content")->valuestring, "Lisbon") && strstr(cJSON_GetObjectItem(cJSON_GetArrayItem(m, 0), "content")->valuestring, "2026"));
        cJSON_Delete(j);
    }
    std::vector<ai::Turn> many;
    for (int i = 0; i < 41; i++) many.push_back({!(i & 1), std::string(10000, 'x')});
    const std::string big = ai::body(many, u, 1, 0);
    OK(big.size() < 135000 && big.size() > 100000 && big.find("\"role\":\"user\"") < big.find("\"role\":\"assistant\"") && big.find("1970") == std::string::npos, "%zu", big.size());

    // ---- the stream, cut anywhere
    const std::string sse = "data: {\"choices\":[{\"delta\":{\"content\":\"Caf\xC3\xA9 \\u2192\"}}]}\r\n\r\n: a comment\n\ndata: {\"choices\":[{\"delta\":{}}]}\n\ndata:{\"choices\":[{\"delta\":{\"content\":\" ok\"},\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\ndata: {\"choices\":[{\"delta\":{\"content\":\"no\"}}]}\n\n";
    for (size_t k = 0; k <= sse.size(); k++) {
        ai::Stream st;
        st.feed(sse.data(), k), st.feed(sse.data() + k, sse.size() - k);
        OK(st.text == "Caf\xC3\xA9 \xE2\x86\x92 ok" && st.finish == "stop" && st.done, "cut at %zu: %s", k, st.text.c_str());
    }
    for (int i = 0; i < 3000; i++) { std::string t = sse; for (int k = 0; k < 6; k++) t[rng() % t.size()] = (char)rng(); ai::Stream st; st.feed(t.data(), t.size()); ai::error_of(t); }
    { ai::Stream st; const std::string e = "data: {\"error\":{\"code\":503,\"message\":\"Busy\"}}\n\n"; st.feed(e.data(), e.size()); OK(st.error == "Busy"); }
    OK(ai::error_of("[{\"error\":{\"message\":\"no\"}}]") == "no" && ai::error_of("<html>").empty() && ai::error_of("").empty());

    // ---- Markdown: laid out while it comes is the same as all at once
    const std::string docs[] = {
        "# Title\nSome **bold** and *it* and `code` words that are long enough to go over a line or two, really.\nNext line.  \nHard.\n\n- one\n- two\n  - deep\n    1. deeper\n- [ ] open\n- [x] done\n\n> quoted\n> more\n\n```c\nint main() { return 0; } // a comment that's much too long for a single line of code here\n\tx\n```\n\nEnd [link](https://a.b/c_(d)) \xF0\x9F\x8E\x89 \xE2\x86\x92 snake_case_name 2*3*4 a * b\n",
        "| A | Bee | C |\n|---|:-:|--:|\n| 1 | two words | `x|y` |\n| **b** | | 3 |\n\nafter\n\n| Name | What it does in some detail | Why anybody would want that at all | More of it | Even more |\n|--|--|--|--|--|\n| a-rather-long-name | explanation | becauseofthisverylongwordhere | anotherverylongwordindeed | end |\n",
        "a | b\n--- | ---\n1 | 2\n***\n~~~\nopen code\n``` not the end\n", "****\n**a\n*b*c**\n_x_y_ __z__ \\*no\\* <br>x &amp; y\n[a](b [c]( ![i](http://x/y.png)\n1. a\n10. b\n100. c\n", "- a\n\n  goes on\n\n- b\ntail\n#nohead\n####### seven\n###\n"};
    for (auto &d : docs)
        for (int w : {60, 200, 296}) {
            md::Doc grown;
            for (size_t n = 1; n <= d.size(); n += 1 + rng() % 3) {
                const std::string part = d.substr(0, n);
                md::Doc at_once;
                grown.set(part, w, true, true), at_once.set(part, w, false, true);
                OK(same(grown, at_once), "width %d, %zu bytes of: %.30s", w, n, d.c_str());
            }
            md::Doc end;
            grown.set(d, w, true, false), end.set(d, w);
            OK(same(grown, end), "the end, width %d: %.30s", w, d.c_str());
            OK(whole_letters(end.out) && end.height > 0);
            if (w > 60) OK(end.widest() <= w + 1, "%d in %d: %.30s", end.widest(), w, d.c_str());
        }
    md::Doc m;
    m.set("Some **bold** and `code`, 2*3*4 and snake_case_name.", 296);
    OK(m.out == "Some bold and code, 2*3*4 and snake_case_name.", "%s", m.out.c_str());
    m.set("a \\* b [t](https://x.y/z) \xE2\x9C\x85", 296);
    OK(m.out == "a * b t (x.y/z) \xE2\x9C\x93", "%s", m.out.c_str());
    m.plain("**as typed** _x_\nnew", 296);
    OK(m.out == "**as typed** _x_\nnew" && m.height == 2 * md::LH);
    OK(md::code_in("x\n```sh\nls -l\n```\ny\n```\nb\n```\n") == "b\n" && md::code_in("none").empty() && md::code_in("```\nopen") == "open\n");
    std::vector<Color> px(320 * 200);
    Gfx g(px.data(), 320, 200);
    static const char MARKS[] = "*_`#>|-[]()!~<&\\\n\n  1.x \xC3\xA9";
    for (int i = 0; i < 1500; i++) {
        std::string t;
        for (int k = 0; k < 160; k++) t += i & 1 ? MARKS[rng() % (sizeof MARKS - 1)] : (char)(rng() % 255 + 1);
        md::Doc a, b;
        for (size_t n = 7; n < t.size(); n += 7) a.set(t.substr(0, n), 180, true, true);
        a.set(t, 180, true), b.set(t, 180);
        OK(same(a, b), "random %d", i);
        a.draw(g, 4, -(int)(rng() % 200), 0xFFFF);
    }
    { std::string t; for (int i = 0; i < 20000; i++) t += "["; for (int i = 0; i < 20000; i++) t += "](b)"; const uint32_t t0 = os::millis(); m.set(t, 296); printf("  20,000 links in links: %u ms\n", os::millis() - t0); }

    // ---- chats on the card
    ai::Chat c;
    c.title = "T", c.said = {{true, "### You\n### Not a heading\nq", ""}, {false, "### A heading\ntext\n### You\nmore", "Gemini 3.8 Flash"}, {true, "last", ""}};
    const ai::Chat r = ai::read(ai::write(c));
    OK(r.title == "T" && r.said.size() == 3 && r.said[1].by == "Gemini 3.8 Flash" && r.said[1].text == "### A heading\ntext\n ### You\nmore" && r.said[2].text == "last" && r.said[0].text == " ### You\n ### Not a heading\nq", "%s", ai::write(r).c_str());
    OK(ai::write(ai::read(ai::write(r))) == ai::write(r));
    const ai::Chat old = ai::read("# MicroAI chat\r\n\r\n### You\r\n\r\nHow\r\n\r\n### claude\r\n\r\nSo\r\n");
    OK(old.title == "How" && old.said.size() == 2 && old.said[1].by == "claude" && old.said[1].text == "So");
    for (int i = 0; i < 500; i++) { std::string t; for (int k = (int)(rng() % 120); k-- > 0;) t += "\xC3\xA9"; OK(whole_letters(ai::title_of(t + " x")) && ai::title_of(t).size() < 90); ai::read(junk.substr(rng() % 3000, rng() % 900)); }
    OK(ai::key_in("a = b\n Gemini_Key =  k1 \n") == "k1" && ai::key_in("").empty());

    // ---- asking
    const char *base = getenv("GEMINI");
    if (!base) { printf("  no pretend Gemini: the rest is left out (tests.sh has one)\n"); return; }
    ai::g_base = base, ai::g_patience = 5;
    u.key = "good";
    const auto ask = [&](const char *q, const char *key = "good") {
        auto a = std::make_shared<ai::Answer>();
        ai::Setup s = u;
        s.key = key;
        ai::forget_busy();
        os::spawn("microai-ask", "microai-ask", 28 * 1024, 0, [a, q = std::string(q), s] { return ai::ask(a, {{true, q}}, s); });
        OK(until(15000, [&] { std::lock_guard<std::mutex> lk(a->mx); return a->state >= ai::Answer::DONE; }), "%s", q);
        return a;
    };
    auto a = ask("Why is the sky blue?");
    OK(a->state == ai::Answer::DONE && a->model == 0 && a->text.find("orange and red**.") != std::string::npos && a->text.find("\xE2\x81\xB4") != std::string::npos && a->trouble.empty() && a->swapped.empty(), "%s", a->text.c_str());
    for (const char *q : {"busy", "daily", "gone", "silent", "nothing"}) { a = ask(q); OK(a->state == ai::Answer::DONE && a->model == 1 && !a->text.empty() && a->swapped.compare(0, 16, "Gemini 3.8 Flash") == 0, "%s: %d %d %s", q, a->state, a->model, a->swapped.c_str()); }
    a = ask("allbusy");
    OK(a->state == ai::Answer::FAILED && a->why == ai::Answer::BUSY);
    a = ask("hello", "wrong");
    OK(a->state == ai::Answer::FAILED && a->why == ai::Answer::KEY);
    a = ask("refuse");
    OK(a->state == ai::Answer::FAILED && a->why == ai::Answer::REFUSED);
    a = ask("endless");
    OK(a->state == ai::Answer::DONE && a->trouble.find("cut off") != std::string::npos);
    a = ask("drop this answer somewhere in the middle");
    OK(a->state == ai::Answer::DONE && !a->text.empty() && a->trouble.find("broke off") != std::string::npos, "%s", a->trouble.c_str());
    ai::g_base = "http://127.0.0.1:9";
    a = ask("nobody there");
    OK(a->state == ai::Answer::FAILED && a->why == ai::Answer::NETWORK);
    ai::g_base = base, ai::g_patience = 100, ai::forget_busy();

    // ---- the app
    const auto name = [] { for (auto &w : wm::windows()) if (w.app == "microai") return w.title; return std::string(); };
    const auto words = [](const char *s) { for (; *s; s++) tap(key_raw(*s)); };
    const auto ctrl = [](char c) { host::key(42, true), usleep(20000), tap(key_raw(c)), host::key(42, false), usleep(150000); };
    const auto chats = [] { std::vector<std::string> v; vfs::list("/mnt/sd/microai/chats", v); return v; };
    const auto chat = [&](size_t i) { const auto v = chats(); std::string t; if (i < v.size()) vfs::read_file("/mnt/sd/microai/chats/" + v[i], &t); return t; };
    const auto log = [] { return slurp(sd_file("asked")); };
    const auto running = [] { os::proc_lock(); bool y = false; for (int q : os::pids()) if (os::Proc *o = os::find(q)) y |= o->comm == "microai-ask" && o->state != os::St::ZOMBIE; os::proc_unlock(); return y; };
    // no key yet: it's typed, and only its owner can read it
    OK(wm::launch("microai") > 0);
    OK(until(4000, [&] { return name() == "MicroAI"; }));
    sleep(1);
    words("abcdefghijklmnopqrstuvwxyz"), tap(41);
    std::string key;
    vfs::Stat st;
    std::string path;
    OK(until(3000, [&] { for (const char *h : {"/home/deck", "/root"}) if (!vfs::stat(std::string(h) + "/.config/microai/key", &st)) { path = std::string(h) + "/.config/microai/key"; return true; } return false; }), "no key file");
    OK(!vfs::read_file(path, &key) && key == "abcdefghijklmnopqrstuvwxyz\n" && (st.mode & 0777) == 0600, "%o", st.mode);
    // without Wi-Fi it says so, and the question is kept
    usleep(400000), words("sky"), tap(41);
    OK(until(3000, [&] { return name() == "sky" && chat(0).find("### You\n\nsky") != std::string::npos; }), "%s", chat(0).c_str());
    OK(!running());
    nm::join("Harbour House", "lighthouse");
    OK(until(8000, [] { return nm::status().state == nm::ONLINE; }));
    const size_t before = log().size();
    ctrl('r');
    OK(until(5000, [&] { return chat(0).find("orange and red**.") != std::string::npos; }), "%s", chat(0).c_str());
    OK(log().size() > before && chats().size() == 1);
    // more in the same chat; the whole of it goes along
    words("and slow"), tap(41);
    OK(until(3000, running));
    sleep(1), tap(41);                         // Enter stops it
    OK(until(1500, [&] { return !running(); }), "still asking");
    OK(until(2000, [&] { return chat(0).find("### You\n\nand slow\n\n### Gemini 3.8 Flash\n\nword") != std::string::npos; }), "%s", chat(0).c_str());
    OK(log().find("\"n\": 4, \"q\": \"and slow\"") != std::string::npos, "%s", log().c_str());
    // from outside; from the home screen the answer is told
    OK(wm::launch("microai", "pause then") > 0);
    OK(until(3000, [&] { return name() == "pause then" && running(); }), "%s", name().c_str());
    wm::go_home();
    OK(until(9000, [] { for (auto &n : wm::notes()) if (n.app == "microai" && n.text.find("pause then") != std::string::npos) return true; return false; }), "nobody was told");
    OK(until(2000, [&] { return chats().size() == 2; }));
    // the chats: open one, delete one
    wm::launch("microai"), usleep(700000);
    ctrl('o'), usleep(500000), tap(53), usleep(100000), tap(41);
    OK(until(3000, [&] { return name() == "sky"; }), "%s", name().c_str());
    ctrl('o'), usleep(400000), tap(key_raw('m')), usleep(300000), tap(key_raw('d')), usleep(100000), tap(41), usleep(300000);
    OK(chats().size() == 2, "deleted without asking");
    tap(key_raw('/')), usleep(100000), tap(41), usleep(200000);
    if (chats().size() == 2) tap(key_raw(',')), usleep(100000), tap(41);   // whichever side it's on
    OK(until(3000, [&] { return chats().size() == 1; }), "%zu", chats().size());
    // closed in the middle of an answer: that much is kept
    ctrl('n'), usleep(300000), words("slow again"), tap(41);
    OK(until(3000, running));
    sleep(1);
    for (auto &w : wm::windows()) wm::close_window(w.id);
    OK(until(3000, [] { return wm::windows().empty(); }) && until(2000, [&] { return !running(); }));
    OK(until(3000, [&] { for (size_t i = 0; i < chats().size(); i++) if (chat(i).find("slow again\n\n### Gemini 3.8 Flash\n\nword") != std::string::npos) return true; return false; }), "what had come wasn't kept");
    OK(until(3000, [] { os::proc_lock(); bool left = false; for (int q : os::pids()) if (os::Proc *o = os::find(q)) left |= o->comm.compare(0, 8, "microai-") == 0; os::proc_unlock(); return !left; }), "a process is left");
}

static void t_monkey()
{
    const int secs = getenv("SECONDS_") ? atoi(getenv("SECONDS_")) : 20;
    const unsigned seed = getenv("SEED") ? (unsigned)atoi(getenv("SEED")) : (unsigned)time(nullptr);
    printf("  seed %u\n", seed);
    rng.seed(seed);
    sleep(1);
    auto apps = wm::apps();
    if (const char *o = getenv("ONLY")) apps = {wm::find_app(o)};   // one app alone
    if (getenv("ONLY")) nm::join("Harbour House", "lighthouse");
    const uint32_t t0 = os::millis();
    uint32_t opened = 0;
    int x = 160, y = 120;
    while (os::millis() - t0 < (uint32_t)secs * 1000) {
        if (os::millis() - opened > 1500) { opened = os::millis(); wm::launch(apps[rng() % apps.size()]->id, "", rng() % 2); }
        const int k = (int)(rng() % 10);
        if (k < 4) { x = (int)(rng() % 320), y = (int)(rng() % 240); wm::input_touch(true, x, y); usleep(rng() % 30000); if (rng() % 3 == 0) for (int i = 0; i < 6; i++) { x = std::max(0, std::min(319, x + (int)(rng() % 61) - 30)), y = std::max(0, std::min(239, y + (int)(rng() % 61) - 30)); wm::input_touch(true, x, y); usleep(8000); } wm::input_touch(false, x, y); usleep(rng() % 20000); }
        else {
            const int mods[] = {28, 29, 42, 43, 44};
            const int m = k < 7 ? -1 : mods[rng() % 5];
            int r = (int)(rng() % 56);
            if (rng() % 3 == 0) r = (const int[]){39, 53, 52, 54, 41, 0, 14}[rng() % 7];
            if (m == 43 && (r == key_raw('p') || r == key_raw('l'))) continue;   // power, lock
            if (m >= 0) host::key(m, true), usleep(6000);
            host::key(r, true), usleep(6000 + rng() % 8000), host::key(r, false), usleep(6000);
            if (m >= 0) host::key(m, false), usleep(6000);
        }
    }
    // still alive: it opens the menu and an app
    host::key(28, false);
    int pid = wm::launch("help", "", true);
    if (pid == -ENOMEM) {   // full, and it said so: closing some makes room
        for (int i = 0; i < 16 && pid == -ENOMEM; i++) {
            const auto v = wm::windows();
            if (!v.empty()) os::kill(v[0].pid, os::sig::TERM);
            if (i > 9) { std::string l; for (auto &w : v) l += " " + w.app + "/" + std::to_string(w.pid); printf("  still short: %zu KB free, open:%s\n", port::mem_free() / 1024, l.c_str()); }
            until(500, [&] { return (pid = wm::launch("help", "", true)) > 0; });
        }
    }
    OK(pid > 0, "%d", pid);
    if (pid > 0) OK(until(4000, [&] { for (auto &w : wm::windows()) if (w.pid == pid) return true; return false; }), "it doesn't answer any more");
    printf("  %zu windows, %zu processes at the end\n", wm::windows().size(), procs());
}

// The other thread's stamp may be a moment newer than the time looked up here.
struct StillBoard : Board {
    uint32_t t = 0;
    int stopped = 0;
    uint32_t ms() override { return t; }
    void send(const uint8_t *, size_t) override {}
    void draw(const uint8_t *, size_t, bool *g) override { *g = true; }
    void light(int) override {}
    void volume(int) override {}
    void tone(int, int) override {}
    int pcm_open(int) override { return 0; }
    void pcm(const int16_t *, size_t) override {}
    uint32_t pcm_played() override { return 0; }
    uint32_t pcm_room() override { return 0; }
    void pcm_close(bool) override {}
    void sense(int) override {}
    int monitor(bool, int, int) override { return 0; }
    void status(bus::Status *) override {}
    int mount() override { return -1; }
    int umount() override { return -1; }
    const char *card() override { return nullptr; }
    int statfs(uint64_t *, uint64_t *) override { return -1; }
    int groove(bool on) override { stopped += !on; return 0; }
    void groove_in(uint8_t, const uint8_t *, size_t) override {}
    std::vector<uint8_t> i2c() override { return {}; }
    void power(bool) override {}
    void clock(uint32_t, const char *) override {}
};
static void t_stamps()
{
    OK(bus::within(1000, 1001, 2500)); OK(bus::within(1000, 1000, 2500)); OK(!bus::within(5000, 1000, 2500)); OK(bus::within(5, 0xFFFFFFF0u, 100)); OK(!bus::within(500, 0xFFFFFFF0u, 100));
    StillBoard b;
    IoService io(&b);
    uint8_t f[16];
    b.t = 10000;
    const uint32_t v = 0;
    memcpy(f + 6, &v, 4);
    io.feed(f, bus::seal(f, bus::T_PING, 0, 4));
    OK(io.online());
    b.t = 9999, io.poll();
    OK(io.online() && !b.stopped, "a stamp from the future took Core 2 for gone");
    b.t = 13500, io.poll();
    OK(!io.online() && b.stopped == 1);
}
static void t_meta()
{
    std::string m;
    auto has = [&](const char *w) { m.clear(); FILE *f = fopen((std::string(port::root_dir()) + "/.fsmeta").c_str(), "rb"); char l[600]; bool y = false; while (f && fgets(l, sizeof l, f)) y |= strstr(l, w) != nullptr; if (f) fclose(f); return y; };
    vfs::settle_later(true);
    OK(vfs::write_file("/tmp/later", "x", false, 0600) == 0);
    vfs::settle(false);
    OK(!has("/tmp/later"), "written at once");
    vfs::settle(true);
    OK(has("/tmp/later"));
    vfs::unlink("/tmp/later"), vfs::settle_later(false);
    OK(!has("/tmp/later"));
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    const std::string g = argc > 1 ? argv[1] : "unit";
    ai::g_base = getenv("GEMINI") ? getenv("GEMINI") : "http://127.0.0.1:9";   // never the real one
    os::kernel_init();
    if (g == "unit") {
        vfs::init(), users::first_boot();
        t_pictures(), t_packets(), t_pcap(), t_targets(), t_keys(), t_esc(), t_level(), t_fractal(), t_wire(), t_stamps(), t_meta();
    } else {
        wm::g_first_tour = false;
        host::core1_start(g == "card" || g == "wire" ? 0.0002 : 0);
        init::boot_desktop(g == "desk" || g == "nav" || g == "edges" || g == "monkey" || g == "maps" || g == "academy" || g == "microai" || g == "rallyapp" || g == "level" || g == "xray" || g == "editor" ? wm::start : [] {});
        OK(until(6000, [] { return c1::status().online; }), "Core 1 isn't there");
        if (g == "card" || g == "wire") { if (g == "card") t_card(); else t_screen(), t_groove(); const auto s = c1::status(); printf("  %u frames damaged, %u requests sent again\n", s.bad, s.resent); OK(s.bad > 0); }
        else if (g == "shell") t_shell();
        else if (g == "python") t_python();
        else if (g == "ssh") t_ssh();
        else if (g == "desk") t_desk();
        else if (g == "nav") t_nav();
        else if (g == "edges") t_edges();
        else if (g == "editor") t_editor();
        else if (g == "maps") t_maps();
        else if (g == "academy") t_academy();
        else if (g == "microai") t_microai();
        else if (g == "rally") t_rally();
        else if (g == "rallyapp") t_rallyapp();
        else if (g == "level") t_levelapp();
        else if (g == "xray") t_xray();
        else if (g == "monkey") t_monkey();
    }
    printf("%-7s %d of %d checks passed\n", g.c_str(), s_n - s_bad, s_n);
    fflush(stdout);
    _exit(s_bad != 0);
}
