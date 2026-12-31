#include "scan.h"
#include "dissect.h"
#include "net.h"
#include "os.h"
#include "port.h"
#include "util.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>

namespace scan {

#ifdef TANDEM_HOST
constexpr int WIDE = 48;
#else
constexpr int WIDE = 20;        // sockets at once (LWIP_MAX_SOCKETS leaves room for everybody else)
#endif

// ---------------------------------------------------------------- what to scan
bool parse_target(const std::string &s, std::pair<uint32_t, uint32_t> *t, std::string *err)
{
    uint32_t ip;
    const size_t q = s.find('/');
    if (q != std::string::npos) {
        const int bits = atoi(s.c_str() + q + 1);
        if (!net::aton(s.substr(0, q), &ip) || bits < 16 || bits > 32) { *err = "\"" + s + "\": a network looks like 192.168.1.0/24 (/16 is the largest)"; return false; }
        const uint32_t m = bits == 32 ? ~0u : ~0u << (32 - bits);
        t->first = ntohl(ip) & m, t->second = ~m + 1;
        if (bits < 31) t->first++, t->second -= 2;   // not the network's own address, nor everybody's
        return true;
    }
    const auto parts = util::split(s, '.');
    if (parts.size() == 4 && !parts[3].empty() && (parts[3] == "*" || (isdigit((uint8_t)parts[3][0]) && parts[3].find('-') != std::string::npos))) {
        int a = 1, b = 254;
        if (parts[3] != "*") sscanf(parts[3].c_str(), "%d-%d", &a, &b);
        if (!net::aton(parts[0] + "." + parts[1] + "." + parts[2] + ".0", &ip) || a < 0 || b > 255 || b < a) { *err = "\"" + s + "\" isn't a range"; return false; }
        t->first = ntohl(ip) + (uint32_t)a, t->second = (uint32_t)(b - a + 1);
        return true;
    }
    if (net::aton(s, &ip)) { t->first = ntohl(ip), t->second = 1; return true; }
    struct addrinfo h = {}, *r = nullptr;
    h.ai_family = AF_INET;
    if (getaddrinfo(s.c_str(), nullptr, &h, &r) || !r) { *err = "Failed to resolve \"" + s + "\"."; return false; }
    t->first = ntohl(((struct sockaddr_in *)r->ai_addr)->sin_addr.s_addr), t->second = 1;
    freeaddrinfo(r);
    return true;
}
bool parse_ports(const std::string &s, std::vector<uint16_t> *v)
{
    v->clear();
    if (s == "-") { for (int i = 1; i < 65536; i++) v->push_back((uint16_t)i); return true; }
    for (auto &p : util::split(s, ',')) {
        if (p.empty()) continue;
        char *e;
        long a = strtol(p.c_str(), &e, 10), b = a;
        if (*e == '-') b = e[1] ? strtol(e + 1, &e, 10) : 65535;
        if (*e || a < 1 || b > 65535 || b < a) return false;
        for (long i = a; i <= b; i++) v->push_back((uint16_t)i);
    }
    return !v->empty();
}
const std::vector<uint16_t> &common_ports(int n)
{
    // the ones that are open most in homes and offices, first things first
    static const std::vector<uint16_t> A = {80, 443, 22, 445, 139, 21, 53, 23, 8080, 3389, 135, 5000, 8443, 62078, 7000, 8009, 554, 631, 9100, 1883,
        25, 110, 143, 111, 993, 995, 587, 465, 515, 548, 88, 389, 636, 853, 873, 1080, 1194, 1433, 1521, 1723, 1900, 2000, 2049, 2222, 2375, 3000, 3128, 3306, 3478, 3689,
        4070, 4433, 4443, 4840, 5001, 5060, 5061, 5222, 5353, 5357, 5432, 5555, 5601, 5672, 5800, 5900, 5901, 5985, 6000, 6379, 6443, 6667, 7100, 7547, 7680, 8000, 8008, 8060, 8081, 8086,
        8088, 8096, 8123, 8200, 8291, 8554, 8883, 8888, 9000, 9090, 9200, 9999, 10000, 11211, 27017, 32400, 32469, 49152, 81, 102};
    static const std::vector<uint16_t> B(A.begin(), A.begin() + 20);
    return n <= 20 ? B : A;
}
bool local_net(std::pair<uint32_t, uint32_t> *t, std::string *text)
{
    for (auto &i : net::ifaces())
        if (!i.loopback && i.ip && i.wireless) {
            const int bits = std::max(22, net::mask_bits(i.mask));
            const uint32_t m = ~0u << (32 - bits), n = ntohl(i.ip) & m;
            *text = net::ntoa(htonl(n)) + "/" + std::to_string(bits);
            std::string e;
            return parse_target(*text, t, &e);
        }
    return false;
}

// ---------------------------------------------------------------- small asks over UDP
static int ask(uint32_t ip, int port, const std::string &q, std::string *a, int ms)
{
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -errno;
    const net::Dial d = net::dial(ip, port);
    struct sockaddr_in sa = {};
    sa.sin_family = AF_INET, sa.sin_addr.s_addr = d.ip, sa.sin_port = htons((uint16_t)d.port);
    int r = -ETIMEDOUT;
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0 && send(fd, q.data(), q.size(), 0) == (ssize_t)q.size()) {
        fd_set s;
        FD_ZERO(&s); FD_SET(fd, &s);
        struct timeval tv = {ms / 1000, ms % 1000 * 1000};
        if (select(fd + 1, &s, nullptr, nullptr, &tv) > 0) {
            a->resize(1500);
            const ssize_t k = recv(fd, &(*a)[0], a->size(), 0);
            r = k < 0 ? -errno : (int)k;
            a->resize(k > 0 ? (size_t)k : 0);
        }
    }
    close(fd);
    return r;
}
static std::string ptr_query(uint32_t ip, bool unicast)
{
    const uint8_t *b = (const uint8_t *)&ip;
    std::string q("\x11\x6D\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00", 12);
    for (int i = 3; i >= 0; i--) { const std::string n = std::to_string(b[i]); q += (char)n.size(); q += n; }
    q += "\x07in-addr\x04" "arpa";
    q += std::string("\0\0\x0C", 3) + (unicast ? "\x80" : std::string(1, '\0')) + "\x01";
    return q;
}
static std::string ptr_answer(const std::string &a)
{
    pkt::Info k;
    std::vector<pkt::Field> f;
    // dressed up as a packet so the one DNS reader does it
    std::vector<uint8_t> p(42 + a.size());
    p[12] = 8, p[14] = 0x45, p[16] = (uint8_t)((28 + a.size()) >> 8), p[17] = (uint8_t)(28 + a.size()), p[23] = 17, p[35] = 53;
    memcpy(&p[42], a.data(), a.size());
    pkt::dissect(pkt::ETHERNET, p.data(), p.size(), p.size(), &k, &f);
    for (auto &x : f)
        if (x.name == "Answer" && !x.value.compare(0, 4, "PTR ")) {
            const size_t e = x.value.find(" = "), c = x.value.rfind(", ");
            if (e != std::string::npos && c > e) return x.value.substr(e + 3, c - e - 3);
        }
    return "";
}
static std::string name_of(uint32_t ip)
{
    std::string a, n;
    const auto dns = net::dns_servers();
    if (!dns.empty() && ask(dns[0], 53, ptr_query(ip, false), &a, 700) > 12) n = ptr_answer(a);
    if (n.empty() && ask(ip, 5353, ptr_query(ip, true), &a, 350) > 12) n = ptr_answer(a);   // Macs, phones, printers, Linux
    if (n.empty()) {   // Windows: a NetBIOS status question
        std::string q("\x11\x6D\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x20", 13);
        q += "CKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";
        q += std::string("\0\x00\x21\x00\x01", 5);
        if (ask(ip, 137, q, &a, 250) > 75) for (int i = 57; i < 72 && a[(size_t)i] != ' ' && a[(size_t)i]; i++) n += a[(size_t)i];
    }
    if (n.size() > 6 && util::ends_with(n, ".local")) n.resize(n.size() - 6);
    if (n.find("in-addr.arpa") != std::string::npos) n.clear();
    return n;
}

// ---------------------------------------------------------------- finding hosts
bool Job::halted() { return stop || os::check(); }

void Job::find(const Options &o, std::vector<Host> &v)
{
    uint32_t me = 0, mask = 0, gw = 0;
    uint8_t mymac[6] = {};
    for (auto &i : net::ifaces()) if (!i.loopback && i.ip && i.wireless) me = ntohl(i.ip), mask = ntohl(i.mask), gw = ntohl(i.gw), memcpy(mymac, i.mac, 6);
    std::vector<uint32_t> far;
    int total = 0, done = 0;
    for (auto &t : o.targets) total += (int)t.second;
    auto seen = [&](uint32_t ip) { return std::any_of(v.begin(), v.end(), [&](const Host &h) { return ntohl(h.ip) == ip; }); };
    auto found = [&](Host h) {
        h.up = true;
        h.gateway = gw && ntohl(h.ip) == gw;
        if (h.has_mac) h.vendor = pkt::vendor(h.mac);
        h.kind = guess_kind(h);
        v.push_back(h);
        if (host) host(v.back());
    };
    auto inside = [&](uint32_t ip) { for (auto &t : o.targets) if (ip >= t.first && ip - t.first < t.second) return true; return false; };
    std::vector<uint32_t> asked;
    std::vector<std::pair<uint32_t, uint64_t>> when;
    auto collect = [&] {
        for (auto &a : net::arp_table()) {
            const uint32_t ip = ntohl(a.ip);
            static const uint8_t Z[6] = {};
            if (!inside(ip) || seen(ip) || !memcmp(a.mac, Z, 6) || std::find(asked.begin(), asked.end(), ip) == asked.end()) continue;
            Host h;
            h.ip = a.ip, h.how = "arp-response", h.has_mac = true;
            memcpy(h.mac, a.mac, 6);
            for (auto &w : when) if (w.first == ip) h.rtt_us = (uint32_t)(os::micros() - w.second);
            found(h);
        }
    };
    for (auto &t : o.targets)
        for (uint32_t k = 0; k < t.second && !halted(); k++) {
            const uint32_t ip = t.first + k;
            done++;
            if (progress && (k % 8 == 0 || t.second < 16)) progress({done, total, "Looking for devices"});
            if (ip == me) { Host h; h.ip = htonl(ip), h.self = true, h.how = "localhost-response", h.has_mac = true, h.name = "", h.kind = D_SELF; memcpy(h.mac, mymac, 6); found(h); continue; }
            if (o.no_ping) { Host h; h.ip = htonl(ip), h.how = "user-set"; found(h); continue; }
            if (me && (ip & mask) == (me & mask)) {   // on our own network: ask for its hardware address; nothing can refuse that
                net::arp_ask(htonl(ip));
                asked.push_back(ip), when.push_back({ip, os::micros()});
                os::sleep_ms(4);
                if (asked.size() % 24 == 0) { os::sleep_ms(40); collect(); }
            } else far.push_back(ip);
        }
    for (int i = 0; i < 12 && !asked.empty() && !halted(); i++) { os::sleep_ms(80); collect(); if (i == 5) for (auto ip : asked) if (!seen(ip)) { net::arp_ask(htonl(ip)); os::sleep_ms(2); } }
    for (uint32_t ip : far) {
        if (halted()) break;
        if (progress) progress({done, total, "Asking " + net::ntoa(htonl(ip))});
        net::IcmpReply r;
        Host h;
        h.ip = htonl(ip);
        if (net::icmp_echo(h.ip, 0x116D, 1, 0, 24, far.size() > 16 ? 400 : 1200, &r) == 0 && r.type == 0) { h.how = "echo-reply", h.ttl = r.ttl, h.rtt_us = r.rtt_us; found(h); continue; }
        // it may not answer pings: does a usual port answer?
        Options q;
        q.ports = {443, 80, 22}, q.timeout_ms = 500;
        Host p = h;
        auto keep = progress;
        progress = nullptr;
        tcp(q, p);
        progress = keep;
        if (!p.ports.empty() || p.closed) { h.how = p.ports.empty() ? "conn-refused" : "syn-ack"; h.rtt_us = p.rtt_us; found(h); }
    }
    std::sort(v.begin(), v.end(), [](const Host &a, const Host &b) { return ntohl(a.ip) < ntohl(b.ip); });
}

// ---------------------------------------------------------------- TCP: connect, many at a time
static int dial_nb(uint32_t ip, int port)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -errno;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    struct linger l = {1, 0};   // closing sends a reset: nothing waits around in TIME_WAIT
    setsockopt(fd, SOL_SOCKET, SO_LINGER, &l, sizeof l);
    const net::Dial d = net::dial(ip, port);
    struct sockaddr_in sa = {};
    sa.sin_family = AF_INET, sa.sin_addr.s_addr = d.ip, sa.sin_port = htons((uint16_t)d.port);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) && errno != EINPROGRESS) { const int e = errno; close(fd); return -e; }
    return fd;
}

void Job::tcp(const Options &o, Host &h)
{
    const auto &ports = o.ports;
    struct Try { int fd; uint16_t port; uint64_t t0; int tries; };
    std::vector<Try> on;
    size_t next = 0;
    std::vector<uint16_t> again;
    const int wide = o.parallel ? o.parallel : WIDE;
    int wait = o.timeout_ms ? o.timeout_ms : h.rtt_us ? std::max(250, std::min(1500, (int)(h.rtt_us / 1000 * 4 + 200))) : 900;
    int done = 0;
    bool second = false;
    uint64_t told = 0;
    auto result = [&](const Try &t, int e) {
        done++;
        if (e == 0) {
            const char *n = pkt::service_name(t.port);
            h.ports.push_back({t.port, false, OPEN, n ? n : "unknown", ""});
        } else if (e == ECONNREFUSED || e == ECONNRESET) h.closed++;
        else if (!second && e == ETIMEDOUT && again.size() < 200) { again.push_back(t.port); done--; return; }
        else h.filtered++;
        if ((e == 0 || e == ECONNREFUSED || e == ECONNRESET) && !h.rtt_us) h.rtt_us = (uint32_t)(os::micros() - t.t0);
        if (e == 0 && host) { std::sort(h.ports.begin(), h.ports.end(), [](const Port &a, const Port &b) { return a.port < b.port; }); host(h); }
    };
    const std::vector<uint16_t> *list = &ports;
    std::vector<uint16_t> retry;
    while (!halted()) {
        while ((int)on.size() < wide && next < list->size()) {
            const uint16_t p = (*list)[next];
            const int fd = dial_nb(h.ip, p);
            if (fd == -EMFILE || fd == -ENFILE || fd == -ENOBUFS || fd == -ENOMEM) { if (on.empty()) os::sleep_ms(30); break; }
            next++;
            Try t = {fd, p, os::micros(), 0};
            if (fd < 0) { result(t, -fd); continue; }
            on.push_back(t);
        }
        if (progress && os::micros() - told > 120000) { told = os::micros(); progress({done, (int)ports.size(), "Ports of " + net::ntoa(h.ip)}); }
        if (on.empty()) {
            if (next < list->size()) continue;
            if (!second && !again.empty() && (!h.ports.empty() || h.closed)) { second = true; retry.swap(again); list = &retry; next = 0; continue; }   // it answers some: ask the silent ones once more
            h.filtered += (int)again.size();
            break;
        }
        fd_set w, x;
        FD_ZERO(&w); FD_ZERO(&x);
        int mx = 0;
        for (auto &t : on) { FD_SET(t.fd, &w); FD_SET(t.fd, &x); mx = std::max(mx, t.fd); }
        struct timeval tv = {0, 40000};
        const int k = select(mx + 1, nullptr, &w, &x, &tv);
        for (size_t i = 0; i < on.size();) {
            Try t = on[i];
            int e = -1;
            if (k > 0 && (FD_ISSET(t.fd, &w) || FD_ISSET(t.fd, &x))) { socklen_t l = sizeof e; if (getsockopt(t.fd, SOL_SOCKET, SO_ERROR, &e, &l)) e = errno; }
            else if (os::micros() - t.t0 > (uint64_t)wait * 1000) e = ETIMEDOUT;
            if (e < 0) { i++; continue; }
            close(t.fd);
            on.erase(on.begin() + (long)i);
            result(t, e);
        }
    }
    for (auto &t : on) close(t.fd);
    std::sort(h.ports.begin(), h.ports.end(), [](const Port &a, const Port &b) { return a.port < b.port; });
}

// ---------------------------------------------------------------- TCP: SYN only, over a raw socket (root)
int Job::syn(const Options &o, Host &h)
{
    const int fd = socket(AF_INET, SOCK_RAW, IPPROTO_TCP);
    if (fd < 0) return -errno;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    uint32_t me = 0;
    for (auto &i : net::ifaces()) if (!i.loopback && i.ip && i.wireless) me = i.ip;
    const uint16_t sport = (uint16_t)(40000 + os::millis() % 20000);
    struct sockaddr_in to = {};
    to.sin_family = AF_INET, to.sin_addr.s_addr = h.ip;
    std::vector<uint8_t> st(o.ports.size(), 0);   // 0 silent, 1 open, 2 closed
    auto hear = [&](int ms) {
        fd_set r;
        FD_ZERO(&r); FD_SET(fd, &r);
        struct timeval tv = {0, ms * 1000};
        if (select(fd + 1, &r, nullptr, nullptr, &tv) <= 0) return;
        uint8_t b[128];
        for (;;) {
            struct sockaddr_in from;
            socklen_t fl = sizeof from;
            const ssize_t k = recvfrom(fd, b, sizeof b, 0, (struct sockaddr *)&from, &fl);
            if (k <= 0) break;
            const int hl = (b[0] & 15) * 4;
            if (from.sin_addr.s_addr != h.ip || k < hl + 14) continue;
            const uint8_t *t = b + hl;
            if ((t[2] << 8 | t[3]) != sport) continue;
            const uint16_t p = (uint16_t)(t[0] << 8 | t[1]);
            const auto it = std::find(o.ports.begin(), o.ports.end(), p);
            if (it == o.ports.end()) continue;
            uint8_t &s = st[(size_t)(it - o.ports.begin())];
            if (s) continue;
            h.ttl = b[8];
            if ((t[13] & 0x12) == 0x12) {   // our own TCP has no such connection and resets it: half open, as intended
                s = 1;
                const char *n = pkt::service_name(p);
                h.ports.push_back({p, false, OPEN, n ? n : "unknown", ""});
                if (host) host(h);
            } else if (t[13] & 4) s = 2;
        }
    };
    int sent = 0;
    for (int round = 0; round < 2 && !halted(); round++) {
        for (size_t i = 0; i < o.ports.size() && !halted(); i++) {
            if (st[i]) continue;
            uint8_t p[24 + 12] = {};
            uint8_t *t = p + 12;
            memcpy(p, &me, 4), memcpy(p + 4, &h.ip, 4), p[9] = 6, p[11] = 24;
            t[0] = (uint8_t)(sport >> 8), t[1] = (uint8_t)sport, t[2] = (uint8_t)(o.ports[i] >> 8), t[3] = (uint8_t)o.ports[i];
            const uint32_t seq = os::millis() * 2654435761u;
            memcpy(t + 4, &seq, 4);
            t[12] = 6 << 4, t[13] = 2, t[14] = 4, t[20] = 2, t[21] = 4, t[22] = 5, t[23] = 0xB4;
            uint32_t c = 0;
            for (int k = 0; k < 36; k += 2) c += (uint32_t)(p[k] << 8 | p[k + 1]);
            while (c >> 16) c = (c & 0xFFFF) + (c >> 16);
            t[16] = (uint8_t)(~c >> 8), t[17] = (uint8_t)~c;
            while (sendto(fd, t, 24, 0, (struct sockaddr *)&to, sizeof to) < 0 && (errno == EAGAIN || errno == ENOBUFS || errno == ENOMEM) && !halted()) hear(5);
            if (++sent % 8 == 0) hear(2);
            if (progress && i % 32 == 0) progress({(int)i, (int)o.ports.size(), "Ports of " + net::ntoa(h.ip)});
        }
        for (int i = 0; i < 8; i++) hear(round ? 80 : 50);
    }
    close(fd);
    for (uint8_t s : st) { if (s == 2) h.closed++; else if (!s) h.filtered++; }
    std::sort(h.ports.begin(), h.ports.end(), [](const Port &a, const Port &b) { return a.port < b.port; });
    return 0;
}

void Job::udp(const Options &, Host &h)
{
    // UDP says nothing unless asked something it understands
    struct Q { uint16_t port; std::string q; };
    std::string ntp(48, '\0');
    ntp[0] = 0x23;
    const std::string dns = std::string("\x11\x6D\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00\x07version\x04" "bind\x00\x00\x10\x00\x03", 30);
    const std::string snmp("\x30\x26\x02\x01\x00\x04\x06public\xA0\x19\x02\x01\x01\x02\x01\x00\x02\x01\x00\x30\x0E\x30\x0C\x06\x08\x2B\x06\x01\x02\x01\x01\x01\x00\x05\x00", 40);
    const Q qs[] = {{53, dns}, {123, ntp}, {161, snmp}, {1900, "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: ssdp:all\r\n\r\n"},
                    {5353, ptr_query(h.ip, true)}, {137, std::string("\x11\x6D\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x20" "CKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA\x00\x00\x21\x00\x01", 50)}, {69, std::string("\0\x01tandem\0octet\0", 15)},
                    {500, std::string(28, '\x11')}, {5683, std::string("\x40\x01\x11\x6D\xBB.well-known\x04" "core", 21)}, {51820, std::string("\x01\0\0\0", 4)}, {3478, std::string("\0\x01\0\0\x21\x12\xA4\x42tandem-scan!", 20)}, {5060, "OPTIONS sip:a SIP/2.0\r\n\r\n"}};
    int i = 0;
    for (auto &q : qs) {
        if (halted()) return;
        if (progress) progress({i++, (int)(sizeof qs / sizeof *qs), "UDP ports of " + net::ntoa(h.ip)});
        std::string a;
        const int r = ask(h.ip, q.port, q.q, &a, 600);
        const char *n = pkt::service_name(q.port, true);
        if (r > 0) h.ports.push_back({q.port, true, OPEN, n ? n : "unknown", ""});
        else if (r == -ECONNREFUSED) h.closed++;
        else h.ports.push_back({q.port, true, OPEN_FILTERED, n ? n : "unknown", ""});
        if (host) host(h);
    }
}

// ---------------------------------------------------------------- what's answering
static std::string clean(const std::string &s, size_t max)
{
    std::string o;
    for (char c : s) { if ((uint8_t)c < 0x20) c = ' '; if (c == ' ' && (o.empty() || o.back() == ' ')) continue; o += c; if (o.size() >= max) break; }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}
static long rd(int fd, std::string *o, size_t max, int ms)
{
    const uint64_t t0 = os::micros();
    while (o->size() < max) {
        const int left = ms - (int)((os::micros() - t0) / 1000);
        if (left <= 0) break;
        fd_set r;
        FD_ZERO(&r); FD_SET(fd, &r);
        struct timeval tv = {left / 1000, left % 1000 * 1000};
        if (select(fd + 1, &r, nullptr, nullptr, &tv) <= 0) break;
        char b[512];
        const ssize_t k = recv(fd, b, sizeof b, 0);
        if (k <= 0) break;
        o->append(b, (size_t)k);
        if (o->find("</title>") != std::string::npos || (o->size() < 200 && o->find('\n') != std::string::npos && o->compare(0, 5, "HTTP/"))) break;
    }
    return (long)o->size();
}
static std::string http_says(const std::string &a)
{
    std::string server, title;
    const std::string low = util::lower(a);
    size_t p = low.find("\nserver:");
    if (p != std::string::npos) server = clean(a.substr(p + 8, a.find('\n', p + 1) - p - 8), 40);
    p = low.find("<title");
    if (p != std::string::npos && (p = a.find('>', p)) != std::string::npos) title = clean(a.substr(p + 1, a.find('<', p) - p - 1), 40);
    if (server.empty() && title.empty() && a.size() > 12) return clean(a.substr(0, a.find('\n')), 30);
    return server + (title.empty() ? "" : (server.empty() ? "\"" : " \"") + title + "\"");
}

void Job::look(Host &h, Port &p)
{
    if (p.udp || p.state != OPEN) return;
    if (progress) progress({0, 0, "What's on port " + std::to_string(p.port)});
    int fd = dial_nb(h.ip, p.port);
    if (fd < 0) return;
    fd_set w;
    FD_ZERO(&w); FD_SET(fd, &w);
    struct timeval tv = {1, 500000};
    if (select(fd + 1, nullptr, &w, nullptr, &tv) <= 0) { close(fd); return; }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) & ~O_NONBLOCK);
    struct timeval to = {4, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof to);
    const bool tls = p.port == 443 || p.port == 8443 || p.port == 4443 || p.port == 4433 || p.port == 853 || p.port == 993 || p.port == 995 || p.port == 465 || p.port == 636 || p.port == 8883 || p.port == 6443;
    if (tls) {
        mbedtls_ssl_context s;
        mbedtls_ssl_config c;
        mbedtls_ssl_init(&s), mbedtls_ssl_config_init(&c);
        mbedtls_ssl_config_defaults(&c, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
        mbedtls_ssl_conf_authmode(&c, MBEDTLS_SSL_VERIFY_NONE);   // we only read who it says it is; nothing private is sent
        mbedtls_ssl_conf_rng(&c, [](void *, unsigned char *b, size_t n) { port::random_bytes(b, n); return 0; }, nullptr);
        if (mbedtls_ssl_setup(&s, &c) == 0) {
            mbedtls_ssl_set_bio(&s, &fd, [](void *x, const unsigned char *b, size_t n) { const ssize_t k = send(*(int *)x, b, n, 0); return k < 0 ? -0x4E : (int)k; },
                                [](void *x, unsigned char *b, size_t n) { const ssize_t k = recv(*(int *)x, b, n, 0); return k <= 0 ? -0x4C : (int)k; }, nullptr);
            int e;
            const uint64_t t0 = os::micros();
            while (((e = mbedtls_ssl_handshake(&s)) == MBEDTLS_ERR_SSL_WANT_READ || e == MBEDTLS_ERR_SSL_WANT_WRITE) && os::micros() - t0 < 8000000 && !halted()) {}
            if (!e) {
                p.version = mbedtls_ssl_get_version(&s);
#if defined(MBEDTLS_SSL_KEEP_PEER_CERTIFICATE)
                if (const mbedtls_x509_crt *crt = mbedtls_ssl_get_peer_cert(&s)) {
                    char dn[200] = "";
                    mbedtls_x509_dn_gets(dn, sizeof dn, &crt->subject);
                    const char *cn = strstr(dn, "CN=");
                    if (cn) p.version += std::string(", cert ") + clean(std::string(cn + 3).substr(0, strcspn(cn + 3, ",")), 40);
                }
#endif
                if (p.port == 443 || p.port == 8443 || p.port == 4443) {
                    const std::string q = "GET / HTTP/1.0\r\nHost: " + net::ntoa(h.ip) + "\r\n\r\n";
                    mbedtls_ssl_write(&s, (const unsigned char *)q.data(), q.size());
                    std::string a;
                    char b[512];
                    int k;
                    while (a.size() < 4096 && (k = mbedtls_ssl_read(&s, (unsigned char *)b, sizeof b)) > 0) a.append(b, (size_t)k);
                    const std::string v = http_says(a);
                    if (!v.empty()) p.version = v + ", " + p.version;
                }
            }
        }
        mbedtls_ssl_free(&s), mbedtls_ssl_config_free(&c);
        close(fd);
        return;
    }
    std::string a;
    rd(fd, &a, 400, 700);   // many speak first
    if (a.empty()) {
        const std::string q = p.port == 554 || p.port == 8554 ? "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n\r\n" : p.port == 6379 ? "PING\r\n" : "GET / HTTP/1.0\r\nHost: " + net::ntoa(h.ip) + "\r\n\r\n";
        send(fd, q.data(), q.size(), 0);
        rd(fd, &a, 4096, 1500);
    }
    close(fd);
    if (a.empty()) return;
    if (!a.compare(0, 5, "HTTP/")) { p.version = http_says(a); if (p.service == "unknown") p.service = "http"; }
    else if (!a.compare(0, 4, "SSH-")) { p.service = "ssh"; p.version = clean(a.substr(0, a.find('\n')), 50); const size_t d = p.version.find('-', 4); if (d != std::string::npos) p.version = p.version.substr(d + 1) + " (protocol " + p.version.substr(4, d - 4) + ")"; }
    else if (!a.compare(0, 4, "RFB ")) { p.service = "vnc"; p.version = clean(a, 20); }
    else if (!a.compare(0, 5, "RTSP/")) { p.service = "rtsp"; const size_t s = util::lower(a).find("\nserver:"); p.version = s == std::string::npos ? "" : clean(a.substr(s + 8, a.find('\n', s + 1) - s - 8), 40); }
    else {
        size_t bin = 0;
        for (char c : a.substr(0, 60)) bin += (uint8_t)c < 9 || (uint8_t)c > 126;
        if (bin < 6) p.version = clean(a.substr(0, a.find('\n')), 50);
    }
}

// ---------------------------------------------------------------- guesses, which say that they are
std::string guess_os(const Host &h)
{
    auto open = [&](int p) { return std::any_of(h.ports.begin(), h.ports.end(), [&](const Port &x) { return x.port == p && x.state == OPEN && !x.udp; }); };
    const std::string v = util::lower(h.vendor);
    for (auto &p : h.ports) {
        for (const char *d : {"Ubuntu", "Debian", "Raspbian", "FreeBSD", "Fedora", "Alpine", "OpenWrt", "RouterOS", "Microsoft-IIS"})
            if (p.version.find(d) != std::string::npos) return strcmp(d, "Microsoft-IIS") ? std::string(d) + " (it says so on port " + std::to_string(p.port) + ")" : "Windows (it says so on port " + std::to_string(p.port) + ")";
        if (p.version.find("dropbear") != std::string::npos) return "Embedded Linux";
    }
    if (open(62078)) return "iOS or iPadOS";
    if (open(3389) || (open(135) && open(445))) return "Windows";
    if (v == "apple") return open(445) || open(5000) || open(7000) || open(22) ? "macOS or tvOS" : "An Apple system";
    if (v == "espressif" || v == "tuya") return "An ESP microcontroller (FreeRTOS)";
    if (open(8009) || open(8008)) return "Android TV or Google Cast";
    if (open(5555)) return "Android with debugging on";
    if (h.ttl > 128) return "Network equipment, or a small device (TTL " + std::to_string(h.ttl) + ")";
    if (h.ttl > 64) return "Windows, by its TTL of " + std::to_string(h.ttl);
    if (h.ttl > 0) return "Linux, Android, macOS or BSD, by its TTL of " + std::to_string(h.ttl);
    return "";
}
Kind guess_kind(const Host &h)
{
    auto open = [&](int p) { return std::any_of(h.ports.begin(), h.ports.end(), [&](const Port &x) { return x.port == p && x.state == OPEN; }); };
    const std::string v = util::lower(h.vendor), n = util::lower(h.name);
    auto is = [&](std::initializer_list<const char *> l) { for (auto s : l) if (v.find(s) != std::string::npos || n.find(s) != std::string::npos) return true; return false; };
    if (h.self) return D_SELF;
    if (h.gateway) return D_ROUTER;
    if (open(9100) || open(515) || open(631) || is({"printer", "epson", "brother", "canon", "laserjet", "officejet"})) return D_PRINTER;
    if (open(554) || is({"hikvision", "dahua", "camera", "reolink", "-cam"})) return D_CAMERA;
    if (open(8009) || open(8060) || is({"roku", "chromecast", "bravia", "appletv", "apple-tv", "-tv", "sonos", "webos"})) return D_TV;
    if (open(62078) || is({"iphone", "ipad", "android", "galaxy", "pixel", "oneplus", "oppo", "vivo"})) return D_PHONE;
    if (is({"espressif", "tuya", "philips hue", "shelly", "murata", "texas instr", "esp32", "esp_", "nest", "echo", "ring-"})) return D_THING;
    if (is({"tp-link", "netgear", "ubiquiti", "mikrotik", "zyxel", "aruba", "ruckus", "router", "arris", "sagemcom", "technicolor"}) && (open(80) || open(443) || open(53))) return D_ROUTER;
    if (open(3389) || open(445) || open(22) || open(135) || open(548) || is({"intel", "dell", "asus", "lenovo", "raspberry", "macbook", "laptop", "desktop", "-pc", "vmware"})) return D_COMPUTER;
    if (h.has_mac && pkt::made_up_mac(h.mac)) return D_PHONE;   // phones hide their address; computers seldom do
    return D_UNKNOWN;
}
const char *kind_name(Kind k)
{
    static const char *const N[] = {"Device", "Router", "Computer", "Phone or tablet", "Printer", "TV or speaker", "Camera", "Smart device", "This microDeck"};
    return N[k];
}

// ----------------------------------------------------------------
int Job::run(const Options &o0)
{
    Options o = o0;
    std::vector<Host> v;
    if (o.targets.empty()) return -EINVAL;
    find(o, v);
    if (halted()) return -EINTR;
    int i = 0;
    for (auto &h : v) {
        if (halted()) return -EINTR;
        if (o.names && !h.self) {
            if (progress) progress({i++, (int)v.size(), "Names"});
            h.name = name_of(h.ip);
            if (!h.ttl) { net::IcmpReply r; if (net::icmp_echo(h.ip, 0x116D, 2, 0, 24, 300, &r) == 0 && r.type == 0) h.ttl = r.ttl, h.rtt_us = r.rtt_us; }
            h.kind = guess_kind(h);
            if (host) host(h);
        }
    }
    if (o.ping_only) return 0;
    if (o.ports.empty()) o.ports = common_ports(100);
    for (auto &h : v) {
        if (halted()) return -EINTR;
        if (o.udp) udp(o, h);
        else if (!o.syn || h.self || syn(o, h)) tcp(o, h);
        if (o.versions) for (auto &p : h.ports) { if (halted()) return -EINTR; look(h, p); if (host) host(h); }
        h.kind = guess_kind(h);
        h.os = guess_os(h);
        if (host) host(h);
    }
    return 0;
}

}  // namespace scan
