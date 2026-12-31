// The Wi-Fi manager: connect once, anywhere, and every app and command is online from then on. It remembers networks
// (/etc/NetworkManager/system-connections, as Linux does), joins the strongest known one at start, and comes back
// after a drop. Settings, nmcli and the panel all go through here.
#pragma once
#include "net.h"

namespace nm {
enum State : uint8_t { OFF, IDLE, SEARCHING, JOINING, ONLINE };
struct Status { State state = OFF; std::string ssid, why; uint32_t since = 0; };   // why: the last failure, in words
Status status();
struct Saved { std::string ssid, psk; bool autoconnect = true; };
std::vector<Saved> saved();
bool find(const std::string &ssid, Saved *s);
void save(const Saved &s);
void forget(const std::string &ssid);

void join(const std::string &ssid, const std::string &pass);           // in the background; saved when it works
int join_wait(const std::string &ssid, const std::string &pass, std::string *why);   // the same, and wait (nmcli)
void leave();                                                          // and stay off it until asked or restarted
void enable(bool on);
void search();                                                         // in the background; results() soon
struct Seen { net::Ap ap; bool known, current; };
std::vector<Seen> results(uint32_t *at = nullptr);                     // one row per name, the strongest
std::vector<net::Ap> all_aps();                                        // every one of them
void start();                                                          // its thread; from net::start
int need_admin(const char *what);                                      // 0 when the calling process may change this
}
