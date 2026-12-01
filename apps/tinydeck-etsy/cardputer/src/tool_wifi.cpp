// WiFi analyzer (receive-only): nearby networks, channel congestion with a
// best-channel pick, a signal tracker for finding an access point, and an
// optional CSV survey log on the SD card.
#include <SD.h>
#include <WiFi.h>
#include <algorithm>
#include <esp_wifi.h>
#include <vector>
#include "config.h"
#include "store.h"
#include "text.h"
#include "tool.h"

namespace tools {
using namespace ui;

struct Ap {
    uint8_t mac[6];
    String ssid;
    int8_t rssi;
    int8_t best;
    uint8_t ch;
    uint8_t enc;
    uint32_t seen;  // millis
};

enum WView { V_LIST, V_CHAN, V_TRACK };
static WView view = V_LIST;
static std::vector<Ap> aps;
static int wSel = 0, wTop = 0;
static bool scanning = false;
static uint32_t nextScan = 0;
static int sweeps = 0;

// tracker
static uint8_t trackMac[6];
static String trackSsid;
static uint8_t trackCh = 0;
static int8_t trackRssi = -127;
static uint32_t trackSeen = 0;
static int8_t histBuf[110];
static int histN = 0;
static bool geiger = false;
static uint32_t nextClick = 0;

// survey log
static bool logging = false;
static File logFile;
static std::vector<uint64_t> logged;  // sorted MACs already written
static String logName;

static const uint32_t AGE_OUT_MS = 45000;

static uint64_t macKey(const uint8_t* m) {
    uint64_t k = 0;
    for (int i = 0; i < 6; i++) k = (k << 8) | m[i];
    return k;
}

static String macStr(const uint8_t* m) {
    char b[18];
    snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
    return b;
}

static const char* encName(uint8_t e) {
    switch (e) {
        case WIFI_AUTH_OPEN: return "open";
        case WIFI_AUTH_WEP: return "WEP";
        case WIFI_AUTH_WPA_PSK: return "WPA";
        case WIFI_AUTH_WPA2_PSK: return "WPA2";
        case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/2";
        case WIFI_AUTH_WPA2_ENTERPRISE: return "ENT";
        case WIFI_AUTH_WPA3_PSK: return "WPA3";
        case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/3";
        default: return "?";
    }
}

static uint16_t sigColor(int r) { return r > -60 ? GREEN : r > -75 ? AMBER : RED; }

// ---------- survey log ----------

static String csvField(const String& s) {
    if (s.indexOf(',') < 0 && s.indexOf('"') < 0) return s;
    String q = s;
    q.replace("\"", "\"\"");
    return "\"" + q + "\"";
}

static void logStop() {
    if (logFile) logFile.close();
    logging = false;
}

static void logStart() {
    if (!store::hasSd() && !store::begin()) {
        flash("Insert a microSD card to log", RED);
        return;
    }
    if (!SD.exists("/wifi")) SD.mkdir("/wifi");
    char name[48];
    if (timeIsSet()) {
        time_t t = time(nullptr);
        struct tm tm;
        localtime_r(&t, &tm);
        strftime(name, sizeof name, "/wifi/survey-%Y%m%d-%H%M%S.csv", &tm);
    } else {
        snprintf(name, sizeof name, "/wifi/survey-%lu.csv", (unsigned long)millis());
    }
    logFile = SD.open(name, FILE_WRITE);
    if (!logFile) {
        flash("Couldn't create log file", RED);
        return;
    }
    logFile.println("MAC,SSID,AuthMode,FirstSeen,Channel,RSSI");
    logged.clear();
    logName = name;
    logging = true;
    flash("Logging to " + logName.substring(6), GREEN, 2500);
}

static void logAp(const Ap& a) {
    if (!logging) return;
    uint64_t k = macKey(a.mac);
    auto it = std::lower_bound(logged.begin(), logged.end(), k);
    if (it != logged.end() && *it == k) return;
    if (logged.size() >= 20000) return;
    logged.insert(it, k);
    String when = timeIsSet() ? fmtDateTime(time(nullptr)) : String(millis() / 1000) + "s";
    logFile.println(macStr(a.mac) + "," + csvField(a.ssid) + "," + encName(a.enc) + "," + when + "," + String(a.ch) +
                    "," + String(a.rssi));
}

// ---------- scanning ----------

static void startScan() {
    int16_t r;
    if (view == V_TRACK && trackCh) r = WiFi.scanNetworks(true, true, false, 90, trackCh);
    else r = WiFi.scanNetworks(true, true, false, 110);
    scanning = r == WIFI_SCAN_RUNNING || r >= 0;
    if (!scanning) nextScan = millis() + 600;  // busy (e.g. reconnecting): try again shortly
}

static void collect(int n) {
    uint32_t now = millis();
    for (int i = 0; i < n; i++) {
        uint8_t* m = WiFi.BSSID(i);
        if (!m) continue;
        int8_t rssi = WiFi.RSSI(i);
        if (view == V_TRACK && memcmp(m, trackMac, 6) == 0) {
            trackRssi = rssi;
            trackSeen = now;
            if (histN < (int)sizeof histBuf) histBuf[histN++] = rssi;
            else {
                memmove(histBuf, histBuf + 1, sizeof histBuf - 1);
                histBuf[sizeof histBuf - 1] = rssi;
            }
        }
        Ap* found = nullptr;
        for (auto& a : aps)
            if (memcmp(a.mac, m, 6) == 0) found = &a;
        if (!found) {
            if (aps.size() >= 80) continue;
            aps.push_back(Ap());
            found = &aps.back();
            memcpy(found->mac, m, 6);
            found->best = rssi;
        }
        found->ssid = WiFi.SSID(i);
        found->rssi = rssi;
        found->best = max(found->best, rssi);
        found->ch = WiFi.channel(i);
        found->enc = WiFi.encryptionType(i);
        found->seen = now;
        logAp(*found);
    }
    WiFi.scanDelete();
    if (view != V_TRACK) {
        aps.erase(std::remove_if(aps.begin(), aps.end(), [now](const Ap& a) { return now - a.seen > AGE_OUT_MS; }),
                  aps.end());
        sweeps++;
    }
    std::sort(aps.begin(), aps.end(), [](const Ap& a, const Ap& b) { return a.rssi > b.rssi; });
}

// ---------- best channel ----------

static int congestion(int ch) {
    int score = 0;
    for (auto& a : aps) {
        int d = abs((int)a.ch - ch);
        if (d > 4) continue;
        int strength = max(0, a.rssi + 100);  // 0..70
        score += strength * (5 - d);
    }
    return score;
}

static int bestChannel() {
    int best = 1, bestScore = INT32_MAX;
    for (int ch : {1, 6, 11}) {
        int s = congestion(ch);
        if (s < bestScore) {
            bestScore = s;
            best = ch;
        }
    }
    return best;
}

// ---------- tool ----------

static void wfEnter() {
    view = V_LIST;
    aps.clear();
    sweeps = 0;
    wSel = wTop = 0;
    scanning = false;
    nextScan = 0;
    if (WiFi.getMode() == WIFI_OFF) WiFi.mode(WIFI_STA);
    // Reconnect attempts make scans fail; stop them while offline (restarted on leave).
    if (WiFi.status() != WL_CONNECTED) WiFi.disconnect();
}

static void wfLeave() {
    if (scanning) esp_wifi_scan_stop();
    WiFi.scanDelete();
    scanning = false;
    logStop();
    aps.clear();
    aps.shrink_to_fit();
    if (cfg.hasWifi() && WiFi.status() != WL_CONNECTED) WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
}

static void startTrack(const Ap& a) {
    memcpy(trackMac, a.mac, 6);
    trackSsid = a.ssid;
    trackCh = a.ch;
    trackRssi = a.rssi;
    trackSeen = millis();
    histN = 0;
    view = V_TRACK;
    if (scanning) esp_wifi_scan_stop();
    WiFi.scanDelete();
    scanning = false;
    nextScan = 0;
}

static bool wfKey(const KeyEv& e) {
    char k = lower(e);
    if (k == 'l') {
        if (logging) {
            logStop();
            flash("Saved " + String(logged.size()) + " networks to " + logName.substring(6), GREEN, 3000);
        } else {
            logStart();
        }
        return true;
    }
    if (view == V_TRACK) {
        if (isBack(e)) {
            view = V_LIST;
            if (scanning) esp_wifi_scan_stop();
            WiFi.scanDelete();
            scanning = false;
            nextScan = 0;
        } else if (k == 's') {
            geiger = !geiger;
        }
        return true;
    }
    if (isBack(e)) return false;
    if (e.tab || isLeft(e) || isRight(e)) {
        view = view == V_LIST ? V_CHAN : V_LIST;
        return true;
    }
    if (view == V_LIST) {
        if (isUp(e) && wSel > 0) wSel--;
        else if (isDown(e) && wSel + 1 < (int)aps.size()) wSel++;
        else if (e.enter && wSel < (int)aps.size()) startTrack(aps[wSel]);
    }
    return true;
}

static bool wfTick() {
    uint32_t now = millis();
    if (scanning) {
        int16_t n = WiFi.scanComplete();
        if (n >= 0) {
            collect(n);
            scanning = false;
            nextScan = now + (view == V_TRACK ? 0 : 300);
            return true;
        } else if (n == WIFI_SCAN_FAILED) {
            scanning = false;
            nextScan = now + 600;
        }
    } else if ((int32_t)(now - nextScan) >= 0) {
        startScan();
    }
    if (view == V_TRACK && geiger && (int32_t)(now - nextClick) >= 0 && now - trackSeen < 5000) {
        int s = constrain(trackRssi + 100, 0, 70);  // 0 weak .. 70 strong
        beep(600 + s * 30, 12);
        nextClick = now + 1000 - s * 13;
    }
    static uint32_t lastDraw = 0;
    if (now - lastDraw > 250) {
        lastDraw = now;
        return true;
    }
    return false;
}

static void drawList(M5Canvas& c) {
    String hint = String(aps.size()) + " found";
    if (logging) hint = "LOG " + String(logged.size()) + "  " + hint;
    header(c, "WiFi", rgb(60, 200, 220), hint);
    if (aps.empty()) {
        drawCentered(sweeps ? "No networks in range" : "Scanning...", 56, UI_F_BOLD, DIM);
        footer(c, "Tab channels   L log to SD   Esc back");
        return;
    }
    const int rowH = 15, rows = (H - HEADER_H - 11) / rowH;
    wSel = constrain(wSel, 0, (int)aps.size() - 1);
    if (wSel < wTop) wTop = wSel;
    if (wSel >= wTop + rows) wTop = wSel - rows + 1;
    wTop = max(0, min(wTop, (int)aps.size() - rows));
    for (int r = 0; r < rows && wTop + r < (int)aps.size(); r++) {
        const Ap& a = aps[wTop + r];
        int y = HEADER_H + 1 + r * rowH;
        if (wTop + r == wSel) c.fillRect(0, y, W, rowH, SELBG);
        // signal bars
        int bars = a.rssi > -55 ? 4 : a.rssi > -67 ? 3 : a.rssi > -78 ? 2 : 1;
        for (int b = 0; b < 4; b++)
            c.fillRect(4 + b * 3, y + 11 - b * 3, 2, 2 + b * 3, b < bars ? sigColor(a.rssi) : PANEL);
        c.setFont(UI_F_SMALL);
        c.setTextDatum(top_right);
        String right = "ch" + String(a.ch) + " " + String(a.rssi) + " " + encName(a.enc);
        c.setTextColor(a.enc == WIFI_AUTH_OPEN ? AMBER : DIM);
        c.drawString(right, W - 5, y + 3);
        int rw = c.textWidth(right);
        c.setTextDatum(top_left);
        c.setFont(UI_F_BODY);
        bool mine = a.ssid.length() && a.ssid == cfg.wifiSsid;
        c.setTextColor(a.ssid.length() ? (mine ? ORANGE : TEXT) : FAINT);
        c.drawString(fit(a.ssid.length() ? a.ssid : "(hidden) " + macStr(a.mac).substring(9), W - 28 - rw), 19,
                     y + 1);
    }
    drawScrollbar(HEADER_H + 1, rows * rowH, aps.size(), rows, wTop);
    footer(c, "Enter track signal   Tab channels   L log");
}

static void drawChannels(M5Canvas& c) {
    header(c, "Channels (2.4 GHz)", rgb(60, 200, 220), "best for you: ch " + String(bestChannel()));
    const int x0 = 6, base = H - 14, topY = HEADER_H + 6;
    const float step = (W - 2 * x0) / 16.0f;  // channels -1 .. 15
    auto xOf = [&](float ch) { return (int)(x0 + (ch + 1) * step); };
    c.drawFastHLine(x0, base, W - 2 * x0, FAINT);
    c.setFont(UI_F_SMALL);
    c.setTextDatum(top_center);
    for (int ch = 1; ch <= 13; ch++) {
        bool main = ch == 1 || ch == 6 || ch == 11;
        c.setTextColor(main ? DIM : FAINT);
        c.drawString(String(ch), xOf(ch), base + 2);
    }
    static const uint16_t pal[] = {rgb(80, 210, 120), rgb(90, 170, 255), rgb(255, 180, 40), rgb(195, 130, 255),
                                   rgb(241, 100, 30), rgb(60, 200, 220),  rgb(240, 70, 60),  rgb(230, 230, 120)};
    // weakest first so the strong ones draw on top
    for (int i = (int)aps.size() - 1; i >= 0; i--) {
        const Ap& a = aps[i];
        if (a.ch < 1 || a.ch > 14) continue;
        int h = constrain((a.rssi + 100) * (base - topY) / 70, 2, base - topY);
        uint16_t col = pal[i % 8];
        int y = base - h;
        c.drawLine(xOf(a.ch - 2), base, xOf(a.ch - 1), y, col);
        c.drawFastHLine(xOf(a.ch - 1), y, xOf(a.ch + 1) - xOf(a.ch - 1), col);
        c.drawLine(xOf(a.ch + 1), y, xOf(a.ch + 2), base, col);
        if (i < 6) {
            c.setTextColor(col);
            c.drawString(fit(a.ssid.length() ? a.ssid : "(hidden)", 60), xOf(a.ch), max(topY, y - 11));
        }
    }
    c.setTextDatum(top_left);
    if (aps.empty()) drawCentered("Scanning...", 56, UI_F_BOLD, DIM);
}

static void drawTrack(M5Canvas& c) {
    header(c, trackSsid.length() ? trackSsid : "(hidden)", rgb(60, 200, 220), geiger ? "S beep: on" : "S beep: off");
    bool lost = millis() - trackSeen > 6000;
    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.drawString(macStr(trackMac) + "  ch " + String(trackCh), 6, HEADER_H + 3);
    c.setFont(&fonts::FreeSansBold18pt7b);
    c.setTextColor(lost ? FAINT : sigColor(trackRssi));
    c.drawString(lost ? "--" : String(trackRssi), 6, 36);
    int nw = c.textWidth(lost ? "--" : String(trackRssi));
    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.drawString("dBm", 10 + nw, 52);
    int q = constrain(2 * (trackRssi + 100), 0, 100);
    c.drawString(lost ? "out of range" : String(q) + "% signal", 6, 70);
    // signal bar
    c.fillRoundRect(100, 40, W - 106, 12, 3, PANEL);
    if (!lost) c.fillRoundRect(100, 40, max(4, (W - 106) * q / 100), 12, 3, sigColor(trackRssi));
    // history graph
    const int gx = 100, gy = 58, gw = W - 106, gh = 50;
    c.drawRect(gx, gy, gw, gh, PANEL);
    for (int i = 1; i < histN; i++) {
        int x1 = gx + (i - 1) * gw / (int)sizeof histBuf, x2 = gx + i * gw / (int)sizeof histBuf;
        int y1 = gy + gh - 1 - constrain(histBuf[i - 1] + 100, 0, 70) * (gh - 2) / 70;
        int y2 = gy + gh - 1 - constrain(histBuf[i] + 100, 0, 70) * (gh - 2) / 70;
        c.drawLine(x1, y1, x2, y2, sigColor(histBuf[i]));
    }
    footer(c, "Walk around: higher = closer   S beep   Esc list");
}

static void wfDraw(M5Canvas& c) {
    c.fillScreen(BG);
    if (view == V_LIST) drawList(c);
    else if (view == V_CHAN) drawChannels(c);
    else drawTrack(c);
}

static bool wfAwake() { return view == V_TRACK || logging; }

const Tool WIFI = {"WiFi", rgb(60, 200, 220), wfEnter, wfLeave, wfKey, wfTick, wfDraw, wfAwake};

}  // namespace tools
