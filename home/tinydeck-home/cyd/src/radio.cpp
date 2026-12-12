#include "radio.h"
#include "link.h"
#include <Arduino.h>
#include <WiFi.h>
#include "esp_wifi.h"
#include "soc/soc_caps.h"
#if SOC_BT_CLASSIC_SUPPORTED
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#define HAVE_BT_CLASSIC 1
#else
#define HAVE_BT_CLASSIC 0   // the C5 has BLE only: no Classic Bluetooth scan to lend
#endif
#include <string.h>

static uint8_t s_mode = RC_OFF, s_lo = 8, s_hi = 13, s_ch = 8;
static bool s_wifi_on, s_bt_on, s_scan_pending;
static uint32_t s_hop_at, s_sec_at;
static ChanStats s_cur[15];

static void wifi_off()
{
    if (!s_wifi_on) return;
    esp_wifi_set_promiscuous(false);
    WiFi.scanDelete();
    WiFi.mode(WIFI_OFF);
    s_wifi_on = false;
}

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
        else if (sub == 0xC || sub == 0xA) c.deauth++;
    } else if (type == WIFI_PKT_DATA) c.data++;
    else if (type == WIFI_PKT_CTRL) c.ctrl++;
}

#if HAVE_BT_CLASSIC
// ---- Classic Bluetooth discovery
static BleDev s_bt[12];
static volatile int s_nbt;
static void bt_cb(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
    if (event == ESP_BT_GAP_DISC_RES_EVT) {
        BleDev d = {};
        memcpy(d.addr, param->disc_res.bda, 6);
        d.rssi = -100;
        for (int i = 0; i < param->disc_res.num_prop; i++) {
            esp_bt_gap_dev_prop_t &pr = param->disc_res.prop[i];
            if (pr.type == ESP_BT_GAP_DEV_PROP_RSSI) d.rssi = *(int8_t *)pr.val;
            else if (pr.type == ESP_BT_GAP_DEV_PROP_BDNAME) { int n = pr.len < 19 ? pr.len : 19; memcpy(d.name, pr.val, n); d.name[n] = 0; }
            else if (pr.type == ESP_BT_GAP_DEV_PROP_EIR && !d.name[0]) {
                uint8_t len = 0;
                uint8_t *nm = esp_bt_gap_resolve_eir_data((uint8_t *)pr.val, ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME, &len);
                if (!nm) nm = esp_bt_gap_resolve_eir_data((uint8_t *)pr.val, ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME, &len);
                if (nm) { int n = len < 19 ? len : 19; memcpy(d.name, nm, n); d.name[n] = 0; }
            }
        }
        d.kind = BK_CLASSIC;
        d.flags = BD_CLASSIC;
        d.rssi_avg = d.rssi;
        int n = s_nbt;
        for (int i = 0; i < n; i++) if (!memcmp(s_bt[i].addr, d.addr, 6)) { s_bt[i] = d; return; }
        if (n < 12) { s_bt[n] = d; s_nbt = n + 1; }
    } else if (event == ESP_BT_GAP_DISC_STATE_CHANGED_EVT && param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED && s_mode == RC_BT_SCAN) {
        esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 10, 0);   // keep looking
    }
}

static void bt_off()
{
    if (!s_bt_on) return;
    esp_bt_gap_cancel_discovery();
    esp_bluedroid_disable();
    esp_bluedroid_deinit();
    esp_bt_controller_disable();
    esp_bt_controller_deinit();
    s_bt_on = false;
}

static bool bt_on()
{
    if (s_bt_on) return true;
    esp_bt_controller_mem_release(ESP_BT_MODE_BLE);
    esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    cfg.mode = ESP_BT_MODE_CLASSIC_BT;
    if (esp_bt_controller_init(&cfg) != ESP_OK) return false;
    if (esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT) != ESP_OK) return false;
    if (esp_bluedroid_init() != ESP_OK || esp_bluedroid_enable() != ESP_OK) return false;
    esp_bt_gap_register_callback(bt_cb);
    esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
    s_bt_on = true;
    return true;
}
#else
static BleDev s_bt[1];
static volatile int s_nbt;
static void bt_off() {}
static bool bt_on() { return false; }
#endif

uint8_t radio_mode() { return s_mode; }
void radio_cmd(uint8_t mode, uint8_t lo, uint8_t hi)
{
    if (mode != RC_BT_SCAN) bt_off();
    if (mode == RC_OFF || mode == RC_BT_SCAN) wifi_off();
    s_mode = mode;
    if (mode == RC_WIFI_SCAN) {
        if (!s_wifi_on) { WiFi.mode(WIFI_STA); s_wifi_on = true; }
        esp_wifi_set_promiscuous(false);
        WiFi.scanNetworks(true, true);
        s_scan_pending = true;
    } else if (mode == RC_WIFI_MON) {
        s_lo = lo < 1 ? 1 : lo, s_hi = hi > 13 ? 13 : hi;
        if (s_lo > s_hi) { s_mode = RC_OFF; return; }
        if (!s_wifi_on) { WiFi.mode(WIFI_STA); s_wifi_on = true; }
        WiFi.disconnect();
        memset(s_cur, 0, sizeof s_cur);
        for (auto &c : s_cur) c.rssi_max = -127;
        wifi_promiscuous_filter_t f = {WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA | WIFI_PROMIS_FILTER_MASK_CTRL};
        esp_wifi_set_promiscuous_filter(&f);
        esp_wifi_set_promiscuous_rx_cb(on_pkt);
        esp_wifi_set_promiscuous(true);
        s_ch = s_lo;
        esp_wifi_set_channel(s_ch, WIFI_SECOND_CHAN_NONE);
        s_hop_at = s_sec_at = millis();
    } else if (mode == RC_BT_SCAN) {
        s_nbt = 0;
#if HAVE_BT_CLASSIC
        if (bt_on()) esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 10, 0);
#endif
    }
}

void radio_poll()
{
    uint32_t now = millis();
    if (s_mode == RC_WIFI_SCAN && s_scan_pending) {
        int n = WiFi.scanComplete();
        if (n >= 0) {
            s_scan_pending = false;
            WifiAp out[5];
            int k = 0;
            for (int i = 0; i < n && i < 30; i++) {
                WifiAp &a = out[k++];
                memset(&a, 0, sizeof a);
                snprintf(a.ssid, sizeof a.ssid, "%s", WiFi.SSID(i).c_str());
                memcpy(a.bssid, WiFi.BSSID(i), 6);
                a.ch = WiFi.channel(i);
                a.rssi = WiFi.RSSI(i);
                switch (WiFi.encryptionType(i)) {
                    case WIFI_AUTH_OPEN: a.auth = AU_OPEN; break;
                    case WIFI_AUTH_WEP: a.auth = AU_WEP; break;
                    case WIFI_AUTH_WPA_PSK: a.auth = AU_WPA; break;
                    case WIFI_AUTH_WPA2_PSK: case WIFI_AUTH_WPA_WPA2_PSK: a.auth = AU_WPA2; break;
                    case WIFI_AUTH_WPA3_PSK: case WIFI_AUTH_WPA2_WPA3_PSK: a.auth = AU_WPA3; break;
                    case WIFI_AUTH_WPA2_ENTERPRISE: a.auth = AU_WPA2E; break;
                    default: a.auth = AU_OTHER; break;
                }
                if (!a.ssid[0]) a.flags |= AP_HIDDEN;
                if (k == 5) { radio_send(L_YAPS, out, sizeof(WifiAp) * k); k = 0; delay(2); }
            }
            if (k) radio_send(L_YAPS, out, sizeof(WifiAp) * k);
            WiFi.scanDelete();
        }
    } else if (s_mode == RC_WIFI_MON) {
        int nch = s_hi - s_lo + 1;
        if (now - s_hop_at >= 125) {
            s_hop_at = now;
            s_ch = s_ch >= s_hi ? s_lo : s_ch + 1;
            esp_wifi_set_channel(s_ch, WIFI_SECOND_CHAN_NONE);
        }
        if (now - s_sec_at >= 1000) {
            s_sec_at = now;
            for (int ch = s_lo; ch <= s_hi; ch++) {
                ChanStats c = s_cur[ch];
                auto sc = [&](uint16_t v) { return (uint16_t)(v * nch > 65535 ? 65535 : v * nch); };
                c.mgmt = sc(c.mgmt), c.data = sc(c.data), c.ctrl = sc(c.ctrl), c.beacon = sc(c.beacon), c.probe = sc(c.probe), c.deauth = sc(c.deauth);
                uint8_t b[1 + sizeof(ChanStats)];
                b[0] = (uint8_t)ch;
                memcpy(b + 1, &c, sizeof c);
                radio_send(L_YCHAN, b, sizeof b);
                memset(&s_cur[ch], 0, sizeof(ChanStats));
                s_cur[ch].rssi_max = -127;
            }
        }
    } else if (s_mode == RC_BT_SCAN) {
        static uint32_t last;
        if (now - last > 1500 && s_nbt) {
            last = now;
            int n = s_nbt;
            for (int i = 0; i < n; i += 6) {
                int k = n - i < 6 ? n - i : 6;
                radio_send(L_YBT, &s_bt[i], sizeof(BleDev) * k);
            }
        }
    }
}
