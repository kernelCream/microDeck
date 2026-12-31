// The PC build's network facts: the host's interfaces, DNS and sockets; Wi-Fi control is device-only.
#include "net.h"
#include "wifi.h"
#include "os.h"
#include "util.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/ip_icmp.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <map>

namespace net {
void register_files();

bool fake_on();           // the pretend network (fake_net.cpp); FAKENET=0 uses the PC's own
bool fake_iface(Iface *i);
bool fake_ping(uint32_t ip, uint16_t seq, IcmpReply *r, int *e);
std::vector<Arp> fake_arp();
std::vector<Iface> ifaces()
{
    if (fake_on()) {
        Iface lo, w;
        lo.name = "lo", lo.up = lo.running = lo.loopback = true, lo.ip = htonl(0x7F000001), lo.mask = htonl(0xFF000000), lo.mtu = 65536;
        fake_iface(&w);
        return {lo, w};
    }
    std::map<std::string, Iface> m;
    struct ifaddrs *ifa = nullptr;
    if (getifaddrs(&ifa)) return {};
    for (struct ifaddrs *p = ifa; p; p = p->ifa_next) {
        Iface &i = m[p->ifa_name];
        i.name = p->ifa_name;
        i.up = p->ifa_flags & IFF_UP;
        i.running = p->ifa_flags & IFF_RUNNING;
        i.loopback = p->ifa_flags & IFF_LOOPBACK;
        if (p->ifa_addr && p->ifa_addr->sa_family == AF_INET) {
            i.ip = ((struct sockaddr_in *)p->ifa_addr)->sin_addr.s_addr;
            if (p->ifa_netmask) i.mask = ((struct sockaddr_in *)p->ifa_netmask)->sin_addr.s_addr;
        }
        if (p->ifa_addr && p->ifa_addr->sa_family == AF_INET6) {
            char b[64];
            inet_ntop(AF_INET6, &((struct sockaddr_in6 *)p->ifa_addr)->sin6_addr, b, sizeof b);
            i.ipv6.push_back(std::string(b) + "/64");
        }
    }
    freeifaddrs(ifa);
    std::vector<Iface> v;
    for (auto &kv : m) {
        Iface i = kv.second;
        auto rd = [&](const char *f) -> std::string {
            FILE *fp = fopen(("/sys/class/net/" + i.name + "/" + f).c_str(), "r");
            if (!fp) return "";
            char b[64] = "";
            if (!fgets(b, sizeof b, fp)) b[0] = 0;
            fclose(fp);
            return util::trim(b);
        };
        unsigned a[6] = {0};
        sscanf(rd("address").c_str(), "%x:%x:%x:%x:%x:%x", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5]);
        for (int k = 0; k < 6; k++) i.mac[k] = (uint8_t)a[k];
        i.mtu = atoi(rd("mtu").c_str());
        i.rx_bytes = strtoull(rd("statistics/rx_bytes").c_str(), nullptr, 10);
        i.tx_bytes = strtoull(rd("statistics/tx_bytes").c_str(), nullptr, 10);
        i.rx_packets = strtoull(rd("statistics/rx_packets").c_str(), nullptr, 10);
        i.tx_packets = strtoull(rd("statistics/tx_packets").c_str(), nullptr, 10);
        i.wireless = i.name[0] == 'w';
        v.push_back(i);
    }
    FILE *fp = fopen("/proc/net/route", "r");
    if (fp) {
        char line[256];
        while (fgets(line, sizeof line, fp)) {
            char name[32];
            unsigned dst, gw;
            if (sscanf(line, "%31s %x %x", name, &dst, &gw) == 3 && dst == 0)
                for (auto &i : v) if (i.name == name) i.gw = gw;
        }
        fclose(fp);
    }
    return v;
}

int set_iface_up(const std::string &, bool) { return -EPERM; }
int set_static_ip(const std::string &, uint32_t, uint32_t, uint32_t) { return -EPERM; }

std::vector<uint32_t> dns_servers()
{
    if (fake_on()) return {inet_addr("192.168.1.1")};
    std::vector<uint32_t> v;
    FILE *fp = fopen("/etc/resolv.conf", "r");
    if (!fp) return v;
    char line[256];
    while (fgets(line, sizeof line, fp)) {
        char ip[64];
        uint32_t a;
        if (sscanf(line, "nameserver %63s", ip) == 1 && aton(ip, &a)) v.push_back(a);
    }
    fclose(fp);
    return v;
}
int set_dns(const std::vector<uint32_t> &) { return -EPERM; }

std::vector<Arp> arp_table()
{
    if (fake_on()) return fake_arp();
    std::vector<Arp> v;
    FILE *fp = fopen("/proc/net/arp", "r");
    if (!fp) return v;
    char line[256];
    if (!fgets(line, sizeof line, fp)) { fclose(fp); return v; }
    while (fgets(line, sizeof line, fp)) {
        char ip[64], hw[64], dev[32];
        unsigned t, fl;
        if (sscanf(line, "%63s 0x%x 0x%x %63s %*s %31s", ip, &t, &fl, hw, dev) == 5) {
            Arp a;
            aton(ip, &a.ip);
            unsigned mm[6];
            sscanf(hw, "%x:%x:%x:%x:%x:%x", &mm[0], &mm[1], &mm[2], &mm[3], &mm[4], &mm[5]);
            for (int k = 0; k < 6; k++) a.mac[k] = (uint8_t)mm[k];
            a.dev = dev;
            a.permanent = fl & 4;
            v.push_back(a);
        }
    }
    fclose(fp);
    return v;
}

std::vector<Sock> sockets()
{
    std::vector<Sock> v;
    static const char *const ST[] = {"", "ESTABLISHED", "SYN_SENT", "SYN_RECV", "FIN_WAIT1", "FIN_WAIT2", "TIME_WAIT", "CLOSE", "CLOSE_WAIT", "LAST_ACK", "LISTEN", "CLOSING"};
    for (const char *proto : {"tcp", "udp"}) {
        FILE *fp = fopen((std::string("/proc/net/") + proto).c_str(), "r");
        if (!fp) continue;
        char line[512];
        if (!fgets(line, sizeof line, fp)) { fclose(fp); continue; }
        while (fgets(line, sizeof line, fp)) {
            unsigned lip, lport, rip, rport, st, tx, rx;
            if (sscanf(line, "%*d: %x:%x %x:%x %x %x:%x", &lip, &lport, &rip, &rport, &st, &tx, &rx) == 7)
                v.push_back({proto, lip, (int)lport, rip, (int)rport, st < 12 ? ST[st] : "UNKNOWN", (int)rx, (int)tx});
        }
        fclose(fp);
    }
    return v;
}

int icmp_echo(uint32_t dst, uint16_t id, uint16_t seq, int ttl, size_t payload, int timeout_ms, IcmpReply *r)
{
    int fe;
    if (fake_on() && fake_ping(dst, seq, r, &fe)) return fe;
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);   // the unprivileged ping socket
    if (fd < 0) return -errno;
    if (ttl > 0) setsockopt(fd, IPPROTO_IP, IP_TTL, &ttl, sizeof ttl);
    int on = 1;
    setsockopt(fd, IPPROTO_IP, IP_RECVERR, &on, sizeof on);
    std::string pkt(8 + payload, 0);
    pkt[0] = 8;
    pkt[6] = (char)(seq >> 8);
    pkt[7] = (char)seq;
    for (size_t k = 0; k < payload; k++) pkt[8 + k] = (char)(0x10 + k);
    struct sockaddr_in sa = {};
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = dst;
    uint64_t t0 = os::micros();
    (void)id;
    if (sendto(fd, pkt.data(), pkt.size(), 0, (struct sockaddr *)&sa, sizeof sa) < 0) { int e = errno; close(fd); return -e; }
    for (;;) {
        if ((int)((os::micros() - t0) / 1000) >= timeout_ms) { close(fd); return -ETIMEDOUT; }
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(fd, &rs);
        struct timeval tv = {0, 50000};
        int sel = select(fd + 1, &rs, nullptr, nullptr, &tv);
        if (sel <= 0) {
            if (os::fatal_pending()) { close(fd); return -EINTR; }
            // time-exceeded errors are on the error queue (select reports them as readable too)
            continue;
        }
        char buf[2048];
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        long k = recvfrom(fd, buf, sizeof buf, MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
        if (k < 0) {
            char cbuf[512];
            struct msghdr mh = {};
            struct iovec iov = {buf, sizeof buf};
            mh.msg_iov = &iov;
            mh.msg_iovlen = 1;
            mh.msg_control = cbuf;
            mh.msg_controllen = sizeof cbuf;
            if (recvmsg(fd, &mh, MSG_ERRQUEUE | MSG_DONTWAIT) >= 0) {
                for (struct cmsghdr *c = CMSG_FIRSTHDR(&mh); c; c = CMSG_NXTHDR(&mh, c)) {
                    if (c->cmsg_level != IPPROTO_IP || c->cmsg_type != IP_RECVERR) continue;
                    struct ee_t { uint32_t ee_errno; uint8_t ee_origin, ee_type, ee_code, ee_pad; uint32_t ee_info, ee_data; } *ee = (ee_t *)CMSG_DATA(c);
                    struct sockaddr_in *off = (struct sockaddr_in *)(ee + 1);
                    r->from = off->sin_addr.s_addr;
                    r->type = ee->ee_type;
                    r->code = ee->ee_code;
                    r->rtt_us = (uint32_t)(os::micros() - t0);
                    r->ttl = 0;
                    r->bytes = 0;
                    r->seq = seq;
                    close(fd);
                    return 0;
                }
            }
            continue;
        }
        if (k < 8 || (unsigned char)buf[0] != 0) continue;
        uint16_t rs2 = (uint16_t)((unsigned char)buf[6] << 8 | (unsigned char)buf[7]);
        if (rs2 != seq) continue;
        r->from = from.sin_addr.s_addr;
        r->type = 0;
        r->code = 0;
        r->ttl = 64;
        r->rtt_us = (uint32_t)(os::micros() - t0);
        r->bytes = (size_t)k;
        r->seq = seq;
        close(fd);
        return 0;
    }
}

int tls_trust_roots(mbedtls_ssl_config *conf)
{
    static mbedtls_x509_crt *roots = nullptr;
    if (!roots) {
        roots = new mbedtls_x509_crt;
        mbedtls_x509_crt_init(roots);
        mbedtls_x509_crt_parse_file(roots, "/etc/ssl/certs/ca-certificates.crt");
    }
    mbedtls_ssl_conf_ca_chain(conf, roots, nullptr);
    return 0;
}

void fake_start();
void start() { register_files(); fake_start(); nm::start(); }

}  // namespace net
