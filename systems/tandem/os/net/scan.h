// The network scanner behind `nmap` and the Network app: who is on the network, which ports answer, and what answers.
// Written for this system; it borrows nmap's habits and command line, not its code or data.
#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <vector>
#include <stdint.h>

namespace scan {

enum PortState : uint8_t { OPEN, CLOSED, FILTERED, OPEN_FILTERED };
struct Port { uint16_t port; bool udp; PortState state; std::string service, version; };
enum Kind : uint8_t { D_UNKNOWN, D_ROUTER, D_COMPUTER, D_PHONE, D_PRINTER, D_TV, D_CAMERA, D_THING, D_SELF };
struct Host {
    uint32_t ip = 0;                 // network byte order
    bool up = false, has_mac = false, gateway = false, self = false;
    std::string how, name;           // how: "arp-response", "echo-reply", "syn-ack"
    uint8_t mac[6] = {};
    std::string vendor;
    int ttl = 0;
    uint32_t rtt_us = 0;
    std::vector<Port> ports;         // what isn't simply closed (or silent)
    int closed = 0, filtered = 0;
    std::string os;                  // a guess, and says so
    Kind kind = D_UNKNOWN;
};
struct Options {
    std::vector<std::pair<uint32_t, uint32_t>> targets;   // first address (host order), how many
    std::vector<uint16_t> ports;                          // empty: the usual ones
    bool ping_only = false, no_ping = false, syn = false, udp = false, versions = false, os = false, names = true;
    int parallel = 0, timeout_ms = 0;                     // 0: to suit
};
struct Progress { int done, total; std::string what; };
struct Job {
    std::atomic<bool> stop{false};
    std::function<void(const Host &)> host;               // each time something is learned about it
    std::function<void(const Progress &)> progress;
    int run(const Options &o);                            // 0 or -errno; from a process's own thread
private:
    bool halted();
    void find(const Options &o, std::vector<Host> &v);
    void tcp(const Options &o, Host &h);
    int syn(const Options &o, Host &h);
    void udp(const Options &o, Host &h);
    void look(Host &h, Port &p);
};
// "192.168.1.0/24", "10.0.0.5-20", "printer.local", "10.0.0.*"
bool parse_target(const std::string &s, std::pair<uint32_t, uint32_t> *t, std::string *err);
bool parse_ports(const std::string &s, std::vector<uint16_t> *v);     // "22,80,8000-8100", "-"
const std::vector<uint16_t> &common_ports(int n);                    // 20, 100 or everything usual
bool local_net(std::pair<uint32_t, uint32_t> *t, std::string *text); // the network we're on
std::string guess_os(const Host &h);
Kind guess_kind(const Host &h);
const char *kind_name(Kind k);
}
