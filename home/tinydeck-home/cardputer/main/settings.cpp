// Settings: Wi-Fi, display, sound, clock, theme, about.
#include "menu.h"
#include "net.h"
#include "weather.h"
#include "lcd.h"
#include "hw.h"
#include "esp_system.h"
#include "esp_chip_info.h"
#include "esp_partition.h"
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include "esp_sntp.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include <time.h>

namespace {

std::string onoff(bool v) { return v ? "\x01" : "\x02"; }
std::string pct(int v) { return std::to_string(v) + "%"; }

std::string tz_name(int m)
{
    char b[16];
    snprintf(b, sizeof b, "UTC%c%d:%02d", m < 0 ? '-' : '+', abs(m) / 60, abs(m) % 60);
    return b;
}

// ---- Wi-Fi: what's around (pick one to join), and what's saved
class WifiPage : public MenuPage {
public:
    WifiPage() : MenuPage("Wi-Fi", I_WIFI, APPS[A_SETTINGS].accent) { net::scan_start(); rebuild(); on_tick = [this] { if (was_scanning_ && !net::scanning()) rebuild(); was_scanning_ = net::scanning(); }; }
    void rebuild()
    {
        int keep = sel_;
        items.clear();
        items.push_back({"Status", [] {
                             if (g_st.wifi == 2) return std::string(g_st.ip);
                             return std::string(g_st.wifi == 1 ? "connecting..." : "not connected");
                         }, nullptr, nullptr, 0});
        if (g_st.wifi) items.push_back({"Disconnect", nullptr, nullptr, [] { net::disconnect(); toast(0, "Disconnected"); }, 0});
        items.push_back({"Auto-connect at start", [] { return onoff(g_prefs.wifi_auto); }, [](int) { g_prefs.wifi_auto ^= 1; prefs_save(); }, nullptr, 0});
        items.push_back({net::scanning() ? "NETWORKS (scanning...)" : "NETWORKS", nullptr, nullptr, nullptr, MI_HEADER});
        auto aps = net::aps();
        int shown = 0;
        for (auto &a : aps) {
            if (!a.ssid[0] || shown >= 12) continue;
            bool dup = false;
            for (auto &it : items) if (it.label == a.ssid) dup = true;
            if (dup) continue;
            shown++;
            std::string name = a.ssid, pass_needed = a.auth != AU_OPEN ? "1" : "";
            int rssi = a.rssi;
            int auth = a.auth;
            items.push_back({name, [rssi, auth] { return std::string(auth == AU_OPEN ? "open " : "") + std::to_string(rssi) + " dBm"; }, nullptr,
                             [name, auth] {
                                 if (auth == AU_OPEN) { net::connect(name.c_str(), "", true); toast(0, "Connecting..."); return; }
                                 nav::push(new TextInputPage(name.c_str(), "Password", "", true, [name](const std::string &p) {
                                     net::connect(name.c_str(), p.c_str(), true);
                                     toast(0, "Connecting...");
                                 }));
                             }, 0});
        }
        if (!shown) items.push_back({net::scanning() ? "looking..." : "none found", nullptr, nullptr, nullptr, MI_DISABLED});
        items.push_back({"Scan again", nullptr, nullptr, [this] { net::scan_start(); rebuild(); }, 0});
        items.push_back({"Hidden network...", nullptr, nullptr, [] {
                             nav::push(new TextInputPage("Hidden network", "Its name (SSID)", "", false, [](const std::string &ssid) {
                                 nav::push(new TextInputPage(ssid.c_str(), "Password", "", true, [ssid](const std::string &p) { net::connect(ssid.c_str(), p.c_str(), true); }));
                             }));
                         }, 0});
        auto sv = net::saved();
        if (!sv.empty()) items.push_back({"SAVED (Enter forgets)", nullptr, nullptr, nullptr, MI_HEADER});
        for (auto &s : sv) items.push_back({s, [] { return std::string(""); }, nullptr, [this, s] { net::forget(s.c_str()); toast(0, "Forgotten"); rebuild(); }, 0});
        sel_ = keep < (int)items.size() ? keep : 0;
        while (items[sel_].flags & MI_HEADER) sel_++;
    }
    bool was_scanning_ = true;
};

class Settings : public MenuPage {
public:
    Settings() : MenuPage("Settings", I_GEAR, APPS[A_SETTINGS].accent)
    {
        items.push_back({"CONNECTIONS", nullptr, nullptr, nullptr, MI_HEADER});
        items.push_back({"Wi-Fi", [] { return g_st.wifi == 2 ? std::string(g_st.ssid) : std::string("off"); }, nullptr, [] { nav::push(new WifiPage()); }, 0});
        items.push_back({"WEATHER", nullptr, nullptr, nullptr, MI_HEADER});
        items.push_back({"City", [] { return weather::city()[0] ? std::string(weather::city()) : std::string("not set"); }, nullptr, [] {
                             nav::push(new TextInputPage("Weather", "City or town", weather::city(), false, [](const std::string &c) {
                                 if (c.empty()) { weather::clear(); toast(0, "Weather off"); return; }
                                 weather::set_city(c.c_str());
                                 toast(0, "Looking it up...");
                             }));
                         }, 0});
        items.push_back({"Units", [] { return std::string(weather::fahrenheit() ? "Fahrenheit" : "Celsius"); }, [](int) { weather::set_fahrenheit(!weather::fahrenheit()); }, nullptr, 0});
        items.push_back({"DISPLAY", nullptr, nullptr, nullptr, MI_HEADER});
        items.push_back({"Cardputer brightness", [] { return pct(g_prefs.bright_cp); }, [](int d) { step(g_prefs.bright_cp, d * 10, 10, 100); lcd::brightness(g_prefs.bright_cp); }, nullptr, 0});
        items.push_back({"CYD brightness", [] { return pct(g_prefs.bright_cyd); }, [](int d) { step(g_prefs.bright_cyd, d * 10, 10, 100); g_st.brightness_cyd = g_prefs.bright_cyd; }, nullptr, 0});
        items.push_back({"Theme colour", [] { return std::string(th::ACCENT_NAMES[g_prefs.accent % 6]); }, [](int d) { g_prefs.accent = (uint8_t)((g_prefs.accent + 6 + d) % 6); g_st.accent = g_prefs.accent; }, nullptr, 0});
        items.push_back({"SOUND", nullptr, nullptr, nullptr, MI_HEADER});
        items.push_back({"Volume", [] { return pct(g_prefs.volume); }, [](int d) { step(g_prefs.volume, d * 10, 0, 100); sound::beep(880, 0.08f); }, nullptr, 0});
        items.push_back({"Key clicks", [] { return onoff(g_prefs.click); }, [](int) { g_prefs.click ^= 1; }, nullptr, 0});
        items.push_back({"CLOCK", nullptr, nullptr, nullptr, MI_HEADER});
        items.push_back({"Time", [] {
                             if (!g_st.epoch) return std::string(g_st.wifi == 2 ? "syncing..." : "needs Wi-Fi");
                             time_t t = g_st.epoch;
                             struct tm tm;
                             gmtime_r(&t, &tm);
                             char b[24];
                             snprintf(b, sizeof b, "%02d:%02d %02d/%02d", tm.tm_hour, tm.tm_min, tm.tm_mday, tm.tm_mon + 1);
                             return std::string(b);
                         }, nullptr, [] { if (g_st.wifi == 2) { esp_sntp_restart(); toast(0, "Syncing the clock..."); } else toast(2, "Connect to Wi-Fi first"); }, 0});
        items.push_back({"Time zone", [] { return tz_name(g_prefs.tz_min); }, [](int d) { g_prefs.tz_min = (int16_t)(g_prefs.tz_min + d * 30); if (g_prefs.tz_min > 840) g_prefs.tz_min = -720; if (g_prefs.tz_min < -720) g_prefs.tz_min = 840; sys::sample(); }, nullptr, 0});
        items.push_back({"Summer time (+1 h)", [] { return onoff(g_prefs.dst); }, [](int) { g_prefs.dst ^= 1; sys::sample(); }, nullptr, 0});
        items.push_back({"BATTERY", nullptr, nullptr, nullptr, MI_HEADER});
        items.push_back({"Charge", [] {
                             char b[32];
                             const int p = hw::battery_pct();
                             const float v = hw::battery_volts();
                             if (p < 0) return std::string("not measured");
                             if (hw::battery_charging()) snprintf(b, sizeof b, "charging  %.2f V", v);
                             else snprintf(b, sizeof b, "%d%%  %.2f V", p, v);
                             return std::string(b);
                         }, nullptr, nullptr, 0});
        items.push_back({"Calibrate as full", nullptr, nullptr, [] {
                             switch (hw::battery_calibrate_full()) {
                                 case 0: toast(0, "Calibrated: this is 100%"); break;
                                 case 1: toast(0, "Unplug USB first"); break;
                                 default: toast(0, "Charge it to full first"); break;
                             }
                         }, 0});
        items.push_back({"Correction", [] {
                             const float g = hw::battery_gain();
                             if (g > 0.9995f && g < 1.0005f) return std::string("none");
                             char b[16];
                             snprintf(b, sizeof b, "%+.1f%%", (g - 1) * 100);
                             return std::string(b);
                         }, nullptr, [] { hw::battery_reset_cal(); toast(0, "Calibration cleared"); }, 0});
        items.push_back({"SYSTEM", nullptr, nullptr, nullptr, MI_HEADER});
        items.push_back({"Installed firmwares", nullptr, nullptr, [] { nav::push(new TextPage("Installed", installed(), I_GEAR)); }, 0});
        items.push_back({"About this TinyDeck", nullptr, nullptr, [] { nav::push(new TextPage("About", about(), I_GEAR)); }, 0});
        items.push_back({"Restart", nullptr, nullptr, [] { prefs_save(); esp_restart(); }, 0});
        items.push_back({"Reset settings", nullptr, nullptr, [] {
                             Prefs keep_tz = g_prefs;
                             prefs_load();
                             memset(&g_prefs, 0, sizeof g_prefs);
                             prefs_load();
                             g_prefs.tz_min = keep_tz.tz_min;
                             prefs_save();
                             apply_prefs();
                             toast(1, "Settings reset");
                         }, MI_DANGER});
    }
    void leave() override { prefs_save(); }
    static void step(uint8_t &v, int d, int lo, int hi) { int x = v + d; v = (uint8_t)(x < lo ? lo : x > hi ? hi : x); }

    static std::string installed()
    {
        // the app slots: what each holds (the apps themselves live on the SD card)
        std::string s = "#App slots in this TinyDeck's flash\n";
        const char *const SLOTS[3] = {"maps", "notes", "sd"};
        for (const char *sl : SLOTS) {
            const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, sl);
            if (!p) continue;
            esp_app_desc_t d;
            char b[80];
            bool have = esp_ota_get_partition_description(p, &d) == ESP_OK;
            snprintf(b, sizeof b, "%-6s %4d KB  %s\n", sl, (int)(p->size / 1024), have ? d.project_name : "empty");
            s += b;
        }
        s += "\nThe apps are on the SD card\n(/tinydeck/apps). Hold G0 for 2 s\nin any of them to come back here.\n";
        return s;
    }
    static std::string about()
    {
        esp_chip_info_t ci;
        esp_chip_info(&ci);
        const esp_app_desc_t *d = esp_app_get_description();
        uint8_t mac[6];
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        char b[512];
        snprintf(b, sizeof b,
                 "#TinyDeck Home %s\n"
                 "built %s %s, ESP-IDF %s\n"
                 "#Cardputer ADV\n"
                 "ESP32-S3, 2 cores, rev %d.%d\n"
                 "RAM free %u KB (lowest %u KB)\n"
                 "Wi-Fi MAC %02X:%02X:%02X:%02X:%02X:%02X\n"
                 "#CYD (ESP32-2432S028)\n"
                 "%s\n"
                 "RAM free %u KB, %d fps\n",
                 d->version, d->date, d->time, d->idf_ver, ci.revision / 100, ci.revision % 100, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                 (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024), mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                 g_st.link_ok ? "connected" : "not connected", (unsigned)(g_st.cyd.heap / 1024), g_st.cyd.fps);
        return b;
    }
};
}  // namespace

Page *make_settings() { return new Settings(); }
