// Network commands: ip ifconfig iw iwconfig iwlist nmcli ping traceroute nslookup host dig whois curl wget
// nc telnet netstat ss arp route ntpdate timedatectl httpd openssl s_client.
#include "common.h"
#include "../net.h"
#include "../port.h"
#include "../procfs.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/error.h"
#include "mbedtls/net_sockets.h"
#if defined(MBEDTLS_PSA_CRYPTO_C)
#include "psa/crypto.h"
#endif
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <algorithm>
#include <sys/select.h>
#include <math.h>

using namespace cmd;

std::string tui_fit(const std::string &s);

// ---------------------------------------------------------------- shared helpers
std::string net::ntoa(uint32_t ip)
{
    const uint8_t *b = (const uint8_t *)&ip;
    return os::format("%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}
bool net::aton(const std::string &s, uint32_t *ip)
{
    unsigned a, b, c, d;
    char x;
    if (sscanf(s.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &x) != 4 || a > 255 || b > 255 || c > 255 || d > 255) return false;
    uint8_t *p = (uint8_t *)ip;
    p[0] = (uint8_t)a, p[1] = (uint8_t)b, p[2] = (uint8_t)c, p[3] = (uint8_t)d;
    return true;
}
std::string net::mac_str(const uint8_t *m) { return os::format("%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]); }
int net::mask_bits(uint32_t mask)
{
    uint32_t m = ntohl(mask);
    int n = 0;
    while (m & 0x80000000u) { n++; m <<= 1; }
    return n;
}

std::string net_ip_list()
{
    std::string o;
    for (auto &i : net::ifaces())
        if (!i.loopback && i.ip) o += net::ntoa(i.ip) + " ";
    return o;
}

static bool resolve(const std::string &host, uint32_t *ip, std::string *err = nullptr)
{
    if (net::aton(host, ip)) return true;
    struct addrinfo hints = {}, *res = nullptr;
    hints.ai_family = AF_INET;
    int e = getaddrinfo(host.c_str(), nullptr, &hints, &res);
    if (e || !res) {
        if (err) *err = "Name or service not known";
        return false;
    }
    *ip = ((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr;
    freeaddrinfo(res);
    return true;
}

static int tcp_connect(uint32_t ip, int port, int timeout_ms)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -errno;
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    struct sockaddr_in sa = {};
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    sa.sin_addr.s_addr = ip;
    int r = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (r < 0 && errno != EINPROGRESS) { int e = errno; close(fd); return -e; }
    if (r < 0) {
        uint64_t until = os::micros() + (uint64_t)timeout_ms * 1000;
        for (;;) {
            fd_set w;
            FD_ZERO(&w);
            FD_SET(fd, &w);
            struct timeval tv = {0, 100000};
            int s = select(fd + 1, nullptr, &w, nullptr, &tv);
            if (s > 0) break;
            if (os::fatal_pending()) { close(fd); return -EINTR; }
            if (os::micros() > until) { close(fd); return -ETIMEDOUT; }
        }
        int err = 0;
        socklen_t len = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err) { close(fd); return -err; }
    }
    fcntl(fd, F_SETFL, fl);
    return fd;
}

// wait until fd is readable; 1 ready, 0 timeout, -1 interrupted
static int wait_readable(int fd, int timeout_ms)
{
    uint64_t until = timeout_ms < 0 ? 0 : os::micros() + (uint64_t)timeout_ms * 1000;
    for (;;) {
        fd_set r;
        FD_ZERO(&r);
        FD_SET(fd, &r);
        struct timeval tv = {0, 50000};
        int s = select(fd + 1, &r, nullptr, nullptr, &tv);
        if (s > 0) return 1;
        if (os::fatal_pending()) return -1;
        if (timeout_ms >= 0 && os::micros() > until) return 0;
    }
}

static int rng_cb(void *, unsigned char *out, size_t n)
{
    port::random_bytes(out, n);
    return 0;
}

static void tls_global_init()
{
#if defined(MBEDTLS_PSA_CRYPTO_C)
    static bool done = false;
    if (!done) { psa_crypto_init(); done = true; }
#endif
}

namespace {
// A TCP connection, optionally wrapped in TLS.
struct Conn {
    int fd = -1;
    bool tls = false, ssl_ready = false;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    std::string err;
    int verify_result = 0;
    std::vector<std::string> chain_subjects, chain_issuers;
    std::string peer_subject, peer_issuer, expire;

    ~Conn() { close_all(); }
    void close_all()
    {
        if (ssl_ready) {
            mbedtls_ssl_close_notify(&ssl);
            mbedtls_ssl_free(&ssl);
            mbedtls_ssl_config_free(&conf);
            ssl_ready = false;
        }
        if (fd >= 0) { ::close(fd); fd = -1; }
    }
    static int send_cb(void *ctx, const unsigned char *b, size_t n)
    {
        int fd = *(int *)ctx;
        long k = ::send(fd, b, n, 0);
        if (k < 0) return errno == EAGAIN ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED;
        return (int)k;
    }
    static int recv_cb(void *ctx, unsigned char *b, size_t n)
    {
        int fd = *(int *)ctx;
        int w = wait_readable(fd, 20000);
        if (w <= 0) return w == 0 ? MBEDTLS_ERR_SSL_TIMEOUT : MBEDTLS_ERR_NET_RECV_FAILED;
        long k = ::recv(fd, b, n, 0);
        if (k < 0) return errno == EAGAIN ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_NET_RECV_FAILED;
        if (k == 0) return MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
        return (int)k;
    }
    bool start_tls(const std::string &host, bool insecure)
    {
        tls_global_init();
        tls = true;
        mbedtls_ssl_init(&ssl);
        mbedtls_ssl_config_init(&conf);
        ssl_ready = true;
        mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
        mbedtls_ssl_conf_rng(&conf, rng_cb, nullptr);
        if (insecure) mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
        else {
            mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_OPTIONAL);
            net::tls_trust_roots(&conf);
        }
        if (mbedtls_ssl_setup(&ssl, &conf)) { err = "TLS setup failed"; return false; }
        mbedtls_ssl_set_hostname(&ssl, host.c_str());
        mbedtls_ssl_set_bio(&ssl, &fd, send_cb, recv_cb, nullptr);
        int r;
        while ((r = mbedtls_ssl_handshake(&ssl)) != 0) {
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            char b[128];
            mbedtls_strerror(r, b, sizeof b);
            err = std::string("TLS handshake failed: ") + b;
            return false;
        }
        verify_result = (int)mbedtls_ssl_get_verify_result(&ssl);
        const mbedtls_x509_crt *crt = mbedtls_ssl_get_peer_cert(&ssl);
        char b[512];
        for (const mbedtls_x509_crt *c = crt; c; c = c->next) {
            mbedtls_x509_dn_gets(b, sizeof b, &c->subject);
            chain_subjects.push_back(b);
            mbedtls_x509_dn_gets(b, sizeof b, &c->issuer);
            chain_issuers.push_back(b);
        }
        if (crt) {
            peer_subject = chain_subjects.empty() ? "" : chain_subjects[0];
            peer_issuer = chain_issuers.empty() ? "" : chain_issuers[0];
            expire = os::format("%04d-%02d-%02d %02d:%02d:%02d GMT", crt->valid_to.year, crt->valid_to.mon, crt->valid_to.day, crt->valid_to.hour, crt->valid_to.min, crt->valid_to.sec);
        }
        if (!insecure && verify_result) {
            char vb[256];
            mbedtls_x509_crt_verify_info(vb, sizeof vb, "", verify_result);
            err = std::string("SSL certificate problem: ") + util::trim(vb);
            return false;
        }
        return true;
    }
    std::string tls_info()
    {
        if (!tls) return "";
        return std::string(mbedtls_ssl_get_version(&ssl)) + " / " + mbedtls_ssl_get_ciphersuite(&ssl);
    }
    long write(const void *b, size_t n)
    {
        if (!tls) {
            size_t done = 0;
            while (done < n) {
                long k = ::send(fd, (const char *)b + done, n - done, 0);
                if (k <= 0) return done ? (long)done : -1;
                done += k;
            }
            return (long)n;
        }
        size_t done = 0;
        while (done < n) {
            int k = mbedtls_ssl_write(&ssl, (const unsigned char *)b + done, n - done);
            if (k == MBEDTLS_ERR_SSL_WANT_WRITE || k == MBEDTLS_ERR_SSL_WANT_READ) continue;
            if (k <= 0) return done ? (long)done : -1;
            done += k;
        }
        return (long)n;
    }
    // 0 = closed, -1 error/timeout
    long read(void *b, size_t n, int timeout_ms = 30000)
    {
        if (!tls) {
            int w = wait_readable(fd, timeout_ms);
            if (w <= 0) return -1;
            long k = ::recv(fd, b, n, 0);
            return k < 0 ? -1 : k;
        }
        if (mbedtls_ssl_get_bytes_avail(&ssl) == 0) {
            int w = wait_readable(fd, timeout_ms);
            if (w <= 0) return -1;
        }
        for (;;) {
            int k = mbedtls_ssl_read(&ssl, (unsigned char *)b, n);
            if (k == MBEDTLS_ERR_SSL_WANT_READ || k == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
#ifdef MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
            if (k == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
#endif
            if (k == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || k == 0) return 0;
            if (k < 0) return -1;
            return k;
        }
    }
    bool pending() { return tls && mbedtls_ssl_get_bytes_avail(&ssl) > 0; }
};
}  // namespace

// ---------------------------------------------------------------- interfaces
static std::string flags_str(const net::Iface &i)
{
    std::vector<std::string> f;
    if (i.up) f.push_back("UP");
    if (i.loopback) f.push_back("LOOPBACK");
    else f.push_back("BROADCAST");
    if (i.running) f.push_back("RUNNING");
    if (!i.loopback) f.push_back("MULTICAST");
    unsigned v = (i.up ? 1 : 0) | (i.loopback ? 8 : 2) | (i.running ? 0x40 : 0) | (!i.loopback ? 0x1000 : 0);
    return os::format("flags=%u<%s>", v, util::join(f, ",").c_str());
}

DCMD(ifconfig, 10, "configure a network interface")
{
    auto ifs = net::ifaces();
    std::vector<std::string> ops = operands(argc, argv, 1);
    bool all = !ops.empty() && ops[0] == "-a";
    if (all) ops.erase(ops.begin());
    if (ops.size() >= 2) {
        if (os::self()->euid != 0) { eprintf("SIOCSIFFLAGS: Operation not permitted\n"); return 1; }
        if (ops[1] == "up" || ops[1] == "down") {
            int e = net::set_iface_up(ops[0], ops[1] == "up");
            if (e) { eprintf("SIOCSIFFLAGS: %s\n", os::errstr(e)); return 1; }
            return 0;
        }
        uint32_t ip, mask = htonl(0xffffff00);
        if (!net::aton(ops[1], &ip)) { eprintf("%s: host name lookup failure\n", ops[1].c_str()); return 1; }
        for (size_t k = 2; k + 1 < ops.size(); k++) if (ops[k] == "netmask") net::aton(ops[k + 1], &mask);
        uint32_t gw = 0;
        for (auto &i : ifs) if (i.name == ops[0]) gw = i.gw;
        int e = net::set_static_ip(ops[0], ip, mask, gw);
        if (e) { eprintf("SIOCSIFADDR: %s\n", os::errstr(e)); return 1; }
        return 0;
    }
    bool found = false;
    for (auto &i : ifs) {
        if (!ops.empty() && ops[0] != i.name) continue;
        if (ops.empty() && !all && !i.up) continue;
        found = true;
        os::printf("%s: %s  mtu %d\n", i.name.c_str(), flags_str(i).c_str(), i.mtu);
        if (i.ip) {
            uint32_t bc = i.ip | ~i.mask;
            if (i.loopback) os::printf("        inet %s  netmask %s\n", net::ntoa(i.ip).c_str(), net::ntoa(i.mask).c_str());
            else os::printf("        inet %s  netmask %s  broadcast %s\n", net::ntoa(i.ip).c_str(), net::ntoa(i.mask).c_str(), net::ntoa(bc).c_str());
        }
        for (auto &v6 : i.ipv6) {
            size_t sl = v6.find('/');
            os::printf("        inet6 %s  prefixlen %s  scopeid 0x%x<%s>\n", v6.substr(0, sl).c_str(), sl == std::string::npos ? "64" : v6.substr(sl + 1).c_str(),
                       i.loopback ? 0x10 : 0x20, i.loopback ? "host" : "link");
        }
        if (i.loopback) os::printf("        loop  txqueuelen 1000  (Local Loopback)\n");
        else os::printf("        ether %s  txqueuelen 1000  (Ethernet)\n", net::mac_str(i.mac).c_str());
        os::printf("        RX packets %llu  bytes %llu (%s)\n        RX errors %llu  dropped %llu  overruns 0  frame 0\n", (unsigned long long)i.rx_packets,
                   (unsigned long long)i.rx_bytes, os::human(i.rx_bytes).c_str(), (unsigned long long)i.rx_errors, (unsigned long long)i.rx_dropped);
        os::printf("        TX packets %llu  bytes %llu (%s)\n        TX errors %llu  dropped 0 overruns 0  carrier 0  collisions 0\n\n", (unsigned long long)i.tx_packets,
                   (unsigned long long)i.tx_bytes, os::human(i.tx_bytes).c_str(), (unsigned long long)i.tx_errors);
    }
    if (!found && !ops.empty()) { eprintf("%s: error fetching interface information: Device not found\n", ops[0].c_str()); return 1; }
    return 0;
}

static int ip_main(int argc, char **argv)
{
    int i = 1;
    bool brief = false, stats = false, color = false;
    int family = 0;
    while (i < argc && argv[i][0] == '-') {
        std::string a = argv[i];
        if (a == "-br" || a == "-brief") brief = true;
        else if (a == "-s" || a == "-stats") stats = true;
        else if (a == "-4") family = 4;
        else if (a == "-6") family = 6;
        else if (a == "-c" || a == "-color" || a == "--color") color = true;
        else if (a == "-j") {}
        i++;
    }
    (void)color;
    std::string obj = i < argc ? argv[i++] : "";
    std::string verb = i < argc ? argv[i++] : "show";
    auto ifs = net::ifaces();
    auto is = [&](const std::string &o, const char *full, const char *a, const char *b = nullptr) { return o == full || o == a || (b && o == b); };
    if (obj.empty() || obj == "help") {
        eprintf("Usage: ip [ OPTIONS ] OBJECT { COMMAND | help }\nwhere  OBJECT := { address | link | neighbour | route }\n       OPTIONS := { -s[tatistics] | -br[ief] | -4 | -6 }\n");
        return obj.empty() ? 255 : 0;
    }
    if (is(obj, "address", "a", "addr")) {
        if (verb == "add" || verb == "del") {
            if (os::self()->euid != 0) { eprintf("RTNETLINK answers: Operation not permitted\n"); return 2; }
            std::string cidr = i < argc ? argv[i++] : "";
            std::string dev = "wlan0";
            for (; i < argc; i++) if (!strcmp(argv[i], "dev") && i + 1 < argc) dev = argv[++i];
            if (verb == "del") return net::set_static_ip(dev, 0, 0, 0) ? 2 : 0;
            size_t sl = cidr.find('/');
            uint32_t ip;
            if (!net::aton(cidr.substr(0, sl), &ip)) { eprintf("Error: inet prefix is expected rather than \"%s\".\n", cidr.c_str()); return 1; }
            int bits = sl == std::string::npos ? 32 : atoi(cidr.c_str() + sl + 1);
            uint32_t mask = bits ? htonl(0xffffffffu << (32 - bits)) : 0;
            uint32_t gw = 0;
            for (auto &x : ifs) if (x.name == dev) gw = x.gw;
            return net::set_static_ip(dev, ip, mask, gw) ? 2 : 0;
        }
        std::string only;
        for (; i < argc; i++) if (strcmp(argv[i], "dev")) only = argv[i];
        int idx = 0;
        for (auto &x : ifs) {
            idx++;
            if (!only.empty() && x.name != only) continue;
            if (brief) {
                std::string addrs = x.ip && family != 6 ? net::ntoa(x.ip) + "/" + std::to_string(net::mask_bits(x.mask)) : "";
                if (family != 4) for (auto &v6 : x.ipv6) addrs += (addrs.empty() ? "" : " ") + v6;
                os::printf("%-16s %-14s %s\n", x.name.c_str(), x.loopback ? "UNKNOWN" : x.running ? "UP" : "DOWN", addrs.c_str());
                continue;
            }
            os::printf("%d: %s: <%s> mtu %d qdisc %s state %s group default qlen 1000\n", idx, x.name.c_str(),
                       x.loopback ? "LOOPBACK,UP,LOWER_UP" : (std::string("BROADCAST,MULTICAST") + (x.up ? ",UP" : "") + (x.running ? ",LOWER_UP" : "")).c_str(), x.mtu,
                       x.loopback ? "noqueue" : "mq", x.loopback ? "UNKNOWN" : x.running ? "UP" : "DOWN");
            os::printf("    link/%s %s brd %s\n", x.loopback ? "loopback" : "ether", net::mac_str(x.mac).c_str(), x.loopback ? "00:00:00:00:00:00" : "ff:ff:ff:ff:ff:ff");
            if (x.ip && family != 6) {
                if (x.loopback) os::printf("    inet %s/%d scope host lo\n       valid_lft forever preferred_lft forever\n", net::ntoa(x.ip).c_str(), net::mask_bits(x.mask));
                else os::printf("    inet %s/%d brd %s scope global %s%s\n       valid_lft forever preferred_lft forever\n", net::ntoa(x.ip).c_str(), net::mask_bits(x.mask),
                                net::ntoa(x.ip | ~x.mask).c_str(), x.dhcp ? "dynamic " : "", x.name.c_str());
            }
            if (family != 4)
                for (auto &v6 : x.ipv6) os::printf("    inet6 %s scope %s\n       valid_lft forever preferred_lft forever\n", v6.c_str(), x.loopback ? "host" : "link");
        }
        return 0;
    }
    if (is(obj, "link", "l")) {
        if (verb == "set") {
            if (os::self()->euid != 0) { eprintf("RTNETLINK answers: Operation not permitted\n"); return 2; }
            std::string dev, state;
            for (; i < argc; i++) {
                if (!strcmp(argv[i], "dev") && i + 1 < argc) dev = argv[++i];
                else if (!strcmp(argv[i], "up") || !strcmp(argv[i], "down")) state = argv[i];
                else if (dev.empty()) dev = argv[i];
            }
            int e = net::set_iface_up(dev, state == "up");
            if (e) { eprintf("Cannot find device \"%s\"\n", dev.c_str()); return 1; }
            return 0;
        }
        int idx = 0;
        for (auto &x : ifs) {
            idx++;
            if (brief) { os::printf("%-16s %-14s %s <%s>\n", x.name.c_str(), x.loopback ? "UNKNOWN" : x.running ? "UP" : "DOWN", net::mac_str(x.mac).c_str(), x.loopback ? "LOOPBACK,UP,LOWER_UP" : "BROADCAST,MULTICAST,UP,LOWER_UP"); continue; }
            os::printf("%d: %s: <%s> mtu %d qdisc %s state %s mode DEFAULT group default qlen 1000\n    link/%s %s brd %s\n", idx, x.name.c_str(),
                       x.loopback ? "LOOPBACK,UP,LOWER_UP" : (std::string("BROADCAST,MULTICAST") + (x.up ? ",UP" : "") + (x.running ? ",LOWER_UP" : "")).c_str(), x.mtu,
                       x.loopback ? "noqueue" : "mq", x.loopback ? "UNKNOWN" : x.running ? "UP" : "DOWN", x.loopback ? "loopback" : "ether", net::mac_str(x.mac).c_str(),
                       x.loopback ? "00:00:00:00:00:00" : "ff:ff:ff:ff:ff:ff");
            if (stats)
                os::printf("    RX:  bytes packets errors dropped  missed   mcast\n    %10llu %7llu %6llu %7llu       0       0\n    TX:  bytes packets errors dropped carrier collsns\n    %10llu %7llu %6llu       0       0       0\n",
                           (unsigned long long)x.rx_bytes, (unsigned long long)x.rx_packets, (unsigned long long)x.rx_errors, (unsigned long long)x.rx_dropped,
                           (unsigned long long)x.tx_bytes, (unsigned long long)x.tx_packets, (unsigned long long)x.tx_errors);
        }
        return 0;
    }
    if (is(obj, "route", "r", "ro")) {
        for (auto &x : ifs) {
            if (x.loopback || !x.ip) continue;
            if (x.gw) os::printf("default via %s dev %s proto %s src %s metric 600\n", net::ntoa(x.gw).c_str(), x.name.c_str(), x.dhcp ? "dhcp" : "static", net::ntoa(x.ip).c_str());
            os::printf("%s/%d dev %s proto kernel scope link src %s metric 600\n", net::ntoa(x.ip & x.mask).c_str(), net::mask_bits(x.mask), x.name.c_str(), net::ntoa(x.ip).c_str());
        }
        return 0;
    }
    if (is(obj, "neighbour", "n", "neigh") || obj == "neighbor") {
        for (auto &a : net::arp_table())
            os::printf("%s dev %s lladdr %s %s\n", net::ntoa(a.ip).c_str(), a.dev.c_str(), net::mac_str(a.mac).c_str(), a.permanent ? "PERMANENT" : "REACHABLE");
        return 0;
    }
    eprintf("Object \"%s\" is unknown, try \"ip help\".\n", obj.c_str());
    return 1;
}
DCMD(ip, 10, "show / manipulate routing, network devices, interfaces") { return ip_main(argc, argv); }

DCMD(route, 8, "show the IP routing table")
{
    os::printf("Kernel IP routing table\nDestination     Gateway         Genmask         Flags Metric Ref    Use Iface\n");
    for (auto &x : net::ifaces()) {
        if (x.loopback || !x.ip) continue;
        if (x.gw) os::printf("%-15s %-15s %-15s UG    600    0        0 %s\n", "0.0.0.0", net::ntoa(x.gw).c_str(), "0.0.0.0", x.name.c_str());
        os::printf("%-15s %-15s %-15s U     600    0        0 %s\n", net::ntoa(x.ip & x.mask).c_str(), "0.0.0.0", net::ntoa(x.mask).c_str(), x.name.c_str());
    }
    return 0;
}

DCMD(arp, 8, "manipulate the system ARP cache")
{
    bool numeric = false;
    for (int i = 1; i < argc; i++) if (strchr(argv[i], 'n')) numeric = true;
    (void)numeric;
    os::printf("Address                  HWtype  HWaddress           Flags Mask            Iface\n");
    for (auto &a : net::arp_table())
        os::printf("%-24s ether   %-19s %-5s                 %s\n", net::ntoa(a.ip).c_str(), net::mac_str(a.mac).c_str(), a.permanent ? "CM" : "C", a.dev.c_str());
    return 0;
}

static std::string ap_bars(int rssi)
{
    int b = rssi >= -55 ? 4 : rssi >= -67 ? 3 : rssi >= -78 ? 2 : 1;
    static const char *const B[] = {"▂___", "▂▄__", "▂▄▆_", "▂▄▆█"};
    return B[b - 1];
}
static int quality(int rssi) { int q = 2 * (rssi + 100); return q < 0 ? 0 : q > 100 ? 100 : q; }

// ---------------------------------------------------------------- Wi-Fi
static std::string nm_dir() { return "/etc/NetworkManager/system-connections"; }

static void nm_save(const std::string &ssid, const std::string &pass)
{
    users::AsRoot r;
    vfs::mkdir("/etc/NetworkManager", 0755);
    vfs::mkdir(nm_dir(), 0700);
    std::string uuid;
    vfs::read_file("/proc/sys/kernel/random/uuid", &uuid);
    std::string f = "[connection]\nid=" + ssid + "\nuuid=" + util::trim(uuid) + "\ntype=wifi\ninterface-name=wlan0\nautoconnect=true\n\n[wifi]\nmode=infrastructure\nssid=" + ssid +
                    "\n\n" + (pass.empty() ? "" : "[wifi-security]\nkey-mgmt=wpa-psk\npsk=" + pass + "\n\n") + "[ipv4]\nmethod=auto\n\n[ipv6]\nmethod=auto\n";
    std::string path = nm_dir() + "/" + ssid + ".nmconnection";
    vfs::write_file(path, f, false, 0600);
    vfs::chmod(path, 0600);
}

static int need_net_admin(const char *what)
{
    if (os::self()->euid == 0) return 0;
    // Like NetworkManager's polkit rule on desktop distros: members of netdev may manage Wi-Fi.
    for (int g : os::self()->groups)
        if (users::gname(g) == "netdev" || users::gname(g) == "sudo") return 0;
    eprintf("Error: %s: Not authorized to control networking.\n", what);
    return 1;
}

static void print_scan(const std::vector<net::Ap> &aps, const std::string &cur_bssid)
{
    os::printf("IN-USE  BSSID              SSID                       MODE   CHAN  RATE        SIGNAL  BARS  SECURITY\n");
    for (auto &a : aps) {
        std::string bssid = util::upper(net::mac_str(a.bssid));
        bool inuse = bssid == cur_bssid;
        std::string ssid = a.ssid.empty() ? "--" : a.ssid;
        os::printf("%-7s %s  %-26s Infra  %-5d %-11s %-7d %s  %s\n", inuse ? "*" : "", bssid.c_str(), tui_fit(ssid).c_str(), a.channel, "54 Mbit/s", quality(a.rssi),
                   ap_bars(a.rssi).c_str(), a.security.c_str());
    }
}

DCMD(nmcli, 14, "command-line tool for controlling NetworkManager (Wi-Fi)")
{
    std::vector<std::string> a = operands(argc, argv, 1);
    while (!a.empty() && a[0][0] == '-') a.erase(a.begin());   // -t -f -p ... (plain output only)
    auto st = net::wifi_status();
    auto word = [&](size_t k, const char *full) { return k < a.size() && !strncmp(full, a[k].c_str(), a[k].size()) && !a[k].empty(); };
    if (a.empty() || word(0, "general")) {
        bool online = st.connected;
        os::printf("STATE      CONNECTIVITY  WIFI-HW  WIFI     WWAN-HW  WWAN\n%-10s %-13s enabled  %-8s missing  disabled\n", online ? "connected" : st.enabled ? "disconnected" : "asleep",
                   online ? "full" : "none", st.enabled ? "enabled" : "disabled");
        return 0;
    }
    if (word(0, "radio")) {
        if (a.size() < 3) { os::printf("WIFI-HW  WIFI     WWAN-HW  WWAN\nenabled  %-8s missing  disabled\n", st.enabled ? "enabled" : "disabled"); return 0; }
        if (need_net_admin("radio")) return 1;
        return net::wifi_enable(a[2] == "on") ? 1 : 0;
    }
    if (word(0, "device")) {
        if (a.size() < 2 || word(1, "status")) {
            os::printf("DEVICE  TYPE      STATE         CONNECTION\nwlan0   wifi      %-13s %s\nlo      loopback  connected     lo\n", st.connected ? "connected" : st.enabled ? "disconnected" : "unavailable",
                       st.connected ? st.ssid.c_str() : "--");
            return 0;
        }
        if (word(1, "disconnect")) {
            if (need_net_admin("disconnect")) return 1;
            net::wifi_disconnect();
            os::printf("Device 'wlan0' successfully disconnected.\n");
            return 0;
        }
        if (word(1, "show")) {
            auto ifs = net::ifaces();
            for (auto &x : ifs) {
                if (x.loopback) continue;
                os::printf("GENERAL.DEVICE:                         %s\nGENERAL.TYPE:                           wifi\nGENERAL.HWADDR:                         %s\nGENERAL.MTU:                            %d\n"
                           "GENERAL.STATE:                          %s\nGENERAL.CONNECTION:                     %s\nIP4.ADDRESS[1]:                         %s/%d\nIP4.GATEWAY:                            %s\n",
                           x.name.c_str(), util::upper(net::mac_str(x.mac)).c_str(), x.mtu, st.connected ? "100 (connected)" : "30 (disconnected)", st.connected ? st.ssid.c_str() : "--",
                           net::ntoa(x.ip).c_str(), net::mask_bits(x.mask), x.gw ? net::ntoa(x.gw).c_str() : "--");
                int k = 1;
                for (auto d : net::dns_servers()) os::printf("IP4.DNS[%d]:                             %s\n", k++, net::ntoa(d).c_str());
            }
            return 0;
        }
        if (word(1, "wifi")) {
            if (a.size() < 3 || word(2, "list")) {
                std::vector<net::Ap> aps;
                int e = net::wifi_scan(&aps);
                if (e) { eprintf("Error: Wi-Fi scan failed: %s\n", os::errstr(e)); return 1; }
                std::sort(aps.begin(), aps.end(), [](const net::Ap &x, const net::Ap &y) { return x.rssi > y.rssi; });
                print_scan(aps, st.connected ? util::upper(net::mac_str(st.bssid)) : "");
                return 0;
            }
            if (word(2, "rescan")) { std::vector<net::Ap> aps; net::wifi_scan(&aps); return 0; }
            if (word(2, "connect")) {
                if (a.size() < 4) { eprintf("Error: SSID or BSSID are missing.\n"); return 1; }
                if (need_net_admin("connect")) return 1;
                std::string ssid = a[3], pass;
                bool ask = false;
                for (size_t k = 4; k < a.size(); k++) {
                    if (a[k] == "password" && k + 1 < a.size()) pass = a[++k];
                    else if (a[k] == "--ask") ask = true;
                }
                (void)ask;
                std::string why;
                // a saved password for this network?
                if (pass.empty()) {
                    std::string d;
                    users::AsRoot r;
                    if (vfs::read_file(nm_dir() + "/" + ssid + ".nmconnection", &d) == 0) {
                        size_t p = d.find("psk=");
                        if (p != std::string::npos) pass = d.substr(p + 4, d.find('\n', p) - p - 4);
                    }
                }
                int e = net::wifi_connect(ssid, pass, 20000, &why);
                if (e) {
                    eprintf("Error: Connection activation failed: %s.\n", why.empty() ? os::errstr(e) : why.c_str());
                    return 4;
                }
                nm_save(ssid, pass);
                os::printf("Device 'wlan0' successfully activated with '%s'.\n", ssid.c_str());
                return 0;
            }
            if (word(2, "hotspot")) { eprintf("Error: hotspot mode is not supported on this device.\n"); return 1; }
        }
        eprintf("Error: argument '%s' not understood. Try passing --help instead.\n", a.size() > 1 ? a[1].c_str() : "");
        return 2;
    }
    if (word(0, "connection")) {
        std::vector<std::string> names;
        {
            users::AsRoot r;
            vfs::list(nm_dir(), names);
        }
        if (a.size() < 2 || word(1, "show")) {
            os::printf("NAME%-24sUUID                                  TYPE      DEVICE\n", "");
            for (auto &n : names) {
                if (!util::ends_with(n, ".nmconnection")) continue;
                std::string d;
                users::AsRoot r;
                vfs::read_file(nm_dir() + "/" + n, &d);
                size_t u = d.find("uuid=");
                std::string id = n.substr(0, n.size() - 13);
                std::string uuid = u == std::string::npos ? "" : d.substr(u + 5, 36);
                os::printf("%-28s%-38s%-10s%s\n", id.c_str(), uuid.c_str(), "wifi", st.connected && st.ssid == id ? "wlan0" : "--");
            }
            os::printf("%-28s%-38s%-10s%s\n", "lo", "00000000-0000-0000-0000-000000000000", "loopback", "lo");
            return 0;
        }
        if ((word(1, "up") || word(1, "down") || word(1, "delete")) && a.size() >= 3) {
            std::string id = a[2] == "id" && a.size() > 3 ? a[3] : a[2];
            if (need_net_admin(a[1].c_str())) return 1;
            std::string path = nm_dir() + "/" + id + ".nmconnection";
            users::AsRoot r;
            if (!vfs::exists(path)) { eprintf("Error: unknown connection '%s'.\n", id.c_str()); return 10; }
            if (word(1, "delete")) {
                vfs::unlink(path);
                os::printf("Connection '%s' successfully deleted.\n", id.c_str());
                return 0;
            }
            if (word(1, "down")) { net::wifi_disconnect(); os::printf("Connection '%s' successfully deactivated.\n", id.c_str()); return 0; }
            std::string d, pass;
            vfs::read_file(path, &d);
            size_t p = d.find("psk=");
            if (p != std::string::npos) pass = d.substr(p + 4, d.find('\n', p) - p - 4);
            std::string why;
            if (net::wifi_connect(id, pass, 20000, &why)) { eprintf("Error: Connection activation failed: %s.\n", why.c_str()); return 4; }
            os::printf("Connection successfully activated.\n");
            return 0;
        }
    }
    eprintf("Error: Object '%s' is unknown, try 'nmcli help'.\n", a[0].c_str());
    return 2;
}

std::string tui_fit(const std::string &s)
{
    std::string o = s.size() > 26 ? s.substr(0, 23) + "..." : s;
    return o;
}

DCMD(iw, 12, "show / manipulate wireless devices")
{
    std::vector<std::string> a = operands(argc, argv, 1);
    if (a.empty() || a[0] == "help") { os::printf("Usage: iw dev [wlan0] {info|link|scan}\n       iw reg get\n"); return 0; }
    auto st = net::wifi_status();
    if (a[0] == "reg") { os::printf("global\ncountry %s: DFS-UNSET\n", st.country.empty() ? "01" : st.country.c_str()); return 0; }
    if (a[0] == "dev" && a.size() == 1) {
        auto ifs = net::ifaces();
        for (auto &x : ifs) {
            if (x.loopback) continue;
            os::printf("phy#0\n\tInterface %s\n\t\tifindex 2\n\t\taddr %s\n\t\ttype managed\n", x.name.c_str(), net::mac_str(x.mac).c_str());
            if (st.connected) os::printf("\t\tssid %s\n\t\tchannel %d (%d MHz)\n\t\ttxpower %d.00 dBm\n", st.ssid.c_str(), st.channel, 2407 + 5 * st.channel, st.tx_power_dbm);
        }
        return 0;
    }
    std::string verb = a.size() >= 3 ? a[2] : a.size() >= 2 ? a[1] : "";
    if (verb == "link") {
        if (!st.connected) { os::printf("Not connected.\n"); return 0; }
        os::printf("Connected to %s (on wlan0)\n\tSSID: %s\n\tfreq: %d\n\tsignal: %d dBm\n\ttx bitrate: 54.0 MBit/s\n", net::mac_str(st.bssid).c_str(), st.ssid.c_str(),
                   2407 + 5 * st.channel, st.rssi);
        return 0;
    }
    if (verb == "scan") {
        std::vector<net::Ap> aps;
        int e = net::wifi_scan(&aps);
        if (e) { eprintf("command failed: %s (%d)\n", os::errstr(e), e); return 1; }
        for (auto &x : aps)
            os::printf("BSS %s(on wlan0)%s\n\tfreq: %d\n\tsignal: %d.00 dBm\n\tSSID: %s\n\tDS Parameter set: channel %d\n\t%s\n", net::mac_str(x.bssid).c_str(),
                       st.connected && !memcmp(st.bssid, x.bssid, 6) ? " -- associated" : "", 2407 + 5 * x.channel, x.rssi, x.ssid.c_str(), x.channel,
                       x.security == "--" ? "capability: ESS ShortSlotTime" : ("RSN:\t * Version: 1\n\t\t * Authentication suites: " + std::string(x.security.find("WPA3") != std::string::npos ? "SAE" : "PSK")).c_str());
        return 0;
    }
    if (verb == "info") { char a0[] = "iw", a1[] = "dev"; char *av[] = {a0, a1, nullptr}; return cmd_iw(2, av); }
    eprintf("command failed: Operation not supported (-95)\n");
    return 1;
}

DCMD(iwconfig, 8, "configure a wireless network interface")
{
    auto st = net::wifi_status();
    os::printf("lo        no wireless extensions.\n\n");
    if (!st.connected) {
        os::printf("wlan0     IEEE 802.11  ESSID:off/any\n          Mode:Managed  Access Point: Not-Associated   Tx-Power=%d dBm\n          Power Management:on\n\n", st.tx_power_dbm);
        return 0;
    }
    os::printf("wlan0     IEEE 802.11  ESSID:\"%s\"\n          Mode:Managed  Frequency:%.3f GHz  Access Point: %s\n          Bit Rate=54 Mb/s   Tx-Power=%d dBm\n"
               "          Power Management:on\n          Link Quality=%d/70  Signal level=%d dBm\n\n",
               st.ssid.c_str(), (2407 + 5 * st.channel) / 1000.0, util::upper(net::mac_str(st.bssid)).c_str(), st.tx_power_dbm, quality(st.rssi) * 70 / 100, st.rssi);
    return 0;
}

DCMD(iwlist, 12, "get detailed wireless information from a wireless interface")
{
    std::vector<std::string> a = operands(argc, argv, 1);
    if (a.size() < 2 || (a[1] != "scan" && a[1] != "scanning")) { eprintf("Usage: iwlist [interface] scanning\n"); return 1; }
    std::vector<net::Ap> aps;
    int e = net::wifi_scan(&aps);
    if (e) { eprintf("%s    Interface doesn't support scanning : %s\n", a[0].c_str(), os::errstr(e)); return 1; }
    os::printf("%s     Scan completed :\n", a[0].c_str());
    int k = 1;
    for (auto &x : aps)
        os::printf("          Cell %02d - Address: %s\n                    Channel:%d\n                    Frequency:%.3f GHz (Channel %d)\n"
                   "                    Quality=%d/70  Signal level=%d dBm\n                    Encryption key:%s\n                    ESSID:\"%s\"\n                    Mode:Master\n",
                   k++, util::upper(net::mac_str(x.bssid)).c_str(), x.channel, (2407 + 5 * x.channel) / 1000.0, x.channel, quality(x.rssi) * 70 / 100, x.rssi,
                   x.security == "--" ? "off" : "on", x.ssid.c_str());
    return 0;
}

// ---------------------------------------------------------------- ICMP
DCMD(ping, 10, "send ICMP ECHO_REQUEST to network hosts")
{
    long count = -1;
    double interval = 1.0, deadline = 0;
    int size = 56, ttl = 0, wait = 4;
    bool quiet = false, numeric = false, audible = false;
    std::string host;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto val = [&](std::string &dst) { if (a.size() > 2) dst = a.substr(2); else if (i + 1 < argc) dst = argv[++i]; };
        std::string v;
        if (!a.compare(0, 2, "-c")) { val(v); count = atol(v.c_str()); }
        else if (!a.compare(0, 2, "-i")) { val(v); interval = atof(v.c_str()); }
        else if (!a.compare(0, 2, "-s")) { val(v); size = atoi(v.c_str()); }
        else if (!a.compare(0, 2, "-t")) { val(v); ttl = atoi(v.c_str()); }
        else if (!a.compare(0, 2, "-W")) { val(v); wait = atoi(v.c_str()); }
        else if (!a.compare(0, 2, "-w")) { val(v); deadline = atof(v.c_str()); }
        else if (a == "-q") quiet = true;
        else if (a == "-n") numeric = true;
        else if (a == "-a") audible = true;
        else if (a == "-4" || a == "-D" || a == "-O") {}
        else if (a[0] == '-') { eprintf("ping: invalid option -- '%s'\n", a.c_str() + 1); return 2; }
        else host = a;
    }
    (void)numeric;
    if (host.empty()) { eprintf("ping: usage error: Destination address required\n"); return 1; }
    if (interval < 0.2 && os::self()->euid != 0) { eprintf("ping: cannot flood; minimal interval allowed for user is 200ms\n"); return 2; }
    if (size < 0 || size > 1400) { eprintf("ping: invalid -s value: '%d': out of range: 0 <= value <= 1400\n", size); return 1; }
    uint32_t ip;
    std::string err;
    if (!resolve(host, &ip, &err)) { eprintf("ping: %s: %s\n", host.c_str(), err.c_str()); return 2; }
    os::printf("PING %s (%s) %d(%d) bytes of data.\n", host.c_str(), net::ntoa(ip).c_str(), size, size + 28);
    os::flush();
    long sent = 0, recvd = 0;
    double mn = 1e9, mx = 0, sum = 0, sum2 = 0;
    uint16_t id = (uint16_t)(os::self()->pid ^ 0xd116);
    uint64_t t0 = os::micros();
    bool host_is_ip = host == net::ntoa(ip);
    while (count < 0 || sent < count) {
        if (stop()) break;
        if (deadline > 0 && (os::micros() - t0) / 1e6 >= deadline) break;
        net::IcmpReply r;
        uint64_t s0 = os::micros();
        int e = net::icmp_echo(ip, id, (uint16_t)(sent + 1), ttl, size, wait * 1000, &r);
        sent++;
        if (e == 0 && r.type == 0) {
            recvd++;
            double ms = r.rtt_us / 1000.0;
            mn = std::min(mn, ms), mx = std::max(mx, ms), sum += ms, sum2 += ms * ms;
            if (!quiet) os::printf("%zu bytes from %s: icmp_seq=%u ttl=%d time=%.*f ms%s\n", r.bytes, host_is_ip ? net::ntoa(r.from).c_str() : (host + " (" + net::ntoa(r.from) + ")").c_str(),
                                   r.seq, r.ttl, ms < 10 ? 2 : ms < 100 ? 1 : 0, ms, audible ? "\a" : "");
        } else if (e == 0 && r.type == 11) {
            if (!quiet) os::printf("From %s icmp_seq=%ld Time to live exceeded\n", net::ntoa(r.from).c_str(), sent);
        } else if (e == 0 && r.type == 3) {
            if (!quiet) os::printf("From %s icmp_seq=%ld Destination %s Unreachable\n", net::ntoa(r.from).c_str(), sent, r.code == 1 ? "Host" : r.code == 3 ? "Port" : "Net");
        } else if (e == -EINTR) break;
        else if (e != -ETIMEDOUT && e != 0) { eprintf("ping: sendmsg: %s\n", os::errstr(e)); }
        os::flush();
        if (count >= 0 && sent >= count) break;
        double el = (os::micros() - s0) / 1e6;
        if (el < interval) os::sleep_ms((uint32_t)((interval - el) * 1000));
    }
    double total = (os::micros() - t0) / 1000.0;
    os::printf("\n--- %s ping statistics ---\n%ld packets transmitted, %ld received, %ld%% packet loss, time %.0fms\n", host.c_str(), sent, recvd,
               sent ? (sent - recvd) * 100 / sent : 0, total);
    if (recvd) {
        double avg = sum / recvd;
        os::printf("rtt min/avg/max/mdev = %.3f/%.3f/%.3f/%.3f ms\n", mn, avg, mx, sqrt(std::max(0.0, sum2 / recvd - avg * avg)));
    }
    return recvd ? 0 : 1;
}

DCMD(traceroute, 10, "print the route packets trace to network host")
{
    int maxhops = 30, queries = 3, wait = 3, first = 1;
    std::string host;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-m" && i + 1 < argc) maxhops = atoi(argv[++i]);
        else if (a == "-q" && i + 1 < argc) queries = atoi(argv[++i]);
        else if (a == "-w" && i + 1 < argc) wait = atoi(argv[++i]);
        else if (a == "-f" && i + 1 < argc) first = atoi(argv[++i]);
        else if (a == "-n" || a == "-I" || a == "-4") {}
        else if (a[0] != '-') host = a;
    }
    if (host.empty()) { eprintf("Usage: traceroute [ -nI ] [ -m max_ttl ] [ -q nqueries ] host\n"); return 2; }
    uint32_t ip;
    if (!resolve(host, &ip)) { eprintf("%s: Name or service not known\nCannot handle \"host\" cmdline arg `%s' on position 1 (argc 1)\n", host.c_str(), host.c_str()); return 2; }
    os::printf("traceroute to %s (%s), %d hops max, 60 byte packets\n", host.c_str(), net::ntoa(ip).c_str(), maxhops);
    uint16_t id = (uint16_t)(os::self()->pid ^ 0x7ace);
    uint16_t seq = 1;
    for (int ttl = first; ttl <= maxhops; ttl++) {
        std::string line = os::format("%2d ", ttl);
        uint32_t last = 0;
        bool reached = false;
        for (int q = 0; q < queries; q++) {
            net::IcmpReply r;
            int e = net::icmp_echo(ip, id, seq++, ttl, 32, wait * 1000, &r);
            if (e == -EINTR || stop()) return 130;
            if (e) { line += " *"; continue; }
            if (r.from != last) { line += " " + net::ntoa(r.from) + " (" + net::ntoa(r.from) + ")"; last = r.from; }
            line += os::format("  %.3f ms", r.rtt_us / 1000.0);
            if (r.type == 0 || r.type == 3) reached = true;
        }
        os::printf("%s\n", line.c_str());
        os::flush();
        if (reached) break;
    }
    return 0;
}

// ---------------------------------------------------------------- DNS
namespace {
struct DnsRR { std::string name; int type, cls; uint32_t ttl; std::string data; };
struct DnsResult { int rcode = 0; bool aa = false, tc = false; std::vector<DnsRR> ans, auth, add; double ms = 0; std::string server; };

const char *type_name(int t)
{
    switch (t) {
        case 1: return "A"; case 2: return "NS"; case 5: return "CNAME"; case 6: return "SOA"; case 12: return "PTR"; case 15: return "MX";
        case 16: return "TXT"; case 28: return "AAAA"; case 33: return "SRV"; case 255: return "ANY"; case 257: return "CAA"; case 99: return "SPF";
        default: return nullptr;
    }
}
int type_num(const std::string &s)
{
    std::string u = util::upper(s);
    static const struct { const char *n; int v; } T[] = {{"A", 1}, {"NS", 2}, {"CNAME", 5}, {"SOA", 6}, {"PTR", 12}, {"MX", 15}, {"TXT", 16}, {"AAAA", 28}, {"SRV", 33}, {"ANY", 255}, {"CAA", 257}};
    for (auto &t : T) if (u == t.n) return t.v;
    if (!u.compare(0, 4, "TYPE")) return atoi(u.c_str() + 4);
    return 0;
}

bool read_name(const std::string &m, size_t &p, std::string *out, int depth = 0)
{
    out->clear();
    size_t jump_back = 0;
    bool jumped = false;
    for (int guard = 0; guard < 128; guard++) {
        if (p >= m.size()) return false;
        uint8_t len = (uint8_t)m[p];
        if ((len & 0xC0) == 0xC0) {
            if (p + 1 >= m.size() || depth > 10) return false;
            size_t off = ((len & 0x3F) << 8) | (uint8_t)m[p + 1];
            if (!jumped) jump_back = p + 2;
            jumped = true;
            p = off;
            depth++;
            continue;
        }
        p++;
        if (len == 0) break;
        if (p + len > m.size()) return false;
        *out += m.substr(p, len) + ".";
        p += len;
    }
    if (out->empty()) *out = ".";
    if (jumped) p = jump_back;
    return true;
}

bool parse_rr(const std::string &m, size_t &p, DnsRR *rr)
{
    if (!read_name(m, p, &rr->name)) return false;
    if (p + 10 > m.size()) return false;
    const uint8_t *b = (const uint8_t *)m.data() + p;
    rr->type = b[0] << 8 | b[1];
    rr->cls = b[2] << 8 | b[3];
    rr->ttl = (uint32_t)b[4] << 24 | b[5] << 16 | b[6] << 8 | b[7];
    size_t len = b[8] << 8 | b[9];
    p += 10;
    if (p + len > m.size()) return false;
    size_t q = p;
    const uint8_t *d = (const uint8_t *)m.data() + p;
    std::string s;
    switch (rr->type) {
        case 1: if (len == 4) rr->data = os::format("%u.%u.%u.%u", d[0], d[1], d[2], d[3]); break;
        case 28:
            if (len == 16) {
                char buf[64];
                inet_ntop(AF_INET6, d, buf, sizeof buf);
                rr->data = buf;
            }
            break;
        case 2: case 5: case 12: read_name(m, q, &rr->data); break;
        case 15: { q += 2; read_name(m, q, &s); rr->data = std::to_string(d[0] << 8 | d[1]) + " " + s; break; }
        case 16: case 99: {
            size_t k = 0;
            while (k < len) {
                size_t l = d[k++];
                rr->data += (rr->data.empty() ? "" : " ") + std::string("\"") + m.substr(p + k, l) + "\"";
                k += l;
            }
            break;
        }
        case 6: {
            std::string mname, rname;
            read_name(m, q, &mname);
            read_name(m, q, &rname);
            if (q + 20 <= m.size()) {
                const uint8_t *x = (const uint8_t *)m.data() + q;
                auto u32 = [&](int o) { return (unsigned)((uint32_t)x[o] << 24 | x[o + 1] << 16 | x[o + 2] << 8 | x[o + 3]); };
                rr->data = os::format("%s %s %u %u %u %u %u", mname.c_str(), rname.c_str(), u32(0), u32(4), u32(8), u32(12), u32(16));
            }
            break;
        }
        case 33: { q += 6; read_name(m, q, &s); rr->data = os::format("%u %u %u %s", d[0] << 8 | d[1], d[2] << 8 | d[3], d[4] << 8 | d[5], s.c_str()); break; }
        case 257: { size_t tl = d[1]; rr->data = os::format("%u %s \"%s\"", d[0], m.substr(p + 2, tl).c_str(), m.substr(p + 2 + tl, len - 2 - tl).c_str()); break; }
        default: rr->data = "\\# " + std::to_string(len); break;
    }
    p += len;
    return true;
}

int dns_query(const std::string &name, int qtype, uint32_t server, DnsResult *res, bool tcp_fallback = true)
{
    std::string q;
    uint16_t id;
    port::random_bytes(&id, 2);
    q += (char)(id >> 8);
    q += (char)id;
    q += (char)0x01;   // RD
    q += (char)0x00;
    q += std::string("\0\x01\0\0\0\0\0\0", 8);
    std::string n = name;
    if (n.empty() || n.back() != '.') n += '.';
    size_t st = 0;
    while (st < n.size()) {
        size_t e = n.find('.', st);
        if (e == st) break;
        q += (char)(e - st);
        q += n.substr(st, e - st);
        st = e + 1;
    }
    q += '\0';
    q += (char)(qtype >> 8);
    q += (char)qtype;
    q += std::string("\0\x01", 2);
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -errno;
    struct sockaddr_in sa = {};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(53);
    sa.sin_addr.s_addr = server;
    uint64_t t0 = os::micros();
    std::string m;
    for (int attempt = 0; attempt < 3; attempt++) {
        sendto(fd, q.data(), q.size(), 0, (struct sockaddr *)&sa, sizeof sa);
        int w = wait_readable(fd, 2500);
        if (w < 0) { close(fd); return -EINTR; }
        if (w == 0) continue;
        char buf[1500];
        long k = recv(fd, buf, sizeof buf, 0);
        if (k > 12 && (uint8_t)buf[0] == (uint8_t)(id >> 8) && (uint8_t)buf[1] == (uint8_t)id) { m.assign(buf, k); break; }
    }
    close(fd);
    if (m.empty()) return -ETIMEDOUT;
    res->ms = (os::micros() - t0) / 1000.0;
    res->server = net::ntoa(server);
    const uint8_t *h = (const uint8_t *)m.data();
    res->rcode = h[3] & 15;
    res->aa = h[2] & 4;
    res->tc = h[2] & 2;
    int qd = h[4] << 8 | h[5], an = h[6] << 8 | h[7], ns = h[8] << 8 | h[9], ar = h[10] << 8 | h[11];
    size_t p = 12;
    for (int i = 0; i < qd; i++) {
        std::string qn;
        if (!read_name(m, p, &qn)) return -EBADMSG;
        p += 4;
    }
    for (int i = 0; i < an; i++) { DnsRR rr; if (!parse_rr(m, p, &rr)) break; res->ans.push_back(rr); }
    for (int i = 0; i < ns; i++) { DnsRR rr; if (!parse_rr(m, p, &rr)) break; res->auth.push_back(rr); }
    for (int i = 0; i < ar; i++) { DnsRR rr; if (!parse_rr(m, p, &rr)) break; if (rr.type != 41) res->add.push_back(rr); }
    (void)tcp_fallback;
    return 0;
}

std::string reverse_name(uint32_t ip)
{
    const uint8_t *b = (const uint8_t *)&ip;
    return os::format("%u.%u.%u.%u.in-addr.arpa", b[3], b[2], b[1], b[0]);
}

uint32_t default_dns()
{
    auto d = net::dns_servers();
    if (!d.empty()) return d[0];
    uint32_t ip;
    net::aton("1.1.1.1", &ip);
    return ip;
}

const char *rcode_name(int r)
{
    static const char *const N[] = {"NOERROR", "FORMERR", "SERVFAIL", "NXDOMAIN", "NOTIMP", "REFUSED"};
    return r >= 0 && r < 6 ? N[r] : "UNKNOWN";
}
}  // namespace

DCMD(dig, 12, "DNS lookup utility")
{
    std::string name, server;
    int type = 1;
    bool shortf = false, reverse = false, trace = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a[0] == '@') server = a.substr(1);
        else if (a == "+short") shortf = true;
        else if (a == "+trace") trace = true;
        else if (a[0] == '+') {}
        else if (a == "-x" && i + 1 < argc) { name = argv[++i]; reverse = true; type = 12; }
        else if (a == "-t" && i + 1 < argc) type = type_num(argv[++i]);
        else if (type_num(a) && !name.empty()) type = type_num(a);
        else if (name.empty()) name = a;
        else if (type_num(a)) type = type_num(a);
    }
    (void)trace;
    if (name.empty()) { name = "."; type = 2; }
    if (reverse) {
        uint32_t ip;
        if (!net::aton(name, &ip)) { eprintf("dig: '%s' is not a valid IPv4 address\n", name.c_str()); return 1; }
        name = reverse_name(ip);
    }
    uint32_t srv = default_dns();
    if (!server.empty() && !resolve(server, &srv)) { eprintf("dig: couldn't get address for '%s': not found\n", server.c_str()); return 10; }
    DnsResult r;
    int e = dns_query(name, type, srv, &r);
    if (e == -ETIMEDOUT) { os::printf(";; communications error to %s#53: timed out\n;; no servers could be reached\n", net::ntoa(srv).c_str()); return 9; }
    if (e) { eprintf("dig: %s\n", os::errstr(e)); return 9; }
    const char *tn = type_name(type);
    std::string tname = tn ? tn : "TYPE" + std::to_string(type);
    if (shortf) {
        for (auto &rr : r.ans) os::printf("%s\n", rr.data.c_str());
        return 0;
    }
    os::printf("\n; <<>> dig (dark116) <<>> %s %s\n;; global options: +cmd\n;; Got answer:\n;; ->>HEADER<<- opcode: QUERY, status: %s, id: %u\n", name.c_str(), tname.c_str(),
               rcode_name(r.rcode), (unsigned)(os::micros() & 0xffff));
    os::printf(";; flags: qr rd ra%s; QUERY: 1, ANSWER: %d, AUTHORITY: %d, ADDITIONAL: %d\n\n;; QUESTION SECTION:\n;%s.\t\t\tIN\t%s\n", r.aa ? " aa" : "", (int)r.ans.size(),
               (int)r.auth.size(), (int)r.add.size(), name.back() == '.' ? name.substr(0, name.size() - 1).c_str() : name.c_str(), tname.c_str());
    auto section = [&](const char *title, const std::vector<DnsRR> &v) {
        if (v.empty()) return;
        os::printf("\n;; %s SECTION:\n", title);
        for (auto &rr : v) {
            const char *t = type_name(rr.type);
            os::printf("%-23s %u\tIN\t%s\t%s\n", rr.name.c_str(), (unsigned)rr.ttl, t ? t : ("TYPE" + std::to_string(rr.type)).c_str(), rr.data.c_str());
        }
    };
    section("ANSWER", r.ans);
    section("AUTHORITY", r.auth);
    section("ADDITIONAL", r.add);
    time_t now = time(nullptr);
    char tb[64];
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(tb, sizeof tb, "%a %b %d %H:%M:%S %Z %Y", &tm);
    os::printf("\n;; Query time: %.0f msec\n;; SERVER: %s#53(%s) (UDP)\n;; WHEN: %s\n\n", r.ms, r.server.c_str(), r.server.c_str(), tb);
    return 0;
}

DCMD(nslookup, 12, "query Internet name servers interactively")
{
    std::string name, server;
    int type = 1;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (!a.compare(0, 6, "-type=") || !a.compare(0, 7, "-query=")) type = type_num(a.substr(a.find('=') + 1));
        else if (a[0] == '-') {}
        else if (name.empty()) name = a;
        else server = a;
    }
    if (name.empty()) { eprintf("Usage: nslookup [-type=TYPE] name [server]\n"); return 1; }
    uint32_t srv = default_dns();
    if (!server.empty() && !resolve(server, &srv)) { eprintf(";; connection timed out; no servers could be reached\n"); return 1; }
    uint32_t ip;
    bool rev = net::aton(name, &ip);
    os::printf("Server:\t\t%s\nAddress:\t%s#53\n\n", net::ntoa(srv).c_str(), net::ntoa(srv).c_str());
    if (rev) {
        DnsResult r;
        if (dns_query(reverse_name(ip), 12, srv, &r) || r.ans.empty()) { os::printf("** server can't find %s: %s\n\n", reverse_name(ip).c_str(), rcode_name(r.rcode ? r.rcode : 3)); return 1; }
        for (auto &rr : r.ans) os::printf("%s\tname = %s\n", rr.name.c_str(), rr.data.c_str());
        os::printf("\nAuthoritative answers can be found from:\n\n");
        return 0;
    }
    std::vector<int> types = type == 1 ? std::vector<int>{1, 28} : std::vector<int>{type};
    bool any = false;
    bool header = false;
    for (int t : types) {
        DnsResult r;
        int e = dns_query(name, t, srv, &r);
        if (e) { os::printf(";; connection timed out; no servers could be reached\n\n"); return 1; }
        if (r.rcode == 3) { os::printf("** server can't find %s: NXDOMAIN\n\n", name.c_str()); return 1; }
        if (!header) { os::printf("Non-authoritative answer:\n"); header = true; }
        for (auto &rr : r.ans) {
            any = true;
            std::string nm = rr.name.size() > 1 ? rr.name.substr(0, rr.name.size() - 1) : rr.name;
            if (rr.type == 5) os::printf("%s\tcanonical name = %s\n", nm.c_str(), rr.data.c_str());
            else if (rr.type == 1 || rr.type == 28) os::printf("Name:\t%s\nAddress: %s\n", nm.c_str(), rr.data.c_str());
            else if (rr.type == 15) os::printf("%s\tmail exchanger = %s\n", nm.c_str(), rr.data.c_str());
            else if (rr.type == 2) os::printf("%s\tnameserver = %s\n", nm.c_str(), rr.data.c_str());
            else if (rr.type == 16) os::printf("%s\ttext = %s\n", nm.c_str(), rr.data.c_str());
            else os::printf("%s\t%s\n", nm.c_str(), rr.data.c_str());
        }
    }
    if (!any) os::printf("*** Can't find %s: No answer\n", name.c_str());
    os::printf("\n");
    return 0;
}

DCMD(host, 12, "DNS lookup utility")
{
    std::string name, server;
    int type = 0;
    bool verbose = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-t" && i + 1 < argc) type = type_num(argv[++i]);
        else if (a == "-a" || a == "-v") { verbose = true; type = 255; }
        else if (a[0] == '-') {}
        else if (name.empty()) name = a;
        else server = a;
    }
    (void)verbose;
    if (name.empty()) { eprintf("Usage: host [-t type] name [server]\n"); return 1; }
    uint32_t srv = default_dns();
    if (!server.empty() && !resolve(server, &srv)) { eprintf(";; connection timed out; no servers could be reached\n"); return 1; }
    if (!server.empty()) os::printf("Using domain server:\nName: %s\nAddress: %s#53\nAliases: \n\n", server.c_str(), net::ntoa(srv).c_str());
    uint32_t ip;
    if (net::aton(name, &ip)) {
        DnsResult r;
        if (dns_query(reverse_name(ip), 12, srv, &r) || r.ans.empty()) { os::printf("Host %s not found: 3(NXDOMAIN)\n", reverse_name(ip).c_str()); return 1; }
        for (auto &rr : r.ans) os::printf("%s domain name pointer %s\n", reverse_name(ip).c_str(), rr.data.c_str());
        return 0;
    }
    std::vector<int> types = type ? std::vector<int>{type} : std::vector<int>{1, 28, 15};
    bool found = false;
    for (int t : types) {
        DnsResult r;
        int e = dns_query(name, t, srv, &r);
        if (e) { os::printf(";; communications error to %s#53: timed out\n;; no servers could be reached\n", net::ntoa(srv).c_str()); return 1; }
        if (r.rcode == 3) { os::printf("Host %s not found: 3(NXDOMAIN)\n", name.c_str()); return 1; }
        for (auto &rr : r.ans) {
            found = true;
            std::string nm = rr.name.size() > 1 ? rr.name.substr(0, rr.name.size() - 1) : rr.name;
            if (rr.type == 1) os::printf("%s has address %s\n", nm.c_str(), rr.data.c_str());
            else if (rr.type == 28) os::printf("%s has IPv6 address %s\n", nm.c_str(), rr.data.c_str());
            else if (rr.type == 15) os::printf("%s mail is handled by %s\n", nm.c_str(), rr.data.c_str());
            else if (rr.type == 5) { if (t == types[0]) os::printf("%s is an alias for %s\n", nm.c_str(), rr.data.c_str()); }
            else if (rr.type == 16) os::printf("%s descriptive text %s\n", nm.c_str(), rr.data.c_str());
            else if (rr.type == 2) os::printf("%s name server %s\n", nm.c_str(), rr.data.c_str());
            else os::printf("%s has %s record %s\n", nm.c_str(), type_name(rr.type) ? type_name(rr.type) : "?", rr.data.c_str());
        }
    }
    if (!found && type) os::printf("%s has no %s record\n", name.c_str(), type_name(type) ? type_name(type) : "such");
    return 0;
}

DCMD(whois, 12, "client for the whois directory service")
{
    std::string q, server;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-h" && i + 1 < argc) server = argv[++i];
        else if (a[0] != '-') q = a;
    }
    if (q.empty()) { eprintf("Usage: whois [-h server] OBJECT\n"); return 1; }
    auto ask = [&](const std::string &srv, std::string *resp) -> int {
        uint32_t ip;
        if (!resolve(srv, &ip)) { eprintf("whois: %s: Name or service not known\n", srv.c_str()); return 1; }
        int fd = tcp_connect(ip, 43, 10000);
        if (fd < 0) { eprintf("whois: connect: %s\n", os::errstr(fd)); return 1; }
        std::string req = q + "\r\n";
        send(fd, req.data(), req.size(), 0);
        char b[512];
        for (;;) {
            if (wait_readable(fd, 15000) <= 0) break;
            long k = recv(fd, b, sizeof b, 0);
            if (k <= 0) break;
            resp->append(b, k);
            if (resp->size() > 64 * 1024) break;
        }
        close(fd);
        return 0;
    };
    std::string srv = server.empty() ? "whois.iana.org" : server;
    std::string resp;
    if (ask(srv, &resp)) return 1;
    if (server.empty()) {
        // follow IANA's referral to the registry
        std::string refer;
        for (auto &l : util::split(resp, '\n')) {
            if (!l.compare(0, 6, "refer:") || !l.compare(0, 6, "whois:")) { refer = util::trim(l.substr(6)); break; }
        }
        if (!refer.empty() && refer != srv) {
            std::string r2;
            if (ask(refer, &r2) == 0 && !r2.empty()) {
                // registries like Verisign give a further registrar referral
                std::string refer2;
                for (auto &l : util::split(r2, '\n')) {
                    std::string t = util::trim(l);
                    if (!t.compare(0, 21, "Registrar WHOIS Server")) { refer2 = util::trim(t.substr(t.find(':') + 1)); break; }
                }
                if (!refer2.empty() && refer2 != refer) {
                    std::string r3;
                    if (ask(refer2, &r3) == 0 && !r3.empty()) { out(r2 + "\n" + r3); return 0; }
                }
                resp = r2;
            }
        }
    }
    std::string o;
    for (char c : resp) if (c != '\r') o += c;
    out(o);
    return 0;
}

// ---------------------------------------------------------------- HTTP
namespace {
struct Url { std::string scheme = "http", host, path = "/", user, pass; int port = 80; };

bool parse_url(const std::string &s, Url *u)
{
    std::string r = s;
    size_t p = r.find("://");
    if (p != std::string::npos) {
        u->scheme = util::lower(r.substr(0, p));
        r = r.substr(p + 3);
    }
    if (u->scheme != "http" && u->scheme != "https") return false;
    u->port = u->scheme == "https" ? 443 : 80;
    size_t sl = r.find('/');
    std::string hostport = sl == std::string::npos ? r : r.substr(0, sl);
    u->path = sl == std::string::npos ? "/" : r.substr(sl);
    size_t q = hostport.find('?');
    if (q != std::string::npos && sl == std::string::npos) { u->path = "/" + hostport.substr(q); hostport = hostport.substr(0, q); }
    size_t at = hostport.rfind('@');
    if (at != std::string::npos) {
        std::string cred = hostport.substr(0, at);
        hostport = hostport.substr(at + 1);
        size_t c = cred.find(':');
        u->user = cred.substr(0, c);
        u->pass = c == std::string::npos ? "" : cred.substr(c + 1);
    }
    size_t c = hostport.rfind(':');
    if (c != std::string::npos && hostport.find(']') == std::string::npos) {
        u->port = atoi(hostport.c_str() + c + 1);
        hostport = hostport.substr(0, c);
    }
    u->host = hostport;
    return !u->host.empty();
}

std::string b64(const std::string &s)
{
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (size_t i = 0; i < s.size(); i += 3) {
        unsigned v = (unsigned char)s[i] << 16 | (i + 1 < s.size() ? (unsigned char)s[i + 1] << 8 : 0) | (i + 2 < s.size() ? (unsigned char)s[i + 2] : 0);
        o += T[v >> 18 & 63];
        o += T[v >> 12 & 63];
        o += i + 1 < s.size() ? T[v >> 6 & 63] : '=';
        o += i + 2 < s.size() ? T[v & 63] : '=';
    }
    return o;
}

std::string urlencode(const std::string &s)
{
    std::string o;
    for (unsigned char c : s) {
        if (isalnum(c) || strchr("-_.~", c)) o += (char)c;
        else if (c == ' ') o += '+';
        else o += os::format("%%%02X", c);
    }
    return o;
}

struct HttpOpts {
    std::string method = "GET", data, ua = "curl/8.5.0 (dark116)", user;
    std::vector<std::string> headers;
    bool head = false, include = false, verbose = false, insecure = false, follow = false, fail = false, silent = false, show_err = false;
    int max_redirs = 20;
    double max_time = 0, connect_timeout = 30;
    std::string writeout;
};

struct HttpResult { int code = 0; std::string reason, version, ctype, location, effective_url, remote_ip; long long length = -1; uint64_t bytes = 0; double total = 0; int redirects = 0; };

// Fetch a URL; the body goes to sink (chunked encoding removed). Returns 0, or a curl-style exit code.
int http_fetch(const std::string &url0, const HttpOpts &o, const std::function<bool(const char *, size_t)> &sink, const std::function<void(const std::string &)> &hdr_sink,
               HttpResult *res, const char *prog)
{
    std::string url = url0;
    uint64_t t0 = os::micros();
    for (int hop = 0;; hop++) {
        Url u;
        if (url.find("://") == std::string::npos) url = "http://" + url;
        if (!parse_url(url, &u)) { if (!o.silent || o.show_err) eprintf("%s: (3) URL using bad/illegal format or missing URL\n", prog); return 3; }
        res->effective_url = url;
        uint32_t ip;
        if (o.verbose) eprintf("*   Trying %s:%d...\n", u.host.c_str(), u.port);
        if (!resolve(u.host, &ip)) { if (!o.silent || o.show_err) eprintf("%s: (6) Could not resolve host: %s\n", prog, u.host.c_str()); return 6; }
        res->remote_ip = net::ntoa(ip);
        Conn c;
        c.fd = tcp_connect(ip, u.port, (int)(o.connect_timeout * 1000));
        if (c.fd < 0) {
            if (!o.silent || o.show_err) eprintf("%s: (7) Failed to connect to %s port %d after %.0f ms: %s\n", prog, u.host.c_str(), u.port, (os::micros() - t0) / 1000.0, os::errstr(c.fd));
            return c.fd == -ETIMEDOUT ? 28 : 7;
        }
        if (o.verbose) eprintf("* Connected to %s (%s) port %d\n", u.host.c_str(), net::ntoa(ip).c_str(), u.port);
        if (u.scheme == "https") {
            if (!c.start_tls(u.host, o.insecure)) {
                if (!o.silent || o.show_err) eprintf("%s: (%d) %s\n", prog, c.err.find("certificate") != std::string::npos ? 60 : 35, c.err.c_str());
                return c.err.find("certificate") != std::string::npos ? 60 : 35;
            }
            if (o.verbose) {
                eprintf("* SSL connection using %s\n* Server certificate:\n*  subject: %s\n*  expire date: %s\n*  issuer: %s\n", c.tls_info().c_str(), c.peer_subject.c_str(),
                        c.expire.c_str(), c.peer_issuer.c_str());
                eprintf(c.verify_result ? "*  SSL certificate verify result: problem (ignored with -k)\n" : "*  SSL certificate verify ok.\n");
            }
        }
        std::string method = o.head ? "HEAD" : o.method;
        if (method == "GET" && !o.data.empty()) method = "POST";
        std::string req = method + " " + u.path + " HTTP/1.1\r\nHost: " + u.host + ((u.scheme == "https" && u.port != 443) || (u.scheme == "http" && u.port != 80) ? ":" + std::to_string(u.port) : "") + "\r\n";
        bool has_ua = false, has_accept = false, has_ct = false;
        for (auto &h : o.headers) {
            std::string l = util::lower(h);
            if (!l.compare(0, 11, "user-agent:")) has_ua = true;
            if (!l.compare(0, 7, "accept:")) has_accept = true;
            if (!l.compare(0, 13, "content-type:")) has_ct = true;
        }
        if (!has_ua) req += "User-Agent: " + o.ua + "\r\n";
        if (!has_accept) req += "Accept: */*\r\n";
        std::string user = !o.user.empty() ? o.user : (!u.user.empty() ? u.user + ":" + u.pass : "");
        if (!user.empty()) req += "Authorization: Basic " + b64(user) + "\r\n";
        for (auto &h : o.headers) req += h + "\r\n";
        if (!o.data.empty() || method == "POST" || method == "PUT") {
            if (!has_ct) req += "Content-Type: application/x-www-form-urlencoded\r\n";
            req += "Content-Length: " + std::to_string(o.data.size()) + "\r\n";
        }
        req += "Connection: close\r\n\r\n";
        if (o.verbose) for (auto &l : util::split(req, '\n')) if (!l.empty() && l != "\r") eprintf("> %s\n", util::trim(l).c_str());
        if (o.verbose) eprintf(">\n");
        if (c.write(req.data(), req.size()) < 0 || (!o.data.empty() && c.write(o.data.data(), o.data.size()) < 0)) {
            if (!o.silent || o.show_err) eprintf("%s: (55) Failed sending data to the peer\n", prog);
            return 55;
        }
        // read the header block
        std::string head;
        char b[1024];
        std::string rest;
        for (;;) {
            long k = c.read(b, sizeof b);
            if (k <= 0) break;
            head.append(b, k);
            size_t e = head.find("\r\n\r\n");
            if (e != std::string::npos) { rest = head.substr(e + 4); head.resize(e + 2); break; }
            if (head.size() > 64 * 1024) break;
            if (o.max_time > 0 && (os::micros() - t0) / 1e6 > o.max_time) { eprintf("%s: (28) Operation timed out\n", prog); return 28; }
        }
        if (head.empty()) { if (!o.silent || o.show_err) eprintf("%s: (52) Empty reply from server\n", prog); return 52; }
        auto lines = util::split(head, '\n');
        std::string status = util::trim(lines[0]);
        res->version = status.substr(0, status.find(' '));
        res->code = atoi(status.c_str() + status.find(' ') + 1);
        size_t rp = status.find(' ', status.find(' ') + 1);
        res->reason = rp == std::string::npos ? "" : status.substr(rp + 1);
        bool chunked = false;
        res->length = -1;
        res->location.clear();
        for (auto &l : lines) {
            std::string t = util::trim(l);
            if (o.verbose && !t.empty()) eprintf("< %s\n", t.c_str());
            std::string lo = util::lower(t);
            if (!lo.compare(0, 15, "content-length:")) res->length = atoll(t.c_str() + 15);
            else if (!lo.compare(0, 18, "transfer-encoding:") && lo.find("chunked") != std::string::npos) chunked = true;
            else if (!lo.compare(0, 9, "location:")) res->location = util::trim(t.substr(9));
            else if (!lo.compare(0, 13, "content-type:")) res->ctype = util::trim(t.substr(13));
        }
        if (o.verbose) eprintf("<\n");
        bool redirect = o.follow && res->location.size() && (res->code == 301 || res->code == 302 || res->code == 303 || res->code == 307 || res->code == 308);
        if ((o.include || o.head) && hdr_sink && !redirect) {
            std::string h;
            for (auto &l : lines) h += util::trim(l) + "\r\n";
            hdr_sink(h + "\r\n");
        } else if ((o.include || o.head) && hdr_sink && redirect) {
            std::string h;
            for (auto &l : lines) h += util::trim(l) + "\r\n";
            hdr_sink(h + "\r\n");
        }
        if (redirect) {
            if (hop >= o.max_redirs) { eprintf("%s: (47) Maximum (%d) redirects followed\n", prog, o.max_redirs); return 47; }
            std::string loc = res->location;
            if (loc.find("://") == std::string::npos) {
                if (loc[0] == '/') loc = u.scheme + "://" + u.host + (u.port != (u.scheme == "https" ? 443 : 80) ? ":" + std::to_string(u.port) : "") + loc;
                else loc = url.substr(0, url.rfind('/') + 1) + loc;
            }
            if (o.verbose) eprintf("* Issue another request to this URL: '%s'\n", loc.c_str());
            url = loc;
            res->redirects++;
            continue;
        }
        if (o.fail && res->code >= 400) {
            if (!o.silent || o.show_err) eprintf("%s: (22) The requested URL returned error: %d\n", prog, res->code);
            return 22;
        }
        if (o.head || method == "HEAD") { res->total = (os::micros() - t0) / 1e6; return 0; }
        // the body
        auto deliver = [&](const char *p, size_t n) -> bool { res->bytes += n; return sink(p, n); };
        if (chunked) {
            std::string buf = rest;
            auto fill = [&]() -> bool { long k = c.read(b, sizeof b); if (k <= 0) return false; buf.append(b, k); return true; };
            for (;;) {
                size_t e;
                while ((e = buf.find("\r\n")) == std::string::npos) if (!fill()) goto done;
                long long n = strtoll(buf.c_str(), nullptr, 16);
                buf.erase(0, e + 2);
                if (n == 0) break;
                while ((long long)buf.size() < n + 2) if (!fill()) { deliver(buf.data(), std::min<size_t>(buf.size(), (size_t)n)); goto done; }
                if (!deliver(buf.data(), (size_t)n)) goto done;
                buf.erase(0, (size_t)n + 2);
                if (stop()) return 130;
            }
        } else {
            if (!rest.empty()) {
                size_t n = res->length >= 0 ? std::min<size_t>(rest.size(), (size_t)res->length) : rest.size();
                if (!deliver(rest.data(), n)) goto done;
            }
            while (res->length < 0 || (long long)res->bytes < res->length) {
                long k = c.read(b, sizeof b);
                if (k <= 0) break;
                if (!deliver(b, k)) break;
                if (stop()) return 130;
                if (o.max_time > 0 && (os::micros() - t0) / 1e6 > o.max_time) { eprintf("\n%s: (28) Operation timed out after %.0f milliseconds with %llu bytes received\n", prog, o.max_time * 1000, (unsigned long long)res->bytes); return 28; }
            }
            if (res->length >= 0 && (long long)res->bytes < res->length) {
                if (!o.silent || o.show_err) eprintf("%s: (18) end of response with %lld bytes missing\n", prog, res->length - (long long)res->bytes);
                return 18;
            }
        }
    done:
        res->total = (os::micros() - t0) / 1e6;
        return 0;
    }
}
}  // namespace

DCMD(curl, 28, "transfer a URL")
{
    HttpOpts o;
    std::string url, outfile;
    bool remote_name = false, progress_bar = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "-X" || a == "--request") o.method = next();
        else if (a == "-H" || a == "--header") o.headers.push_back(next());
        else if (a == "-d" || a == "--data" || a == "--data-ascii" || a == "--data-binary" || a == "--data-raw") {
            std::string d = next();
            if (a != "--data-raw" && !d.empty() && d[0] == '@') { std::string f; vfs::read_file(d.substr(1), &f); if (a != "--data-binary") { f.erase(std::remove(f.begin(), f.end(), '\n'), f.end()); f.erase(std::remove(f.begin(), f.end(), '\r'), f.end()); } d = f; }
            o.data += (o.data.empty() ? "" : "&") + d;
        } else if (a == "--data-urlencode") {
            std::string d = next();
            size_t eq = d.find('=');
            o.data += (o.data.empty() ? "" : "&") + (eq == std::string::npos ? urlencode(d) : d.substr(0, eq) + "=" + urlencode(d.substr(eq + 1)));
        } else if (a == "--json") { o.data = next(); o.headers.push_back("Content-Type: application/json"); o.headers.push_back("Accept: application/json"); }
        else if (a == "-I" || a == "--head") o.head = true;
        else if (a == "-i" || a == "--include") o.include = true;
        else if (a == "-o" || a == "--output") outfile = next();
        else if (a == "-O" || a == "--remote-name") remote_name = true;
        else if (a == "-L" || a == "--location") o.follow = true;
        else if (a == "-s" || a == "--silent") o.silent = true;
        else if (a == "-S" || a == "--show-error") o.show_err = true;
        else if (a == "-v" || a == "--verbose") o.verbose = true;
        else if (a == "-k" || a == "--insecure") o.insecure = true;
        else if (a == "-f" || a == "--fail") o.fail = true;
        else if (a == "-u" || a == "--user") o.user = next();
        else if (a == "-A" || a == "--user-agent") o.ua = next();
        else if (a == "-e" || a == "--referer") o.headers.push_back("Referer: " + next());
        else if (a == "-b" || a == "--cookie") o.headers.push_back("Cookie: " + next());
        else if (a == "-m" || a == "--max-time") o.max_time = atof(next().c_str());
        else if (a == "--connect-timeout") o.connect_timeout = atof(next().c_str());
        else if (a == "--max-redirs") o.max_redirs = atoi(next().c_str());
        else if (a == "-w" || a == "--write-out") o.writeout = next();
        else if (a == "-#" || a == "--progress-bar") progress_bar = true;
        else if (a == "-G" || a == "--get") o.method = "GET\x01";
        else if (a == "--compressed" || a == "-N" || a == "--no-buffer" || a == "-4" || a == "--http1.1" || a == "-g") {}
        else if (a == "--version" || a == "-V") { os::printf("curl 8.5.0-compatible (dark116) mbedTLS/3.6.5\nProtocols: http https\nFeatures: SSL\n"); return 0; }
        else if (a == "-h" || a == "--help") { os::printf("Usage: curl [options...] <url>\n -d, --data <data>   HTTP POST data\n -f, --fail          Fail fast with no output on HTTP errors\n -H, --header <h>    Pass custom header(s) to server\n -i, --include       Include protocol response headers in the output\n -I, --head          Show document info only\n -k, --insecure      Allow insecure server connections\n -L, --location      Follow redirects\n -o, --output <file> Write to file instead of stdout\n -O, --remote-name   Write output to a file named as the remote file\n -s, --silent        Silent mode\n -u, --user <u:p>    Server user and password\n -v, --verbose       Make the operation more talkative\n -w, --write-out <f> Output FORMAT after completion\n -X, --request <m>   Specify request method to use\n"); return 0; }
        else if (a[0] == '-' && a.size() > 1) {
            // combined short flags: -sSL
            bool ok = true;
            for (char c : a.substr(1)) {
                if (c == 's') o.silent = true; else if (c == 'S') o.show_err = true; else if (c == 'L') o.follow = true; else if (c == 'k') o.insecure = true;
                else if (c == 'v') o.verbose = true; else if (c == 'i') o.include = true; else if (c == 'I') o.head = true; else if (c == 'f') o.fail = true;
                else if (c == 'O') remote_name = true; else ok = false;
            }
            if (!ok) { eprintf("curl: option %s: is unknown\ncurl: try 'curl --help' for more information\n", a.c_str()); return 2; }
        } else url = a;
    }
    if (url.empty()) { eprintf("curl: no URL specified!\ncurl: try 'curl --help' for more information\n"); return 2; }
    if (o.method == "GET\x01") {
        o.method = "GET";
        if (!o.data.empty()) { url += (url.find('?') == std::string::npos ? "?" : "&") + o.data; o.data.clear(); }
    }
    if (remote_name) {
        Url u;
        parse_url(url.find("://") == std::string::npos ? "http://" + url : url, &u);
        std::string p = u.path.substr(0, u.path.find('?'));
        outfile = vfs::basename(p);
        if (outfile.empty() || outfile == "/") { eprintf("curl: (23) Failed writing received data to disk/application\n"); return 23; }
    }
    os::FileP of;
    if (!outfile.empty()) {
        int e = vfs::open(outfile, os::WR | os::CREAT | os::TRUNC, &of);
        if (e) { eprintf("curl: (23) Failure writing output to destination: %s\n", os::errstr(e)); return 23; }
    }
    bool show_progress = !o.silent && !outfile.empty() && os::isatty(2);
    uint64_t last_p = 0, t0 = os::micros();
    HttpResult res;
    int r = http_fetch(url, o, [&](const char *p, size_t n) {
        if (of) { if (of->write(p, n) != (long)n) return false; }
        else os::outn(p, n);
        if (show_progress && os::micros() - last_p > 500000) {
            last_p = os::micros();
            double s = (last_p - t0) / 1e6;
            if (progress_bar && res.length > 0) {
                int pct = (int)(100.0 * res.bytes / res.length);
                eprintf("\r%s %5.1f%%", std::string(pct * 60 / 100, '#').c_str(), (double)pct);
            } else eprintf("\r  %% Received: %s   %s/s   %.0fs ", os::human(res.bytes).c_str(), os::human((uint64_t)(res.bytes / std::max(s, 0.001))).c_str(), s);
        }
        return true;
    }, [&](const std::string &h) { if (of) of->write(h.data(), h.size()); else out(h); }, &res, "curl");
    if (show_progress) eprintf("\r%s\r", std::string(70, ' ').c_str());
    if (!o.writeout.empty()) {
        std::string w = o.writeout, f;
        for (size_t k = 0; k < w.size(); k++) {
            if (w[k] == '\\' && k + 1 < w.size()) { f += util::unescape(w.substr(k, 2)); k++; continue; }
            if (w[k] == '%' && k + 1 < w.size() && w[k + 1] == '{') {
                size_t e = w.find('}', k);
                std::string v = w.substr(k + 2, e - k - 2);
                if (v == "http_code" || v == "response_code") f += os::format("%03d", res.code);
                else if (v == "size_download") f += std::to_string(res.bytes);
                else if (v == "time_total") f += os::format("%.6f", res.total);
                else if (v == "url_effective") f += res.effective_url;
                else if (v == "content_type") f += res.ctype;
                else if (v == "redirect_url") f += res.location;
                else if (v == "remote_ip") f += res.remote_ip;
                else if (v == "num_redirects") f += std::to_string(res.redirects);
                k = e;
                continue;
            }
            f += w[k];
        }
        out(f);
    }
    return r;
}

DCMD(wget, 28, "the non-interactive network downloader")
{
    HttpOpts o;
    o.ua = "Wget/1.21.4 (dark116)";
    o.follow = true;
    o.silent = true;
    o.show_err = true;
    std::string url, outfile;
    bool quiet = false, to_stdout = false, server_resp = false, spider = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "-O" || a == "--output-document") { outfile = next(); if (outfile == "-") to_stdout = true; }
        else if (!a.compare(0, 2, "-O") && a.size() > 2) { outfile = a.substr(2); if (outfile == "-") to_stdout = true; }
        else if (a == "-q" || a == "--quiet") quiet = true;
        else if (a == "-S" || a == "--server-response") server_resp = true;
        else if (a == "--spider") spider = true;
        else if (a == "--no-check-certificate") o.insecure = true;
        else if (a == "--header") o.headers.push_back(next());
        else if (a == "-U" || a == "--user-agent") o.ua = next();
        else if (a == "--post-data") { o.data = next(); o.method = "POST"; }
        else if (a == "-T" || a == "--timeout") { o.max_time = atof(next().c_str()); o.connect_timeout = o.max_time; }
        else if (a == "--user") o.user = next() + ":" + (o.user.find(':') == std::string::npos ? "" : "");
        else if (a == "-c" || a == "--continue" || a == "-nv" || a == "--no-verbose" || a == "-N") {}
        else if (a[0] == '-') {}
        else url = a;
    }
    if (url.empty()) { eprintf("wget: missing URL\nUsage: wget [OPTION]... [URL]...\n"); return 1; }
    if (url.find("://") == std::string::npos) url = "http://" + url;
    Url u;
    if (!parse_url(url, &u)) { eprintf("%s: Unsupported scheme.\n", url.c_str()); return 1; }
    if (outfile.empty()) {
        std::string p = u.path.substr(0, u.path.find('?'));
        outfile = vfs::basename(p);
        if (outfile.empty() || outfile == "/") outfile = "index.html";
        if (vfs::exists(outfile)) {
            for (int k = 1; k < 1000; k++) if (!vfs::exists(outfile + "." + std::to_string(k))) { outfile += "." + std::to_string(k); break; }
        }
    }
    if (spider) o.head = true;
    auto ts = []() { time_t t = time(nullptr); struct tm tm; localtime_r(&t, &tm); char b[32]; strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &tm); return std::string(b); };
    if (!quiet) {
        uint32_t ip = 0;
        eprintf("--%s--  %s\nResolving %s (%s)... ", ts().c_str(), url.c_str(), u.host.c_str(), u.host.c_str());
        if (!resolve(u.host, &ip)) { eprintf("failed: Name or service not known.\nwget: unable to resolve host address '%s'\n", u.host.c_str()); return 4; }
        eprintf("%s\nConnecting to %s (%s)|%s|:%d... connected.\n%s request sent, awaiting response... ", net::ntoa(ip).c_str(), u.host.c_str(), u.host.c_str(),
                net::ntoa(ip).c_str(), u.port, u.scheme == "https" ? "HTTP" : "HTTP");
    }
    os::FileP of;
    bool opened = false;
    HttpResult res;
    uint64_t t0 = os::micros(), lastp = 0;
    int r = http_fetch(url, o, [&](const char *p, size_t n) {
        if (!opened) {
            opened = true;
            if (!quiet) {
                eprintf("%d %s\n", res.code, res.reason.c_str());
                if (res.length >= 0) eprintf("Length: %lld (%s) [%s]\n", res.length, os::human(res.length).c_str(), res.ctype.c_str());
                else eprintf("Length: unspecified [%s]\n", res.ctype.c_str());
                if (!to_stdout) eprintf("Saving to: '%s'\n\n", outfile.c_str());
            }
            if (!to_stdout && vfs::open(outfile, os::WR | os::CREAT | os::TRUNC, &of)) { eprintf("%s: Permission denied\n", outfile.c_str()); return false; }
        }
        if (to_stdout) os::outn(p, n);
        else if (of->write(p, n) != (long)n) return false;
        if (!quiet && os::isatty(2) && os::micros() - lastp > 300000 && !to_stdout) {
            lastp = os::micros();
            double s = (lastp - t0) / 1e6;
            int pct = res.length > 0 ? (int)(100.0 * res.bytes / res.length) : 0;
            int w = 30, fillw = res.length > 0 ? pct * w / 100 : (int)(res.bytes / 4096 % w);
            eprintf("\r%-20.20s %3d%%[%s>%s] %8s  %s/s", outfile.c_str(), pct, std::string(std::max(0, fillw - 1), '=').c_str(), std::string(w - fillw, ' ').c_str(),
                    os::human(res.bytes).c_str(), os::human((uint64_t)(res.bytes / std::max(0.001, s))).c_str());
        }
        return true;
    }, server_resp ? std::function<void(const std::string &)>([&](const std::string &h) { eprintf("%s", h.c_str()); }) : nullptr, &res, "wget");
    if (r) {
        if (r == 22 || (res.code >= 400)) { if (!quiet) eprintf("%d %s\n%s ERROR %d: %s.\n\n", res.code, res.reason.c_str(), ts().c_str(), res.code, res.reason.c_str()); return 8; }
        return 4;
    }
    if (!opened && !spider) {
        if (!quiet) eprintf("%d %s\n", res.code, res.reason.c_str());
        if (res.code >= 400) { if (!quiet) eprintf("%s ERROR %d: %s.\n\n", ts().c_str(), res.code, res.reason.c_str()); return 8; }
        if (!to_stdout) { os::FileP f; vfs::open(outfile, os::WR | os::CREAT | os::TRUNC, &f); }
    }
    if (spider) { if (!quiet) eprintf("%d %s\nRemote file exists.\n\n", res.code, res.reason.c_str()); return res.code >= 400 ? 8 : 0; }
    if (!quiet && !to_stdout) {
        double s = (os::micros() - t0) / 1e6;
        eprintf("\r%-20.20s 100%%[%s>] %8s  %s/s    in %.1fs\n\n%s (%s/s) - '%s' saved [%llu%s]\n\n", outfile.c_str(), std::string(29, '=').c_str(), os::human(res.bytes).c_str(),
                os::human((uint64_t)(res.bytes / std::max(0.001, s))).c_str(), s, ts().c_str(), os::human((uint64_t)(res.bytes / std::max(0.001, s))).c_str(), outfile.c_str(),
                (unsigned long long)res.bytes, res.length >= 0 ? ("/" + std::to_string(res.length)).c_str() : "");
    }
    return 0;
}

// ---------------------------------------------------------------- netcat / telnet
static void relay(int fd, Conn *c, bool udp, int idle_ms, bool crlf, bool close_on_eof, const sockaddr_in *udp_peer)
{
    os::FileP in = os::get(0);
    bool in_open = in != nullptr;
    char b[1024];
    uint64_t last = os::micros();
    for (;;) {
        if (stop()) return;
        bool sock_ready = c && c->pending();
        if (!sock_ready) {
            fd_set r;
            FD_ZERO(&r);
            FD_SET(fd, &r);
            struct timeval tv = {0, 20000};
            sock_ready = select(fd + 1, &r, nullptr, nullptr, &tv) > 0;
        }
        if (sock_ready) {
            long k;
            if (c) k = c->read(b, sizeof b, 1000);
            else if (udp) k = recv(fd, b, sizeof b, 0);
            else k = recv(fd, b, sizeof b, 0);
            if (k <= 0) return;
            os::write(1, b, k);
            last = os::micros();
        }
        if (in_open && in->readable_now()) {
            long k = in->read(b, sizeof b);
            if (k <= 0) {
                in_open = false;
                if (!udp) shutdown(fd, SHUT_WR);
                if (close_on_eof || udp) return;
                continue;
            }
            std::string d(b, k);
            if (crlf) {
                std::string o;
                for (char ch : d) { if (ch == '\n') o += "\r\n"; else o += ch; }
                d = o;
            }
            if (c) c->write(d.data(), d.size());
            else if (udp && udp_peer) sendto(fd, d.data(), d.size(), 0, (const struct sockaddr *)udp_peer, sizeof *udp_peer);
            else send(fd, d.data(), d.size(), 0);
            last = os::micros();
        }
        if (idle_ms > 0 && os::micros() - last > (uint64_t)idle_ms * 1000) return;
    }
}

DCMD(nc, 14, "arbitrary TCP and UDP connections and listens (netcat)")
{
    bool listen_mode = false, udp = false, verbose = false, zero = false, keep = false, crlf = false, close_eof = false;
    int lport = -1, wait_s = 0;
    std::vector<std::string> ops;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a[0] == '-' && a.size() > 1) {
            for (size_t k = 1; k < a.size(); k++) {
                char c = a[k];
                if (c == 'l') listen_mode = true;
                else if (c == 'u') udp = true;
                else if (c == 'v') verbose = true;
                else if (c == 'z') zero = true;
                else if (c == 'k') keep = true;
                else if (c == 'C') crlf = true;
                else if (c == 'N' || c == 'q') { close_eof = true; if (c == 'q' && i + 1 < argc && k + 1 == a.size()) i++; }
                else if (c == 'n' || c == '4') {}
                else if (c == 'p' || c == 'w' || c == 's' || c == 'i') {
                    std::string v = k + 1 < a.size() ? a.substr(k + 1) : (i + 1 < argc ? argv[++i] : "");
                    if (c == 'p') lport = atoi(v.c_str());
                    else if (c == 'w') wait_s = atoi(v.c_str());
                    break;
                } else { eprintf("nc: invalid option -- '%c'\nusage: nc [-46CDdFhklNnrStUuvZz] [-I length] [-i interval] [-M ttl]\n\t  [-m minttl] [-O length] [-P proxy_username] [-p source_port]\n\t  [-q seconds] [-s sourceaddr] [-T keyword] [-V rtable] [-W recvlimit]\n\t  [-w timeout] [-X proxy_protocol] [-x proxy_address[:port]]\n\t  [destination] [port]\n", c); return 1; }
            }
        } else ops.push_back(a);
    }
    if (listen_mode) {
        int port = lport >= 0 ? lport : ops.empty() ? -1 : atoi(ops.back().c_str());
        if (port <= 0) { eprintf("nc: missing port number\n"); return 1; }
        if (port < 1024 && os::self()->euid != 0) { eprintf("nc: Permission denied\n"); return 1; }
        int s = socket(AF_INET, udp ? SOCK_DGRAM : SOCK_STREAM, 0);
        int one = 1;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        struct sockaddr_in sa = {};
        sa.sin_family = AF_INET;
        sa.sin_port = htons((uint16_t)port);
        sa.sin_addr.s_addr = INADDR_ANY;
        if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0) { eprintf("nc: Address already in use\n"); close(s); return 1; }
        if (!udp) listen(s, 2);
        if (verbose) eprintf("Listening on 0.0.0.0 %d\n", port);
        do {
            if (udp) {
                // the first datagram fixes the peer
                if (wait_readable(s, -1) <= 0) break;
                char b[1500];
                struct sockaddr_in peer;
                socklen_t pl = sizeof peer;
                long k = recvfrom(s, b, sizeof b, 0, (struct sockaddr *)&peer, &pl);
                if (k > 0) os::write(1, b, k);
                if (verbose) eprintf("Connection received on %s %d\n", net::ntoa(peer.sin_addr.s_addr).c_str(), ntohs(peer.sin_port));
                connect(s, (struct sockaddr *)&peer, pl);
                relay(s, nullptr, true, wait_s * 1000, crlf, false, &peer);
                break;
            }
            if (wait_readable(s, -1) <= 0) break;
            struct sockaddr_in peer;
            socklen_t pl = sizeof peer;
            int c = accept(s, (struct sockaddr *)&peer, &pl);
            if (c < 0) break;
            if (verbose) eprintf("Connection received on %s %d\n", net::ntoa(peer.sin_addr.s_addr).c_str(), ntohs(peer.sin_port));
            relay(c, nullptr, false, wait_s * 1000, crlf, close_eof, nullptr);
            close(c);
        } while (keep && !stop());
        close(s);
        return 0;
    }
    if (ops.size() < 2) { eprintf("usage: nc [-lnuvz] [-p port] [-w timeout] [destination] [port]\n"); return 1; }
    uint32_t ip;
    if (!resolve(ops[0], &ip)) { eprintf("nc: getaddrinfo for host \"%s\" port %s: Name or service not known\n", ops[0].c_str(), ops[1].c_str()); return 1; }
    // ports: N, N-M, or several
    std::vector<int> ports;
    for (size_t k = 1; k < ops.size(); k++) {
        size_t d = ops[k].find('-');
        if (d != std::string::npos) { int a = atoi(ops[k].c_str()), b = atoi(ops[k].c_str() + d + 1); for (int p = a; p <= b && p < 65536; p++) ports.push_back(p); }
        else ports.push_back(atoi(ops[k].c_str()));
    }
    int ret = 1;
    for (int port : ports) {
        if (port <= 0 || port > 65535) { eprintf("nc: port number invalid: %d\n", port); return 1; }
        if (udp) {
            int s = socket(AF_INET, SOCK_DGRAM, 0);
            struct sockaddr_in sa = {};
            sa.sin_family = AF_INET;
            sa.sin_port = htons((uint16_t)port);
            sa.sin_addr.s_addr = ip;
            connect(s, (struct sockaddr *)&sa, sizeof sa);
            if (zero) { if (verbose) eprintf("Connection to %s %d port [udp/*] succeeded!\n", ops[0].c_str(), port); close(s); ret = 0; continue; }
            relay(s, nullptr, true, wait_s * 1000, crlf, true, &sa);
            close(s);
            return 0;
        }
        int fd = tcp_connect(ip, port, wait_s > 0 ? wait_s * 1000 : 30000);
        if (fd < 0) {
            if (verbose || !zero) eprintf("nc: connect to %s port %d (tcp) failed: %s\n", ops[0].c_str(), port, os::errstr(fd));
            if (stop()) return 130;
            continue;
        }
        ret = 0;
        if (zero) {
            if (verbose) eprintf("Connection to %s %d port [tcp/*] succeeded!\n", ops[0].c_str(), port);
            close(fd);
            continue;
        }
        if (verbose) eprintf("Connection to %s %d port [tcp/*] succeeded!\n", ops[0].c_str(), port);
        relay(fd, nullptr, false, wait_s * 1000, crlf, close_eof, nullptr);
        close(fd);
        return 0;
    }
    return ret;
}
DCMD_ALIAS(netcat_, "netcat", cmd_nc, 14, "arbitrary TCP and UDP connections and listens")

DCMD(telnet, 14, "user interface to the TELNET protocol")
{
    if (argc < 2) { eprintf("usage: telnet host [port]\n"); return 1; }
    std::string host = argv[1];
    int port = argc > 2 ? atoi(argv[2]) : 23;
    uint32_t ip;
    os::printf("Trying %s...\n", host.c_str());
    os::flush();
    if (!resolve(host, &ip)) { eprintf("telnet: could not resolve %s/%d: Name or service not known\n", host.c_str(), port); return 1; }
    int fd = tcp_connect(ip, port, 20000);
    if (fd < 0) { eprintf("telnet: Unable to connect to remote host: %s\n", os::errstr(fd)); return 1; }
    os::printf("Connected to %s.\nEscape character is '^]'.\n", host.c_str());
    os::flush();
    os::Termios saved = os::tty_getattr();
    os::Termios t = saved;
    t.icanon = false;
    t.echo = port != 23;
    t.isig = false;
    os::tty_setattr(t);
    os::FileP in = os::get(0);
    unsigned char b[1024];
    bool quit = false;
    while (!quit && !stop()) {
        fd_set r;
        FD_ZERO(&r);
        FD_SET(fd, &r);
        struct timeval tv = {0, 20000};
        if (select(fd + 1, &r, nullptr, nullptr, &tv) > 0) {
            long k = recv(fd, b, sizeof b, 0);
            if (k <= 0) { os::printf("\nConnection closed by foreign host.\n"); break; }
            std::string o, reply;
            for (long i = 0; i < k; i++) {
                if (b[i] == 255 && i + 2 < k && b[i + 1] >= 251 && b[i + 1] <= 254) {
                    // refuse every option: DO -> WONT, WILL -> DONT
                    unsigned char cmd = b[i + 1], opt = b[i + 2];
                    unsigned char ans = cmd == 253 ? 252 : cmd == 251 ? 254 : 0;
                    if (opt == 1 && cmd == 251) { ans = 253; t.echo = false; os::tty_setattr(t); }   // server echoes
                    if (opt == 3 && cmd == 251) ans = 253;                                         // suppress go-ahead
                    if (ans) { reply += (char)255; reply += (char)ans; reply += (char)opt; }
                    i += 2;
                    continue;
                }
                if (b[i] == 255 && i + 1 < k) { i++; continue; }
                o += (char)b[i];
            }
            if (!reply.empty()) send(fd, reply.data(), reply.size(), 0);
            os::write(1, o.data(), o.size());
        }
        while (in && in->readable_now()) {
            char c;
            if (in->read(&c, 1) <= 0) { quit = true; break; }
            if (c == 0x1d) {   // ^]
                os::tty_setattr(saved);
                os::printf("\ntelnet> quit\nConnection closed.\n");
                quit = true;
                break;
            }
            if (c == '\n' || c == '\r') send(fd, "\r\n", 2, 0);
            else send(fd, &c, 1, 0);
        }
    }
    close(fd);
    os::tty_setattr(saved);
    return 0;
}

int openssl_s_client(std::vector<std::string> &a)
{
    std::string target, sni;
    bool showcerts = false, quiet = false, insecure = true;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i] == "-connect" && i + 1 < a.size()) target = a[++i];
        else if (a[i] == "-servername" && i + 1 < a.size()) sni = a[++i];
        else if (a[i] == "-showcerts") showcerts = true;
        else if (a[i] == "-quiet") quiet = true;
        else if (a[i] == "-verify_return_error") insecure = false;
        else if (a[i][0] != '-') target = a[i];
    }
    if (target.empty()) { eprintf("s_client: -connect host:port is required\n"); return 1; }
    size_t c = target.rfind(':');
    std::string host = c == std::string::npos ? target : target.substr(0, c);
    int port = c == std::string::npos ? 443 : atoi(target.c_str() + c + 1);
    if (sni.empty()) sni = host;
    uint32_t ip;
    if (!resolve(host, &ip)) { eprintf("s_client: %s: Name or service not known\nconnect:errno=2\n", host.c_str()); return 1; }
    Conn conn;
    conn.fd = tcp_connect(ip, port, 15000);
    if (conn.fd < 0) { eprintf("connect:errno=%d (%s)\n", -conn.fd, os::errstr(conn.fd)); return 1; }
    if (!quiet) os::printf("CONNECTED(%08X)\n", conn.fd);
    bool ok = conn.start_tls(sni, insecure);
    if (!ok) { eprintf("%s\n", conn.err.c_str()); return 1; }
    if (!quiet) {
        os::printf("---\nCertificate chain\n");
        for (size_t k = 0; k < conn.chain_subjects.size(); k++)
            os::printf(" %zu s:%s\n   i:%s\n", k, conn.chain_subjects[k].c_str(), conn.chain_issuers[k].c_str());
        if (showcerts) {
            const mbedtls_x509_crt *crt = mbedtls_ssl_get_peer_cert(&conn.ssl);
            for (; crt; crt = crt->next) {
                std::string der((const char *)crt->raw.p, crt->raw.len);
                static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
                std::string e;
                for (size_t i = 0; i < der.size(); i += 3) {
                    unsigned v = (unsigned char)der[i] << 16 | (i + 1 < der.size() ? (unsigned char)der[i + 1] << 8 : 0) | (i + 2 < der.size() ? (unsigned char)der[i + 2] : 0);
                    e += T[v >> 18 & 63]; e += T[v >> 12 & 63]; e += i + 1 < der.size() ? T[v >> 6 & 63] : '='; e += i + 2 < der.size() ? T[v & 63] : '=';
                }
                os::printf("-----BEGIN CERTIFICATE-----\n");
                for (size_t i = 0; i < e.size(); i += 64) os::printf("%s\n", e.substr(i, 64).c_str());
                os::printf("-----END CERTIFICATE-----\n");
            }
        }
        char vb[256] = "ok";
        if (conn.verify_result) mbedtls_x509_crt_verify_info(vb, sizeof vb, "", conn.verify_result);
        os::printf("---\nServer certificate\nsubject=%s\nissuer=%s\n---\nNew, %s\nVerify return code: %d (%s)\n---\n", conn.peer_subject.c_str(), conn.peer_issuer.c_str(),
                   conn.tls_info().c_str(), conn.verify_result ? 1 : 0, conn.verify_result ? util::trim(vb).c_str() : "ok");
        os::flush();
    }
    relay(conn.fd, &conn, false, 0, true, false, nullptr);
    if (!quiet) os::printf("closed\n");
    return 0;
}

// ---------------------------------------------------------------- sockets
static int netstat_main(int argc, char **argv, bool ss)
{
    bool tcp = false, udp = false, listen_only = false, all = false, route = false, ifs = false, numeric = false, summary = false, procs = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a[0] != '-') continue;
        for (char c : a.substr(1)) {
            if (c == 't') tcp = true;
            else if (c == 'u') udp = true;
            else if (c == 'l') listen_only = true;
            else if (c == 'a') all = true;
            else if (c == 'r') route = true;
            else if (c == 'i') ifs = true;
            else if (c == 'n') numeric = true;
            else if (c == 's') summary = true;
            else if (c == 'p') procs = true;
        }
    }
    (void)numeric;
    (void)procs;
    if (route) return cmd_route(1, argv);
    if (ifs) {
        os::printf("Kernel Interface table\nIface      MTU    RX-OK RX-ERR RX-DRP RX-OVR    TX-OK TX-ERR TX-DRP TX-OVR Flg\n");
        for (auto &x : net::ifaces())
            os::printf("%-10s %-6d %-8llu %-6llu %-6llu 0      %-8llu %-6llu 0      0      %s\n", x.name.c_str(), x.mtu, (unsigned long long)x.rx_packets, (unsigned long long)x.rx_errors,
                       (unsigned long long)x.rx_dropped, (unsigned long long)x.tx_packets, (unsigned long long)x.tx_errors, x.loopback ? "LRU" : "BMRU");
        return 0;
    }
    auto socks = net::sockets();
    if (summary) {
        int t = 0, u = 0, est = 0;
        for (auto &s : socks) { if (s.proto == "tcp") { t++; if (s.state == "ESTABLISHED" || s.state == "ESTAB") est++; } else u++; }
        if (ss) os::printf("Total: %d\nTCP:   %d (estab %d)\nUDP:   %d\n", t + u, t, est, u);
        else os::printf("Tcp:\n    %d connections established\nUdp:\n    %d sockets\n", est, u);
        return 0;
    }
    if (!tcp && !udp) tcp = udp = true;
    if (ss) os::printf("%-6s %-7s %-6s %-6s %-22s %-22s\n", "Netid", "State", "Recv-Q", "Send-Q", "Local Address:Port", "Peer Address:Port");
    else os::printf("Active Internet connections (%s)\nProto Recv-Q Send-Q Local Address           Foreign Address         State\n", listen_only ? "only servers" : all ? "servers and established" : "w/o servers");
    for (auto &s : socks) {
        if (s.proto == "tcp" && !tcp) continue;
        if (s.proto == "udp" && !udp) continue;
        bool is_listen = s.state == "LISTEN" || s.proto == "udp";
        if (listen_only && !is_listen) continue;
        if (!listen_only && !all && is_listen && !ss) continue;
        if (ss && !listen_only && !all && is_listen) continue;
        std::string l = (s.lip ? net::ntoa(s.lip) : (ss ? "0.0.0.0" : "0.0.0.0")) + ":" + (s.lport ? std::to_string(s.lport) : "*");
        std::string r = s.rip || s.rport ? net::ntoa(s.rip) + ":" + std::to_string(s.rport) : (ss ? "0.0.0.0:*" : "0.0.0.0:*");
        if (ss) os::printf("%-6s %-7s %-6d %-6d %-22s %-22s\n", s.proto.c_str(), s.state == "ESTABLISHED" ? "ESTAB" : s.proto == "udp" ? "UNCONN" : s.state.c_str(), s.rxq, s.txq, l.c_str(), r.c_str());
        else os::printf("%-5s %6d %6d %-23s %-23s %s\n", s.proto.c_str(), s.rxq, s.txq, l.c_str(), r.c_str(), s.proto == "udp" ? "" : s.state.c_str());
    }
    return 0;
}
DCMD(netstat, 10, "print network connections, routing tables, interface statistics") { return netstat_main(argc, argv, false); }
DCMD(ss, 10, "another utility to investigate sockets") { return netstat_main(argc, argv, true); }

// ---------------------------------------------------------------- time
DCMD(ntpdate, 10, "set the date and time via NTP")
{
    std::string server = argc > 1 && argv[argc - 1][0] != '-' ? argv[argc - 1] : "pool.ntp.org";
    bool query_only = false;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "-q")) query_only = true;
    if (!query_only && os::self()->euid != 0) { eprintf("ntpdate: can't adjust the time of day: Operation not permitted\n"); return 1; }
    double off = 0;
    int e = net::ntp_sync(server, 8000, query_only ? nullptr : &off);
    if (e) { eprintf("ntpdate: no server suitable for synchronization found\n"); return 1; }
    time_t t = time(nullptr);
    struct tm tm;
    localtime_r(&t, &tm);
    char b[64];
    strftime(b, sizeof b, "%e %b %H:%M:%S", &tm);
    os::printf("%s ntpdate: %s time server %s offset %+.6f sec\n", b, query_only ? "query" : "adjust", server.c_str(), off);
    return 0;
}

static const struct { const char *name, *posix; } ZONES[] = {
    {"UTC", "UTC0"}, {"Etc/UTC", "UTC0"}, {"Europe/London", "GMT0BST,M3.5.0/1,M10.5.0"}, {"Europe/Dublin", "IST-1GMT0,M10.5.0,M3.5.0/1"},
    {"Europe/Paris", "CET-1CEST,M3.5.0,M10.5.0/3"}, {"Europe/Berlin", "CET-1CEST,M3.5.0,M10.5.0/3"}, {"Europe/Madrid", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Rome", "CET-1CEST,M3.5.0,M10.5.0/3"}, {"Europe/Amsterdam", "CET-1CEST,M3.5.0,M10.5.0/3"}, {"Europe/Stockholm", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Athens", "EET-2EEST,M3.5.0/3,M10.5.0/4"}, {"Europe/Istanbul", "<+03>-3"}, {"Europe/Moscow", "MSK-3"},
    {"America/New_York", "EST5EDT,M3.2.0,M11.1.0"}, {"America/Chicago", "CST6CDT,M3.2.0,M11.1.0"}, {"America/Denver", "MST7MDT,M3.2.0,M11.1.0"},
    {"America/Phoenix", "MST7"}, {"America/Los_Angeles", "PST8PDT,M3.2.0,M11.1.0"}, {"America/Anchorage", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"Pacific/Honolulu", "HST10"}, {"America/Toronto", "EST5EDT,M3.2.0,M11.1.0"}, {"America/Vancouver", "PST8PDT,M3.2.0,M11.1.0"},
    {"America/Mexico_City", "CST6"}, {"America/Sao_Paulo", "<-03>3"}, {"America/Argentina/Buenos_Aires", "<-03>3"},
    {"Asia/Dubai", "<+04>-4"}, {"Asia/Karachi", "PKT-5"}, {"Asia/Kolkata", "IST-5:30"}, {"Asia/Dhaka", "<+06>-6"}, {"Asia/Bangkok", "<+07>-7"},
    {"Asia/Shanghai", "CST-8"}, {"Asia/Singapore", "<+08>-8"}, {"Asia/Hong_Kong", "HKT-8"}, {"Asia/Tokyo", "JST-9"}, {"Asia/Seoul", "KST-9"},
    {"Asia/Riyadh", "<+03>-3"}, {"Asia/Tehran", "<+0330>-3:30"}, {"Asia/Jerusalem", "IST-2IDT,M3.4.4/26,M10.5.0"}, {"Africa/Cairo", "EET-2EEST,M4.5.5/0,M10.5.4/24"},
    {"Africa/Johannesburg", "SAST-2"}, {"Africa/Lagos", "WAT-1"}, {"Africa/Nairobi", "EAT-3"}, {"Australia/Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Australia/Melbourne", "AEST-10AEDT,M10.1.0,M4.1.0/3"}, {"Australia/Brisbane", "AEST-10"}, {"Australia/Perth", "AWST-8"}, {"Pacific/Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
};

DCMD(timedatectl, 10, "control the system time and date")
{
    std::string verb = argc > 1 ? argv[1] : "status";
    if (verb == "list-timezones") { for (auto &z : ZONES) os::printf("%s\n", z.name); return 0; }
    if (verb == "set-timezone") {
        if (argc < 3) { eprintf("Too few arguments.\n"); return 1; }
        if (os::self()->euid != 0) { eprintf("Failed to set time zone: Access denied\n"); return 1; }
        std::string tz = argv[2], posix;
        for (auto &z : ZONES) if (tz == z.name) posix = z.posix;
        if (posix.empty() && (tz.find(',') != std::string::npos || isdigit((unsigned char)tz.back()))) posix = tz;   // a POSIX TZ string
        if (posix.empty()) { eprintf("Failed to set time zone: Invalid or not installed time zone '%s'\n", tz.c_str()); return 1; }
        vfs::write_file("/etc/TZ", posix + "\n");
        vfs::write_file("/etc/timezone", tz + "\n");
        setenv("TZ", posix.c_str(), 1);
        tzset();
        return 0;
    }
    if (verb == "set-time") {
        if (argc < 3) { eprintf("Too few arguments.\n"); return 1; }
        std::vector<char *> a = {(char *)"date", (char *)"-s", argv[2], nullptr};
        const os::Cmd *d = os::find_cmd("date");
        return d->fn(3, a.data());
    }
    if (verb == "set-ntp" || verb == "timesync-status" || verb == "show") {
        if (verb == "set-ntp") return 0;
    }
    time_t t = time(nullptr);
    struct tm lt, ut;
    localtime_r(&t, &lt);
    gmtime_r(&t, &ut);
    char a[64], b[64];
    strftime(a, sizeof a, "%a %Y-%m-%d %H:%M:%S %Z", &lt);
    strftime(b, sizeof b, "%a %Y-%m-%d %H:%M:%S UTC", &ut);
    std::string tzname;
    vfs::read_file("/etc/timezone", &tzname);
    tzname = util::trim(tzname);
    char z[8], tzabbr[16];
    strftime(z, sizeof z, "%z", &lt);
    strftime(tzabbr, sizeof tzabbr, "%Z", &lt);
    os::printf("               Local time: %s\n           Universal time: %s\n                 RTC time: n/a\n                Time zone: %s (%s, %s)\nSystem clock synchronized: %s\n              NTP service: active\n          RTC in local TZ: no\n",
               a, b, tzname.empty() ? "Etc/UTC" : tzname.c_str(), tzabbr, z, net::time_synced() ? "yes" : "no");
    return 0;
}

// ---------------------------------------------------------------- a small web server
DCMD(httpd, 16, "serve the files of a directory over HTTP")
{
    int port = 8000;
    std::string dir = ".";
    bool fg = true;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-p" && i + 1 < argc) port = atoi(argv[++i]);
        else if (a == "-h" && i + 1 < argc) dir = argv[++i];
        else if (a == "-f") fg = true;
        else if (isdigit((unsigned char)a[0])) port = atoi(a.c_str());
    }
    (void)fg;
    if (port < 1024 && os::self()->euid != 0) { eprintf("httpd: bind: Permission denied (ports below 1024 need root)\n"); return 1; }
    std::string root;
    if (vfs::realpath(dir, &root)) { eprintf("httpd: %s: No such file or directory\n", dir.c_str()); return 1; }
    int s = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in sa = {};
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    sa.sin_addr.s_addr = INADDR_ANY;
    if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(s, 4) < 0) { eprintf("httpd: bind: Address already in use\n"); close(s); return 1; }
    std::string ips = util::trim(net_ip_list());
    os::printf("Serving HTTP on 0.0.0.0 port %d (http://%s:%d/) ...\n", port, ips.empty() ? "0.0.0.0" : ips.substr(0, ips.find(' ')).c_str(), port);
    os::flush();
    auto mime = [](const std::string &p) -> std::string {
        std::string e = util::lower(p.substr(p.rfind('.') == std::string::npos ? p.size() : p.rfind('.') + 1));
        if (e == "html" || e == "htm") return "text/html";
        if (e == "css") return "text/css";
        if (e == "js") return "text/javascript";
        if (e == "json") return "application/json";
        if (e == "png") return "image/png";
        if (e == "jpg" || e == "jpeg") return "image/jpeg";
        if (e == "gif") return "image/gif";
        if (e == "svg") return "image/svg+xml";
        if (e == "txt" || e == "md" || e == "sh" || e == "py" || e == "c" || e == "log" || e == "conf") return "text/plain; charset=utf-8";
        if (e == "pdf") return "application/pdf";
        if (e == "wav") return "audio/wav";
        return "application/octet-stream";
    };
    while (!stop()) {
        if (wait_readable(s, -1) <= 0) break;
        struct sockaddr_in peer;
        socklen_t pl = sizeof peer;
        int c = accept(s, (struct sockaddr *)&peer, &pl);
        if (c < 0) continue;
        std::string req;
        char b[1024];
        while (req.find("\r\n\r\n") == std::string::npos && req.size() < 8192) {
            if (wait_readable(c, 5000) <= 0) break;
            long k = recv(c, b, sizeof b, 0);
            if (k <= 0) break;
            req.append(b, k);
        }
        std::string line = req.substr(0, req.find("\r\n"));
        auto parts = util::split(line, ' ');
        int code = 400;
        std::string body, ctype = "text/html", path;
        os::FileP file;
        uint64_t fsize = 0;
        if (parts.size() >= 2 && (parts[0] == "GET" || parts[0] == "HEAD")) {
            std::string up = parts[1].substr(0, parts[1].find('?'));
            // %XX decoding
            std::string dec;
            for (size_t k = 0; k < up.size(); k++) {
                if (up[k] == '%' && k + 2 < up.size()) { dec += (char)strtol(up.substr(k + 1, 2).c_str(), nullptr, 16); k += 2; }
                else dec += up[k];
            }
            path = vfs::abspath(root + "/" + dec);
            if (path.compare(0, root.size(), root)) code = 403;
            else if (vfs::isdir(path)) {
                if (dec.empty() || dec.back() != '/') { code = 301; body = ""; ctype = dec + "/"; }
                else if (vfs::exists(path + "/index.html")) { path += "/index.html"; code = 200; }
                else {
                    std::vector<std::string> names;
                    if (vfs::list(path, names)) code = 403;
                    else {
                        code = 200;
                        body = "<!DOCTYPE HTML>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n<title>Directory listing for " + dec + "</title>\n</head>\n<body>\n<h1>Directory listing for " +
                               dec + "</h1>\n<hr>\n<ul>\n";
                        for (auto &n : names) body += "<li><a href=\"" + n + (vfs::isdir(path + "/" + n) ? "/" : "") + "\">" + n + (vfs::isdir(path + "/" + n) ? "/" : "") + "</a></li>\n";
                        body += "</ul>\n<hr>\n</body>\n</html>\n";
                    }
                }
            } else code = 200;
            if (code == 200 && body.empty()) {
                int e = vfs::open(path, os::RD, &file);
                vfs::Stat st;
                if (e || vfs::stat(path, &st)) code = e == -EACCES ? 403 : 404;
                else { fsize = st.size; ctype = mime(path); }
            }
        } else if (parts.size() >= 2) code = 501;
        const char *reason = code == 200 ? "OK" : code == 301 ? "Moved Permanently" : code == 403 ? "Forbidden" : code == 404 ? "File not found" : code == 501 ? "Unsupported method" : "Bad request";
        if (code != 200 && code != 301) body = "<!DOCTYPE HTML>\n<html><head><title>Error response</title></head><body><h1>Error response</h1><p>Error code: " + std::to_string(code) + "</p><p>Message: " + reason + ".</p></body></html>\n";
        std::string hdr = "HTTP/1.0 " + std::to_string(code) + " " + reason + "\r\nServer: dark116-httpd/1.0\r\n";
        if (code == 301) hdr += "Location: " + ctype + "\r\nContent-Length: 0\r\n";
        else hdr += "Content-Type: " + ctype + "\r\nContent-Length: " + std::to_string(file ? fsize : body.size()) + "\r\n";
        hdr += "Connection: close\r\n\r\n";
        send(c, hdr.data(), hdr.size(), 0);
        if (parts.size() < 1 || parts[0] != "HEAD") {
            if (file) {
                long k;
                while ((k = file->read(b, sizeof b)) > 0)
                    if (send(c, b, k, 0) < 0) break;
            } else if (!body.empty() && code != 301) send(c, body.data(), body.size(), 0);
        }
        close(c);
        time_t now = time(nullptr);
        struct tm tm;
        localtime_r(&now, &tm);
        char tb[32];
        strftime(tb, sizeof tb, "%d/%b/%Y %H:%M:%S", &tm);
        eprintf("%s - - [%s] \"%s\" %d -\n", net::ntoa(peer.sin_addr.s_addr).c_str(), tb, line.c_str(), code);
    }
    close(s);
    return 0;
}
