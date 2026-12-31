// nmap, tcpdump and airscan: the command-line side of os/net.
#include "common.h"
#include "core1.h"
#include "net.h"
#include "../../net/capture.h"
#include "../../net/scan.h"
#include <arpa/inet.h>
#include <map>
#include <string.h>
#include <time.h>

using namespace cmd;

static const char *const NMAP_HELP =
    "Usage: nmap [options] target ...\n"
    "  target            192.168.1.0/24, 10.0.0.5-20, printer.local; none: the network you're on\n"
    "  -sn               only find who is there\n"
    "  -Pn               don't look first, just scan\n"
    "  -p PORTS          22,80,8000-8100 or - for all (default: the 100 usual ones)\n"
    "  -F                the 20 most usual\n"
    "  -sT / -sS / -sU   connect (default) / half-open, as root / UDP\n"
    "  -sV, -O, -A       what answers / guess the system / both\n"
    "  -T0 .. -T5        slower .. faster     --open  only open ports     -n  no names\n"
    "  -oG FILE, -oN FILE  save the result too\n"
    "Scan networks that are yours, or that you've been asked to look at.\n"
    "This is Tandem's own scanner in nmap's style, not the Nmap Project's program.\n";

DCMD(nmap, 24, "find devices, open ports and services on a network")
{
    scan::Options o;
    std::vector<std::string> targets;
    bool only_open = false, os_ = false, reason = false;
    int timing = 3;
    std::string save;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        auto val = [&](size_t n) { return a.size() > n ? a.substr(n) : i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "-h" || a == "--help") { os::out(NMAP_HELP); return 0; }
        else if (a == "-V" || a == "--version") { os::printf("nmap (Tandem) 1.0, its own implementation\n"); return 0; }
        else if (a == "-sn" || a == "-sP") o.ping_only = true;
        else if (a == "-Pn") o.no_ping = true;
        else if (a == "-sT") o.syn = false;
        else if (a == "-sS") o.syn = true;
        else if (a == "-sU") o.udp = true;
        else if (a == "-sV") o.versions = true;
        else if (a == "-O") os_ = true;
        else if (a == "-A") o.versions = os_ = true;
        else if (a == "-F") o.ports = scan::common_ports(20);
        else if (a == "-n") o.names = false;
        else if (a == "--open") only_open = true;
        else if (a == "--reason") reason = true;
        else if (a.compare(0, 2, "-T") == 0) timing = atoi(val(2).c_str());
        else if (a.compare(0, 3, "-oG") == 0 || a.compare(0, 3, "-oN") == 0) save = val(3);
        else if (a.compare(0, 2, "-p") == 0) { const std::string p = val(2); if (!scan::parse_ports(p, &o.ports)) { eprintf("nmap: \"%s\" isn't a list of ports\n", p.c_str()); return 1; } }
        else if (a == "-v" || a == "-R" || a == "-r") {}
        else if (a[0] == '-') { eprintf("nmap: unrecognized option '%s'\nSee nmap --help\n", a.c_str()); return 255; }
        else targets.push_back(a);
    }
    if (o.syn && os::self()->euid != 0) { eprintf("You requested a scan type which requires root privileges.\nQUITTING!\n"); return 1; }
    std::string err;
    std::pair<uint32_t, uint32_t> t;
    if (targets.empty()) {
        std::string text;
        if (!scan::local_net(&t, &text)) { eprintf("nmap: not on a network; join one first (Settings, or nmcli), or name a target\n"); return 1; }
        targets.push_back(text);
        o.targets.push_back(t);
        if (o.ports.empty()) o.ports = scan::common_ports(20);
    } else for (auto &s : targets) { if (!scan::parse_target(s, &t, &err)) { eprintf("%s\n", err.c_str()); continue; } o.targets.push_back(t); }
    if (o.targets.empty()) { eprintf("WARNING: No targets were specified, so 0 hosts scanned.\n"); return 1; }
    static const int PAR[] = {1, 2, 6, 0, 0, 0}, TMO[] = {3000, 2000, 1500, 0, 600, 350};
    timing = timing < 0 ? 0 : timing > 5 ? 5 : timing;
    o.parallel = PAR[timing], o.timeout_ms = TMO[timing];
    std::string text;
    auto say = [&](const std::string &s) { os::out(s); if (!save.empty()) text += s; };
    time_t now = time(nullptr);
    char tb[64];
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(tb, sizeof tb, "%Y-%m-%d %H:%M %Z", &tm);
    say(std::string("Starting nmap (Tandem) at ") + tb + "\n");
    os::flush();
    const uint64_t t0 = os::micros();
    std::map<uint32_t, scan::Host> hosts;
    scan::Job job;
    const bool tty = os::isatty(2);
    bool line = false;
    job.host = [&](const scan::Host &h) { hosts[ntohl(h.ip)] = h; };
    job.progress = [&](const scan::Progress &p) {
        if (!tty) return;
        if (p.total) eprintf("\r\033[K\033[2m%s: %d of %d, %zu up\033[0m", p.what.c_str(), p.done, p.total, hosts.size());
        else eprintf("\r\033[K\033[2m%s\033[0m", p.what.c_str());
        os::flush(2);
        line = true;
    };
    const int r = job.run(o);
    if (line) { eprintf("\r\033[K"); os::flush(2); }
    uint64_t total = 0;
    for (auto &x : o.targets) total += x.second;
    static const char *const ST[] = {"open", "closed", "filtered", "open|filtered"};
    for (auto &kv : hosts) {
        const scan::Host &h = kv.second;
        const std::string ip = net::ntoa(h.ip);
        say("Nmap scan report for " + (h.name.empty() ? ip : h.name + " (" + ip + ")") + (h.gateway ? "  [gateway]" : h.self ? "  [this microDeck]" : "") + "\n");
        say("Host is up" + (reason ? ", " + h.how : "") + (h.rtt_us ? os::format(" (%.4fs latency)", h.rtt_us / 1e6) : "") + ".\n");
        if (!o.ping_only) {
            std::string shut;
            if (h.closed) shut += os::format("%d closed", h.closed);
            if (h.filtered) shut += os::format("%s%d filtered (no answer)", shut.empty() ? "" : ", ", h.filtered);
            if (!shut.empty()) say("Not shown: " + shut + " ports\n");
            size_t w = 7;
            for (auto &p : h.ports) w = std::max(w, p.service.size());
            bool head = false;
            for (auto &p : h.ports) {
                if (only_open && p.state != scan::OPEN) continue;
                if (!head) say(os::format("%-9s %-*s %-*s%s\n", "PORT", o.udp ? 13 : 5, "STATE", (int)w, "SERVICE", o.versions ? " VERSION" : "")), head = true;
                say(os::format("%-9s \033[32m%-*s\033[0m %-*s %s\n", (std::to_string(p.port) + (p.udp ? "/udp" : "/tcp")).c_str(), o.udp ? 13 : 5, ST[p.state], (int)w, p.service.c_str(), p.version.c_str()));
            }
        }
        if (h.has_mac && !h.self) say("MAC Address: " + util::upper(net::mac_str(h.mac)) + " (" + (h.vendor.empty() ? "Unknown" : h.vendor) + ")\n");
        if (os_ && !h.os.empty()) say("OS guess: " + h.os + "\n");
        if (h.kind != scan::D_UNKNOWN && !h.self) say(std::string("Looks like: ") + scan::kind_name(h.kind) + "\n");
        say("\n");
    }
    say(os::format("nmap done: %llu IP address%s (%zu host%s up) scanned in %.2f seconds\n", (unsigned long long)total, total == 1 ? "" : "es", hosts.size(), hosts.size() == 1 ? "" : "s", (os::micros() - t0) / 1e6));
    if (!save.empty()) {
        std::string plain;   // without the colours
        for (size_t i = 0; i < text.size(); i++) { if (text[i] == '\033') { while (i < text.size() && text[i] != 'm') i++; continue; } plain += text[i]; }
        const int e = vfs::write_file(save, plain);
        if (e) { eprintf("nmap: %s: %s\n", save.c_str(), os::errstr(e)); return 1; }
    }
    return r == -EINTR ? 130 : r ? 1 : 0;
}

DCMD(tcpdump, 16, "print and save the packets of a network interface")
{
    std::string iface = "wlan0", rfile, wfile, expr;
    long count = -1;
    int snap = 1514, channel = 0, hex = 0;
    bool verbose = false, quiet = false, ether = false;
    int ts = 1;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        auto val = [&] { return a.size() > 2 ? a.substr(2) : i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "-h" || a == "--help") {
            os::out("Usage: tcpdump [-i wlan0|mon0] [-c count] [-w file.pcap] [-r file.pcap] [-s snaplen]\n               [-H channel] [-vextXA] [filter]\n"
                    "  mon0 is Core 1's radio listening to the air: -H 6 stays on channel 6, -H 0 hops.\n"
                    "  Filters: host 10.0.0.5, port 443, udp, arp, dns, net 10.0.0.0/24, beacon, not, and, or, ( )\n");
            return 0;
        }
        if (a == "-D") { os::out("1.wlan0 [Up, this computer's Wi-Fi]\n2.mon0 [Core 1's radio, listening to the air]\n"); return 0; }
        else if (!a.compare(0, 2, "-i")) iface = val();
        else if (!a.compare(0, 2, "-c")) count = atol(val().c_str());
        else if (!a.compare(0, 2, "-w")) wfile = val();
        else if (!a.compare(0, 2, "-r")) rfile = val();
        else if (!a.compare(0, 2, "-s")) snap = atoi(val().c_str());
        else if (!a.compare(0, 2, "-H")) channel = atoi(val().c_str());
        else if (a[0] == '-' && a.size() > 1) {
            for (char c : a.substr(1)) switch (c) {
                case 'v': verbose = true; break;
                case 'q': quiet = true; break;
                case 'e': ether = true; break;
                case 't': ts = 0; break;
                case 'x': case 'X': case 'A': hex = c == 'A' ? 2 : 1; break;
                case 'n': case 'l': case 'U': break;
                default: eprintf("tcpdump: invalid option -- '%c'\n", c); return 1;
            }
        } else expr += (expr.empty() ? "" : " ") + a;
    }
    pkt::Filter f;
    std::string err;
    if (!f.compile(expr, &err)) { eprintf("tcpdump: %s\n", err.c_str()); return 1; }
    if (snap <= 0) snap = 1514;
    cap::Capture c;
    if (!rfile.empty()) { if (c.load(rfile, &err) < 0) { eprintf("tcpdump: %s: %s\n", rfile.c_str(), err.c_str()); return 1; } }
    else {
        if (os::self()->euid != 0) { eprintf("tcpdump: %s: You don't have permission to capture on that device\n(try: sudo tcpdump)\n", iface.c_str()); return 1; }
        const int e = c.start(iface, snap, channel, wfile.empty() ? 256 * 1024 : 1024 * 1024);
        if (e) { eprintf("tcpdump: %s: %s\n", iface.c_str(), e == -ENODEV ? "No such device exists, or Core 1 isn't answering" : e == -EBUSY ? "Somebody else is capturing on it" : os::errstr(e)); return 1; }
        eprintf("listening on %s, link-type %s, snapshot length %d bytes\n", iface.c_str(), c.link == pkt::WIFI ? "IEEE802_11_RADIO (802.11)" : "EN10MB (Ethernet)", snap);
        os::flush(2);
    }
    uint32_t at = 0, shown = 0, seen = 0;
    cap::Packet p;
    std::vector<uint8_t> d;
    std::vector<pkt::Field> fl;
    while (count < 0 || shown < (uint32_t)count) {
        if (at < c.first()) at = c.first();
        if (!c.get(at, &p, &d)) { if (!rfile.empty()) break; os::flush(); os::sleep_ms(40); if (stop()) break; continue; }
        at++, seen++;
        pkt::Info k;
        pkt::dissect(c.link, d.data(), d.size(), p.len, &k, verbose ? &fl : nullptr);
        if (!f.match(k, p.len)) continue;
        shown++;
        if (!wfile.empty() && rfile.empty()) { if (os::isatty(2) && shown % 16 == 0) { eprintf("\rGot %u", (unsigned)shown); os::flush(2); } continue; }
        if (ts) {
            const time_t s = (time_t)(p.us / 1000000);
            struct tm tm;
            localtime_r(&s, &tm);
            os::printf("%02d:%02d:%02d.%06u ", tm.tm_hour, tm.tm_min, tm.tm_sec, (unsigned)(p.us % 1000000));
        }
        if (c.link == pkt::WIFI) os::printf("%ddBm ch%d ", p.rssi, p.channel);
        if (ether) os::printf("%s > %s, ", net::mac_str(k.smac).c_str(), net::mac_str(k.dmac).c_str());
        os::printf("%s%s%s%s: %s%s%s, length %d\n", k.src.empty() ? "" : k.src.c_str(), k.src.empty() ? "" : " > ", k.dst.c_str(), "", k.proto.c_str(), quiet ? "" : " ", quiet ? "" : k.info.c_str(), p.len);
        if (verbose) for (auto &x : fl) os::printf("    %*s%s: %s\n", x.depth * 2, "", x.name.c_str(), x.value.c_str());
        if (hex == 1) os::out(pkt::hexdump(d.data(), d.size()));
        if (hex == 2 && k.data_off >= 0) { std::string s; for (int i = 0; i < k.data_len; i++) { const char b = (char)d[(size_t)(k.data_off + i)]; s += (b >= 0x20 && b < 0x7F) || b == '\n' || b == '\t' ? b : '.'; } os::out(s + "\n"); }
        if (stop()) break;
    }
    os::flush();
    const bool live = c.running();
    c.stop();
    if (!wfile.empty()) {
        const int n = c.save(wfile, &f);
        if (n < 0) { eprintf("\ntcpdump: %s: %s\n", wfile.c_str(), os::errstr(n)); return 1; }
        eprintf("\r%d packets saved to %s\n", n, wfile.c_str());
    }
    if (live) eprintf("\n%u packets captured\n%u packets received by filter\n%u packets dropped\n", (unsigned)shown, (unsigned)seen, (unsigned)c.lost);
    return 0;
}

DCMD(airscan, 16, "list the Wi-Fi networks and devices heard by Core 1's radio")
{
    int secs = 12, channel = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-t") && i + 1 < argc) secs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-H") && i + 1 < argc) channel = atoi(argv[++i]);
        else { os::out("Usage: airscan [-t seconds] [-H channel]\nListens only: names, channels, signal, and which devices talk to which network.\n"); return strcmp(argv[i], "--help") ? 1 : 0; }
    }
    if (os::self()->euid != 0) { eprintf("airscan: needs root (try: sudo airscan)\n"); return 1; }
    struct Net { std::string ssid, sec; int ch = 0, rssi = -100; uint32_t beacons = 0, data = 0; };
    struct Sta { std::string net; int rssi = -100; uint32_t n = 0; std::string asks; };
    std::map<std::string, Net> nets;
    std::map<std::string, Sta> stas;
    cap::Capture c;
    const int e = c.start("mon0", 256, channel, 256 * 1024);
    if (e) { eprintf("airscan: mon0: %s\n", e == -ENODEV ? "Core 1 isn't answering" : os::errstr(e)); return 1; }
    const uint32_t t0 = os::millis();
    uint32_t at = 0;
    cap::Packet p;
    std::vector<uint8_t> d;
    while (os::millis() - t0 < (uint32_t)secs * 1000 && !stop()) {
        if (at < c.first()) at = c.first();
        if (!c.get(at, &p, &d)) { os::sleep_ms(50); if (os::isatty(2)) { eprintf("\r\033[KListening, %u s left: %zu networks, %zu devices", (unsigned)(secs - (os::millis() - t0) / 1000), nets.size(), stas.size()); os::flush(2); } continue; }
        at++;
        pkt::Info k;
        pkt::dissect(c.link, d.data(), d.size(), p.len, &k);
        static const uint8_t Z[6] = {};
        if (k.beacon) {
            Net &n = nets[net::mac_str(k.bssid)];
            n.ssid = k.ssid, n.ch = k.wifi_ch ? k.wifi_ch : p.channel, n.rssi = std::max(n.rssi, (int)p.rssi), n.beacons++;
            const size_t q = k.info.rfind(", ");
            if (q != std::string::npos) n.sec = k.info.substr(q + 2);
        } else if (memcmp(k.smac, Z, 6) && !(k.smac[0] & 1) && (k.kind == pkt::K_WIFI_MGMT || k.kind == pkt::K_WIFI_DATA)) {
            const std::string s = net::mac_str(k.smac);
            if (nets.count(s)) { nets[s].data++; continue; }
            Sta &x = stas[s];
            x.n++, x.rssi = std::max(x.rssi, (int)p.rssi);
            if (k.kind == pkt::K_WIFI_DATA) x.net = net::mac_str(k.bssid), nets.count(x.net) ? nets[x.net].data++ : 0;
            if (!k.ssid.empty() && k.kind == pkt::K_WIFI_MGMT) x.asks = k.ssid;
        }
    }
    if (os::isatty(2)) eprintf("\r\033[K");
    os::flush(2);
    os::printf("%-17s  %4s %2s %7s %5s  %-15s %s\n", "NETWORK", "dBm", "CH", "BEACONS", "DATA", "SECURITY", "NAME");
    for (auto &n : nets) os::printf("%-17s  %4d %2d %7u %5u  %-15s %s\n", n.first.c_str(), n.second.rssi, n.second.ch, (unsigned)n.second.beacons, (unsigned)n.second.data, n.second.sec.c_str(), n.second.ssid.empty() ? "(hidden)" : n.second.ssid.c_str());
    os::printf("\n%-17s  %4s %6s  %-17s %s\n", "DEVICE", "dBm", "FRAMES", "NETWORK", "MAKER");
    for (auto &s : stas) {
        unsigned m[6];
        uint8_t mac[6];
        sscanf(s.first.c_str(), "%x:%x:%x:%x:%x:%x", m, m + 1, m + 2, m + 3, m + 4, m + 5);
        for (int i = 0; i < 6; i++) mac[i] = (uint8_t)m[i];
        const std::string v = pkt::made_up_mac(mac) ? "private address" : pkt::vendor(mac);
        os::printf("%-17s  %4d %6u  %-17s %s%s\n", s.first.c_str(), s.second.rssi, (unsigned)s.second.n, s.second.net.empty() ? "-" : s.second.net.c_str(), v.c_str(), s.second.asks.empty() ? "" : (" looks for \"" + s.second.asks + "\"").c_str());
    }
    return 0;
}
