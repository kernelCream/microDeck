// What the screens show, as plain data (both chips, and the PC preview, fill these in).
#pragma once
#include <stdint.h>

struct ChipInfo {          // one ESP32's vital signs
    uint8_t cpu[2];        // load per core, %
    uint32_t heap, heap_min;
    int16_t temp_c10;      // internal temperature, 0.1 C (-1000: none)
    uint32_t uptime_s;
    uint16_t fps;          // the CYD's frames a second (0 on the Cardputer)
};

// the weather where you are (Settings > Weather), fetched by the Cardputer from Open-Meteo
enum : uint8_t { WX_UNSET, WX_LOADING, WX_OK, WX_ERROR };
struct Weather {
    uint8_t state;         // WX_
    uint8_t code;          // WMO weather code
    uint8_t is_day, fahrenheit;
    int16_t t10, hi10, lo10;   // 0.1 C
    char city[20];
};

struct Status {
    uint32_t epoch;        // local time, seconds (0: not set)
    int8_t battery;        // %, -1 unknown
    uint8_t charging;
    uint8_t wifi;          // 0 off, 1 connecting, 2 connected
    int8_t rssi;
    char ssid[33];
    char ip[16];
    uint8_t accent;        // th::ACCENTS index
    uint8_t brightness_cyd, volume;
    ChipInfo cp, cyd;
    uint8_t link_ok;       // the other chip answers
    Weather wx;
};

// ---- Wi-Fi Lab
enum Auth : uint8_t { AU_OPEN, AU_WEP, AU_WPA, AU_WPA2, AU_WPA3, AU_WPA2E, AU_OTHER };
struct WifiAp {
    char ssid[33];
    uint8_t bssid[6];
    uint8_t ch;
    int8_t rssi;
    uint8_t auth;
    uint8_t flags;         // AP_TWIN: same name, different radio or security; AP_HIDDEN; AP_CYD: found by the CYD
};
enum { AP_TWIN = 1, AP_HIDDEN = 2, AP_CYD = 4, AP_MINE = 8 };

struct ChanStats {         // one second on one channel
    uint16_t mgmt, data, ctrl, deauth, beacon, probe;
    int8_t rssi_max;
};

// ---- Bluetooth
enum BleKind : uint8_t { BK_UNKNOWN, BK_APPLE, BK_MICROSOFT, BK_SAMSUNG, BK_GOOGLE, BK_AIRTAG, BK_TILE, BK_SMARTTAG, BK_CHIPOLO, BK_AUDIO, BK_WATCH, BK_CLASSIC };
struct BleDev {
    uint8_t addr[6];
    int8_t rssi, rssi_avg;
    uint8_t kind;
    uint8_t flags;         // BD_TRACKER, BD_RANDOM, BD_CLASSIC, BD_FOLLOWING (seen for a long time while you moved)
    uint16_t seen_s;       // seconds since first seen
    char name[20];
};
enum { BD_TRACKER = 1, BD_RANDOM = 2, BD_CLASSIC = 4, BD_FOLLOWING = 8, BD_SPAM = 16 };
