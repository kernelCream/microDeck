// Networking facts and Wi-Fi control. The device implements this over ESP-IDF (esp_wifi + lwIP),
// the PC build over Linux. TCP/UDP themselves are plain BSD sockets on both.
#pragma once
#include <stdint.h>
#include <functional>
#include <string>
#include <vector>

struct mbedtls_ssl_config;

namespace net {

struct Iface {
    std::string name;          // "wlan0", "lo"
    bool up = false, running = false, loopback = false, wireless = false;
    uint8_t mac[6] = {0};
    uint32_t ip = 0, mask = 0, gw = 0;   // network byte order
    int mtu = 1500;
    uint64_t rx_bytes = 0, tx_bytes = 0, rx_packets = 0, tx_packets = 0, rx_errors = 0, tx_errors = 0, rx_dropped = 0;
    std::vector<std::string> ipv6;       // "fe80::.../64"
    bool dhcp = false;
};
std::vector<Iface> ifaces();
int set_iface_up(const std::string &name, bool up);
int set_static_ip(const std::string &name, uint32_t ip, uint32_t mask, uint32_t gw);   // 0 ip = back to DHCP

std::vector<uint32_t> dns_servers();
int set_dns(const std::vector<uint32_t> &servers);

struct Arp { uint32_t ip; uint8_t mac[6]; std::string dev; bool permanent; };
std::vector<Arp> arp_table();

struct Sock { std::string proto; uint32_t lip; int lport; uint32_t rip; int rport; std::string state; int rxq = 0, txq = 0; };
std::vector<Sock> sockets();

// Wi-Fi
struct Ap { std::string ssid; uint8_t bssid[6]; int rssi; int channel; std::string security; bool hidden = false; };
int wifi_scan(std::vector<Ap> *out, int timeout_ms = 6000);
int wifi_connect(const std::string &ssid, const std::string &pass, int timeout_ms, std::string *why);
int wifi_disconnect();
struct WifiStatus { bool enabled = false, connected = false; std::string ssid; uint8_t bssid[6] = {0}; int rssi = 0, channel = 0; std::string security; int tx_power_dbm = 0; std::string country; std::string mode = "station"; };
WifiStatus wifi_status();
int wifi_enable(bool on);
int wifi_set_power(int dbm);

// ICMP echo (ping, traceroute). ttl 0 = default. Returns 0 and fills r on a reply (echo reply,
// time exceeded or unreachable), -ETIMEDOUT when nothing came back.
struct IcmpReply { uint32_t from; int type, code, ttl; uint32_t rtt_us; size_t bytes; uint16_t seq; };
int icmp_echo(uint32_t dst, uint16_t id, uint16_t seq, int ttl, size_t payload, int timeout_ms, IcmpReply *r);

// For the network tools: every Ethernet frame that comes and goes on wlan0 (nullptr stops it; called from the network
// thread, be quick), an ARP question, and a chance for the PC build to stand in a pretend network for a real address.
void tap(std::function<void(const uint8_t *frame, size_t n, bool out)> fn);
int arp_ask(uint32_t ip);
struct Dial { uint32_t ip; int port; };
Dial dial(uint32_t ip, int port);

// TLS trust: point the config at the system's root certificates.
int tls_trust_roots(mbedtls_ssl_config *conf);

// Time sync over NTP (started automatically once online).
bool time_synced();
int ntp_sync(const std::string &server, int timeout_ms, double *offset_s);

// Boot: start the stack, reconnect to saved networks (/etc/NetworkManager/system-connections).
void start();
std::string ntoa(uint32_t ip);   // network order -> "1.2.3.4"
bool aton(const std::string &s, uint32_t *ip);
std::string mac_str(const uint8_t *m);
int mask_bits(uint32_t mask);

}  // namespace net

std::string net_ip_list();   // hostname -I
