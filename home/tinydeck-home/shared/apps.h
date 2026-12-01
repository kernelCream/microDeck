// Everything on the home screen: the firmwares it can switch to, and the tools built into it.
#pragma once
#include <stdint.h>
#include "theme.h"

enum AppId : uint8_t {
    // firmwares (each one a whole OS on both chips)
    A_FLIGHT, A_GROOVE, A_SNAKEBYTE, A_SDAPPS,
    // tools built into TinyDeck Home
    A_WIFI, A_BLE, A_IR, A_SSH, A_LEVEL, A_SYSMON, A_SETTINGS,
    A_COUNT
};

enum AppKind : uint8_t { K_FIRMWARE, K_TOOL };
enum Category : uint8_t { CAT_APPS, CAT_TOOLS, CAT_SECURITY, CAT_SYSTEM };
constexpr const char *CATEGORY_NAMES[4] = {"APPS", "TOOLS", "SECURITY", "SYSTEM"};

enum IconId : uint8_t { I_PLANE, I_GROOVE, I_CAR, I_MOON, I_CODE, I_SNAKE, I_TERM, I_WIFI, I_BT, I_IR, I_SSH, I_LEVEL, I_CHART, I_GEAR, I_SD };

struct AppInfo {
    AppId id;
    AppKind kind;
    Category cat;
    IconId icon;
    const char *name;
    const char *tagline;      // a line under the name
    const char *about;        // (no longer shown: the menu keeps to names)
    uint16_t accent;
    const char *cp_slot;      // the Cardputer partition it lives in (firmwares)
    const char *cyd_slot;     // the CYD partition it runs there ("sd": its CYD half comes from the SD card,
                              // /tinydeck/cyd/<cyd_file(id)>.bin, as GBDuo 2 took the CYD's other slots)
    uint8_t mode;             // for a slot that holds more than one thing: which one (saved as "tdk"/"mode")
};

constexpr AppInfo APPS[A_COUNT] = {
    {A_FLIGHT, K_FIRMWARE, CAT_APPS, I_PLANE, "Flight", "Cessna 172 simulator", "",
     th::c565(10, 132, 255), "flight", "sd"},
    {A_GROOVE, K_FIRMWARE, CAT_APPS, I_GROOVE, "Groove", "Groovebox + Beat Quest", "",
     th::c565(255, 55, 95), "groove", "sd"},
    {A_SNAKEBYTE, K_FIRMWARE, CAT_APPS, I_SNAKE, "SnakeByte", "Learn Python", "",
     th::c565(48, 209, 88), "snakebyte", "sd"},
    {A_SDAPPS, K_TOOL, CAT_APPS, I_SD, "SD Apps", "More apps from the card", "",
     th::c565(255, 179, 0), "sd", "sd", 0},
    {A_WIFI, K_TOOL, CAT_SECURITY, I_WIFI, "Wi-Fi Lab", "Scan, monitor, detect", "",
     th::c565(64, 200, 224), nullptr, nullptr},
    {A_BLE, K_TOOL, CAT_SECURITY, I_BT, "Bluetooth", "Devices and trackers", "",
     th::c565(94, 92, 230), nullptr, nullptr},
    {A_IR, K_TOOL, CAT_TOOLS, I_IR, "IR Remote", "TVs, projectors, more", "",
     th::c565(255, 69, 58), nullptr, nullptr},
    {A_SSH, K_TOOL, CAT_TOOLS, I_SSH, "SSH", "Secure shell client", "",
     th::c565(191, 90, 242), nullptr, nullptr},
    {A_LEVEL, K_TOOL, CAT_TOOLS, I_LEVEL, "Level", "Spirit level", "",
     th::c565(255, 159, 10), nullptr, nullptr},
    {A_SYSMON, K_TOOL, CAT_SYSTEM, I_CHART, "System", "Both chips, live", "",
     th::c565(100, 210, 255), nullptr, nullptr},
    {A_SETTINGS, K_TOOL, CAT_SYSTEM, I_GEAR, "Settings", "Wi-Fi, display, sound", "",
     th::c565(142, 142, 147), nullptr, nullptr},
};
