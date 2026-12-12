// The tools built into TinyDeck Home (a fixed table), and the home screen's list: those tools and every app
// on the SD card (home_list(), filled at run time: the Cardputer scans the card and sends the CYD the list).
// Since 2026-12-11 the firmwares (Flight, Groove, SnakeByte) are SD apps too; the flash keeps Home, a slot
// each for Maps and Notes, and one for whichever other app runs.
#pragma once
#include <stdint.h>
#include "theme.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

enum AppId : uint8_t {
    // tools built into TinyDeck Home
    A_WIFI, A_BLE, A_IR, A_SSH, A_LEVEL, A_FILES, A_SYSMON, A_SETTINGS,
    A_COUNT
};

enum AppKind : uint8_t { K_FIRMWARE, K_TOOL };
enum Category : uint8_t { CAT_APPS, CAT_TOOLS, CAT_SECURITY, CAT_SYSTEM, CAT_MORE };
constexpr const char *CATEGORY_NAMES[5] = {"APPS", "TOOLS", "SECURITY", "SYSTEM", "MORE APPS"};

enum IconId : uint8_t { I_PLANE, I_GROOVE, I_CAR, I_MOON, I_CODE, I_SNAKE, I_TERM, I_WIFI, I_BT, I_IR, I_SSH, I_LEVEL, I_CHART, I_GEAR, I_SD, I_FOLDER, I_DOC, I_CHIP, I_MAP, I_NOTE, I_BOOK, I_CHAT, I_PAD, I_GRID, I_COUNT };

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
    {A_FILES, K_TOOL, CAT_SYSTEM, I_FOLDER, "Files", "SD card and flash", "",
     th::c565(10, 132, 255), nullptr, nullptr},
    {A_SYSMON, K_TOOL, CAT_SYSTEM, I_CHART, "System", "Both chips, live", "",
     th::c565(100, 210, 255), nullptr, nullptr},
    {A_SETTINGS, K_TOOL, CAT_SYSTEM, I_GEAR, "Settings", "Wi-Fi, display, sound", "",
     th::c565(142, 142, 147), nullptr, nullptr},
};

// ---------------------------------------------------------------- the home screen's list
// A row: a tool (tool = its AppId) or an SD app (tool = HOME_SD, sd = its place in the Cardputer's scan).
constexpr uint8_t HOME_SD = 0xFF;
constexpr uint8_t LAUNCH_SD = 0xFE;
constexpr uint8_t HOME_MORE = 0xFD;   // the home screen's "More Apps": the second carousel   // L_LAUNCH: the SD app just sent (the CYD boots the slot holding its half)
constexpr int HOME_MAX = 48;
struct HomeApp {
    char name[20];
    char tagline[34];
    uint8_t icon, cat, tool, sd;
    uint16_t accent;
};
struct HomeList { int n = 0; int gen = 0; HomeApp a[HOME_MAX]; };   // gen: goes up each time the list changes
inline HomeList &home_list() { static HomeList l; return l; }
inline const HomeApp &home_app(int i) { HomeList &l = home_list(); return l.a[i < 0 ? 0 : i >= l.n ? (l.n ? l.n - 1 : 0) : i]; }
inline HomeApp home_tool(int id)
{
    HomeApp h = {};
    snprintf(h.name, sizeof h.name, "%s", APPS[id].name);
    snprintf(h.tagline, sizeof h.tagline, "%s", APPS[id].tagline);
    h.icon = APPS[id].icon, h.cat = APPS[id].cat, h.tool = (uint8_t)id, h.sd = 0, h.accent = APPS[id].accent;
    return h;
}
// just the tools (what the CYD shows until the Cardputer sends the whole list)
inline void home_list_tools()
{
    HomeList &l = home_list();
    l.n = 0;
    for (int i = 0; i < A_COUNT && l.n < HOME_MAX; i++) l.a[l.n++] = home_tool(i);
}

// an SD app's look when its info.txt doesn't say (icon=, accent=): what the known ones are
inline uint8_t icon_named(const char *s)
{
    static const struct { const char *name; uint8_t icon; } N[] = {
        {"plane", I_PLANE}, {"grid", I_GRID}, {"groove", I_GROOVE}, {"music", I_GROOVE}, {"car", I_CAR}, {"moon", I_MOON}, {"code", I_CODE},
        {"snake", I_SNAKE}, {"term", I_TERM}, {"terminal", I_TERM}, {"wifi", I_WIFI}, {"chart", I_CHART}, {"gear", I_GEAR},
        {"sd", I_SD}, {"folder", I_FOLDER}, {"doc", I_DOC}, {"chip", I_CHIP}, {"map", I_MAP}, {"note", I_NOTE},
        {"book", I_BOOK}, {"chat", I_CHAT}, {"game", I_PAD}, {"pad", I_PAD},
    };
    for (auto &x : N) if (!strcasecmp(s, x.name)) return x.icon;
    return 0xFF;
}
struct KnownApp { const char *dir; uint8_t icon; uint16_t accent; };
inline const KnownApp *known_app(const char *dir)
{
    static const KnownApp K[] = {
        {"Maps", I_MAP, th::c565(52, 199, 89)}, {"Notes", I_NOTE, th::c565(255, 204, 0)}, {"Flight", I_PLANE, th::c565(10, 132, 255)},
        {"Groove", I_GROOVE, th::c565(255, 55, 95)}, {"SnakeByte", I_SNAKE, th::c565(48, 209, 88)}, {"Wiki", I_BOOK, th::c565(142, 142, 147)},
        {"Academy", I_BOOK, th::c565(255, 149, 0)}, {"MicroKnowledge", I_BOOK, th::c565(90, 200, 250)}, {"MicroAI", I_CHAT, th::c565(191, 90, 242)},
        {"Rally", I_CAR, th::c565(255, 69, 58)}, {"Curbside", I_CAR, th::c565(255, 159, 10)}, {"Suncoast", I_CAR, th::c565(255, 179, 64)},
        {"Umbra", I_MOON, th::c565(94, 92, 230)}, {"Code", I_CODE, th::c565(100, 210, 255)}, {"dark116", I_TERM, th::c565(152, 152, 157)},
        {"GBDuo2", I_PAD, th::c565(142, 126, 230)}, {"Writer", I_DOC, th::c565(0, 122, 255)}, {"Etsy", I_CHART, th::c565(255, 112, 67)},
    };
    for (auto &k : K) if (!strcasecmp(dir, k.dir)) return &k;
    return nullptr;
}

