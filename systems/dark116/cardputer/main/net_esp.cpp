// Networking on the Cardputer: esp_wifi station mode + lwIP. Interface counters are counted at the
// netif (wrapped input/output functions), sockets and ARP come from lwIP's own tables.
#include "net.h"
#include "os.h"
#include "vfs.h"
#include "users.h"
#include "util.h"
#include "procfs.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_netif_net_stack.h"
#include "esp_event.h"
#include "esp_mac.h"
#include "esp_sntp.h"
#include "esp_crt_bundle.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "lwip/sockets.h"
#include "lwip/netif.h"
#include "lwip/etharp.h"
#include "lwip/tcpip.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/dns.h"
#include "lwip/inet_chksum.h"
#include "lwip/prot/icmp.h"
#include "lwip/prot/ip4.h"
#include "mbedtls/ssl.h"
#include <string.h>
#include <mutex>

namespace net {
void register_files();

static esp_netif_t *g_sta = nullptr;
static EventGroupHandle_t g_ev;
static const int EV_IP = 1, EV_FAIL = 2, EV_SCAN = 4;
static volatile int g_last_reason = 0;
static volatile bool g_enabled = false, g_connected = false, g_started = false;
static std::mutex g_mx;
static std::string g_ssid;

// ---- counters
static volatile uint64_t g_rx_bytes, g_tx_bytes, g_rx_pkts, g_tx_pkts, g_tx_err;
static netif_input_fn g_orig_input;
static netif_linkoutput_fn g_orig_linkout;
static err_t count_input(struct pbuf *p, struct netif *n)
{
    g_rx_bytes += p->tot_len;
    g_rx_pkts++;
    return g_orig_input(p, n);
}
static err_t count_linkout(struct netif *n, struct pbuf *p)
{
    g_tx_bytes += p->tot_len;
    g_tx_pkts++;
    err_t e = g_orig_linkout(n, p);
    if (e != ERR_OK) g_tx_err++;
    return e;
}
static void hook_counters()
{
    struct netif *n = (struct netif *)esp_netif_get_netif_impl(g_sta);
    if (!n || n->linkoutput == count_linkout) return;
    LOCK_TCPIP_CORE();
    g_orig_input = n->input;
    g_orig_linkout = n->linkoutput;
    n->input = count_input;
    n->linkoutput = count_linkout;
    UNLOCK_TCPIP_CORE();
}

static const char *reason_text(int r)
{
    switch (r) {
        case WIFI_REASON_NO_AP_FOUND: return "No network with that SSID was found";
        case WIFI_REASON_AUTH_FAIL: case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT: case WIFI_REASON_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_MIC_FAILURE: return "Secrets were required, but not provided (wrong password?)";
        case WIFI_REASON_ASSOC_FAIL: case WIFI_REASON_ASSOC_EXPIRE: return "The access point refused the association";
        case WIFI_REASON_BEACON_TIMEOUT: return "The access point went out of range";
        case WIFI_REASON_CONNECTION_FAIL: return "The connection failed";
        default: return "The Wi-Fi network could not be found";
    }
}

static void on_event(void *, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        auto *d = (wifi_event_sta_disconnected_t *)data;
        g_last_reason = d->reason;
        bool was = g_connected;
        g_connected = false;
        xEventGroupSetBits(g_ev, EV_FAIL);
        if (was) os::dmesg_log((std::string("wlan0: disconnected from ") + g_ssid + " (reason " + std::to_string(d->reason) + ")").c_str());
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        os::dmesg_log((std::string("wlan0: associated with ") + g_ssid).c_str());
        esp_netif_create_ip6_linklocal(g_sta);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        xEventGroupSetBits(g_ev, EV_SCAN);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        auto *e = (ip_event_got_ip_t *)data;
        g_connected = true;
        xEventGroupSetBits(g_ev, EV_IP);
        char b[96];
        snprintf(b, sizeof b, "wlan0: DHCP lease " IPSTR " gateway " IPSTR, IP2STR(&e->ip_info.ip), IP2STR(&e->ip_info.gw));
        os::dmesg_log(b);
        hook_counters();
        if (!esp_sntp_enabled()) {
            esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
            esp_sntp_setservername(0, "pool.ntp.org");
            esp_sntp_setservername(1, "time.google.com");
            esp_sntp_init();
        }
    }
}

static void wifi_up()
{
    if (g_started) return;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.nvs_enable = 0;
    if (esp_wifi_init(&cfg) != ESP_OK) { os::dmesg_log("wlan0: driver init failed (not enough memory?)"); return; }
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    g_started = g_enabled = true;
    esp_netif_set_hostname(g_sta, procfs::hostname().c_str());
    os::dmesg_log("wlan0: ESP32-S3 802.11 b/g/n radio up");
}

static void wifi_down()
{
    if (!g_started) return;
    esp_wifi_disconnect();
    esp_wifi_stop();
    esp_wifi_deinit();
    g_started = g_enabled = g_connected = false;
    os::dmesg_log("wlan0: radio off");
}

// autoconnect: the saved networks in /etc/NetworkManager/system-connections, strongest first
static void autoconnect_task(void *)
{
    os::proc_lock();
    os::proc_unlock();
    vTaskDelay(pdMS_TO_TICKS(1500));
    struct Saved { std::string ssid, psk; };
    std::vector<Saved> saved;
    {
        std::vector<std::string> names;
        users::AsRoot r;
        vfs::list("/etc/NetworkManager/system-connections", names);
        for (auto &n : names) {
            std::string d;
            if (vfs::read_file("/etc/NetworkManager/system-connections/" + n, &d)) continue;
            if (d.find("autoconnect=false") != std::string::npos) continue;
            Saved s;
            size_t p = d.find("\nssid=");
            if (p == std::string::npos) continue;
            s.ssid = d.substr(p + 6, d.find('\n', p + 1) - p - 6);
            p = d.find("\npsk=");
            if (p != std::string::npos) s.psk = d.substr(p + 5, d.find('\n', p + 1) - p - 5);
            saved.push_back(s);
        }
    }
    if (!saved.empty() && g_enabled) {
        std::vector<Ap> aps;
        wifi_scan(&aps, 5000);
        std::sort(aps.begin(), aps.end(), [](const Ap &a, const Ap &b) { return a.rssi > b.rssi; });
        for (auto &ap : aps)
            for (auto &s : saved)
                if (ap.ssid == s.ssid && !g_connected) {
                    std::string why;
                    if (wifi_connect(s.ssid, s.psk, 15000, &why) == 0) goto done;
                }
    }
done:
    vTaskDelete(nullptr);
}

void start()
{
    register_files();
    g_ev = xEventGroupCreate();
    esp_netif_init();
    esp_event_loop_create_default();
    g_sta = esp_netif_create_default_wifi_sta();
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr);
    std::string radio;
    {
        users::AsRoot r;
        vfs::read_file("/etc/NetworkManager/radio", &radio);
    }
    if (util::trim(radio) != "off") wifi_up();
    xTaskCreatePinnedToCore(autoconnect_task, "NetworkManager", 6144, nullptr, 3, nullptr, tskNO_AFFINITY);
}

// ---------------------------------------------------------------- facts
std::vector<Iface> ifaces()
{
    std::vector<Iface> v;
    Iface lo;
    lo.name = "lo";
    lo.up = lo.running = lo.loopback = true;
    lo.ip = htonl(0x7f000001);
    lo.mask = htonl(0xff000000);
    lo.mtu = 65536;
    lo.ipv6.push_back("::1/128");
    v.push_back(lo);
    Iface w;
    w.name = "wlan0";
    w.wireless = true;
    w.up = g_enabled;
    w.running = g_connected;
    esp_read_mac(w.mac, ESP_MAC_WIFI_STA);
    esp_netif_ip_info_t ip;
    if (g_sta && esp_netif_get_ip_info(g_sta, &ip) == ESP_OK && g_connected) {
        w.ip = ip.ip.addr;
        w.mask = ip.netmask.addr;
        w.gw = ip.gw.addr;
    }
    esp_netif_dhcp_status_t ds;
    w.dhcp = g_sta && esp_netif_dhcpc_get_status(g_sta, &ds) == ESP_OK && ds == ESP_NETIF_DHCP_STARTED;
    esp_ip6_addr_t v6[4];
    int n6 = g_sta && g_connected ? esp_netif_get_all_ip6(g_sta, v6) : 0;
    for (int i = 0; i < n6; i++) {
        char b[64];
        snprintf(b, sizeof b, IPV6STR "/64", IPV62STR(v6[i]));
        w.ipv6.push_back(b);
    }
    w.mtu = 1500;
    w.rx_bytes = g_rx_bytes, w.tx_bytes = g_tx_bytes, w.rx_packets = g_rx_pkts, w.tx_packets = g_tx_pkts, w.tx_errors = g_tx_err;
    v.push_back(w);
    return v;
}

int set_iface_up(const std::string &name, bool up)
{
    if (name == "lo") return 0;
    if (name != "wlan0") return -ENODEV;
    return wifi_enable(up);
}

int set_static_ip(const std::string &name, uint32_t ip, uint32_t mask, uint32_t gw)
{
    if (name != "wlan0" || !g_sta) return -ENODEV;
    if (!ip) return esp_netif_dhcpc_start(g_sta) == ESP_OK || true ? 0 : -EIO;
    esp_netif_dhcpc_stop(g_sta);
    esp_netif_ip_info_t info = {};
    info.ip.addr = ip;
    info.netmask.addr = mask;
    info.gw.addr = gw;
    return esp_netif_set_ip_info(g_sta, &info) == ESP_OK ? 0 : -EINVAL;
}

std::vector<uint32_t> dns_servers()
{
    std::vector<uint32_t> v;
    if (!g_sta) return v;
    for (auto t : {ESP_NETIF_DNS_MAIN, ESP_NETIF_DNS_BACKUP}) {
        esp_netif_dns_info_t d;
        if (esp_netif_get_dns_info(g_sta, t, &d) == ESP_OK && d.ip.type == ESP_IPADDR_TYPE_V4 && d.ip.u_addr.ip4.addr) v.push_back(d.ip.u_addr.ip4.addr);
    }
    return v;
}

int set_dns(const std::vector<uint32_t> &s)
{
    if (!g_sta) return -ENODEV;
    for (size_t i = 0; i < s.size() && i < 2; i++) {
        esp_netif_dns_info_t d = {};
        d.ip.type = ESP_IPADDR_TYPE_V4;
        d.ip.u_addr.ip4.addr = s[i];
        esp_netif_set_dns_info(g_sta, i ? ESP_NETIF_DNS_BACKUP : ESP_NETIF_DNS_MAIN, &d);
    }
    return 0;
}

std::vector<Arp> arp_table()
{
    std::vector<Arp> v;
    LOCK_TCPIP_CORE();
    for (size_t i = 0; i < ARP_TABLE_SIZE; i++) {
        ip4_addr_t *ip;
        struct netif *nf;
        struct eth_addr *eth;
        if (etharp_get_entry(i, &ip, &nf, &eth)) {
            Arp a;
            a.ip = ip->addr;
            memcpy(a.mac, eth->addr, 6);
            a.dev = "wlan0";
            a.permanent = false;
            v.push_back(a);
        }
    }
    UNLOCK_TCPIP_CORE();
    return v;
}

std::vector<Sock> sockets()
{
    std::vector<Sock> v;
    static const char *const ST[] = {"CLOSE", "LISTEN", "SYN_SENT", "SYN_RECV", "ESTABLISHED", "FIN_WAIT1", "FIN_WAIT2", "CLOSE_WAIT", "CLOSING", "LAST_ACK", "TIME_WAIT"};
    LOCK_TCPIP_CORE();
    for (struct tcp_pcb_listen *p = tcp_listen_pcbs.listen_pcbs; p; p = p->next)
        v.push_back({"tcp", ip_2_ip4(&p->local_ip)->addr, p->local_port, 0, 0, "LISTEN", 0, 0});
    for (struct tcp_pcb *p : {tcp_active_pcbs, tcp_tw_pcbs})
        for (; p; p = p->next)
            v.push_back({"tcp", ip_2_ip4(&p->local_ip)->addr, p->local_port, ip_2_ip4(&p->remote_ip)->addr, p->remote_port, p->state < 11 ? ST[p->state] : "?", 0, (int)p->snd_queuelen});
    for (struct udp_pcb *p = udp_pcbs; p; p = p->next)
        v.push_back({"udp", ip_2_ip4(&p->local_ip)->addr, p->local_port, ip_2_ip4(&p->remote_ip)->addr, p->remote_port, "", 0, 0});
    UNLOCK_TCPIP_CORE();
    return v;
}

// ---------------------------------------------------------------- Wi-Fi control
static std::string auth_name(wifi_auth_mode_t m)
{
    switch (m) {
        case WIFI_AUTH_OPEN: return "--";
        case WIFI_AUTH_WEP: return "WEP";
        case WIFI_AUTH_WPA_PSK: return "WPA1";
        case WIFI_AUTH_WPA2_PSK: return "WPA2";
        case WIFI_AUTH_WPA_WPA2_PSK: return "WPA1 WPA2";
        case WIFI_AUTH_WPA3_PSK: return "WPA3";
        case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2 WPA3";
        case WIFI_AUTH_WPA2_ENTERPRISE: return "WPA2 802.1X";
        case WIFI_AUTH_OWE: return "OWE";
        default: return "WPA2";
    }
}

int wifi_scan(std::vector<Ap> *out, int timeout_ms)
{
    if (!g_enabled) return -ENETDOWN;
    std::lock_guard<std::mutex> lk(g_mx);
    xEventGroupClearBits(g_ev, EV_SCAN);
    wifi_scan_config_t sc = {};
    sc.show_hidden = true;
    if (esp_wifi_scan_start(&sc, false) != ESP_OK) return -EBUSY;
    EventBits_t b = xEventGroupWaitBits(g_ev, EV_SCAN, pdTRUE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    if (!(b & EV_SCAN)) { esp_wifi_scan_stop(); return -ETIMEDOUT; }
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    if (n > 40) n = 40;
    std::vector<wifi_ap_record_t> recs(n);
    esp_wifi_scan_get_ap_records(&n, recs.data());
    for (int i = 0; i < n; i++) {
        Ap a;
        a.ssid = (const char *)recs[i].ssid;
        memcpy(a.bssid, recs[i].bssid, 6);
        a.rssi = recs[i].rssi;
        a.channel = recs[i].primary;
        a.security = auth_name(recs[i].authmode);
        a.hidden = a.ssid.empty();
        out->push_back(a);
    }
    return 0;
}

int wifi_connect(const std::string &ssid, const std::string &pass, int timeout_ms, std::string *why)
{
    if (!g_enabled) { *why = "Wi-Fi is disabled (nmcli radio wifi on)"; return -ENETDOWN; }
    if (ssid.size() > 32 || pass.size() > 64) { *why = "invalid SSID or password length"; return -EINVAL; }
    std::lock_guard<std::mutex> lk(g_mx);
    wifi_config_t wc = {};
    memcpy(wc.sta.ssid, ssid.data(), ssid.size());
    memcpy(wc.sta.password, pass.data(), pass.size());
    wc.sta.threshold.authmode = pass.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WEP;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    if (g_connected) { esp_wifi_disconnect(); vTaskDelay(pdMS_TO_TICKS(200)); }
    esp_netif_dhcpc_start(g_sta);
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    g_ssid = ssid;
    xEventGroupClearBits(g_ev, EV_IP | EV_FAIL);
    g_last_reason = 0;
    if (esp_wifi_connect() != ESP_OK) { *why = "the driver refused to connect"; return -EIO; }
    EventBits_t b = xEventGroupWaitBits(g_ev, EV_IP | EV_FAIL, pdTRUE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    if (b & EV_IP) return 0;
    esp_wifi_disconnect();
    *why = b & EV_FAIL ? reason_text(g_last_reason) : "no IP address from DHCP in time";
    return b & EV_FAIL ? -ECONNREFUSED : -ETIMEDOUT;
}

int wifi_disconnect()
{
    if (!g_enabled) return -ENETDOWN;
    esp_wifi_disconnect();
    g_connected = false;
    return 0;
}

WifiStatus wifi_status()
{
    WifiStatus s;
    s.enabled = g_enabled;
    s.connected = g_connected;
    if (!g_enabled) return s;
    int8_t pw = 0;
    if (esp_wifi_get_max_tx_power(&pw) == ESP_OK) s.tx_power_dbm = pw / 4;
    wifi_country_t c;
    if (esp_wifi_get_country(&c) == ESP_OK) s.country = std::string(c.cc, 2);
    wifi_ap_record_t ap;
    if (g_connected && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        s.ssid = (const char *)ap.ssid;
        memcpy(s.bssid, ap.bssid, 6);
        s.rssi = ap.rssi;
        s.channel = ap.primary;
        s.security = auth_name(ap.authmode);
    }
    return s;
}

int wifi_enable(bool on)
{
    users::AsRoot r;
    vfs::mkdir("/etc/NetworkManager", 0755);
    vfs::write_file("/etc/NetworkManager/radio", on ? "on\n" : "off\n");
    if (on) wifi_up();
    else wifi_down();
    return 0;
}

int wifi_set_power(int dbm)
{
    if (!g_enabled) return -ENETDOWN;
    return esp_wifi_set_max_tx_power((int8_t)(dbm * 4)) == ESP_OK ? 0 : -EINVAL;
}

// ---------------------------------------------------------------- ICMP over a raw socket
int icmp_echo(uint32_t dst, uint16_t id, uint16_t seq, int ttl, size_t payload, int timeout_ms, IcmpReply *r)
{
    int fd = lwip_socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
    if (fd < 0) return -errno;
    if (ttl > 0) lwip_setsockopt(fd, IPPROTO_IP, IP_TTL, &ttl, sizeof ttl);
    std::string pkt(8 + payload, 0);
    pkt[0] = ICMP_ECHO;
    pkt[4] = (char)(id >> 8);
    pkt[5] = (char)id;
    pkt[6] = (char)(seq >> 8);
    pkt[7] = (char)seq;
    for (size_t k = 0; k < payload; k++) pkt[8 + k] = (char)(0x10 + k);
    uint16_t ck = inet_chksum(pkt.data(), pkt.size());
    memcpy(&pkt[2], &ck, 2);
    struct sockaddr_in sa = {};
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = dst;
    uint64_t t0 = os::micros();
    if (lwip_sendto(fd, pkt.data(), pkt.size(), 0, (struct sockaddr *)&sa, sizeof sa) < 0) { int e = errno; lwip_close(fd); return -e; }
    for (;;) {
        int left = timeout_ms - (int)((os::micros() - t0) / 1000);
        if (left <= 0) { lwip_close(fd); return -ETIMEDOUT; }
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(fd, &rs);
        struct timeval tv = {0, (left > 100 ? 100 : left) * 1000};
        if (lwip_select(fd + 1, &rs, nullptr, nullptr, &tv) <= 0) {
            if (os::fatal_pending()) { lwip_close(fd); return -EINTR; }
            continue;
        }
        char buf[600];
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        int k = lwip_recvfrom(fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
        if (k < 28) continue;
        int ihl = (buf[0] & 0x0f) * 4;
        const uint8_t *ic = (const uint8_t *)buf + ihl;
        int type = ic[0];
        uint16_t rid, rseq;
        if (type == ICMP_ER) {
            rid = (uint16_t)(ic[4] << 8 | ic[5]);
            rseq = (uint16_t)(ic[6] << 8 | ic[7]);
        } else if ((type == ICMP_TE || type == ICMP_DUR) && k >= ihl + 8 + 28) {
            // the original packet is quoted after the 8-byte ICMP header
            const uint8_t *orig = ic + 8;
            int oihl = (orig[0] & 0x0f) * 4;
            const uint8_t *oic = orig + oihl;
            rid = (uint16_t)(oic[4] << 8 | oic[5]);
            rseq = (uint16_t)(oic[6] << 8 | oic[7]);
        } else continue;
        if (rid != id || rseq != seq) continue;
        r->from = from.sin_addr.s_addr;
        r->type = type;
        r->code = ic[1];
        r->ttl = (uint8_t)buf[8];
        r->rtt_us = (uint32_t)(os::micros() - t0);
        r->bytes = (size_t)(k - ihl);
        r->seq = seq;
        lwip_close(fd);
        return 0;
    }
}

int tls_trust_roots(mbedtls_ssl_config *conf) { return esp_crt_bundle_attach(conf) == ESP_OK ? 0 : -EIO; }

}  // namespace net
