// What a captured packet says, layer by layer: Ethernet and 802.11 up to DNS, DHCP, TLS and HTTP. tcpdump and the
// Packets app both read packets through this.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

namespace pkt {

enum Link : uint8_t { ETHERNET = 1, WIFI = 105, WIFI_RADIOTAP = 127 };   // pcap's numbers

enum Kind : uint8_t { K_OTHER, K_ARP, K_ICMP, K_TCP, K_UDP, K_DNS, K_DHCP, K_HTTP, K_TLS, K_WIFI_MGMT, K_WIFI_DATA, K_WIFI_CTRL, K_EAPOL, K_BAD };

struct Field { int depth; std::string name, value; int off, len; };

struct Info {
    Kind kind = K_OTHER;
    std::string src, dst;            // names for a list: addresses, or hardware addresses where there are none
    std::string proto, info;         // "DNS", "Standard query A example.org"
    uint8_t smac[6] = {}, dmac[6] = {}, bssid[6] = {};
    uint16_t ether = 0;
    uint8_t ipver = 0, ipproto = 0;
    uint32_t sip = 0, dip = 0;       // network byte order
    uint16_t sport = 0, dport = 0;
    uint8_t tflags = 0;
    int data_off = -1, data_len = 0; // the application's bytes
    std::string ssid;
    uint8_t wifi_ch = 0;             // the channel a beacon says it's on; it's often heard from the next ones too
    bool beacon = false, encrypted = false;
};
// f: the tree of fields for reading one packet (nullptr when only the line is wanted)
void dissect(Link link, const uint8_t *p, size_t cap, size_t len, Info *out, std::vector<Field> *f = nullptr);

// tcpdump's filter language, the part people use: host, net, port, portrange, src/dst, ether host, tcp udp icmp arp ip
// ip6 dns dhcp http tls beacon broadcast multicast, less/greater N, and/or/not, ( ).
struct Filter {
    bool compile(const std::string &text, std::string *err);
    bool match(const Info &i, size_t len) const;
    bool empty() const { return prog_.empty(); }
private:
    struct Op { uint8_t op, dir; uint32_t a, b; uint8_t mac[6]; };
    std::vector<Op> prog_;           // postfix
    friend struct FilterParser;
};

std::string hexdump(const uint8_t *p, size_t n, int per = 16);
const char *service_name(int port, bool udp = false);     // "http", nullptr
std::string vendor(const uint8_t *mac);                   // "Espressif", "" when it isn't known
bool made_up_mac(const uint8_t *mac);                     // a random one, as phones use

}  // namespace pkt
