// Arduino's WiFi object, the part the CYD's radio code uses: station mode on/off, an asynchronous scan
// and its results. On the C5 a scan covers 2.4 and 5 GHz.
#pragma once
#include <stdint.h>
#include <string>
#include "esp_wifi.h"

enum WiFiMode_t { WIFI_OFF = 0, WIFI_STA = 1 };
#define WIFI_SCAN_RUNNING (-1)
#define WIFI_SCAN_FAILED (-2)

class WiFiClass {
public:
    bool mode(WiFiMode_t m);
    bool disconnect();
    int16_t scanNetworks(bool async = false, bool show_hidden = false);
    int16_t scanComplete();
    void scanDelete();
    std::string SSID(int i);
    const uint8_t *BSSID(int i);
    int32_t channel(int i);
    int32_t RSSI(int i);
    wifi_auth_mode_t encryptionType(int i);
};
extern WiFiClass WiFi;
