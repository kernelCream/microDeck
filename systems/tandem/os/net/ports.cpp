// Port names and hardware makers.
#include "dissect.h"
#include <string.h>
#include "oui.inc"

namespace pkt {

struct Svc { uint16_t port; const char *tcp, *udp; };
static const Svc S[] = {
    {7, "echo", "echo"}, {9, "discard", "discard"}, {13, "daytime", nullptr}, {20, "ftp-data", nullptr}, {21, "ftp", nullptr}, {22, "ssh", nullptr}, {23, "telnet", nullptr}, {25, "smtp", nullptr},
    {37, "time", "time"}, {43, "whois", nullptr}, {49, "tacacs", nullptr}, {53, "dns", "dns"}, {67, nullptr, "dhcp"}, {68, nullptr, "dhcp"}, {69, nullptr, "tftp"}, {70, "gopher", nullptr}, {79, "finger", nullptr},
    {80, "http", nullptr}, {81, "http-alt", nullptr}, {88, "kerberos", "kerberos"}, {102, "s7comm", nullptr}, {110, "pop3", nullptr}, {111, "rpcbind", "rpcbind"}, {113, "ident", nullptr}, {119, "nntp", nullptr},
    {123, nullptr, "ntp"}, {135, "msrpc", nullptr}, {137, nullptr, "netbios-ns"}, {138, nullptr, "netbios-dgm"}, {139, "netbios-ssn", nullptr}, {143, "imap", nullptr}, {161, nullptr, "snmp"}, {162, nullptr, "snmptrap"},
    {179, "bgp", nullptr}, {389, "ldap", nullptr}, {427, "svrloc", "svrloc"}, {443, "https", "quic"}, {445, "microsoft-ds", nullptr}, {465, "smtps", nullptr}, {500, nullptr, "isakmp"}, {502, "modbus", nullptr},
    {512, "exec", nullptr}, {513, "login", nullptr}, {514, "shell", "syslog"}, {515, "printer", nullptr}, {520, nullptr, "route"}, {543, "klogin", nullptr}, {548, "afp", nullptr}, {554, "rtsp", nullptr}, {587, "submission", nullptr},
    {623, nullptr, "ipmi"}, {631, "ipp", "ipp"}, {636, "ldaps", nullptr}, {646, "ldp", nullptr}, {853, "dns-tls", nullptr}, {873, "rsync", nullptr}, {902, "vmware-auth", nullptr}, {990, "ftps", nullptr}, {993, "imaps", nullptr}, {995, "pop3s", nullptr},
    {1080, "socks", nullptr}, {1194, "openvpn", "openvpn"}, {1433, "ms-sql", nullptr}, {1521, "oracle", nullptr}, {1701, nullptr, "l2tp"}, {1723, "pptp", nullptr}, {1883, "mqtt", nullptr}, {1900, "upnp", "ssdp"},
    {2000, "cisco-sccp", nullptr}, {2049, "nfs", "nfs"}, {2082, "cpanel", nullptr}, {2181, "zookeeper", nullptr}, {2222, "ssh-alt", nullptr}, {2375, "docker", nullptr}, {2376, "docker-tls", nullptr}, {3000, "http-dev", nullptr},
    {3128, "squid-http", nullptr}, {3268, "globalcat", nullptr}, {3306, "mysql", nullptr}, {3389, "ms-rdp", nullptr}, {3478, "stun", "stun"}, {3689, "daap", nullptr}, {4000, "remoteanything", nullptr}, {4070, "spotify", nullptr}, {4433, "https-alt", nullptr},
    {4443, "https-alt", nullptr}, {4500, nullptr, "ipsec-nat"}, {4840, "opcua", nullptr}, {5000, "upnp-http", nullptr}, {5001, "http-dev", nullptr}, {5004, "rtp", "rtp"}, {5060, "sip", "sip"}, {5061, "sips", nullptr}, {5222, "xmpp", nullptr},
    {5353, nullptr, "mdns"}, {5355, nullptr, "llmnr"}, {5357, "wsd", nullptr}, {5432, "postgresql", nullptr}, {5555, "adb", nullptr}, {5601, "kibana", nullptr}, {5631, "pcanywhere", nullptr}, {5672, "amqp", nullptr}, {5683, nullptr, "coap"},
    {5800, "vnc-http", nullptr}, {5900, "vnc", nullptr}, {5901, "vnc-1", nullptr}, {5985, "winrm", nullptr}, {6000, "x11", nullptr}, {6379, "redis", nullptr}, {6443, "kubernetes", nullptr}, {6646, "unknown", nullptr}, {6667, "irc", nullptr},
    {7000, "airplay", nullptr}, {7100, "airplay", nullptr}, {7547, "cwmp", nullptr}, {7680, "delivery-opt", nullptr}, {8000, "http-alt", nullptr}, {8008, "cast-http", nullptr}, {8009, "cast", nullptr}, {8060, "roku", nullptr}, {8080, "http-proxy", nullptr},
    {8081, "http-alt", nullptr}, {8086, "influxdb", nullptr}, {8088, "http-alt", nullptr}, {8096, "jellyfin", nullptr}, {8123, "home-assistant", nullptr}, {8200, "dlna", nullptr}, {8291, "winbox", nullptr}, {8443, "https-alt", nullptr},
    {8554, "rtsp-alt", nullptr}, {8883, "mqtts", nullptr}, {8888, "http-alt", nullptr}, {9000, "http-alt", nullptr}, {9090, "prometheus", nullptr}, {9100, "jetdirect", nullptr}, {9200, "elasticsearch", nullptr}, {9999, "tplink-smart", nullptr},
    {10000, "webmin", nullptr}, {11211, "memcached", nullptr}, {27017, "mongodb", nullptr}, {32400, "plex", nullptr}, {32469, "plex-dlna", nullptr}, {49152, "upnp", nullptr}, {51820, nullptr, "wireguard"}, {62078, "iphone-sync", nullptr}};

const char *service_name(int port, bool udp)
{
    int lo = 0, hi = (int)(sizeof S / sizeof *S) - 1;
    while (lo <= hi) {
        const int m = (lo + hi) / 2;
        if (S[m].port == port) return udp ? S[m].udp : S[m].tcp;
        if (S[m].port < port) lo = m + 1; else hi = m - 1;
    }
    return nullptr;
}

std::string vendor(const uint8_t *mac)
{
    if (made_up_mac(mac)) return "";
    const uint32_t want = (uint32_t)mac[0] << 16 | mac[1] << 8 | mac[2];
    int lo = 0, hi = (int)(sizeof OUI_START / 8) - 1;
    while (lo < hi) { const int m = (lo + hi + 1) / 2; if (OUI_START[m * 2] <= want) lo = m; else hi = m - 1; }
    if (OUI_START[lo * 2] > want) return "";
    const uint8_t *p = OUI_DATA + OUI_START[lo * 2 + 1];
    uint32_t at = OUI_START[lo * 2];
    auto var = [&] { uint32_t v = 0; int s = 0; while (*p & 128) v |= (uint32_t)(*p++ & 127) << s, s += 7; return v | (uint32_t)*p++ << s; };
    const int left = OUI_N - lo * 64;
    for (int i = 0; i < 64 && i < left; i++) {
        at += var();
        const uint32_t n = var();
        if (at == want) return (const char *)OUI_NAMES + OUI_NAME_AT[n];
        if (at > want) break;
    }
    return "";
}

}  // namespace pkt
