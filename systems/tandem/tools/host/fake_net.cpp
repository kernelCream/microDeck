// A pretend network for the PC: Wi-Fi names to join, and a home LAN whose devices are real little servers on this
// computer's own loopback addresses, so the scanner and the capture code do real work without touching anything real.
#include "net.h"
#include "os.h"
#include <arpa/inet.h>
#include <atomic>
#include <mutex>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace net {
void register_files();
namespace {
struct Dev { int n; const char *name; uint8_t mac[6]; std::vector<std::pair<int, std::string>> serve; };
const std::string HTTP = "HTTP/1.0 200 OK\r\nServer: ";
const std::vector<Dev> LAN = {
    {1, "router", {0x9C, 0x05, 0xD6, 0x10, 0x20, 0x30}, {{53, ""}, {80, HTTP + "lighttpd/1.4.69\r\n\r\n<html><head><title>Router settings</title>"}, {443, ""}}},
    {23, "office-printer", {0x00, 0x80, 0x77, 0x31, 0x5A, 0x02}, {{80, HTTP + "debut/1.30\r\n\r\n<title>HL-2370DN</title>"}, {515, ""}, {631, ""}, {9100, ""}}},
    {40, "nas", {0x00, 0x11, 0x32, 0x7C, 0x90, 0x11}, {{22, "SSH-2.0-OpenSSH_9.6p1 Ubuntu-3ubuntu13\r\n"}, {80, HTTP + "nginx/1.24.0\r\n\r\n<title>Files at home</title>"}, {139, ""}, {445, ""}, {5000, ""}, {32400, ""}}},
    {57, "", {0x24, 0x0A, 0xC4, 0x51, 0x66, 0x02}, {{80, HTTP + "esp-httpd\r\n\r\n<title>Garden sensor</title>"}}},
    {71, "living-room-tv", {0x54, 0x60, 0x09, 0x12, 0x34, 0x56}, {{8008, ""}, {8009, ""}, {8443, ""}}},
    {88, "", {0xDA, 0xA1, 0x19, 0x33, 0x44, 0x55}, {{62078, ""}}},
};
std::mutex s_mx;
std::vector<Arp> s_arp;
std::atomic<bool> s_on{true}, s_joined{false};
std::string s_ssid;
uint32_t s_since;
std::function<void(const uint8_t *, size_t, bool)> s_tap;
struct FakeAp { const char *ssid; int rssi, ch; const char *sec, *pass; };
const FakeAp APS[] = {{"Harbour House", -48, 6, "WPA2", "lighthouse"}, {"Harbour House 5", -61, 11, "WPA2 WPA3", "lighthouse"}, {"CoffeeBar Guest", -66, 1, "--", ""},
                      {"printer-setup", -71, 6, "--", ""}, {"Flat 12", -74, 3, "WPA2", "x"}, {"", -80, 9, "WPA2", "x"}, {"Studio North", -83, 13, "WPA2", "x"}};

void serve(int n, int port, std::string say)
{
    const int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {};
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(0x7F000A00u + (uint32_t)n), a.sin_port = htons((uint16_t)(port < 1024 ? port + 20000 : port));
    if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 16)) { close(s); return; }
    std::thread([s, say] {
        for (;;) {
            const int c = accept(s, nullptr, nullptr);
            if (c < 0) continue;
            std::thread([c, say] {
                struct timeval tv = {3, 0};
                setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
                char b[512];
                if (say.compare(0, 5, "HTTP/") == 0) { if (recv(c, b, sizeof b, 0) > 0) send(c, say.data(), say.size(), MSG_NOSIGNAL); }
                else if (!say.empty()) { send(c, say.data(), say.size(), MSG_NOSIGNAL); recv(c, b, sizeof b, 0); }
                else recv(c, b, sizeof b, 0);
                close(c);
            }).detach();
        }
    }).detach();
}

std::vector<uint8_t> eth(const uint8_t *d, const uint8_t *s, uint16_t t) { std::vector<uint8_t> p(d, d + 6); p.insert(p.end(), s, s + 6); p.push_back((uint8_t)(t >> 8)), p.push_back((uint8_t)t); return p; }
const uint8_t ME[6] = {0x34, 0x85, 0x18, 1, 2, 3}, FF[6] = {255, 255, 255, 255, 255, 255};
std::vector<uint8_t> ip4(uint32_t from, uint32_t to, uint8_t proto, const std::string &pay, const uint8_t *dm, const uint8_t *sm, int ttl = 64)
{
    auto p = eth(dm, sm, 0x0800);
    const size_t n = 20 + pay.size();
    const uint8_t h[20] = {0x45, 0, (uint8_t)(n >> 8), (uint8_t)n, 0x1D, 0x16, 0x40, 0, (uint8_t)ttl, proto, 0, 0, (uint8_t)(from >> 24), (uint8_t)(from >> 16), (uint8_t)(from >> 8), (uint8_t)from, (uint8_t)(to >> 24), (uint8_t)(to >> 16), (uint8_t)(to >> 8), (uint8_t)to};
    p.insert(p.end(), h, h + 20), p.insert(p.end(), pay.begin(), pay.end());
    return p;
}
std::string udp(int s, int d, const std::string &b) { const size_t n = 8 + b.size(); const char h[8] = {(char)(s >> 8), (char)s, (char)(d >> 8), (char)d, (char)(n >> 8), (char)n, 0, 0}; return std::string(h, 8) + b; }
std::string tcp(int s, int d, uint32_t seq, int fl, const std::string &b) { char h[20] = {(char)(s >> 8), (char)s, (char)(d >> 8), (char)d, (char)(seq >> 24), (char)(seq >> 16), (char)(seq >> 8), (char)seq, 0, 0, 0, 1, 0x50, (char)fl, (char)0x72, 0x10, 0, 0, 0, 0}; return std::string(h, 20) + b; }
std::string hello(const std::string &host)
{
    std::string ext("\x00\x00", 2), sni;
    const size_t n = host.size();
    sni += std::string("\0", 1) + (char)(n + 3) + std::string("\0\0", 2) + (char)n + host;
    ext += std::string("\0", 1) + (char)sni.size() + sni;
    std::string b("\x03\x03", 2);
    b += std::string(32, 'r') + std::string("\0", 1) + std::string("\0\x04\x13\x01\x13\x02", 6) + std::string("\x01\0", 2) + std::string("\0", 1) + (char)ext.size() + ext;
    std::string hs = std::string("\x01\0\0", 3) + (char)b.size() + b;
    return std::string("\x16\x03\x01\0", 4) + (char)hs.size() + hs;
}
void chatter()
{
    const uint32_t me = 0xC0A8012A, gw = 0xC0A80101;
    const uint8_t *g = LAN[0].mac;
    for (int i = 0;; i++) {
        usleep(150000);
        std::function<void(const uint8_t *, size_t, bool)> t;
        { std::lock_guard<std::mutex> lk(s_mx); t = s_tap; }
        if (!t) continue;
        auto send = [&](const std::vector<uint8_t> &p, bool out) { t(p.data(), p.size(), out); };
        const std::string q("\x12\x34\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00\x07example\x03org\x00\x00\x01\x00\x01", 29), r("\x12\x34\x81\x80\x00\x01\x00\x01\x00\x00\x00\x00\x07example\x03org\x00\x00\x01\x00\x01\xC0\x0C\x00\x01\x00\x01\x00\x00\x0E\x10\x00\x04\x5D\xB8\xD8\x22", 45);
        switch (i % 12) {
            case 0: { auto p = eth(FF, g, 0x0806); const uint8_t a[28] = {0, 1, 8, 0, 6, 4, 0, 1, g[0], g[1], g[2], g[3], g[4], g[5], 192, 168, 1, 1, 0, 0, 0, 0, 0, 0, 192, 168, 1, 57}; p.insert(p.end(), a, a + 28); send(p, false); break; }
            case 1: send(ip4(me, gw, 17, udp(51234, 53, q), g, ME), true); break;
            case 2: send(ip4(gw, me, 17, udp(53, 51234, r), ME, g), false); break;
            case 3: send(ip4(me, 0x5DB8D822, 6, tcp(50110, 443, 1000, 2, ""), g, ME), true); break;
            case 4: send(ip4(0x5DB8D822, me, 6, tcp(443, 50110, 9000, 0x12, ""), ME, g, 52), false); break;
            case 5: send(ip4(me, 0x5DB8D822, 6, tcp(50110, 443, 1001, 0x18, hello("example.org")), g, ME), true); break;
            case 6: send(ip4(0x5DB8D822, me, 6, tcp(443, 50110, 9001, 0x18, std::string("\x17\x03\x03\x02\x00", 5) + std::string(512, '\x5A')), ME, g, 52), false); break;
            case 7: send(ip4(0xC0A80147, 0xEFFFFFFA, 17, udp(40000, 1900, "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nST: ssdp:all\r\n\r\n"), (const uint8_t *)"\x01\x00\x5E\x7F\xFF\xFA", LAN[4].mac), false); break;
            case 8: send(ip4(me, gw, 1, std::string("\x08\0\0\0\0\x01\0", 7) + (char)i + std::string(32, 'p'), g, ME), true); break;
            case 9: send(ip4(gw, me, 1, std::string("\0\0\0\0\0\x01\0", 7) + (char)i + std::string(32, 'p'), ME, g), false); break;
            case 10: send(ip4(me, 0xC0A80128, 6, tcp(50200, 80, 77, 0x18, "GET /photos HTTP/1.1\r\nHost: nas.local\r\nAccept: */*\r\n\r\n"), LAN[2].mac, ME), true); break;
            default: send(ip4(0xC0A80128, me, 6, tcp(80, 50200, 88, 0x18, "HTTP/1.1 200 OK\r\nServer: nginx/1.24.0\r\nContent-Type: text/html\r\n\r\n<html>"), ME, LAN[2].mac), false);
        }
    }
}
}  // namespace

bool fake_on() { static const char *const e = getenv("FAKENET"); return !e || *e != '0'; }
bool fake_ping(uint32_t ip, uint16_t seq, IcmpReply *r, int *e)
{
    const uint32_t h = ntohl(ip);
    if ((h >> 8) != 0xC0A801) return false;
    *e = -ETIMEDOUT;
    for (auto &d : LAN)
        if (s_joined && (h & 255) == (uint32_t)d.n) {
            usleep(2500);
            *r = {ip, 0, 0, d.n == 57 ? 255 : d.n == 88 ? 64 : 64, 2300u + (uint32_t)d.n * 90, 64, seq};
            *e = 0;
        }
    if (*e) usleep(200000);
    return true;
}
// the router's name server: who is 192.168.1.23?
static void names()
{
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = {};
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(0x7F000A01), a.sin_port = htons(20053);
    if (bind(s, (struct sockaddr *)&a, sizeof a)) return;
    for (;;) {
        char b[512];
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        const ssize_t k = recvfrom(s, b, sizeof b, 0, (struct sockaddr *)&from, &fl);
        if (k < 20) continue;
        std::string q(b, (size_t)k), n;
        for (auto &d : LAN) if (atoi(q.c_str() + 13) == d.n) n = d.name;
        q[2] = (char)0x81, q[3] = (char)(n.empty() ? 0x83 : 0x80);
        if (!n.empty()) { q[7] = 1; q += std::string("\xC0\x0C\0\x0C\0\x01\0\0\x0E\x10\0", 11) + (char)(n.size() + 6) + (char)n.size() + n + std::string("\x03lan\0", 5); q[q.size() - n.size() - 7] = (char)(n.size() + 6); }
        sendto(s, q.data(), q.size(), 0, (struct sockaddr *)&from, fl);
    }
}
void fake_start()
{
    if (!fake_on()) { s_on = false; return; }
    std::thread(names).detach();
    for (auto &d : LAN) for (auto &p : d.serve) serve(d.n, p.first, p.second);
    std::thread(chatter).detach();
}
bool fake_iface(Iface *i)
{
    i->name = "wlan0", i->wireless = true, i->up = s_on, i->running = s_joined;
    memcpy(i->mac, ME, 6);
    if (s_joined) i->ip = inet_addr("192.168.1.42"), i->mask = inet_addr("255.255.255.0"), i->gw = inet_addr("192.168.1.1"), i->dhcp = true;
    i->rx_bytes = 1843200 + os::millis() * 3ull, i->tx_bytes = 220160 + os::millis(), i->rx_packets = i->rx_bytes / 900, i->tx_packets = i->tx_bytes / 300;
    return true;
}
std::vector<Arp> fake_arp() { std::lock_guard<std::mutex> lk(s_mx); return s_arp; }

void tap(std::function<void(const uint8_t *, size_t, bool)> fn) { std::lock_guard<std::mutex> lk(s_mx); s_tap = std::move(fn); }
int arp_ask(uint32_t ip)
{
    const uint32_t h = ntohl(ip);
    if (!s_joined || (h >> 8) != 0xC0A801) return 0;
    for (auto &d : LAN)
        if ((h & 255) == (uint32_t)d.n) {
            std::lock_guard<std::mutex> lk(s_mx);
            for (auto &a : s_arp) if (a.ip == ip) return 0;
            Arp a = {ip, {}, "wlan0", false};
            memcpy(a.mac, d.mac, 6);
            s_arp.push_back(a);
        }
    return 0;
}
Dial dial(uint32_t ip, int port)
{
    const uint32_t h = ntohl(ip);
    if ((h >> 8) == 0xC0A801) return {htonl(0x7F000A00u | (h & 255)), port < 1024 ? port + 20000 : port};
    return {ip, port};
}
int wifi_scan(std::vector<Ap> *v, int)
{
    if (!s_on) return -ENETDOWN;
    usleep(700000);
    int k = 0;
    for (auto &a : APS) { Ap x; x.ssid = a.ssid; const uint8_t b[6] = {0x9C, 5, 0xD6, 0x10, 0x20, (uint8_t)(0x30 + k++)}; memcpy(x.bssid, b, 6); x.rssi = a.rssi - (int)(os::millis() / 700 % 5); x.channel = a.ch, x.security = a.sec, x.hidden = !*a.ssid; v->push_back(x); }
    return 0;
}
int wifi_connect(const std::string &ssid, const std::string &pass, int, std::string *why)
{
    if (!s_on) { *why = "Wi-Fi is off"; return -ENETDOWN; }
    s_joined = false;
    usleep(900000);
    for (auto &a : APS)
        if (ssid == a.ssid) {
            if (pass != a.pass) { *why = "The password isn't right"; return -ECONNREFUSED; }
            s_ssid = ssid, s_joined = true, s_since = os::millis();
            return 0;
        }
    *why = "No network with that name was found";
    return -ENOENT;
}
int wifi_disconnect() { s_joined = false; return 0; }
int wifi_enable(bool on) { s_on = on; if (!on) s_joined = false; return 0; }
int wifi_set_power(int) { return 0; }
WifiStatus wifi_status()
{
    WifiStatus s;
    s.enabled = s_on, s.connected = s_joined;
    if (s_joined) for (auto &a : APS) if (s_ssid == a.ssid) { s.ssid = a.ssid, s.rssi = a.rssi, s.channel = a.ch, s.security = a.sec; const uint8_t b[6] = {0x9C, 5, 0xD6, 0x10, 0x20, 0x30}; memcpy(s.bssid, b, 6); }
    s.tx_power_dbm = 20, s.country = "GB";
    return s;
}
}  // namespace net
