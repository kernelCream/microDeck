// Wi-Fi Lab: what's on the air around you, read-only. Networks (with look-alike detection), how
// crowded each channel is, a live packet monitor shared between both chips, and alerts.
#include "menu.h"
#include "net.h"
#include <algorithm>
#include <string.h>

namespace {
uint16_t ACC() { return APPS[A_WIFI].accent; }

void send_aps(const std::vector<WifiAp> &v)
{
    uint8_t buf[2 + 8 * sizeof(WifiAp)];
    int total = (int)(v.size() < 40 ? v.size() : 40);
    if (!total) { buf[0] = 0, buf[1] = 0; lnk::send(L_APS, buf, 2); return; }
    for (int i = 0; i < total; i += 8) {
        int k = total - i < 8 ? total - i : 8;
        buf[0] = (uint8_t)i, buf[1] = (uint8_t)total;
        memcpy(buf + 2, &v[i], k * sizeof(WifiAp));
        lnk::send(L_APS, buf, 2 + k * sizeof(WifiAp));
    }
}

void header(Gfx &g, const char *title, const char *right)
{
    g.fill(0, 0, 240, 135, th::BG);
    cp_status_bar(g, g_st, nullptr, ACC());
    draw_icon(g, I_WIFI, 15, 25, 13, ACC(), th::BG);
    g.text(26, 25, title, th::f_body(), th::TEXT, lgfx::middle_left);
    if (right) g.text(232, 25, right, th::f_small(), th::DIM, lgfx::middle_right);
}

std::string mac(const uint8_t *m)
{
    char b[20];
    snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
    return b;
}

// ---------------------------------------------------------------- the networks
class Networks : public Page {
public:
    uint8_t page_id() override { return P_WIFI_SCAN; }
    int icon() override { return I_WIFI; }
    uint16_t accent() override { return ACC(); }
    void enter() override { if (!net::monitoring()) net::scan_start(); }
    void key(const kbd::Event &e) override
    {
        int n = (int)aps_.size();
        if (e.nav == kbd::N_BACK || e.nav == kbd::N_LEFT) { nav::pop(); return; }
        if (e.nav == kbd::N_UP && sel_ > 0) sel_--;
        if (e.nav == kbd::N_DOWN && sel_ < n - 1) sel_++;
        if (e.key == kbd::K_R) { net::scan_start(); toast(0, "Scanning..."); }
        if (e.nav == kbd::N_OK && sel_ < n) details(aps_[sel_]);
        dirty_ = true;
    }
    void touch(uint8_t a, uint8_t i) override
    {
        if (a == TA_BACK) { nav::pop(); return; }
        if (i < aps_.size()) { sel_ = i; dirty_ = true; if (a == TA_OK) details(aps_[i]); }
    }
    void tick(float dt) override
    {
        t_ += dt;
        if (t_ > 0.5f) {
            t_ = 0;
            auto v = net::aps();
            if (v.size() != aps_.size() || memcmp(v.data(), aps_.data(), v.size() * sizeof(WifiAp))) { aps_ = v; dirty_ = true; }
            if (sel_ >= (int)aps_.size()) sel_ = aps_.empty() ? 0 : (int)aps_.size() - 1;
        }
    }
    void draw(Gfx &g) override
    {
        char r[24];
        snprintf(r, sizeof r, net::scanning() ? "scanning..." : "%d found", (int)aps_.size());
        header(g, "Networks", r);
        int top = sel_ > 4 ? sel_ - 4 : 0;
        for (int i = 0; i < 6 && top + i < (int)aps_.size(); i++) {
            const WifiAp &a = aps_[top + i];
            int y = 36 + i * 15;
            bool on = top + i == sel_;
            if (on) g.sround(4, y, 232, 14, 6, th::mix(th::CARD, ACC(), 0.18f));
            int bars = a.rssi >= -55 ? 4 : a.rssi >= -67 ? 3 : a.rssi >= -78 ? 2 : 1;
            for (int k = 0; k < 4; k++) g.fill(9 + k * 3, y + 10 - k * 2, 2, 2 + k * 2, k < bars ? th::GOOD : th::LINE);
            char nm[34];
            snprintf(nm, sizeof nm, "%s", a.ssid[0] ? a.ssid : "(hidden)");
            g.text(26, y + 7, nm, th::f_small(), a.ssid[0] ? th::TEXT : th::DIM, lgfx::middle_left);
            if (a.flags & AP_TWIN) g.text(26 + g.textw(nm, th::f_small()) + 6, y + 7, "TWIN?", th::f_small(), th::BAD, lgfx::middle_left);
            char inf[20];
            snprintf(inf, sizeof inf, "%d  %s", a.ch, net::auth_name(a.auth));
            g.text(232, y + 7, inf, th::f_small(), a.auth == AU_OPEN ? th::WARN : th::DIM, lgfx::middle_right);
        }
        if (aps_.empty()) g.text(120, 80, net::monitoring() ? "stop the monitor to scan" : "looking...", th::f_body(), th::DIM, lgfx::middle_center);
        int x = 6;
        x += key_hint(g, x, 124, "Enter", "details", ACC());
        key_hint(g, x, 124, "R", "rescan", ACC());
    }
    void sync(bool all) override
    {
        if (!all && !dirty_) return;
        dirty_ = false;
        lnk::page(P_WIFI_SCAN, (uint8_t)sel_);
        send_aps(aps_);
    }

private:
    void details(const WifiAp &a)
    {
        std::string s;
        s += std::string("SSID      ") + (a.ssid[0] ? a.ssid : "(hidden)") + "\n";
        s += "BSSID     " + mac(a.bssid) + "\n";
        s += "channel   " + std::to_string(a.ch) + "\n";
        s += "signal    " + std::to_string(a.rssi) + " dBm\n";
        s += std::string("security  ") + net::auth_name(a.auth) + "\n";
        s += std::string("heard by  ") + ((a.flags & AP_CYD) ? "the CYD" : "the Cardputer") + "\n";
        if (a.flags & AP_TWIN) s += "#Look-alike\nAnother network has this name\nwith different security. An open\ncopy of a protected network is\nhow 'evil twin' traps work:\ndon't join it.\n";
        else if (a.auth == AU_OPEN) s += "#Open network\nAnyone nearby can read what's\nsent unencrypted.\n";
        else if (a.auth == AU_WEP) s += "#WEP\nBroken encryption: treat as open.\n";
        nav::push(new TextPage("Network", s, I_WIFI));
    }
    std::vector<WifiAp> aps_;
    int sel_ = 0;
    float t_ = 1;
    bool dirty_ = true;
};

// ---------------------------------------------------------------- the channels
class Channels : public Page {
public:
    uint8_t page_id() override { return P_WIFI_CHAN; }
    int icon() override { return I_WIFI; }
    uint16_t accent() override { return ACC(); }
    void enter() override { if (!net::monitoring()) net::scan_start(); }
    void key(const kbd::Event &e) override
    {
        if (e.nav == kbd::N_BACK || e.nav == kbd::N_LEFT) nav::pop();
        if (e.key == kbd::K_R) net::scan_start();
    }
    void touch(uint8_t a, uint8_t) override { if (a == TA_BACK) nav::pop(); }
    void tick(float dt) override
    {
        t_ += dt;
        if (t_ > 1) { t_ = 0; aps_ = net::aps(); dirty_ = true; }
    }
    void draw(Gfx &g) override
    {
        int count[14] = {0}, best = 1;
        for (auto &a : aps_) if (a.ch >= 1 && a.ch <= 13) count[a.ch]++;
        for (int c = 1; c <= 13; c++) best = count[c] > best ? count[c] : best;
        // the least crowded of the three that don't overlap
        int pick = 1;
        for (int c : {6, 11}) if (count[c] < count[pick]) pick = c;
        char r[24];
        snprintf(r, sizeof r, "quietest: %d", pick);
        header(g, "Channels", r);
        for (int c = 1; c <= 13; c++) {
            int x = 10 + (c - 1) * 17, h = count[c] * 66 / best;
            g.sround(x, 108 - h - 4, 13, h + 4, 3, c == pick ? th::GOOD : (c == 1 || c == 6 || c == 11) ? ACC() : th::mix(th::CARD2, ACC(), 0.3f));
            char b[4];
            snprintf(b, sizeof b, "%d", c);
            g.text(x + 6, 117, b, th::f_small(), th::DIM, lgfx::middle_center);
            if (count[c]) { snprintf(b, sizeof b, "%d", count[c]); g.text(x + 6, 108 - h - 10, b, th::f_small(), th::TEXT, lgfx::middle_center); }
        }
        g.text(120, 129, "networks per channel (1, 6, 11 don't overlap)", th::f_small(), th::FAINT, lgfx::middle_center);
    }
    void sync(bool all) override
    {
        if (!all && !dirty_) return;
        dirty_ = false;
        send_aps(aps_);
    }

private:
    std::vector<WifiAp> aps_;
    float t_ = 1;
    bool dirty_ = true;
};

// ---------------------------------------------------------------- the packet monitor
class Monitor : public Page {
public:
    uint8_t page_id() override { return P_WIFI_MON; }
    int icon() override { return I_WIFI; }
    uint16_t accent() override { return ACC(); }
    void enter() override { net::monitor_start(1, lnk::cyd_alive() ? 7 : 13); }
    void leave() override { net::monitor_stop(); }
    void key(const kbd::Event &e) override { if (e.nav == kbd::N_BACK || e.nav == kbd::N_LEFT) nav::pop(); }
    void touch(uint8_t a, uint8_t) override { if (a == TA_BACK) nav::pop(); }
    void tick(float dt) override { t_ += dt; }
    bool animating() override { return false; }
    void draw(Gfx &g) override
    {
        uint32_t tot = 0, deauth = 0;
        ChanStats c[14];
        for (int ch = 1; ch <= 13; ch++) {
            c[ch] = net::chan(ch);
            tot += c[ch].mgmt + c[ch].data + c[ch].ctrl;
            deauth += c[ch].deauth;
        }
        char r[24];
        snprintf(r, sizeof r, "%u pkt/s", (unsigned)tot);
        header(g, "Packet monitor", r);
        uint32_t mx = 1;
        for (int ch = 1; ch <= 13; ch++) { uint32_t v = c[ch].mgmt + c[ch].data + c[ch].ctrl; mx = v > mx ? v : mx; }
        for (int ch = 1; ch <= 13; ch++) {
            int x = 10 + (ch - 1) * 17;
            uint32_t v = c[ch].mgmt + c[ch].data + c[ch].ctrl;
            int h = (int)(v * 62 / mx);
            g.sround(x, 104 - h - 2, 13, h + 2, 3, c[ch].deauth > 5 ? th::BAD : ch <= 7 || !lnk::cyd_alive() ? ACC() : th::mix(ACC(), th::INFO, 0.6f));
            char b[4];
            snprintf(b, sizeof b, "%d", ch);
            g.text(x + 6, 113, b, th::f_small(), th::DIM, lgfx::middle_center);
        }
        g.text(8, 127, lnk::cyd_alive() ? "this chip 1-7, the CYD 8-13" : "all 13 channels from this chip", th::f_small(), th::FAINT, lgfx::middle_left);
        if (deauth) { snprintf(r, sizeof r, "%u deauth/s", (unsigned)deauth); g.text(232, 127, r, th::f_small(), th::BAD, lgfx::middle_right); }
    }
    void sync(bool all) override
    {
        // a second's counts for every channel (the CYD keeps the history for its waterfall)
        static uint32_t last;
        uint32_t now = g_st.cp.uptime_s;
        if (!all && now == last) return;
        last = now;
        for (int ch = 1; ch <= 13; ch++) {
            uint8_t b[1 + sizeof(ChanStats)];
            ChanStats c = net::chan(ch);
            b[0] = (uint8_t)ch;
            memcpy(b + 1, &c, sizeof c);
            lnk::send(L_CHAN, b, sizeof b);
        }
    }

private:
    float t_ = 0;
};

// ---------------------------------------------------------------- alerts
class Alerts : public Page {
public:
    uint8_t page_id() override { return P_WIFI_ALERT; }
    int icon() override { return I_WIFI; }
    uint16_t accent() override { return ACC(); }
    void key(const kbd::Event &e) override
    {
        if (e.nav == kbd::N_BACK || e.nav == kbd::N_LEFT) nav::pop();
        if (e.nav == kbd::N_UP && sel_ > 0) sel_--;
        if (e.nav == kbd::N_DOWN) sel_++;
    }
    void touch(uint8_t a, uint8_t) override { if (a == TA_BACK) nav::pop(); }
    void draw(Gfx &g) override
    {
        auto v = net::alerts();
        if (sel_ >= (int)v.size()) sel_ = v.empty() ? 0 : (int)v.size() - 1;
        char r[16];
        snprintf(r, sizeof r, "%d", (int)v.size());
        header(g, "Alerts", r);
        if (v.empty()) {
            g.text(120, 70, "All quiet", th::f_title(), th::GOOD, lgfx::middle_center);
            g.text(120, 92, "the monitor and the scans watch", th::f_small(), th::DIM, lgfx::middle_center);
            g.text(120, 104, "for deauth floods and evil twins", th::f_small(), th::DIM, lgfx::middle_center);
            return;
        }
        for (int i = 0; i < 4 && sel_ + i < (int)v.size(); i++) {
            const auto &a = v[sel_ + i];
            int y = 36 + i * 24;
            g.sround(4, y, 232, 22, 6, th::CARD);
            g.sround(4, y, 4, 22, 2, a.kind == net::AL_DEAUTH ? th::BAD : th::WARN);
            g.text(12, y + 7, a.text, th::f_small(), th::TEXT, lgfx::middle_left);
            g.text(12, y + 16, (mac(a.bssid) + "  ch " + std::to_string(a.ch)).c_str(), th::f_small(), th::DIM, lgfx::middle_left);
        }
    }
    void sync(bool all) override
    {
        if (!all) return;
        // the CYD keeps its own list from L_ALERT; on a fresh start send them all again
        auto v = net::alerts();
        for (int i = (int)v.size() - 1; i >= 0; i--) {
            uint8_t b[60];
            b[0] = v[i].kind, b[1] = v[i].ch, b[2] = (uint8_t)v[i].rssi;
            memcpy(b + 3, v[i].bssid, 6);
            int n = (int)strlen(v[i].text);
            memcpy(b + 9, v[i].text, n);
            lnk::send(L_ALERT, b, 9 + n);
        }
    }

private:
    int sel_ = 0;
};

class WifiLab : public MenuPage {
public:
    bool heavy() override { return true; }
    WifiLab() : MenuPage("Wi-Fi Lab", I_WIFI, ACC())
    {
        items.push_back({"Networks", [] { auto v = net::aps(); return v.empty() ? std::string("") : std::to_string(v.size()); }, nullptr, [] { nav::push(new Networks()); }, 0});
        items.push_back({"Channels", nullptr, nullptr, [] { nav::push(new Channels()); }, 0});
        items.push_back({"Packet monitor", [] { return std::string(lnk::cyd_alive() ? "2 chips" : "1 chip"); }, nullptr, [] { nav::push(new Monitor()); }, 0});
        items.push_back({"Alerts", [] { auto v = net::alerts(); return v.empty() ? std::string("none") : std::to_string(v.size()); }, nullptr, [] { nav::push(new Alerts()); }, 0});
        items.push_back({"What these do", nullptr, nullptr, [] {
                             nav::push(new TextPage("Wi-Fi Lab",
                                                    "#Listen only\n"
                                                    "Everything here receives; nothing\n"
                                                    "is sent but ordinary scans.\n"
                                                    "#Networks\n"
                                                    "Both chips scan; look-alikes (one\n"
                                                    "name, different security) are\n"
                                                    "flagged: the evil-twin trap.\n"
                                                    "#Packet monitor\n"
                                                    "Counts frames on every channel.\n"
                                                    "A burst of deauthentication\n"
                                                    "frames means someone is knocking\n"
                                                    "devices off a network.\n",
                                                    I_WIFI));
                         }, 0});
    }
};
}  // namespace

Page *make_wifi_lab() { return new WifiLab(); }
