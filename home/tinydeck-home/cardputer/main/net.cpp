#include "net.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include <algorithm>
#include <time.h>

namespace net {
static const char *TAG = "net";
static SemaphoreHandle_t s_mx;
static esp_netif_t *s_netif;
static volatile bool s_scanning, s_monitor, s_connected;
static std::vector<WifiAp> s_aps;
static std::vector<Alert> s_alerts;
static std::vector<BleDev> s_ble;
static char s_want_ssid[33], s_want_pass[65];
static int s_retries;

struct Lock { Lock() { xSemaphoreTake(s_mx, portMAX_DELAY); } ~Lock() { xSemaphoreGive(s_mx); } };

const char *auth_name(int a)
{
    static const char *const N[] = {"open", "WEP", "WPA", "WPA2", "WPA3", "WPA2-E", "?"};
    return N[a < 0 || a > 6 ? 6 : a];
}

// ---------------------------------------------------------------- saved networks (NVS "wifi")
struct Saved { char ssid[33]; char pass[65]; };
static int load_saved(Saved *out, int max)
{
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READONLY, &h) != ESP_OK) return 0;
    size_t n = sizeof(Saved) * max;
    int k = 0;
    if (nvs_get_blob(h, "nets", out, &n) == ESP_OK) k = (int)(n / sizeof(Saved));
    nvs_close(h);
    return k;
}
static void store_saved(const Saved *s, int k)
{
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "nets", s, sizeof(Saved) * k);
    nvs_commit(h);
    nvs_close(h);
}
std::vector<std::string> saved()
{
    Saved s[6];
    int k = load_saved(s, 6);
    std::vector<std::string> v;
    for (int i = 0; i < k; i++) v.push_back(s[i].ssid);
    return v;
}
void forget(const char *ssid)
{
    Saved s[6];
    int k = load_saved(s, 6), j = 0;
    for (int i = 0; i < k; i++) if (strcmp(s[i].ssid, ssid)) s[j++] = s[i];
    store_saved(s, j);
}
static void remember(const char *ssid, const char *pass)
{
    Saved s[6];
    int k = load_saved(s, 6);
    Saved n = {};
    snprintf(n.ssid, sizeof n.ssid, "%s", ssid);
    snprintf(n.pass, sizeof n.pass, "%s", pass);
    // newest first, no duplicates
    Saved o[6];
    int j = 0;
    o[j++] = n;
    for (int i = 0; i < k && j < 6; i++) if (strcmp(s[i].ssid, ssid)) o[j++] = s[i];
    store_saved(o, j);
}

// ---------------------------------------------------------------- the connection
static void on_event(void *, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_connected = false;
        g_st.wifi = s_want_ssid[0] && !s_monitor ? 1 : 0;
        g_st.ip[0] = 0;
        if (s_want_ssid[0] && !s_monitor && s_retries++ < 6) esp_wifi_connect();
        else if (s_retries >= 6) g_st.wifi = 0;
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        snprintf(g_st.ip, sizeof g_st.ip, IPSTR, IP2STR(&e->ip_info.ip));
        s_connected = true;
        s_retries = 0;
        g_st.wifi = 2;
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) { snprintf(g_st.ssid, sizeof g_st.ssid, "%s", (char *)ap.ssid); g_st.rssi = ap.rssi; }
        if (!esp_sntp_enabled()) {
            esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
            esp_sntp_setservername(0, "pool.ntp.org");
            esp_sntp_init();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        uint16_t n = 0;
        esp_wifi_scan_get_ap_num(&n);
        if (n > 40) n = 40;
        wifi_ap_record_t *r = (wifi_ap_record_t *)calloc(n ? n : 1, sizeof *r);
        if (r && esp_wifi_scan_get_ap_records(&n, r) == ESP_OK) {
            Lock l;
            // keep the CYD's finds; replace ours
            s_aps.erase(std::remove_if(s_aps.begin(), s_aps.end(), [](const WifiAp &a) { return !(a.flags & AP_CYD); }), s_aps.end());
            for (int i = 0; i < n; i++) {
                WifiAp a = {};
                snprintf(a.ssid, sizeof a.ssid, "%s", (char *)r[i].ssid);
                memcpy(a.bssid, r[i].bssid, 6);
                a.ch = r[i].primary;
                a.rssi = r[i].rssi;
                switch (r[i].authmode) {
                    case WIFI_AUTH_OPEN: a.auth = AU_OPEN; break;
                    case WIFI_AUTH_WEP: a.auth = AU_WEP; break;
                    case WIFI_AUTH_WPA_PSK: a.auth = AU_WPA; break;
                    case WIFI_AUTH_WPA2_PSK: case WIFI_AUTH_WPA_WPA2_PSK: a.auth = AU_WPA2; break;
                    case WIFI_AUTH_WPA3_PSK: case WIFI_AUTH_WPA2_WPA3_PSK: a.auth = AU_WPA3; break;
                    case WIFI_AUTH_WPA2_ENTERPRISE: a.auth = AU_WPA2E; break;
                    default: a.auth = AU_OTHER; break;
                }
                if (!a.ssid[0]) a.flags |= AP_HIDDEN;
                if (s_connected && !strcmp(a.ssid, g_st.ssid)) a.flags |= AP_MINE;
                // the same radio found by both chips: keep one
                auto same = std::find_if(s_aps.begin(), s_aps.end(), [&](const WifiAp &b) { return !memcmp(a.bssid, b.bssid, 6); });
                if (same != s_aps.end()) { if (a.rssi > same->rssi) same->rssi = a.rssi; continue; }
                s_aps.push_back(a);
            }
        }
        free(r);
        {
            Lock l;
            // evil twins: one name, different security (an open copy of a protected network is the classic trap)
            for (auto &a : s_aps) a.flags &= ~AP_TWIN;
            for (size_t i = 0; i < s_aps.size(); i++)
                for (size_t j = i + 1; j < s_aps.size(); j++) {
                    WifiAp &a = s_aps[i], &b = s_aps[j];
                    if (!a.ssid[0] || strcmp(a.ssid, b.ssid) || a.auth == b.auth) continue;
                    a.flags |= AP_TWIN, b.flags |= AP_TWIN;
                }
            std::sort(s_aps.begin(), s_aps.end(), [](const WifiAp &a, const WifiAp &b) { return a.rssi > b.rssi; });
        }
        for (auto &a : aps())
            if (a.flags & AP_TWIN && a.auth == AU_OPEN) {
                char t[48];
                snprintf(t, sizeof t, "Open copy of \"%.24s\"", a.ssid);
                alert(AL_OPEN_TWIN, a.ch, a.rssi, a.bssid, t);
            }
        s_scanning = false;
    }
}

void start()
{
    s_mx = xSemaphoreCreateMutex();
    esp_netif_init();
    esp_event_loop_create_default();
    s_netif = esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&cfg) != ESP_OK) { ESP_LOGE(TAG, "wifi init failed"); return; }
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    setenv("TZ", "UTC0", 1);
    tzset();
    if (g_prefs.wifi_auto) {
        Saved s[6];
        int k = load_saved(s, 6);
        if (k > 0) connect(s[0].ssid, s[0].pass, false);
    }
}

void connect(const char *ssid, const char *pass, bool save)
{
    snprintf(s_want_ssid, sizeof s_want_ssid, "%s", ssid);
    snprintf(s_want_pass, sizeof s_want_pass, "%s", pass ? pass : "");
    if (save) remember(ssid, pass ? pass : "");
    wifi_config_t c = {};
    snprintf((char *)c.sta.ssid, sizeof c.sta.ssid, "%s", ssid);
    snprintf((char *)c.sta.password, sizeof c.sta.password, "%s", s_want_pass);
    c.sta.threshold.authmode = s_want_pass[0] ? WIFI_AUTH_WEP : WIFI_AUTH_OPEN;
    s_retries = 0;
    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &c);
    g_st.wifi = 1;
    snprintf(g_st.ssid, sizeof g_st.ssid, "%s", ssid);
    esp_wifi_connect();
}

void disconnect()
{
    s_want_ssid[0] = 0;
    esp_wifi_disconnect();
    g_st.wifi = 0;
}

bool connected() { return s_connected; }

// ---------------------------------------------------------------- scanning
void scan_start()
{
    if (s_scanning || s_monitor) return;
    wifi_scan_config_t c = {};
    c.show_hidden = true;
    c.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    c.scan_time.active.min = 60;
    c.scan_time.active.max = 120;
    if (esp_wifi_scan_start(&c, false) == ESP_OK) s_scanning = true;
    lnk::radio(RC_WIFI_SCAN);   // the CYD scans too; its results come back as L_YAPS
}
bool scanning() { return s_scanning; }
std::vector<WifiAp> aps() { Lock l; return s_aps; }

// ---------------------------------------------------------------- the packet monitor
static ChanStats s_cur[15], s_last[15];
static uint16_t s_hist[15][60];
static int s_hist_pos;
static int s_lo = 1, s_hi = 7, s_ch = 1;
static uint32_t s_deauth_src_count;
static uint8_t s_deauth_src[6];

static void IRAM_ATTR on_pkt(void *buf, wifi_promiscuous_pkt_type_t type)
{
    const wifi_promiscuous_pkt_t *p = (const wifi_promiscuous_pkt_t *)buf;
    int ch = p->rx_ctrl.channel;
    if (ch < 1 || ch > 14) return;
    ChanStats &c = s_cur[ch];
    if (p->rx_ctrl.rssi > c.rssi_max) c.rssi_max = p->rx_ctrl.rssi;
    if (type == WIFI_PKT_MGMT) {
        c.mgmt++;
        uint8_t sub = (p->payload[0] >> 4) & 15;
        if (sub == 0x8) c.beacon++;
        else if (sub == 0x4) c.probe++;
        else if (sub == 0xC || sub == 0xA) {   // deauthentication / disassociation
            c.deauth++;
            memcpy(s_deauth_src, p->payload + 10, 6);   // who sent it (often spoofed as the AP)
            s_deauth_src_count++;
        }
    } else if (type == WIFI_PKT_DATA) c.data++;
    else if (type == WIFI_PKT_CTRL) c.ctrl++;
}

static void monitor_task(void *)
{
    TickType_t last = xTaskGetTickCount();
    int ms = 0;
    while (s_monitor) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(125));
        // hop: each channel gets its share of every second
        s_ch = s_ch >= s_hi ? s_lo : s_ch + 1;
        esp_wifi_set_channel(s_ch, WIFI_SECOND_CHAN_NONE);
        ms += 125;
        if (ms >= 1000) {
            ms = 0;
            Lock l;
            int nch = s_hi - s_lo + 1;
            for (int ch = s_lo; ch <= s_hi; ch++) {
                // each channel was listened to 1/nch of the second: scale to a whole second
                ChanStats c = s_cur[ch];
                auto sc = [&](uint16_t v) { return (uint16_t)(v * nch > 65535 ? 65535 : v * nch); };
                c.mgmt = sc(c.mgmt), c.data = sc(c.data), c.ctrl = sc(c.ctrl), c.beacon = sc(c.beacon), c.probe = sc(c.probe), c.deauth = sc(c.deauth);
                s_last[ch] = c;
                s_hist[ch][s_hist_pos] = c.mgmt + c.data + c.ctrl;
                if (c.deauth >= 20) {
                    char t[48];
                    snprintf(t, sizeof t, "Deauth flood: %d/s on ch %d", c.deauth, ch);
                    alert(AL_DEAUTH, ch, c.rssi_max, s_deauth_src, t);
                }
                memset(&s_cur[ch], 0, sizeof(ChanStats));
                s_cur[ch].rssi_max = -127;
            }
            s_hist_pos = (s_hist_pos + 1) % 60;
        }
    }
    vTaskDelete(nullptr);
}

void monitor_start(int lo, int hi)
{
    if (s_monitor) return;
    s_lo = lo, s_hi = hi, s_ch = lo;
    s_want_ssid[0] = 0;   // the monitor needs the radio: the connection pauses
    esp_wifi_disconnect();
    for (auto &c : s_cur) { memset(&c, 0, sizeof c); c.rssi_max = -127; }
    memset(s_last, 0, sizeof s_last);
    memset(s_hist, 0, sizeof s_hist);
    wifi_promiscuous_filter_t f = {WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA | WIFI_PROMIS_FILTER_MASK_CTRL};
    esp_wifi_set_promiscuous_filter(&f);
    esp_wifi_set_promiscuous_rx_cb(on_pkt);
    esp_wifi_set_promiscuous(true);
    s_monitor = true;
    xTaskCreatePinnedToCore(monitor_task, "wmon", 3072, nullptr, 12, nullptr, 0);
    lnk::radio(RC_WIFI_MON, (uint8_t)(hi + 1), 13);   // the CYD takes the rest of the band
}

void monitor_stop()
{
    if (!s_monitor) return;
    s_monitor = false;
    esp_wifi_set_promiscuous(false);
    lnk::radio(RC_OFF);
    vTaskDelay(pdMS_TO_TICKS(150));
    // back on the network we were on
    if (g_prefs.wifi_auto) {
        Saved s[6];
        int k = load_saved(s, 6);
        if (k > 0) connect(s[0].ssid, s[0].pass, false);
    }
}
bool monitoring() { return s_monitor; }

ChanStats chan(int ch) { Lock l; return ch >= 1 && ch <= 14 ? s_last[ch] : ChanStats{}; }
int chan_history(int ch, uint16_t *out, int n)
{
    Lock l;
    if (ch < 1 || ch > 14) return 0;
    if (n > 60) n = 60;
    for (int i = 0; i < n; i++) out[i] = s_hist[ch][(s_hist_pos - n + i + 60) % 60];
    return n;
}

// ---------------------------------------------------------------- alerts
std::vector<Alert> alerts() { Lock l; return s_alerts; }
void alert(uint8_t kind, uint8_t ch, int8_t rssi, const uint8_t *bssid, const char *text)
{
    Alert a = {};
    a.t = g_st.epoch ? g_st.epoch : g_st.cp.uptime_s;
    a.kind = kind, a.ch = ch, a.rssi = rssi;
    if (bssid) memcpy(a.bssid, bssid, 6);
    snprintf(a.text, sizeof a.text, "%s", text);
    {
        Lock l;
        // the same alert again within a minute: just update it
        for (auto &o : s_alerts)
            if (o.kind == kind && !strcmp(o.text, a.text) && a.t - o.t < 60) { o = a; return; }
        s_alerts.insert(s_alerts.begin(), a);
        if (s_alerts.size() > 30) s_alerts.pop_back();
    }
    uint8_t b[60];
    b[0] = kind, b[1] = ch, b[2] = (uint8_t)rssi;
    memcpy(b + 3, a.bssid, 6);
    int n = (int)strlen(a.text);
    memcpy(b + 9, a.text, n);
    lnk::send(L_ALERT, b, 9 + n);
    toast(2, text, 3);
    sound::chime(3);
}

// ---------------------------------------------------------------- Bluetooth devices
std::vector<BleDev> ble_devs() { Lock l; return s_ble; }
void ble_clear() { Lock l; s_ble.clear(); }
void ble_put(const BleDev &d)
{
    Lock l;
    for (auto &o : s_ble)
        if (!memcmp(o.addr, d.addr, 6)) {
            uint16_t seen = o.seen_s;
            int avg = o.rssi_avg ? o.rssi_avg : d.rssi;
            o.rssi = d.rssi;
            o.rssi_avg = (int8_t)((avg * 3 + d.rssi) / 4);
            if (d.name[0]) memcpy(o.name, d.name, sizeof o.name);
            if (d.kind != BK_UNKNOWN) o.kind = d.kind;
            o.flags |= d.flags;
            o.seen_s = seen;
            return;
        }
    if (s_ble.size() >= 60) {
        // forget the weakest
        auto w = std::min_element(s_ble.begin(), s_ble.end(), [](const BleDev &a, const BleDev &b) { return a.rssi < b.rssi; });
        if (w->rssi > d.rssi) return;
        s_ble.erase(w);
    }
    BleDev n = d;
    n.rssi_avg = d.rssi;
    s_ble.push_back(n);
}

// ---------------------------------------------------------------- what the CYD's radios found
void from_cyd(const lnk::In &m)
{
    if (m.type == L_YAPS) {
        int n = m.len / sizeof(WifiAp);
        Lock l;
        for (int i = 0; i < n; i++) {
            WifiAp a;
            memcpy(&a, m.data + i * sizeof(WifiAp), sizeof a);
            a.flags |= AP_CYD;
            auto same = std::find_if(s_aps.begin(), s_aps.end(), [&](const WifiAp &b) { return !memcmp(a.bssid, b.bssid, 6); });
            if (same != s_aps.end()) continue;
            s_aps.push_back(a);
        }
        std::sort(s_aps.begin(), s_aps.end(), [](const WifiAp &a, const WifiAp &b) { return a.rssi > b.rssi; });
    } else if (m.type == L_YCHAN && m.len >= 1 + sizeof(ChanStats)) {
        int ch = m.data[0];
        if (ch < 1 || ch > 14) return;
        ChanStats c;
        memcpy(&c, m.data + 1, sizeof c);
        Lock l;
        s_last[ch] = c;
        s_hist[ch][(s_hist_pos + 59) % 60] = c.mgmt + c.data + c.ctrl;
        if (c.deauth >= 20) {
            char t[48];
            snprintf(t, sizeof t, "Deauth flood: %d/s on ch %d", c.deauth, ch);
            xSemaphoreGive(s_mx);
            alert(AL_DEAUTH, ch, c.rssi_max, nullptr, t);
            xSemaphoreTake(s_mx, portMAX_DELAY);
        }
    } else if (m.type == L_YBT) {
        int n = m.len / sizeof(BleDev);
        for (int i = 0; i < n; i++) {
            BleDev d;
            memcpy(&d, m.data + i * sizeof(BleDev), sizeof d);
            d.flags |= BD_CLASSIC;
            d.kind = BK_CLASSIC;
            ble_put(d);
        }
    }
}

}  // namespace net
