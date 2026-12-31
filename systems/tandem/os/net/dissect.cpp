#include "dissect.h"
#include "net.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include <sys/socket.h>

namespace pkt {

namespace {
uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
uint32_t ne32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
std::string fmt(const char *f, ...) __attribute__((format(printf, 1, 2)));
std::string fmt(const char *f, ...)
{
    char b[256];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    return b;
}
std::string mac(const uint8_t *m) { return fmt("%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]); }
std::string mac_nice(const uint8_t *m)
{
    static const uint8_t FF[6] = {255, 255, 255, 255, 255, 255};
    if (!memcmp(m, FF, 6)) return "Everyone";
    return mac(m);
}
std::string mac_long(const uint8_t *m) { const std::string v = vendor(m); return mac(m) + (v.empty() ? "" : " (" + v + ")"); }
std::string ip6(const uint8_t *p) { char b[64] = ""; inet_ntop(AF_INET6, p, b, sizeof b); return b; }
std::string printable(const uint8_t *p, size_t n)
{
    std::string s;
    for (size_t i = 0; i < n; i++) s += p[i] >= 0x20 && p[i] != 0x7F ? (char)p[i] : '.';
    return s;
}

struct Ctx {
    const uint8_t *p;
    size_t cap;
    Info *o;
    std::vector<Field> *f;
    void add(int d, const char *n, const std::string &v, size_t off, size_t len) { if (f) f->push_back({d, n, v, (int)off, (int)len}); }
    bool has(size_t off, size_t n) const { return off + n <= cap; }
    void cut() { o->info += o->info.empty() ? "(cut short)" : " (cut short)"; }
};

// ---------------------------------------------------------------- names in DNS messages
bool dns_name(const uint8_t *m, size_t n, size_t *at, std::string *out)
{
    size_t i = *at, jumps = 0;
    bool jumped = false;
    out->clear();
    while (i < n) {
        const uint8_t l = m[i];
        if (!l) { if (!jumped) *at = i + 1; if (out->empty()) *out = "."; return true; }
        if ((l & 0xC0) == 0xC0) {
            if (i + 1 >= n || ++jumps > 12) return false;
            if (!jumped) *at = i + 2;
            jumped = true;
            i = (size_t)(l & 0x3F) << 8 | m[i + 1];
            continue;
        }
        if (l > 63 || i + 1 + l > n) return false;
        if (!out->empty()) *out += '.';
        *out += printable(m + i + 1, l);
        i += 1 + l;
    }
    return false;
}
const char *dns_type(int t)
{
    switch (t) {
        case 1: return "A"; case 2: return "NS"; case 5: return "CNAME"; case 6: return "SOA"; case 12: return "PTR"; case 15: return "MX"; case 16: return "TXT";
        case 28: return "AAAA"; case 33: return "SRV"; case 41: return "OPT"; case 47: return "NSEC"; case 64: return "SVCB"; case 65: return "HTTPS"; case 255: return "ANY";
        default: return "?";
    }
}
void dns(Ctx &c, size_t off, size_t n, int d, bool mdns)
{
    const uint8_t *m = c.p + off;
    c.o->kind = K_DNS, c.o->proto = mdns ? "mDNS" : "DNS";
    if (n < 12) { c.cut(); return; }
    const int fl = be16(m + 2), qd = be16(m + 4), an = be16(m + 6), rcode = fl & 15;
    const bool resp = fl & 0x8000;
    c.add(d, mdns ? "Multicast DNS" : "Domain name system", resp ? "response" : "query", off, n);
    c.add(d + 1, "Transaction", fmt("0x%04x", be16(m)), off, 2);
    static const char *const RC[] = {"no error", "format error", "server failure", "no such name", "not implemented", "refused"};
    c.add(d + 1, "Flags", fmt("0x%04x%s%s%s", fl, resp ? ", response" : ", query", fl & 0x100 ? ", recursion wanted" : "", resp ? (std::string(", ") + (rcode < 6 ? RC[rcode] : "error")).c_str() : ""), off + 2, 2);
    c.add(d + 1, "Counts", fmt("%d question%s, %d answer%s", qd, qd == 1 ? "" : "s", an, an == 1 ? "" : "s"), off + 4, 8);
    size_t at = 12;
    std::string name, first, answers;
    for (int i = 0; i < qd && i < 20; i++) {
        const size_t s = at;
        if (!dns_name(m, n, &at, &name) || at + 4 > n) { c.cut(); return; }
        const int t = be16(m + at);
        at += 4;
        if (i == 0) first = std::string(dns_type(t)) + " " + name;
        c.add(d + 1, "Question", std::string(dns_type(t)) + " " + name, off + s, at - s);
    }
    for (int i = 0; i < an && i < 40; i++) {
        const size_t s = at;
        if (!dns_name(m, n, &at, &name) || at + 10 > n) break;
        const int t = be16(m + at), len = be16(m + at + 8);
        const uint32_t ttl = be32(m + at + 4);
        at += 10;
        if (at + (size_t)len > n) break;
        std::string v;
        size_t k = at;
        if (t == 1 && len == 4) v = net::ntoa(ne32(m + at));
        else if (t == 28 && len == 16) v = ip6(m + at);
        else if (t == 5 || t == 12 || t == 2) dns_name(m, n, &k, &v);
        else if (t == 33 && len > 6) { k += 6; dns_name(m, n, &k, &v); v += fmt(":%d", be16(m + at + 4)); }
        else if (t == 16) v = printable(m + at + 1, (size_t)(len > 1 ? len - 1 : 0));
        else v = fmt("%d bytes", len);
        c.add(d + 1, "Answer", std::string(dns_type(t)) + " " + name + " = " + v + fmt(", %u s", (unsigned)ttl), off + s, at + (size_t)len - s);
        if (first.empty()) first = std::string(dns_type(t)) + " " + name;
        if (answers.size() < 60) answers += " " + v;
        at += (size_t)len;
    }
    c.o->info = (resp ? "Answer " : "Query ") + first + (resp ? (rcode ? std::string(": ") + (rcode < 6 ? RC[rcode] : "error") : answers.empty() ? "" : ":" + answers) : "");
}

void dhcp(Ctx &c, size_t off, size_t n, int d)
{
    const uint8_t *m = c.p + off;
    c.o->kind = K_DHCP, c.o->proto = "DHCP";
    if (n < 240) { c.cut(); return; }
    static const char *const T[] = {"?", "Discover", "Offer", "Request", "Decline", "ACK", "NAK", "Release", "Inform"};
    c.add(d, "DHCP", m[0] == 1 ? "from the client" : "from the server", off, n);
    c.add(d + 1, "Client", mac_long(m + 28), off + 28, 6);
    if (ne32(m + 16)) c.add(d + 1, "Address given", net::ntoa(ne32(m + 16)), off + 16, 4);
    std::string type = "?", host;
    for (size_t i = 240; i + 1 < n && m[i] != 255;) {
        if (!m[i]) { i++; continue; }
        const int o = m[i], l = m[i + 1];
        if (i + 2 + (size_t)l > n) break;
        const uint8_t *v = m + i + 2;
        const size_t at = off + i;
        if (o == 53 && l) { type = v[0] < 9 ? T[v[0]] : "?"; c.add(d + 1, "Message", type, at, (size_t)l + 2); }
        else if (o == 12) { host = printable(v, (size_t)l); c.add(d + 1, "Host name", host, at, (size_t)l + 2); }
        else if (o == 50 && l == 4) c.add(d + 1, "Asks for", net::ntoa(ne32(v)), at, 6);
        else if (o == 1 && l == 4) c.add(d + 1, "Mask", net::ntoa(ne32(v)), at, 6);
        else if (o == 3 && l >= 4) c.add(d + 1, "Router", net::ntoa(ne32(v)), at, (size_t)l + 2);
        else if (o == 6 && l >= 4) c.add(d + 1, "DNS server", net::ntoa(ne32(v)), at, (size_t)l + 2);
        else if (o == 51 && l == 4) c.add(d + 1, "Lease", fmt("%u s", (unsigned)be32(v)), at, 6);
        else if (o == 60) c.add(d + 1, "Maker", printable(v, (size_t)l), at, (size_t)l + 2);
        i += 2 + (size_t)l;
    }
    c.o->info = type + (ne32(m + 16) ? " " + net::ntoa(ne32(m + 16)) : "") + (host.empty() ? "" : " for " + host);
}

void tls(Ctx &c, size_t off, size_t n, int d)
{
    const uint8_t *m = c.p + off;
    c.o->kind = K_TLS, c.o->proto = "TLS";
    static const char *const T[] = {"Change cipher", "Alert", "Handshake", "Data"};
    const int t = m[0];
    const std::string rec = t >= 20 && t <= 23 ? T[t - 20] : "?";
    c.add(d, "TLS", fmt("%s, %d bytes", rec.c_str(), be16(m + 3)), off, n);
    c.o->info = t == 23 ? fmt("Encrypted data, %d bytes", be16(m + 3)) : rec;
    if (t != 22 || n < 6) return;
    const int h = m[5];
    const char *hn = h == 1 ? "Client hello" : h == 2 ? "Server hello" : h == 11 ? "Certificate" : h == 12 ? "Server key exchange" : h == 14 ? "Server hello done" : h == 16 ? "Client key exchange" : "Encrypted handshake";
    c.add(d + 1, "Handshake", hn, off + 5, 1);
    c.o->info = hn;
    if (h != 1 || n < 44) return;
    size_t i = 5 + 4 + 2 + 32;
    if (i >= n) return;
    i += 1 + (size_t)m[i];
    if (i + 2 > n) return;
    c.add(d + 1, "Cipher suites", fmt("%d offered", be16(m + i) / 2), off + i, 2);
    i += 2 + be16(m + i);
    if (i >= n) return;
    i += 1 + (size_t)m[i];
    if (i + 2 > n) return;
    i += 2;
    while (i + 4 <= n) {
        const int e = be16(m + i), l = be16(m + i + 2);
        if (i + 4 + (size_t)l > n) break;
        if (e == 0 && l > 5) {
            const std::string name = printable(m + i + 9, (size_t)l - 5);
            c.add(d + 1, "Server name", name, off + i + 9, (size_t)l - 5);
            c.o->info = "Client hello to " + name;
        } else if (e == 16 && l > 3) c.add(d + 1, "Speaks", printable(m + i + 7, (size_t)(m[i + 6] < l - 3 ? m[i + 6] : l - 3)), off + i, (size_t)l + 4);
        i += 4 + (size_t)l;
    }
}

bool looks_http(const uint8_t *p, size_t n)
{
    static const char *const W[] = {"GET ", "POST ", "PUT ", "HEAD ", "DELETE ", "OPTIONS ", "PATCH ", "HTTP/1", "M-SEARCH ", "NOTIFY "};
    for (auto w : W) if (n >= strlen(w) && !memcmp(p, w, strlen(w))) return true;
    return false;
}
void http(Ctx &c, size_t off, size_t n, int d, bool ssdp)
{
    c.o->kind = K_HTTP, c.o->proto = ssdp ? "SSDP" : "HTTP";
    const char *s = (const char *)c.p + off;
    size_t i = 0;
    bool first = true;
    while (i < n) {
        const char *e = (const char *)memchr(s + i, '\n', n - i);
        size_t l = e ? (size_t)(e - s) - i : n - i;
        std::string line = printable((const uint8_t *)s + i, l && s[i + l - 1] == '\r' ? l - 1 : l);
        if (line.empty()) break;
        if (first) { c.o->info = line; c.add(d, ssdp ? "SSDP" : "HTTP", line, off, n); }
        else {
            const size_t q = line.find(':');
            if (q != std::string::npos) c.add(d + 1, line.substr(0, q).c_str(), line.substr(q + 1 + (line[q + 1] == ' ')), off + i, l);
        }
        first = false;
        i += l + 1;
        if (!e) break;
    }
}

// ---------------------------------------------------------------- transport
void app(Ctx &c, size_t off, size_t n, bool udp, int d)
{
    if (!n || off >= c.cap) return;
    if (off + n > c.cap) n = c.cap - off;
    c.o->data_off = (int)off, c.o->data_len = (int)n;
    const int a = c.o->sport, b = c.o->dport;
    auto on = [&](int p) { return a == p || b == p; };
    if (udp) {
        if (on(53)) return dns(c, off, n, d, false);
        if (on(5353)) return dns(c, off, n, d, true);
        if (on(67) || on(68)) return dhcp(c, off, n, d);
        if (on(1900) && looks_http(c.p + off, n)) return http(c, off, n, d, true);
        if (on(123) && n >= 48) { c.o->proto = "NTP"; const int m = c.p[off] & 7; c.o->info = m == 3 ? "What time is it?" : m == 4 ? "The time" : fmt("mode %d", m); c.add(d, "Network time", c.o->info, off, n); return; }
        if (on(443) && c.p[off] & 0x40) { c.o->proto = "QUIC"; c.o->info = fmt("%s, %zu bytes", c.p[off] & 0x80 ? "Handshake" : "Encrypted data", n); c.add(d, "QUIC", c.o->info, off, n); return; }
    } else {
        if (n >= 6 && c.p[off] >= 20 && c.p[off] <= 23 && c.p[off + 1] == 3) return tls(c, off, n, d);
        if (looks_http(c.p + off, n)) return http(c, off, n, d, false);
        if (n > 4 && !memcmp(c.p + off, "SSH-", 4)) { c.o->proto = "SSH"; c.o->info = printable(c.p + off, n < 60 ? n : 60); c.add(d, "SSH", c.o->info, off, n); return; }
        if (on(53) && n > 14) return dns(c, off + 2, n - 2, d, false);
    }
    c.add(d, "Data", fmt("%zu bytes", n), off, n);
}

void transport(Ctx &c, uint8_t proto, size_t off, size_t n, int d)
{
    c.o->ipproto = proto;
    const uint8_t *m = c.p + off;
    if (proto == 6) {
        c.o->kind = K_TCP, c.o->proto = "TCP";
        if (!c.has(off, 20)) { c.cut(); return; }
        const int sp = be16(m), dp = be16(m + 2), hl = (m[12] >> 4) * 4, fl = m[13];
        c.o->sport = (uint16_t)sp, c.o->dport = (uint16_t)dp, c.o->tflags = (uint8_t)fl;
        std::string f;
        static const char *const N[] = {"FIN", "SYN", "RST", "PSH", "ACK", "URG"};
        for (int i : {1, 4, 3, 0, 2, 5}) if (fl >> i & 1) f += (f.empty() ? "" : " ") + std::string(N[i]);
        const int dl = (int)n - hl;
        const char *svc = service_name(dp < sp ? dp : sp);
        c.add(d, "TCP", fmt("%d to %d%s%s", sp, dp, svc ? ", " : "", svc ? svc : ""), off, (size_t)hl);
        c.add(d + 1, "Flags", f, off + 13, 1);
        c.add(d + 1, "Sequence", fmt("%u", (unsigned)be32(m + 4)), off + 4, 4);
        if (fl & 16) c.add(d + 1, "Acknowledges", fmt("%u", (unsigned)be32(m + 8)), off + 8, 4);
        c.add(d + 1, "Window", fmt("%d", be16(m + 14)), off + 14, 2);
        c.o->info = fmt("%d > %d  %s", sp, dp, f.c_str()) + (dl > 0 ? fmt("  %d bytes", dl) : "");
        if (dl > 0) app(c, off + (size_t)hl, (size_t)dl, false, d);
    } else if (proto == 17) {
        c.o->kind = K_UDP, c.o->proto = "UDP";
        if (!c.has(off, 8)) { c.cut(); return; }
        const int sp = be16(m), dp = be16(m + 2), l = be16(m + 4);
        c.o->sport = (uint16_t)sp, c.o->dport = (uint16_t)dp;
        const char *svc = service_name(dp < sp ? dp : sp, true);
        c.add(d, "UDP", fmt("%d to %d%s%s", sp, dp, svc ? ", " : "", svc ? svc : ""), off, 8);
        c.o->info = fmt("%d > %d  %d bytes", sp, dp, l - 8);
        app(c, off + 8, n > 8 ? n - 8 : 0, true, d);
    } else if (proto == 1 || proto == 58) {
        c.o->kind = K_ICMP, c.o->proto = proto == 1 ? "ICMP" : "ICMPv6";
        if (!c.has(off, 8)) { c.cut(); return; }
        const int t = m[0], code = m[1];
        std::string s = fmt("type %d code %d", t, code);
        if (proto == 1) {
            if (t == 8 || t == 0) s = fmt("%s, number %d", t ? "Ping" : "Ping reply", be16(m + 6));
            else if (t == 3) { static const char *const U[] = {"network", "host", "protocol", "port"}; s = fmt("Can't be reached: %s", code < 4 ? U[code] : code == 13 ? "not allowed" : "other"); }
            else if (t == 11) s = "Time ran out on the way";
            else if (t == 5) s = "Use another router";
        } else {
            if (t == 128 || t == 129) s = fmt("%s, number %d", t == 128 ? "Ping" : "Ping reply", be16(m + 6));
            else if (t == 135 && c.has(off, 24)) s = "Who has " + ip6(m + 8) + "?";
            else if (t == 136 && c.has(off, 24)) s = "I have " + ip6(m + 8);
            else if (t == 133) s = "Is there a router?";
            else if (t == 134) s = "Router here";
            else if (t == 143) s = "Joins a multicast group";
        }
        c.o->info = s;
        c.add(d, c.o->proto.c_str(), s, off, n);
    } else {
        c.o->proto = proto == 2 ? "IGMP" : fmt("IP %d", proto);
        c.o->info = proto == 2 ? "Multicast group" : fmt("%zu bytes", n);
        c.add(d, c.o->proto.c_str(), c.o->info, off, n);
    }
}

void network(Ctx &c, uint16_t type, size_t off, int d)
{
    c.o->ether = type;
    const uint8_t *m = c.p + off;
    if (type == 0x0800) {
        if (!c.has(off, 20)) { c.o->proto = "IP"; c.cut(); return; }
        const int hl = (m[0] & 15) * 4, tl = be16(m + 2), frag = be16(m + 6) & 0x1FFF;
        c.o->ipver = 4, c.o->sip = ne32(m + 12), c.o->dip = ne32(m + 16);
        c.o->src = net::ntoa(c.o->sip), c.o->dst = net::ntoa(c.o->dip);
        c.add(d, "IP version 4", c.o->src + " to " + c.o->dst, off, (size_t)hl);
        c.add(d + 1, "Length", fmt("%d", tl), off + 2, 2);
        c.add(d + 1, "Hops left (TTL)", fmt("%d", m[8]), off + 8, 1);
        c.add(d + 1, "Carries", m[9] == 6 ? "TCP" : m[9] == 17 ? "UDP" : m[9] == 1 ? "ICMP" : fmt("%d", m[9]), off + 9, 1);
        if (frag) { c.o->proto = "IP"; c.o->ipproto = m[9]; c.o->info = fmt("A piece of a bigger packet, at %d", frag * 8); return; }
        transport(c, m[9], off + (size_t)hl, tl > hl ? (size_t)(tl - hl) : 0, d);
    } else if (type == 0x86DD) {
        if (!c.has(off, 40)) { c.o->proto = "IPv6"; c.cut(); return; }
        c.o->ipver = 6;
        c.o->src = ip6(m + 8), c.o->dst = ip6(m + 24);
        c.add(d, "IP version 6", c.o->src + " to " + c.o->dst, off, 40);
        c.add(d + 1, "Hops left", fmt("%d", m[7]), off + 7, 1);
        size_t at = off + 40, n = be16(m + 4);
        uint8_t nh = m[6];
        while ((nh == 0 || nh == 43 || nh == 60) && c.has(at, 8) && n >= 8) { const size_t l = ((size_t)c.p[at + 1] + 1) * 8; nh = c.p[at]; at += l; n = n > l ? n - l : 0; }
        transport(c, nh, at, n, d);
    } else if (type == 0x0806) {
        c.o->kind = K_ARP, c.o->proto = "ARP";
        if (!c.has(off, 28)) { c.cut(); return; }
        const int op = be16(m + 6);
        const std::string s = net::ntoa(ne32(m + 14)), t = net::ntoa(ne32(m + 24));
        c.o->sip = ne32(m + 14), c.o->dip = ne32(m + 24);
        c.o->info = op == 1 ? (s == t ? s + " says it's here" : "Who has " + t + "? Tell " + s) : s + " is at " + mac(m + 8);
        c.add(d, "ARP", c.o->info, off, 28);
        c.add(d + 1, "From", s + ", " + mac_long(m + 8), off + 8, 10);
        c.add(d + 1, "About", t + (op == 1 ? "" : ", " + mac(m + 18)), off + 18, 10);
    } else if (type == 0x888E) {
        c.o->kind = K_EAPOL, c.o->proto = "EAPOL";
        c.o->info = "Wi-Fi key exchange";
        if (c.has(off, 8) && m[1] == 3) {
            const int k = be16(m + 5);
            const int msg = k & 0x80 ? (k & 0x40 ? 3 : 1) : (k & 0x200 ? 4 : 2);
            c.o->info = fmt("Key exchange, message %d of 4", msg);
        }
        c.add(d, "802.1X", c.o->info, off, c.cap - off);
    } else {
        c.o->proto = type < 0x600 ? "LLC" : fmt("0x%04x", type);
        c.o->info = fmt("%zu bytes", c.cap - off);
        c.add(d, "Other", c.o->proto, off, c.cap - off);
    }
}

// ---------------------------------------------------------------- 802.11
void wifi(Ctx &c, size_t off)
{
    if (!c.has(off, 10)) { c.o->kind = K_BAD, c.o->proto = "802.11"; c.cut(); return; }
    const uint8_t *m = c.p + off;
    const int type = m[0] >> 2 & 3, sub = m[0] >> 4, fl = m[1];
    static const char *const MG[] = {"Association request", "Association response", "Reassociation request", "Reassociation response", "Probe request", "Probe response", "Timing", "?",
                                     "Beacon", "ATIM", "Disassociation", "Authentication", "Deauthentication", "Action", "Action", "?"};
    static const char *const CT[] = {"?", "?", "?", "?", "Beamforming", "Beamforming", "?", "Wrapper", "Block ack request", "Block ack", "Power-save poll", "RTS", "CTS", "Ack", "End", "End"};
    c.o->encrypted = fl & 0x40;
    if (type == 1) {
        c.o->kind = K_WIFI_CTRL, c.o->proto = "802.11";
        c.o->info = CT[sub];
        memcpy(c.o->dmac, m + 4, 6);
        c.o->dst = mac_nice(m + 4);
        if (c.has(off, 16) && (sub == 11 || sub == 8 || sub == 9 || sub == 10)) { memcpy(c.o->smac, m + 10, 6); c.o->src = mac_nice(m + 10); }
        c.add(0, "802.11 control", CT[sub], off, c.cap - off);
        c.add(1, "To", mac_long(m + 4), off + 4, 6);
        return;
    }
    if (!c.has(off, 24)) { c.o->proto = "802.11"; c.cut(); return; }
    const uint8_t *a1 = m + 4, *a2 = m + 10, *a3 = m + 16, *sa = a2, *da = a1, *bs = a3;
    if (type == 2) {
        const int ds = fl & 3;
        if (ds == 1) bs = a1, da = a3;
        else if (ds == 2) bs = a2, sa = a3;
        else if (ds == 3) bs = a1, da = a3;
    }
    memcpy(c.o->smac, sa, 6), memcpy(c.o->dmac, da, 6), memcpy(c.o->bssid, bs, 6);
    c.o->src = mac_nice(sa), c.o->dst = mac_nice(da);
    if (type == 0) {
        c.o->kind = K_WIFI_MGMT, c.o->proto = "802.11", c.o->beacon = sub == 8;
        c.add(0, "802.11 management", MG[sub], off, 24);
        c.add(1, "From", mac_long(sa), off + 10, 6), c.add(1, "To", mac_long(da), off + 4, 6), c.add(1, "Network (BSSID)", mac_long(bs), off + 16, 6);
        c.add(1, "Number", fmt("%d", (m[22] | m[23] << 8) >> 4), off + 22, 2);
        size_t i = off + 24;
        std::string ssid, sec;
        bool have = false;
        if (sub == 8 || sub == 5) {
            if (!c.has(i, 12)) { c.o->info = MG[sub]; c.cut(); return; }
            const int cap_ = c.p[i + 10] | c.p[i + 11] << 8;
            sec = cap_ & 0x10 ? "WEP or WPA" : "Open";
            c.add(1, "Beacon interval", fmt("%d", c.p[i + 8] | c.p[i + 9] << 8), i + 8, 2);
            i += 12;
        } else if (sub == 0) i += 4;
        else if (sub == 2) i += 10;
        else if (sub == 11 || sub == 12 || sub == 10 || sub == 13 || sub == 1 || sub == 3) i = c.cap;
        while (i + 2 <= c.cap) {
            const int id = c.p[i], l = c.p[i + 1];
            if (i + 2 + (size_t)l > c.cap) break;
            const uint8_t *v = c.p + i + 2;
            if (id == 0) { have = true; ssid = l ? printable(v, (size_t)l) : ""; c.add(1, "Network name", l ? ssid : "(hidden)", i, (size_t)l + 2); }
            else if (id == 3 && l) c.o->wifi_ch = v[0], c.add(1, "Channel", fmt("%d", v[0]), i, 3);
            else if (id == 1) { std::string r; for (int k = 0; k < l; k++) r += fmt("%s%g", k ? ", " : "", (v[k] & 0x7F) / 2.0); c.add(1, "Rates (Mbit/s)", r, i, (size_t)l + 2); }
            else if (id == 48 && l >= 2) {
                sec = "WPA2";
                size_t k = 6;
                if ((int)k + 2 <= l) { k += 2 + 4u * (size_t)(v[k] | v[k + 1] << 8); if ((int)k + 2 <= l) { const int n = v[k] | v[k + 1] << 8; for (int q = 0; q < n && (int)k + 6 + q * 4 <= l; q++) { const int s = v[k + 2 + (size_t)q * 4 + 3]; if (s == 8 || s == 9) sec = n > 1 ? "WPA2/WPA3" : "WPA3"; if (s == 1 || s == 5) sec = "WPA2 Enterprise"; } } }
                c.add(1, "Security", sec, i, (size_t)l + 2);
            } else if (id == 221 && l > 4 && !memcmp(v, "\0\x50\xF2\x01", 4)) { if (sec != "WPA2") sec = "WPA"; }
            else if (id == 7 && l >= 2) c.add(1, "Country", printable(v, 2), i, (size_t)l + 2);
            else if (id == 45) c.add(1, "802.11n", "yes", i, (size_t)l + 2);
            else if (id == 191) c.add(1, "802.11ac", "yes", i, (size_t)l + 2);
            else if (id == 255 && l && v[0] == 35) c.add(1, "802.11ax", "yes", i, (size_t)l + 2);
            i += 2 + (size_t)l;
        }
        c.o->ssid = ssid;
        c.o->info = MG[sub];
        if (have) c.o->info += sub == 4 ? (ssid.empty() ? " for any network" : " for \"" + ssid + "\"") : ssid.empty() ? ", hidden name" : " \"" + ssid + "\"";
        if (!sec.empty() && sub == 8) c.o->info += ", " + sec;
        if ((sub == 12 || sub == 10) && c.has(off, 26)) c.o->info += fmt(", reason %d", c.p[off + 24] | c.p[off + 25] << 8);
        return;
    }
    c.o->kind = K_WIFI_DATA, c.o->proto = "802.11";
    size_t i = off + 24 + ((fl & 3) == 3 ? 6 : 0) + (sub & 8 ? 2 : 0);
    c.add(0, "802.11 data", c.o->encrypted ? "encrypted" : "not encrypted", off, i - off);
    c.add(1, "From", mac_long(sa), off + 10, 6), c.add(1, "To", mac_long(da), off + 4, 6), c.add(1, "Network (BSSID)", mac_long(bs), off + 16, 6);
    if (sub & 4) { c.o->info = "Nothing to send"; return; }
    if (c.o->encrypted) { c.o->info = "Encrypted data"; c.add(0, "Data", "encrypted, can't be read", i, c.cap > i ? c.cap - i : 0); return; }
    if (c.has(i, 8) && c.p[i] == 0xAA && c.p[i + 1] == 0xAA) network(c, be16(c.p + i + 6), i + 8, 0);
    else c.o->info = "Data";
}
}  // namespace

void dissect(Link link, const uint8_t *p, size_t cap, size_t, Info *o, std::vector<Field> *f)
{
    *o = Info();
    if (f) f->clear();
    Ctx c = {p, cap, o, f};
    if (link == WIFI_RADIOTAP) {
        if (cap < 8) return;
        const size_t l = p[2] | p[3] << 8;
        c.add(0, "Radio", fmt("%zu bytes of radio notes", l), 0, l);
        if (l < cap) wifi(c, l);
        return;
    }
    if (link == WIFI) { wifi(c, 0); return; }
    if (cap < 14) { o->kind = K_BAD, o->proto = "?", o->info = "too short"; return; }
    memcpy(o->dmac, p, 6), memcpy(o->smac, p + 6, 6);
    o->src = mac_nice(p + 6), o->dst = mac_nice(p);
    const uint16_t t = be16(p + 12);
    c.add(0, "Ethernet", mac(p + 6) + " to " + mac(p), 0, 14);
    c.add(1, "From", mac_long(p + 6), 6, 6), c.add(1, "To", mac_nice(p) == "Everyone" ? "Everyone" : mac_long(p), 0, 6);
    network(c, t, 14, 0);
}

std::string hexdump(const uint8_t *p, size_t n, int per)
{
    std::string o;
    for (size_t i = 0; i < n; i += (size_t)per) {
        o += fmt("%04zx ", i);
        for (int k = 0; k < per; k++) o += i + (size_t)k < n ? fmt(k % 8 ? " %02x" : "  %02x", p[i + (size_t)k]) : k % 8 ? "   " : "    ";
        o += "  ";
        for (int k = 0; k < per && i + (size_t)k < n; k++) o += p[i + (size_t)k] >= 0x20 && p[i + (size_t)k] < 0x7F ? (char)p[i + (size_t)k] : '.';
        o += '\n';
    }
    return o;
}

bool made_up_mac(const uint8_t *m) { return (m[0] & 2) && !(m[0] & 1); }

// ---------------------------------------------------------------- filters
struct FilterParser {
    std::vector<std::string> t;
    size_t i = 0;
    Filter *f;
    std::string err;
    enum { AND = 1, OR, NOT, HOST, NET, PORT, PROTO, ETHER, MAC, LESS, GREATER, BCAST, MCAST, KIND, SSID_ANY, FLAGS };
    bool word(const char *w) { if (i < t.size() && t[i] == w) { i++; return true; } return false; }
    void emit(uint8_t op, uint8_t dir = 0, uint32_t a = 0, uint32_t b = 0) { f->prog_.push_back({op, dir, a, b, {}}); }
    bool fail(const std::string &e) { if (err.empty()) err = e; return false; }
    bool expr()
    {
        if (!term()) return false;
        while (word("or") || word("||")) { if (!term()) return false; emit(OR); }
        return true;
    }
    bool term()
    {
        if (!factor()) return false;
        while (i < t.size() && t[i] != ")" && t[i] != "or" && t[i] != "||") { word("and") || word("&&"); if (!factor()) return false; emit(AND); }
        return true;
    }
    bool factor()
    {
        if (i >= t.size()) return fail("the filter stops too early");
        if (word("not") || word("!")) { if (!factor()) return false; emit(NOT); return true; }
        if (word("(")) { if (!expr()) return false; return word(")") || fail("a ) is missing"); }
        return prim();
    }
    bool number(uint32_t *v) { if (i >= t.size()) return fail("a number is missing"); char *e; *v = (uint32_t)strtoul(t[i].c_str(), &e, 10); if (*e) { return fail("\"" + t[i] + "\" isn't a number"); } i++; return true; }
    bool prim()
    {
        uint8_t dir = 0;
        int proto = 0;
        static const struct { const char *n; uint8_t op; uint32_t a; } P[] = {
            {"tcp", PROTO, 6}, {"udp", PROTO, 17}, {"icmp", PROTO, 1}, {"icmp6", PROTO, 58}, {"arp", ETHER, 0x0806}, {"ip", ETHER, 0x0800}, {"ip6", ETHER, 0x86DD},
            {"dns", KIND, K_DNS}, {"dhcp", KIND, K_DHCP}, {"http", KIND, K_HTTP}, {"tls", KIND, K_TLS}, {"eapol", KIND, K_EAPOL}, {"mgmt", KIND, K_WIFI_MGMT}, {"data", KIND, K_WIFI_DATA},
            {"beacon", SSID_ANY, 0}, {"broadcast", BCAST, 0}, {"multicast", MCAST, 0}, {"syn", FLAGS, 2}, {"rst", FLAGS, 4}};
        for (auto &p : P)
            if (t[i] == p.n) {
                i++;
                const bool more = i < t.size() && (t[i] == "port" || t[i] == "src" || t[i] == "dst" || t[i] == "host" || t[i] == "portrange");
                emit(p.op, 0, p.a);
                if (more && (p.a == 6 || p.a == 17) && p.op == PROTO) { proto = 1; break; }
                return true;
            }
        if (word("src")) dir = 1; else if (word("dst")) dir = 2;
        bool ok = true;
        if (word("ether")) {
            if (word("src")) dir = 1; else if (word("dst")) dir = 2;
            word("host");
            if (i >= t.size()) return fail("a hardware address is missing");
            unsigned m[6];
            if (sscanf(t[i].c_str(), "%x:%x:%x:%x:%x:%x", m, m + 1, m + 2, m + 3, m + 4, m + 5) != 6) return fail("\"" + t[i] + "\" isn't a hardware address");
            emit(MAC, dir);
            for (int k = 0; k < 6; k++) f->prog_.back().mac[k] = (uint8_t)m[k];
            i++;
        } else if (word("port") || word("portrange")) {
            if (i >= t.size()) return fail("a port is missing");
            uint32_t a, b;
            char *e;
            a = b = (uint32_t)strtoul(t[i].c_str(), &e, 10);
            if (*e == '-') b = (uint32_t)strtoul(e + 1, &e, 10);
            if (*e || e == t[i].c_str()) {   // by name
                a = 0;
                for (uint32_t p = 1; p < 10000 && !a; p++) { const char *s = service_name((int)p); if (s && t[i] == s) a = b = p; }
                if (!a) return fail("\"" + t[i] + "\" isn't a port");
            }
            i++;
            emit(PORT, dir, a, b);
        } else if (word("less")) { uint32_t v; if (!number(&v)) return false; emit(LESS, 0, v); }
        else if (word("greater")) { uint32_t v; if (!number(&v)) return false; emit(GREATER, 0, v); }
        else {
            const bool isnet = word("net");
            if (!isnet) word("host");
            if (i >= t.size()) return fail("an address is missing");
            std::string s = t[i];
            uint32_t bits = 32, ip = 0;
            const size_t q = s.find('/');
            if (q != std::string::npos) { bits = (uint32_t)atoi(s.c_str() + q + 1); s = s.substr(0, q); }
            if (isnet) { int dots = 0; for (char ch : s) dots += ch == '.'; if (q == std::string::npos) bits = (uint32_t)(dots + 1) * 8; for (; dots < 3; dots++) s += ".0"; }
            if (!net::aton(s, &ip) || bits > 32) return fail("I don't know \"" + t[i] + "\"");
            i++;
            emit(NET, dir, ntohl(ip), bits ? ~0u << (32 - bits) : 0);
        }
        if (ok && proto) emit(AND);
        return ok;
    }
};

bool Filter::compile(const std::string &text, std::string *err)
{
    prog_.clear();
    FilterParser p;
    p.f = this;
    std::string w;
    for (char c : text + " ") {
        const bool one = c == '(' || c == ')' || c == '!';
        if (c == ' ' || one) { if (!w.empty()) p.t.push_back(w); w.clear(); if (one) p.t.push_back(std::string(1, c)); }
        else w += (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    if (p.t.empty()) return true;
    if (p.expr() && p.i == p.t.size()) return true;
    if (err) *err = p.err.empty() ? "I don't understand \"" + p.t[p.i] + "\"" : p.err;
    prog_.clear();
    return false;
}

bool Filter::match(const Info &k, size_t len) const
{
    if (prog_.empty()) return true;
    bool st[32];
    int n = 0;
    for (auto &o : prog_) {
        bool v = false;
        auto pick = [&](bool s, bool d) { return o.dir == 1 ? s : o.dir == 2 ? d : s || d; };
        switch (o.op) {
            case FilterParser::AND: if (n < 2) return false; n--; st[n - 1] = st[n - 1] && st[n]; continue;
            case FilterParser::OR: if (n < 2) return false; n--; st[n - 1] = st[n - 1] || st[n]; continue;
            case FilterParser::NOT: if (n < 1) return false; st[n - 1] = !st[n - 1]; continue;
            case FilterParser::NET: v = (k.sip || k.dip) && pick((ntohl(k.sip) & o.b) == (o.a & o.b), (ntohl(k.dip) & o.b) == (o.a & o.b)); break;
            case FilterParser::PORT: v = pick(k.sport >= o.a && k.sport <= o.b, k.dport >= o.a && k.dport <= o.b); break;
            case FilterParser::PROTO: v = k.ipproto == o.a; break;
            case FilterParser::ETHER: v = k.ether == o.a; break;
            case FilterParser::MAC: v = pick(!memcmp(k.smac, o.mac, 6), !memcmp(k.dmac, o.mac, 6)) || (!o.dir && !memcmp(k.bssid, o.mac, 6)); break;
            case FilterParser::LESS: v = len <= o.a; break;
            case FilterParser::GREATER: v = len >= o.a; break;
            case FilterParser::BCAST: { static const uint8_t F[6] = {255, 255, 255, 255, 255, 255}; v = !memcmp(k.dmac, F, 6); break; }
            case FilterParser::MCAST: v = k.dmac[0] & 1; break;
            case FilterParser::KIND: v = k.kind == o.a; break;
            case FilterParser::SSID_ANY: v = k.beacon; break;
            case FilterParser::FLAGS: v = k.ipproto == 6 && (k.tflags & o.a); break;
        }
        if (n >= 32) return false;
        st[n++] = v;
    }
    return n && st[n - 1];
}

}  // namespace pkt
