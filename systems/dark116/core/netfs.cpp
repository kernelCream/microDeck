// The network's files (/proc/net/*, /sys/class/net/*, /etc/resolv.conf, /dev/tcp, /dev/udp) and NTP.
#include "net.h"
#include "procfs.h"
#include "os.h"
#include "util.h"
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>

namespace net {

static std::string hex_ip(uint32_t ip) { return os::format("%08X", ip); }

// a socket as a file: /dev/tcp/HOST/PORT and /dev/udp/HOST/PORT, like bash
struct SockFile : os::File {
    int fd;
    explicit SockFile(int f) : fd(f) {}
    ~SockFile() override { ::close(fd); }
    long read(void *b, size_t n) override
    {
        for (;;) {
            fd_set r;
            FD_ZERO(&r);
            FD_SET(fd, &r);
            struct timeval tv = {0, 100000};
            int s = select(fd + 1, &r, nullptr, nullptr, &tv);
            if (s > 0) break;
            if (os::fatal_pending()) return -EINTR;
        }
        long k = ::recv(fd, b, n, 0);
        return k < 0 ? -errno : k;
    }
    long write(const void *b, size_t n) override
    {
        long k = ::send(fd, b, n, 0);
        return k < 0 ? -errno : k;
    }
    bool readable_now() override
    {
        fd_set r;
        FD_ZERO(&r);
        FD_SET(fd, &r);
        struct timeval tv = {0, 0};
        return select(fd + 1, &r, nullptr, nullptr, &tv) > 0;
    }
};

static os::FileP open_inet(const std::string &rel, bool udp)
{
    size_t sl = rel.find('/');
    if (sl == std::string::npos) return nullptr;
    std::string host = rel.substr(0, sl);
    int port = atoi(rel.c_str() + sl + 1);
    struct addrinfo hints = {}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = udp ? SOCK_DGRAM : SOCK_STREAM;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &res) || !res) return nullptr;
    struct sockaddr_in sa = *(struct sockaddr_in *)res->ai_addr;
    freeaddrinfo(res);
    sa.sin_port = htons((uint16_t)port);
    int fd = socket(AF_INET, udp ? SOCK_DGRAM : SOCK_STREAM, 0);
    if (fd < 0) return nullptr;
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) { ::close(fd); return nullptr; }
    auto f = std::make_shared<SockFile>(fd);
    f->path = std::string("socket:[") + (udp ? "udp" : "tcp") + "]";
    return f;
}

static procfs::Node file_node(std::function<std::string()> fn)
{
    procfs::Node n;
    n.kind = procfs::FILE;
    n.perm = 0444;
    n.read = std::move(fn);
    return n;
}
static procfs::Node dir_node(std::vector<std::string> k)
{
    procfs::Node n;
    n.kind = procfs::DIR;
    n.perm = 0555;
    n.children = std::move(k);
    return n;
}

static std::string proc_net(const std::string &rel)
{
    std::string o;
    if (rel == "dev") {
        o = "Inter-|   Receive                                                |  Transmit\n face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n";
        for (auto &i : ifaces())
            o += os::format("%6s: %8llu %7llu %4llu %4llu    0     0          0         0 %8llu %7llu %4llu    0    0     0       0          0\n", i.name.c_str(),
                            (unsigned long long)i.rx_bytes, (unsigned long long)i.rx_packets, (unsigned long long)i.rx_errors, (unsigned long long)i.rx_dropped,
                            (unsigned long long)i.tx_bytes, (unsigned long long)i.tx_packets, (unsigned long long)i.tx_errors);
    } else if (rel == "route") {
        o = "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n";
        for (auto &i : ifaces()) {
            if (i.loopback || !i.ip) continue;
            if (i.gw) o += i.name + "\t00000000\t" + hex_ip(i.gw) + "\t0003\t0\t0\t600\t00000000\t0\t0\t0\n";
            o += i.name + "\t" + hex_ip(i.ip & i.mask) + "\t00000000\t0001\t0\t0\t600\t" + hex_ip(i.mask) + "\t0\t0\t0\n";
        }
    } else if (rel == "arp") {
        o = "IP address       HW type     Flags       HW address            Mask     Device\n";
        for (auto &a : arp_table()) o += os::format("%-16s 0x1         %-11s %-21s *        %s\n", ntoa(a.ip).c_str(), a.permanent ? "0x6" : "0x2", mac_str(a.mac).c_str(), a.dev.c_str());
    } else if (rel == "tcp" || rel == "udp") {
        o = "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n";
        int k = 0;
        static const struct { const char *n; int v; } ST[] = {{"ESTABLISHED", 1}, {"SYN_SENT", 2}, {"SYN_RECV", 3}, {"FIN_WAIT1", 4}, {"FIN_WAIT2", 5}, {"TIME_WAIT", 6},
                                                              {"CLOSE", 7}, {"CLOSE_WAIT", 8}, {"LAST_ACK", 9}, {"LISTEN", 10}, {"CLOSING", 11}};
        for (auto &s : sockets()) {
            if (s.proto != rel) continue;
            int st = 7;
            for (auto &x : ST) if (s.state == x.n) st = x.v;
            o += os::format("%4d: %s:%04X %s:%04X %02X %08X:%08X 00:00000000 00000000     0        0 0\n", k++, hex_ip(s.lip).c_str(), s.lport, hex_ip(s.rip).c_str(), s.rport, st, s.txq, s.rxq);
        }
    } else if (rel == "wireless") {
        auto w = wifi_status();
        o = "Inter-| sta-|   Quality        |   Discarded packets               | Missed | WE\n face | tus | link level noise |  nwid  crypt   frag  retry   misc | beacon | 22\n";
        if (w.connected) o += os::format(" wlan0: 0000   %3d.  %4d.  -256        0      0      0      0      0        0\n", std::max(0, std::min(70, (w.rssi + 110))), w.rssi);
    }
    return o;
}

static bool provider_proc_net(const std::string &rel, procfs::Node *n)
{
    if (rel.empty()) { *n = dir_node({"arp", "dev", "route", "tcp", "udp", "wireless"}); return true; }
    if (rel == "dev" || rel == "route" || rel == "arp" || rel == "tcp" || rel == "udp" || rel == "wireless") {
        std::string r = rel;
        *n = file_node([r] { return proc_net(r); });
        return true;
    }
    return false;
}

static bool provider_sys_net(const std::string &rel, procfs::Node *n)
{
    auto ifs = ifaces();
    if (rel.empty()) {
        std::vector<std::string> k;
        for (auto &i : ifs) k.push_back(i.name);
        *n = dir_node(k);
        return true;
    }
    size_t sl = rel.find('/');
    std::string name = rel.substr(0, sl), rest = sl == std::string::npos ? "" : rel.substr(sl + 1);
    const Iface *it = nullptr;
    for (auto &i : ifs) if (i.name == name) it = &i;
    if (!it) return false;
    Iface i = *it;
    if (rest.empty()) { *n = dir_node({"address", "carrier", "mtu", "operstate", "statistics", "type"}); return true; }
    if (rest == "address") { *n = file_node([i] { return mac_str(i.mac) + "\n"; }); return true; }
    if (rest == "mtu") { *n = file_node([i] { return std::to_string(i.mtu) + "\n"; }); return true; }
    if (rest == "operstate") { *n = file_node([i] { return std::string(i.loopback ? "unknown" : i.running ? "up" : "down") + "\n"; }); return true; }
    if (rest == "carrier") { *n = file_node([i] { return std::string(i.running ? "1" : "0") + "\n"; }); return true; }
    if (rest == "type") { *n = file_node([i] { return std::string(i.loopback ? "772" : "1") + "\n"; }); return true; }
    if (rest == "statistics") { *n = dir_node({"rx_bytes", "rx_errors", "rx_packets", "tx_bytes", "tx_errors", "tx_packets"}); return true; }
    if (!rest.compare(0, 11, "statistics/")) {
        std::string s = rest.substr(11);
        uint64_t v = s == "rx_bytes" ? i.rx_bytes : s == "tx_bytes" ? i.tx_bytes : s == "rx_packets" ? i.rx_packets : s == "tx_packets" ? i.tx_packets : s == "rx_errors" ? i.rx_errors : s == "tx_errors" ? i.tx_errors : (uint64_t)-1;
        if (v == (uint64_t)-1) return false;
        *n = file_node([v] { return std::to_string(v) + "\n"; });
        return true;
    }
    return false;
}

static bool provider_dev(const std::string &rel, procfs::Node *n)
{
    if (rel.empty()) { *n = dir_node({}); return true; }   // /dev/tcp is not listed, like bash's
    if (!rel.compare(0, 4, "tcp/") || !rel.compare(0, 4, "udp/")) {
        bool udp = rel[0] == 'u';
        std::string r = rel.substr(4);
        n->kind = procfs::CHR;
        n->perm = 0666;
        n->open = [r, udp](int) { return open_inet(r, udp); };
        return true;
    }
    if (rel == "tcp" || rel == "udp") { *n = dir_node({}); return true; }
    return false;
}

static bool provider_resolv(const std::string &rel, procfs::Node *n)
{
    if (!rel.empty()) return false;
    *n = file_node([] {
        std::string o = "# Generated by the dark116 network stack (DHCP / nmcli). Do not edit.\n";
        for (auto d : dns_servers()) o += "nameserver " + ntoa(d) + "\n";
        o += "search lan\n";
        return o;
    });
    n->perm = 0644;
    return true;
}

void register_files()
{
    procfs::add_provider("/proc/net", provider_proc_net);
    procfs::add_provider("/sys/class/net", provider_sys_net);
    procfs::add_provider("/dev/tcp", [](const std::string &r, procfs::Node *n) { return provider_dev(r.empty() ? "tcp" : "tcp/" + r, n); });
    procfs::add_provider("/dev/udp", [](const std::string &r, procfs::Node *n) { return provider_dev(r.empty() ? "udp" : "udp/" + r, n); });
    procfs::add_provider("/etc/resolv.conf", provider_resolv);
}

// ---------------------------------------------------------------- NTP (RFC 5905 client mode)
static bool g_synced = false;
bool time_synced() { return g_synced || time(nullptr) > 1700000000; }

int ntp_sync(const std::string &server, int timeout_ms, double *offset_s)
{
    struct addrinfo hints = {}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(server.c_str(), "123", &hints, &res) || !res) return -EHOSTUNREACH;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { freeaddrinfo(res); return -errno; }
    uint8_t pkt[48] = {0};
    pkt[0] = 0x23;   // LI 0, version 4, mode 3 (client)
    struct timeval t1;
    gettimeofday(&t1, nullptr);
    sendto(fd, pkt, sizeof pkt, 0, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    fd_set r;
    FD_ZERO(&r);
    FD_SET(fd, &r);
    struct timeval tv = {timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    if (select(fd + 1, &r, nullptr, nullptr, &tv) <= 0) { ::close(fd); return -ETIMEDOUT; }
    uint8_t in[48];
    long k = recv(fd, in, sizeof in, 0);
    ::close(fd);
    struct timeval t4;
    gettimeofday(&t4, nullptr);
    if (k < 48 || (in[0] & 7) != 4) return -EBADMSG;
    auto ts = [&](int off) {
        uint32_t s = (uint32_t)in[off] << 24 | in[off + 1] << 16 | in[off + 2] << 8 | in[off + 3];
        uint32_t f = (uint32_t)in[off + 4] << 24 | in[off + 5] << 16 | in[off + 6] << 8 | in[off + 7];
        return (double)s - 2208988800.0 + f / 4294967296.0;
    };
    double T2 = ts(32), T3 = ts(40);
    double T1 = t1.tv_sec + t1.tv_usec / 1e6, T4 = t4.tv_sec + t4.tv_usec / 1e6;
    double offset = ((T2 - T1) + (T3 - T4)) / 2;
    if (offset_s) {
        *offset_s = offset;
        double now = T4 + offset;
        struct timeval nt = {(time_t)now, (suseconds_t)((now - (time_t)now) * 1e6)};
        if (settimeofday(&nt, nullptr)) return -errno;
        g_synced = true;
    }
    return 0;
}

}  // namespace net
