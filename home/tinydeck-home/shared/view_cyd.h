// The CYD's views of the tool pages (320 x 240). Portable: the PC preview draws them too.
#pragma once
#include "view_menu.h"
#include <math.h>

// everything the CYD knows about the page on show
struct CydData {
    PageMsg page = {};
    MenuView menu = {};
    float menu_hl = 0;
    WifiAp aps[40];
    int naps = 0;
    ChanStats chan[15] = {};
    uint16_t hist[15][60] = {};    // packets per second per channel, oldest first
    struct Alert { uint8_t kind, ch; int8_t rssi; uint8_t bssid[6]; char text[48]; } alerts[8];
    int nalerts = 0;
    BleDev ble[40];
    int nble = 0;
    float pitch = 0, roll = 0;               // the level as drawn: gliding toward the Cardputer's reading
    float pitch_to = 0, roll_to = 0;         // the Cardputer's reading (50 a second)
    bool level_hold = false, level_edge = false;
    int ir_brand = 0, ir_sent = -1;
    bool ir_ok = true;
    float ir_flash = 0;
    char ir_brand_name[24] = "Samsung";
    char text[512] = "";
    int text_first = 0;
    // history for the System page (the status arrives twice a second)
    uint8_t cpu_hist[2][2][90] = {};   // chip, core
    uint16_t heap_hist[2][90] = {};    // KB
    int16_t temp_hist[2][90] = {};
    int hist_n = 0;
    char toast[64] = "";
    int toast_kind = 0;
    float toast_t = 0;
    float t = 0;
};

// a page header: the tool's tile, its name, the time; a "back" chevron (tap it to go back)
inline void cyd_header(Gfx &g, const Status &st, int icon, uint16_t acc, const char *title, const char *sub = nullptr)
{
    g.vgrad(0, 0, 320, 240, th::BG, th::BG2);
    g.text(14, 26, "<", th::f_title(), th::FAINT, lgfx::middle_center);
    g.sround(26, 10, 32, 32, 9, acc);
    draw_icon(g, icon, 42, 26, 20, 0xFFFF, acc);
    g.text(66, sub ? 20 : 27, title, th::f_title(), th::TEXT, lgfx::middle_left);
    if (sub) g.text(66, 37, sub, th::f_small(), th::DIM, lgfx::middle_left);
    char hm[8];
    fmt_clock(st, hm, sizeof hm, nullptr, 0);
    g.text(306, 26, hm, th::f_body(), th::DIM, lgfx::middle_right);
}

inline uint16_t rssi_colour(int r) { return r >= -55 ? th::GOOD : r >= -70 ? th::c565(170, 220, 90) : r >= -80 ? th::WARN : th::BAD; }

// ---------------------------------------------------------------- Wi-Fi: the networks
inline void cyd_draw_aps(Gfx &g, const Status &st, const CydData &d, uint16_t acc)
{
    char sub[40];
    int twins = 0;
    for (int i = 0; i < d.naps; i++) twins += (d.aps[i].flags & AP_TWIN) ? 1 : 0;
    snprintf(sub, sizeof sub, "%d networks%s", d.naps, twins ? ", look-alikes found" : "");
    cyd_header(g, st, I_WIFI, acc, "Networks", sub);
    const int Y0 = 52, RH = 26;
    int top = d.page.sel > 5 ? d.page.sel - 5 : 0;
    for (int r = 0; r < 7 && top + r < d.naps; r++) {
        const WifiAp &a = d.aps[top + r];
        int y = Y0 + r * RH;
        bool on = top + r == d.page.sel;
        g.sround(8, y, 304, RH - 3, 8, on ? th::mix(th::CARD, acc, 0.2f) : th::CARD);
        // signal bars
        int bars = a.rssi >= -55 ? 4 : a.rssi >= -67 ? 3 : a.rssi >= -78 ? 2 : 1;
        for (int k = 0; k < 4; k++) g.sround(16 + k * 4, y + 17 - k * 3 - 3, 3, 4 + k * 3, 1, k < bars ? rssi_colour(a.rssi) : th::LINE);
        char name[40];
        snprintf(name, sizeof name, "%s", a.ssid[0] ? a.ssid : "(hidden)");
        g.text(40, y + 11, name, th::f_body(), a.ssid[0] ? th::TEXT : th::DIM, lgfx::middle_left);
        char info[40];
        snprintf(info, sizeof info, "ch %d  %d dBm", a.ch, a.rssi);
        g.text(304, y + 7, info, th::f_small(), th::DIM, lgfx::middle_right);
        static const char *const AU[] = {"OPEN", "WEP", "WPA", "WPA2", "WPA3", "ENT", "?"};
        uint16_t ac = a.auth == AU_OPEN ? th::WARN : a.auth == AU_WEP ? th::BAD : th::FAINT;
        g.text(304, y + 17, AU[a.auth > 6 ? 6 : a.auth], th::f_small(), ac, lgfx::middle_right);
        if (a.flags & AP_TWIN) {
            int w = g.textw(name, th::f_body());
            g.sround(46 + w, y + 5, 50, 12, 6, th::BAD);
            g.text(71 + w, y + 11, "TWIN?", th::f_small(), 0xFFFF, lgfx::middle_center);
        } else if (a.flags & AP_MINE) {
            int w = g.textw(name, th::f_body());
            g.text(46 + w, y + 11, "connected", th::f_small(), th::GOOD, lgfx::middle_left);
        }
        if (a.flags & AP_CYD) g.scircle(30, y + 18, 2, th::mix(th::CARD, acc, 0.8f));   // found by the CYD's radio
    }
    if (!d.naps) g.text(160, 130, "scanning...", th::f_body(), th::DIM, lgfx::middle_center);
}

// ---------------------------------------------------------------- Wi-Fi: how crowded each channel is
inline void cyd_draw_channels(Gfx &g, const Status &st, const CydData &d, uint16_t acc)
{
    cyd_header(g, st, I_WIFI, acc, "Channels", "2.4 GHz, every network as its signal shape");
    const int X0 = 40, X1 = 300, YB = 214, YT = 58;
    auto cx = [&](float ch) { return X0 + (ch - 1) * (X1 - X0) / 12.0f; };
    auto cy = [&](int rssi) { float k = (rssi + 95) / 65.0f; k = k < 0 ? 0 : k > 1 ? 1 : k; return YB - k * (YB - YT); };
    // the grid
    for (int ch = 1; ch <= 13; ch++) {
        int x = (int)cx(ch);
        g.vline(x, YT, YB - YT, th::mix(th::BG2, th::LINE, 0.4f));
        char b[4];
        snprintf(b, sizeof b, "%d", ch);
        g.text(x, YB + 10, b, th::f_small(), (ch == 1 || ch == 6 || ch == 11) ? th::DIM : th::FAINT, lgfx::middle_center);
    }
    for (int r = -90; r <= -40; r += 10) {
        int y = (int)cy(r);
        g.hline(X0, y, X1 - X0, th::mix(th::BG2, th::LINE, 0.4f));
        char b[8];
        snprintf(b, sizeof b, "%d", r);
        g.text(X0 - 3, y, b, th::f_small(), th::FAINT, lgfx::middle_right);
    }
    // each network: a hump 22 MHz wide (about 4 channels either side... drawn as +-2)
    for (int i = d.naps - 1; i >= 0; i--) {
        const WifiAp &a = d.aps[i];
        if (a.ch < 1 || a.ch > 13) continue;
        uint16_t c = th::mix(acc, th::c565(255, 120, 180), (i * 37 % 100) / 100.0f);
        if (a.flags & AP_TWIN) c = th::BAD;
        float px = cx(a.ch - 2), py = YB;
        for (int k = 1; k <= 16; k++) {
            float f = k / 16.0f;
            float x = cx(a.ch - 2 + 4 * f), y = YB - (YB - cy(a.rssi)) * sinf(f * 3.14159f);
            // only the part over the band's 13 channels
            if (px >= X0 && x <= X1) g.wline(px, py, x, y, 1.6f, c);
            px = x, py = y;
        }
        if (i < 8 && a.ssid[0]) {
            char b[14];
            snprintf(b, sizeof b, "%.12s", a.ssid);
            g.text((int)cx(a.ch), (int)cy(a.rssi) - 7, b, th::f_small(), c, lgfx::bottom_center);
        }
    }
}

// ---------------------------------------------------------------- Wi-Fi: the live packet monitor
inline void cyd_draw_monitor(Gfx &g, const Status &st, const CydData &d, uint16_t acc)
{
    uint32_t total = 0, deauth = 0;
    for (int ch = 1; ch <= 13; ch++) total += d.chan[ch].mgmt + d.chan[ch].data + d.chan[ch].ctrl, deauth += d.chan[ch].deauth;
    char sub[48];
    snprintf(sub, sizeof sub, "%u packets/s, both chips listening", (unsigned)total);
    cyd_header(g, st, I_WIFI, acc, "Packet monitor", sub);
    // one waterfall column per channel: the last 60 seconds, newest at the top
    const int X0 = 12, CW = 22, Y0 = 54, H = 120;
    uint16_t mx = 1;
    for (int ch = 1; ch <= 13; ch++)
        for (int i = 0; i < 60; i++) mx = d.hist[ch][i] > mx ? d.hist[ch][i] : mx;
    for (int ch = 1; ch <= 13; ch++) {
        int x = X0 + (ch - 1) * (CW + 1);
        for (int i = 0; i < 60; i++) {
            int y = Y0 + (59 - i) * H / 60;
            float k = sqrtf(d.hist[ch][i] / (float)mx);
            uint16_t c = k < 0.02f ? th::mix(th::BG2, th::CARD, 0.6f) : th::mix(th::dim(acc, 0.25f), th::mix(acc, 0xFFFF, 0.5f), k);
            g.fill(x, y, CW, H / 60 + 1, c);
        }
        char b[4];
        snprintf(b, sizeof b, "%d", ch);
        g.text(x + CW / 2, Y0 + H + 8, b, th::f_small(), d.chan[ch].deauth > 5 ? th::BAD : th::FAINT, lgfx::middle_center);
    }
    // the last second, by kind
    int y = Y0 + H + 22;
    uint32_t mg = 0, dt = 0, ct = 0, bc = 0, pr = 0;
    for (int ch = 1; ch <= 13; ch++) mg += d.chan[ch].mgmt, dt += d.chan[ch].data, ct += d.chan[ch].ctrl, bc += d.chan[ch].beacon, pr += d.chan[ch].probe;
    struct K { const char *n; uint32_t v; uint16_t c; } ks[5] = {{"data", dt, acc}, {"mgmt", mg, th::INFO}, {"ctrl", ct, th::DIM}, {"beacons", bc, th::GOOD}, {"probes", pr, th::WARN}};
    for (int k = 0; k < 5; k++) {
        int x = 12 + k * 61;
        char b[12];
        snprintf(b, sizeof b, "%u", (unsigned)ks[k].v);
        g.text(x, y + 6, b, th::f_body(), th::TEXT, lgfx::middle_left);
        g.text(x, y + 20, ks[k].n, th::f_small(), ks[k].c, lgfx::middle_left);
    }
    if (deauth > 0) {
        char b[40];
        snprintf(b, sizeof b, "%u deauth/s", (unsigned)deauth);
        g.fill(250, 14, 64, 24, th::BG);
        int w = g.textw(b, th::f_small()) + 16;
        g.sround(310 - w, 15, w, 22, 11, deauth >= 20 ? th::BAD : th::WARN);
        g.text(310 - w / 2, 26, b, th::f_small(), 0xFFFF, lgfx::middle_center);
    }
}

// ---------------------------------------------------------------- security alerts
inline void cyd_draw_alerts(Gfx &g, const Status &st, const CydData &d, uint16_t acc)
{
    cyd_header(g, st, I_WIFI, acc, "Alerts", d.nalerts ? "what the detectors saw" : "all quiet");
    if (!d.nalerts) {
        g.ring(160, 136, 40, 3, th::GOOD);
        g.wline(142, 136, 154, 148, 4, th::GOOD);
        g.wline(154, 148, 178, 122, 4, th::GOOD);
        g.text(160, 196, "No deauth floods, no evil twins", th::f_body(), th::DIM, lgfx::middle_center);
        return;
    }
    for (int i = 0; i < d.nalerts && i < 6; i++) {
        const auto &a = d.alerts[i];
        int y = 54 + i * 30;
        g.sround(8, y, 304, 27, 8, th::CARD);
        g.sround(8, y, 5, 27, 2, a.kind == 0 ? th::BAD : th::WARN);
        g.text(20, y + 9, a.text, th::f_body(), th::TEXT, lgfx::middle_left);
        char b[48];
        snprintf(b, sizeof b, "ch %d  %d dBm  %02X:%02X:%02X:%02X:%02X:%02X", a.ch, a.rssi, a.bssid[0], a.bssid[1], a.bssid[2], a.bssid[3], a.bssid[4], a.bssid[5]);
        g.text(20, y + 21, b, th::f_small(), th::DIM, lgfx::middle_left);
    }
}

// ---------------------------------------------------------------- Bluetooth: a radar of what's near
inline const char *ble_kind_name(int k)
{
    static const char *const N[] = {"device", "Apple", "Microsoft", "Samsung", "Google", "AirTag / Find My", "Tile", "SmartTag", "Chipolo", "audio", "watch", "Classic"};
    return N[k < 0 || k > 11 ? 0 : k];
}

inline void cyd_draw_ble(Gfx &g, const Status &st, const CydData &d, uint16_t acc)
{
    int trackers = 0;
    for (int i = 0; i < d.nble; i++) trackers += (d.ble[i].flags & BD_TRACKER) ? 1 : 0;
    char sub[48];
    snprintf(sub, sizeof sub, "%d devices%s", d.nble, trackers ? ", trackers nearby" : "");
    cyd_header(g, st, I_BT, acc, "Bluetooth", sub);
    // the radar: distance from the centre by signal, angle from the address
    const int CX = 92, CY = 144, R = 82;
    for (int k = 1; k <= 3; k++) g.ring(CX, CY, R * k / 3, 1, th::mix(th::BG2, acc, 0.25f));
    float sweep = fmodf(d.t * 1.4f, 6.2832f);
    for (int k = 0; k < 10; k++) {
        float a = sweep - k * 0.06f;
        g.wline(CX, CY, CX + cosf(a) * R, CY + sinf(a) * R, 1.5f, th::mix(th::BG2, acc, 0.45f - k * 0.04f));
    }
    g.scircle(CX, CY, 3, acc);
    for (int i = 0; i < d.nble; i++) {
        const BleDev &b = d.ble[i];
        float a = (b.addr[5] * 7 + b.addr[4] * 3) * 0.0245f;
        float k = (-(b.rssi_avg ? b.rssi_avg : b.rssi) - 35) / 65.0f;
        k = k < 0.08f ? 0.08f : k > 1 ? 1 : k;
        int x = CX + (int)(cosf(a) * R * k), y = CY + (int)(sinf(a) * R * k);
        uint16_t c = (b.flags & BD_TRACKER) ? th::BAD : (b.flags & BD_CLASSIC) ? th::WARN : i == d.page.sel ? 0xFFFF : acc;
        g.scircle(x, y, i == d.page.sel ? 5 : 3, c);
    }
    // the list: the strongest first
    const int X = 184;
    int top = d.page.sel > 6 ? d.page.sel - 6 : 0;
    for (int r = 0; r < 8 && top + r < d.nble; r++) {
        const BleDev &b = d.ble[top + r];
        int y = 52 + r * 23;
        bool on = top + r == d.page.sel;
        g.sround(X, y, 128, 21, 7, on ? th::mix(th::CARD, acc, 0.25f) : th::CARD);
        char nm[24];
        if (b.name[0]) snprintf(nm, sizeof nm, "%.15s", b.name);
        else snprintf(nm, sizeof nm, "%s", ble_kind_name(b.kind));
        g.text(X + 6, y + 7, nm, th::f_small(), (b.flags & BD_TRACKER) ? th::BAD : th::TEXT, lgfx::middle_left);
        char inf[24];
        snprintf(inf, sizeof inf, "%d dBm%s", b.rssi, (b.flags & BD_CLASSIC) ? "  classic" : "");
        g.text(X + 6, y + 16, inf, th::f_small(), th::DIM, lgfx::middle_left);
    }
}

// the finder: one device, a big signal meter (walk toward it)
inline void cyd_draw_finder(Gfx &g, const Status &st, const CydData &d, uint16_t acc)
{
    const BleDev *b = d.page.sel < d.nble ? &d.ble[d.page.sel] : nullptr;
    char title[32];
    snprintf(title, sizeof title, "%s", b ? (b->name[0] ? b->name : ble_kind_name(b->kind)) : "Finder");
    cyd_header(g, st, I_BT, acc, title, "walk around: the ring fills as you get closer");
    if (!b) return;
    int r = b->rssi_avg ? b->rssi_avg : b->rssi;
    float k = (r + 100) / 60.0f;
    k = k < 0 ? 0 : k > 1 ? 1 : k;
    uint16_t c = th::mix(th::INFO, th::BAD, k);
    g.arc(160, 140, 62, 76, 135, 405, th::CARD);
    g.arc(160, 140, 62, 76, 135, 135 + 270 * k, c);
    char b2[16];
    snprintf(b2, sizeof b2, "%d", r);
    g.text(160, 134, b2, th::f_huge(), th::TEXT, lgfx::middle_center);
    g.text(160, 166, "dBm", th::f_body(), th::DIM, lgfx::middle_center);
    const char *w = k > 0.8f ? "right here" : k > 0.6f ? "very close" : k > 0.4f ? "close" : k > 0.2f ? "in the room" : "far";
    g.text(160, 222, w, th::f_title(), c, lgfx::middle_center);
}

// ---------------------------------------------------------------- the IR remote: a touch pad
struct IrBtn { int x, y, w, h, id; const char *label; };
constexpr IrBtn IR_PAD[] = {
    {14, 54, 56, 34, 0, "Power"}, {78, 54, 56, 34, 6, "Input"}, {142, 54, 56, 34, 3, "Mute"},
    {14, 96, 56, 34, 1, "Vol +"}, {14, 138, 56, 34, 2, "Vol -"}, {142, 96, 56, 34, 4, "Ch +"}, {142, 138, 56, 34, 5, "Ch -"},
    {78, 96, 56, 76, 11, "OK"},
    {14, 182, 56, 30, 12, "Back"}, {78, 182, 56, 30, 13, "Home"}, {142, 182, 56, 30, 14, "Menu"},
    {210, 54, 30, 30, 15, "1"}, {244, 54, 30, 30, 16, "2"}, {278, 54, 30, 30, 17, "3"},
    {210, 88, 30, 30, 18, "4"}, {244, 88, 30, 30, 19, "5"}, {278, 88, 30, 30, 20, "6"},
    {210, 122, 30, 30, 21, "7"}, {244, 122, 30, 30, 22, "8"}, {278, 122, 30, 30, 23, "9"},
    {244, 156, 30, 30, 24, "0"},
    {210, 194, 48, 30, 7, "Up"}, {262, 194, 48, 30, 8, "Down"},
};
constexpr int IR_NPAD = sizeof IR_PAD / sizeof IR_PAD[0];

inline void cyd_draw_ir(Gfx &g, const Status &st, const CydData &d, uint16_t acc)
{
    cyd_header(g, st, I_IR, acc, d.ir_brand_name, "tap a button; < > on the title changes brand");
    for (int i = 0; i < IR_NPAD; i++) {
        const IrBtn &b = IR_PAD[i];
        bool hot = d.ir_sent == b.id && d.ir_flash > 0;
        uint16_t c = b.id == 0 ? th::mix(th::CARD, th::BAD, 0.5f) : b.id == 11 ? th::mix(th::CARD, acc, 0.4f) : th::CARD;
        if (hot) c = th::mix(c, d.ir_ok ? acc : th::BAD, d.ir_flash / 0.6f);
        g.sround(b.x, b.y, b.w, b.h, 9, c);
        g.text(b.x + b.w / 2, b.y + b.h / 2, b.label, th::f_small(), th::TEXT, lgfx::middle_center);
    }
}

// ---------------------------------------------------------------- the level: a big bubble
inline void cyd_draw_level(Gfx &g, const Status &st, const CydData &d, uint16_t acc)
{
    bool level = fabsf(d.pitch) < 0.3f && fabsf(d.roll) < 0.3f;
    uint16_t c = level ? th::GOOD : acc;
    g.vgrad(0, 0, 320, 240, th::BG, th::BG2);
    if (!d.level_edge) {
        const int CX = 120, CY = 120, R = 104;
        g.scircle(CX, CY, R, th::mix(th::BG2, c, 0.08f));
        g.ring(CX, CY, R, 2, th::mix(th::BG2, c, 0.5f));
        g.ring(CX, CY, R / 2, 1, th::mix(th::BG2, c, 0.3f));
        g.ring(CX, CY, 20, 2, th::mix(th::BG2, c, 0.8f));
        g.hline(CX - R, CY, 2 * R, th::mix(th::BG2, c, 0.25f));
        g.vline(CX, CY - R, 2 * R, th::mix(th::BG2, c, 0.25f));
        float bx = fmaxf(-R + 18, fminf(R - 18, d.roll * 6)), by = fmaxf(-R + 18, fminf(R - 18, -d.pitch * 6));
        g.scircle(CX + (int)bx, CY + (int)by, 16, th::mix(c, 0xFFFF, 0.25f));
        g.scircle(CX + (int)bx - 5, CY + (int)by - 5, 4, th::mix(c, 0xFFFF, 0.7f));
        char b[16];
        snprintf(b, sizeof b, "%+.1f", d.roll);
        g.text(310, 70, "X", th::f_body(), th::DIM, lgfx::middle_right);
        g.text(310, 100, b, th::f_huge(), th::TEXT, lgfx::middle_right);
        snprintf(b, sizeof b, "%+.1f", d.pitch);
        g.text(310, 146, "Y", th::f_body(), th::DIM, lgfx::middle_right);
        g.text(310, 176, b, th::f_huge(), th::TEXT, lgfx::middle_right);
    } else {
        char b[16];
        snprintf(b, sizeof b, "%+.1f", d.roll);
        g.text(160, 92, b, th::f_huge(), level ? th::GOOD : th::TEXT, lgfx::middle_center);
        g.sround(20, 150, 280, 34, 17, th::mix(th::BG2, c, 0.12f));
        g.frame(20, 150, 280, 34, 17, th::mix(th::BG2, c, 0.5f));
        g.vline(140, 152, 30, th::mix(th::BG2, c, 0.6f));
        g.vline(180, 152, 30, th::mix(th::BG2, c, 0.6f));
        float bx = fmaxf(-118, fminf(118, d.roll * 10));
        g.sround(160 + (int)bx - 22, 155, 44, 24, 12, th::mix(c, 0xFFFF, 0.2f));
    }
    if (d.level_hold) { g.sround(250, 210, 60, 22, 11, th::WARN); g.text(280, 221, "HELD", th::f_small(), 0, lgfx::middle_center); }
    g.text(12, 228, level ? "level" : "", th::f_body(), th::GOOD, lgfx::middle_left);
}

// ---------------------------------------------------------------- System: both chips over time
inline void graph(Gfx &g, int x, int y, int w, int h, const uint8_t *v, int n, int hn, uint16_t c, int maxv)
{
    g.sround(x, y, w, h, 6, th::CARD);
    if (n < 2) return;
    float px = 0, py = 0;
    for (int i = 0; i < n; i++) {
        int idx = (hn - n + i + 90) % 90;
        float fx = x + 4 + (w - 8) * i / 89.0f, fy = y + h - 4 - (h - 8) * v[idx] / (float)maxv;
        if (i) g.wline(px, py, fx, fy, 1.4f, c);
        px = fx, py = fy;
    }
}

inline void cyd_draw_sysmon(Gfx &g, const Status &st, const CydData &d, uint16_t acc)
{
    cyd_header(g, st, I_CHART, acc, "System", "the last 45 seconds of both chips");
    const char *names[2] = {"Cardputer  ESP32-S3", "CYD  ESP32"};
    const ChipInfo *ci[2] = {&st.cp, &st.cyd};
    int n = d.hist_n < 90 ? d.hist_n : 90;
    for (int c = 0; c < 2; c++) {
        int x = 8 + c * 156;
        g.text(x + 2, 58, names[c], th::f_small(), th::DIM, lgfx::middle_left);
        static uint8_t tmp[90];
        // CPU: both cores
        graph(g, x, 66, 148, 58, d.cpu_hist[c][0], n, d.hist_n, acc, 100);
        for (int i = 0; i < 90; i++) tmp[i] = d.cpu_hist[c][1][i];
        {
            float px = 0, py = 0;
            for (int i = 0; i < n; i++) {
                int idx = (d.hist_n - n + i + 90) % 90;
                float fx = x + 4 + 140 * i / 89.0f, fy = 66 + 54 - 50 * tmp[idx] / 100.0f;
                if (i) g.wline(px, py, fx, fy, 1.2f, th::mix(acc, th::BG, 0.45f));
                px = fx, py = fy;
            }
        }
        char b[32];
        snprintf(b, sizeof b, "CPU %d%% / %d%%", ci[c]->cpu[0], ci[c]->cpu[1]);
        g.text(x + 8, 74, b, th::f_small(), th::TEXT, lgfx::middle_left);
        // memory
        for (int i = 0; i < 90; i++) {
            int v = d.heap_hist[c][i];
            tmp[i] = (uint8_t)(v > 320 ? 255 : v * 255 / 320);
        }
        graph(g, x, 130, 148, 46, tmp, n, d.hist_n, th::GOOD, 255);
        snprintf(b, sizeof b, "RAM %u KB free", (unsigned)(ci[c]->heap / 1024));
        g.text(x + 8, 138, b, th::f_small(), th::TEXT, lgfx::middle_left);
        // temperature
        for (int i = 0; i < 90; i++) { int v = d.temp_hist[c][i] / 10; tmp[i] = (uint8_t)(v < 20 ? 0 : v > 80 ? 60 : v - 20); }
        graph(g, x, 182, 148, 46, tmp, n, d.hist_n, th::WARN, 60);
        if (ci[c]->temp_c10 > -1000) snprintf(b, sizeof b, "%.1f C", ci[c]->temp_c10 / 10.0f);
        else snprintf(b, sizeof b, "temperature -");
        g.text(x + 8, 190, b, th::f_small(), th::TEXT, lgfx::middle_left);
    }
}

// ---------------------------------------------------------------- a page of text
inline void cyd_draw_text(Gfx &g, const Status &st, const CydData &d, uint16_t acc, int icon)
{
    // the first line is the title (with a #)
    const char *p = d.text;
    char title[40] = "";
    if (*p == '#') {
        const char *e = strchr(p, '\n');
        int n = e ? (int)(e - p - 1) : (int)strlen(p + 1);
        snprintf(title, sizeof title, "%.*s", n < 39 ? n : 39, p + 1);
        p = e ? e + 1 : p + strlen(p);
    }
    cyd_header(g, st, icon >= 0 ? icon : I_GEAR, acc, title[0] ? title : "TinyDeck");
    int y = 58, line = 0;
    while (*p && y < 234) {
        const char *e = strchr(p, '\n');
        int n = e ? (int)(e - p) : (int)strlen(p);
        if (line >= d.text_first) {
            char b[80];
            snprintf(b, sizeof b, "%.*s", n < 79 ? n : 79, p);
            bool head = b[0] == '#';
            g.text(16, y, head ? b + 1 : b, head ? th::f_body() : th::f_small(), head ? acc : th::TEXT, lgfx::middle_left);
            y += head ? 18 : 13;
        }
        line++;
        if (!e) break;
        p = e + 1;
    }
}

// a text field being typed into (Wi-Fi password, SSH host...): title, hint, the text
inline void cyd_draw_input(Gfx &g, const Status &st, const CydData &d, uint16_t acc)
{
    char l[3][64] = {"", "", ""};
    const char *p = d.text;
    for (int i = 0; i < 3 && p; i++) {
        const char *e = strchr(p, '\n');
        int n = e ? (int)(e - p) : (int)strlen(p);
        snprintf(l[i], sizeof l[i], "%.*s", n < 63 ? n : 63, p);
        p = e ? e + 1 : nullptr;
    }
    cyd_header(g, st, I_GEAR, acc, l[0], l[1]);
    g.sround(16, 96, 288, 46, 12, th::CARD);
    g.frame(16, 96, 288, 46, 12, th::mix(th::CARD, acc, 0.7f));
    g.text(30, 119, l[2], th::f_title(), th::TEXT, lgfx::middle_left);
    if (fmodf(d.t, 1) < 0.6f) g.fill(32 + g.textw(l[2], th::f_title()), 108, 2, 22, acc);
    g.text(160, 176, "type on the Cardputer, Enter when done", th::f_small(), th::DIM, lgfx::middle_center);
}

inline void cyd_draw_toast(Gfx &g, const CydData &d)
{
    if (d.toast_t <= 0 || !d.toast[0]) return;
    float a = fminf(1, d.toast_t * 4);
    int w = g.textw(d.toast, th::f_body()) + 34;
    if (w > 300) w = 300;
    int y = 240 - (int)(36 * th::ease_out(a));
    uint16_t c = d.toast_kind == 1 ? th::GOOD : d.toast_kind == 2 ? th::BAD : th::INFO;
    g.sround(160 - w / 2, y, w, 28, 14, th::CARD2);
    g.scircle(160 - w / 2 + 14, y + 14, 4, c);
    g.text(160 - w / 2 + 24, y + 14, d.toast, th::f_body(), th::TEXT, lgfx::middle_left);
}

// the restart into another firmware
inline void cyd_draw_launch(Gfx &g, int app, float t)
{
    const HomeApp &a = home_app(app);
    float k = th::ease_out(t / 0.7f);
    cyd_background(g, a.accent, t, 160, 104);
    draw_tile(g, app, 160, 104, (int)(92 + 40 * k), a.accent, 1);
    g.text(160, 196, a.name, th::f_disp(), th::TEXT, lgfx::middle_center);
    g.text(160, 222, "Opening...", th::f_body(), th::DIM, lgfx::middle_center);
}
