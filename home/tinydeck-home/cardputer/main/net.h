// Wi-Fi on the Cardputer: the connection (saved networks, the clock from the network), scans, and
// the packet monitor; plus what the CYD's radios report. The data the Wi-Fi Lab and Bluetooth
// pages show lives here.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>
#include "model.h"
#include "app.h"

namespace net {
void start();                          // Wi-Fi up; connects to a saved network if the setting says so
void connect(const char *ssid, const char *pass, bool save);
void disconnect();
void forget(const char *ssid);
std::vector<std::string> saved();
bool connected();

// scanning (both chips: the CYD scans too and its finds are merged in)
void scan_start();
bool scanning();
std::vector<WifiAp> aps();             // strongest first; AP_TWIN marks a suspicious duplicate

// the packet monitor: this chip hops channels lo..hi, the CYD the rest
void monitor_start(int lo, int hi);
void monitor_stop();
bool monitoring();
ChanStats chan(int ch);                // the last full second on channel ch (1..13)
int chan_history(int ch, uint16_t *out, int n);   // packets per second, oldest first

struct Alert { uint32_t t; uint8_t kind, ch; int8_t rssi; uint8_t bssid[6]; char text[48]; };
enum { AL_DEAUTH, AL_TWIN, AL_OPEN_TWIN, AL_BLE_SPAM, AL_TRACKER };
std::vector<Alert> alerts();
void alert(uint8_t kind, uint8_t ch, int8_t rssi, const uint8_t *bssid, const char *text);

// Bluetooth devices (BLE from this chip, Classic from the CYD)
std::vector<BleDev> ble_devs();
void ble_put(const BleDev &d);         // from the BLE scanner
void ble_clear();

void from_cyd(const lnk::In &m);      // its scans, channel counts, Classic devices
const char *auth_name(int a);
}
