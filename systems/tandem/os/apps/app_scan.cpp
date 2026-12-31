// The network scanner with a face: who's here, what's open, the air around, and the usual tools. The work is os/net/scan.
#include "wm.h"
#include "scan.h"
#include "wifi.h"
#include "dissect.h"
#include "os.h"
#include "util.h"
#include "vfs.h"
#include <arpa/inet.h>
#include <string.h>
#include <time.h>
#include <algorithm>
#include <map>
#include <memory>

using namespace wm;

namespace {
Icon kind_icon(scan::Kind k)
{
    static const Icon I[] = {I_DEVICE, I_ROUTER, I_DEVICE, I_PHONE, I_FILE, I_PLAY, I_CAMERA, I_CHIP, I_HOME};
    return I[k];
}

struct Shared {   // between the window and the scanning process
    std::mutex mx;
    std::map<uint32_t, scan::Host> hosts;
    scan::Progress prog{0, 0, ""};
    scan::Job job;
    bool done = true;
    int result = 0;
};

struct Network : App {
    std::shared_ptr<Shared> sh = std::make_shared<Shared>();
    int tab = 0, pid = 0;
    ListState st, ports, aps, tools;
    std::vector<scan::Host> v;
    uint32_t open_ip = 0;          // the device being looked at
    std::string range, err;
    uint32_t asked = 0, at = 0, tool_ip = 0;
    int tool = 0;
    std::vector<net::Ap> air;
    bool five = false;

    ~Network() override { sh->job.stop = true; }
    void opened(const std::string &arg) override
    {
        ui.focus("hosts");
        std::pair<uint32_t, uint32_t> t;
        if (arg == "air") tab = 1;
        else if (!arg.empty()) range = arg;
        else scan::local_net(&t, &range);
        if (!range.empty() && !tab) find();
    }
    int period() override { return 250; }
    bool tick() override
    {
        if (tab == 1 && os::millis() - asked > 6000) { asked = os::millis(); nm::search(); }
        if (tab == 1) { air = nm::all_aps(); return true; }
        if (pid) {
            os::WaitResult r;
            if (os::wait(pid, &r, true, false) == pid) { pid = 0; if (sh->result == -EINTR) toast("Stopped", I_STOP); }
            take();
            return true;
        }
        std::pair<uint32_t, uint32_t> t;
        if (range.empty() && scan::local_net(&t, &range)) { find(); return true; }
        return false;
    }
    void take()
    {
        std::lock_guard<std::mutex> lk(sh->mx);
        v.clear();
        for (auto &h : sh->hosts) v.push_back(h.second);
    }

    void go(scan::Options o, bool fresh)
    {
        if (pid) { toast("It's still busy: stop it first", I_INFO); return; }
        { std::lock_guard<std::mutex> lk(sh->mx); if (fresh) sh->hosts.clear(); sh->prog = {0, 0, "Starting"}; sh->done = false; }
        sh->job.stop = false;
        auto s = sh;
        s->job.host = [s](const scan::Host &h) {
            std::lock_guard<std::mutex> lk(s->mx);
            auto &q = s->hosts[ntohl(h.ip)];
            const scan::Host was = q;
            q = h;
            if (q.name.empty()) q.name = was.name;
            if (!q.has_mac && was.has_mac) { q.has_mac = true, q.vendor = was.vendor; memcpy(q.mac, was.mac, 6); }
            q.gateway |= was.gateway;
        };
        s->job.progress = [s](const scan::Progress &p) { std::lock_guard<std::mutex> lk(s->mx); s->prog = p; };
        pid = os::spawn("nmap", "nmap (Network)", 24 * 1024, 0, [s, o] {
            const int r = s->job.run(o);
            std::lock_guard<std::mutex> lk(s->mx);
            s->done = true, s->result = r;
            return r ? 1 : 0;
        });
        if (pid < 0) { pid = 0; toast("There isn't enough memory for that", I_WARNING); }
    }
    void find()
    {
        scan::Options o;
        std::pair<uint32_t, uint32_t> t;
        std::string e;
        for (auto &p : util::split(range, ' ')) if (!p.empty()) { if (!scan::parse_target(p, &t, &e)) { toast(e, I_WARNING); return; } o.targets.push_back(t); }
        o.ping_only = true;
        open_ip = 0;
        go(o, true);
    }
    void look(const scan::Host &h, bool all)
    {
        scan::Options o;
        o.targets = {{ntohl(h.ip), 1}};
        o.no_ping = true, o.versions = true, o.names = h.name.empty();
        if (all) for (int i = 1; i <= 10000; i++) o.ports.push_back((uint16_t)i);
        go(o, false);
    }
    bool close() override { sh->job.stop = true; return true; }

    void bar(Rect b)
    {
        scan::Progress p;
        { std::lock_guard<std::mutex> lk(sh->mx); p = sh->prog; }
        if (ui.drawing) {
            ui.g.fill(b, th.panel);
            ui.g.text(10, b.y + 5, p.what, F10, th.text, ui.w - 60);
            ui.g.round({10, b.y + 21, ui.w - 60, 4}, 2, th.press);
            if (p.total > 0) ui.g.round({10, b.y + 21, (ui.w - 60) * p.done / p.total, 4}, 2, th.accent);
        }
        if (ui.icon_button({ui.w - 42, b.y, 40, b.h}, I_STOP, "stop")) sh->job.stop = true;
    }

    static std::string port_word(const scan::Port &p) { return std::to_string(p.port) + (p.udp ? " udp" : ""); }

    void device(Rect r)
    {
        scan::Host *h = nullptr;
        for (auto &x : v) if (x.ip == open_ip) h = &x;
        if (!h) { open_ip = 0; return; }
        Rect b = r.top(50);
        if (ui.icon_button(b.left(34), I_LEFT, "back") || ui.back()) { open_ip = 0; ui.focus("hosts"); return; }
        if (ui.icon_button(b.right(36), I_MORE, "devmore") || ui.plain('m')) ui.open_menu("dev", h->name.empty() ? net::ntoa(h->ip) : h->name, {"Scan 10,000 ports", "Ping it", "Trace the way", "Open its web page's text", "Copy the address"}, {I_SEARCH, I_REFRESH, I_LINK, I_GLOBE, I_COPY});
        if (ui.drawing) {
            ui.g.icon(b.x + 4, b.y + 9, kind_icon(h->kind), th.accent, 32);
            ui.g.text(b.x + 44, b.y + 5, h->name.empty() ? net::ntoa(h->ip) : h->name, F12B, th.text, b.w - 48);
            const std::string m = h->has_mac ? net::mac_str(h->mac) : "";
            ui.g.text(b.x + 44, b.y + 21, net::ntoa(h->ip) + (m.empty() ? "" : "  " + m), F10, th.dim, b.w - 48);
            ui.g.text(b.x + 44, b.y + 34, std::string(scan::kind_name(h->kind)) + (h->vendor.empty() ? (h->has_mac && pkt::made_up_mac(h->mac) ? ", private address" : "") : ", " + h->vendor) + (h->os.empty() ? "" : ". Maybe " + h->os), F10, th.dim, b.w - 48);
            ui.g.hline(0, r.y, ui.w, th.line);
        }
        ui.first("ports");
        if (pid) bar(r.bottom(32));
        if (h->ports.empty()) {
            if (h->closed || h->filtered) { if (ui.drawing) ui.g.text_in(r.top(60), h->closed ? "Nothing is open" : "It doesn't answer", F12, th.dim, CENTER); }
            else if (!pid && ui.button(Rect{ui.w / 2 - 80, r.y + 24, 160, 38}, "Look at its ports", I_SEARCH, true)) look(*h, false);
            return;
        }
        ui.list("ports", r, (int)h->ports.size(), 34, ports, [&](int i, Rect q, bool sel) {
            const auto &p = h->ports[(size_t)i];
            if (!ui.drawing) return;
            if (sel) ui.g.round(q.in(4, 1), RAD, th.sel);
            ui.g.text_in({q.x + 12, q.y, 46, q.h}, port_word(p), F12B, th.accent);
            if (p.version.empty()) ui.g.text_in({q.x + 62, q.y, q.w - 74, q.h}, p.service, F12, th.text);
            else { ui.g.text(q.x + 62, q.y + 3, p.service, F12, th.text, q.w - 74); ui.g.text(q.x + 62, q.y + 18, p.version, F10, th.dim, q.w - 74); }
        });
    }

    void devices(Rect r)
    {
        if (open_ip) { device(r); return; }
        Rect b = r.top(36);
        if (ui.drawing) ui.g.hline(0, b.b(), ui.w, th.line);
        b = b.in(6, 4);
        if (ui.button(b.right(74), pid ? "Stop" : "Scan", pid ? I_STOP : I_REFRESH, !pid)) { if (pid) sh->job.stop = true; else find(); }
        b.right(6);
        const auto h = ui.hit(ui.id("range"), b);
        if (ui.drawing) { ui.g.round(b, RAD, h.focus ? th.sel : h.down ? th.press : th.card); ui.g.text_in(b.in(9, 0), range.empty() ? "Not on a network" : range, F12, range.empty() ? th.faint : th.text); }
        if (h.click) ui.prompt("range", "What to scan", range, "Scan", false, "A network, a range or a name: 192.168.1.0/24, 10.0.0.5-20");
        if (pid) bar(r.bottom(32));
        else if (!v.empty()) { Rect f = r.bottom(18); if (ui.drawing) ui.g.text_in(f.in(12, 0), std::to_string(v.size()) + (v.size() == 1 ? " device" : " devices"), F10, th.faint); }
        const int hit = ui.list("hosts", r, (int)v.size(), 36, st, [&](int i, Rect q, bool sel) {
            const auto &d = v[(size_t)i];
            const std::string ip = net::ntoa(d.ip), sub = std::string(scan::kind_name(d.kind)) + (d.vendor.empty() ? "" : ", " + d.vendor);
            int open = 0;
            for (auto &p : d.ports) open += p.state == scan::OPEN;
            ui.row(q, sel, kind_icon(d.kind), d.self ? "This microDeck" : d.name.empty() ? (d.vendor.empty() ? scan::kind_name(d.kind) : d.vendor + " device") : d.name, sub, ip + (open ? "   " + std::to_string(open) + " open" : ""));
        });
        if (hit >= 0) { open_ip = v[(size_t)hit].ip; ports = ListState(); ui.focus("ports"); if (v[(size_t)hit].ports.empty() && !v[(size_t)hit].closed && !pid) look(v[(size_t)hit], false); }
        if (v.empty() && !pid && ui.drawing) {
            ui.g.text_in({0, r.y + 40, ui.w, 20}, range.empty() ? "Join a Wi-Fi network first" : "Nobody was found", F12, th.dim, CENTER);
        }
        if (range.empty() && !pid && ui.button({ui.w / 2 - 60, r.y + 70, 120, 34}, "Settings", I_WIFI3)) launch("settings", "wifi");
        if (ui.plain('r') && !pid) find();
    }

    // the channels, drawn as the networks overlap on them
    void around(Rect r)
    {
        if (ui.drawing) {
            const Rect g = Rect{8, r.y + 6, ui.w - 16, 86};
            ui.g.round(g, RAD, th.panel);
            const Rect in = g.in(8, 4);
            const float cw = (float)in.w / 15;
            for (int c = 1; c <= 13; c++) ui.g.text_in({in.x + (int)(cw * (float)c) - 8, g.b() - 14, 16, 12}, std::to_string(c), F10, th.faint, CENTER);
            const Color cs[] = {th.accent, th.good, th.warn, th.bad, hex(0xA98BFF), hex(0x3CC8B4), th.dim};
            int k = 0;
            const Rect whole = ui.g.clip;
            ui.g.clip = g.meet(ui.body());
            for (auto &a : air) {
                if (a.channel > 14 || k > 12) continue;
                const Color c = cs[k++ % 7];
                const float top = (float)(a.rssi + 95) / 60 * (float)(in.h - 14), mid = (float)in.x + cw * (float)a.channel;
                float px = 0, py = 0;
                for (int i = -20; i <= 20; i++) {
                    const float t = (float)i / 20, x = mid + t * cw * 2, y = (float)(g.b() - 15) - std::max(0.0f, std::min(1.2f, 1 - t * t)) * std::max(3.0f, top);
                    if (i > -20) { ui.g.line(px, py, x, y, 1.4f, c); for (int xx = (int)px; xx < (int)x; xx++) ui.g.tint({xx, (int)y, 1, g.b() - 15 - (int)y}, c, 3); }
                    px = x, py = y;
                }
            }
            ui.g.clip = whole;
        }
        r.top(96);
        ui.list("aps", r, (int)air.size(), 30, aps, [&](int i, Rect q, bool sel) {
            const auto &a = air[(size_t)i];
            ui.row(q, sel, a.rssi > -60 ? I_WIFI3 : a.rssi > -72 ? I_WIFI2 : I_WIFI1, a.ssid.empty() ? "(hidden)" : a.ssid, "", "ch " + std::to_string(a.channel) + "   " + std::to_string(a.rssi) + " dBm   " + (a.security == "--" ? "Open" : a.security));
        });
        if (air.empty() && ui.drawing) ui.g.text_in(r, "Listening...", F12, th.dim, CENTER);
    }

    struct Tool { Icon ic; const char *name, *what, *ask, *cmd; };
    void toolbox(Rect r)
    {
        static const Tool T[] = {{I_REFRESH, "Ping", "Is it there, and how far away?", "Address or name", "ping -c 10 "}, {I_LINK, "Trace the way", "Every router in between", "Address or name", "traceroute "},
                                 {I_GLOBE, "Look up a name", "What DNS says about it", "Name", "dig "}, {I_INFO, "Whose is it?", "whois for a domain or address", "Domain or address", "whois "},
                                 {I_SEARCH, "Ports and versions", "nmap -A on one device", "Address or name", "nmap -A "}, {I_DOWNLOAD, "Fetch a page", "Headers and what's in them", "Address", "curl -sIL "},
                                 {I_LINK, "Connections", "What this microDeck talks to", nullptr, "ss -tuna"}, {I_EYE, "Listen to the air", "Networks and devices, by Core 1's radio", nullptr, "sudo airscan"}};
        const int hit = ui.list("tools", r, sizeof T / sizeof *T, 38, tools, [&](int i, Rect q, bool sel) { ui.row(q, sel, T[i].ic, T[i].name, T[i].what); });
        if (hit >= 0) { tool = hit; if (T[hit].ask) ui.prompt("tool", T[hit].name, tool_ip ? net::ntoa(tool_ip) : "", "Go", false, T[hit].ask); else launch("terminal", T[hit].cmd, true); }
        std::string t;
        if (ui.entered("tool", &t) && !t.empty()) launch("terminal", T[tool].cmd + util::shell_quote(t), true);
    }

    void view() override
    {
        Rect r = ui.body();
        if (!open_ip || tab) {
            const int was = tab;
            if (ui.tabs(r.top(30), {"Devices", "Air", "Tools"}, &tab) && tab != was) asked = 0;
            ui.first(tab == 0 ? "hosts" : tab == 1 ? "aps" : "tools");
        }
        if (tab == 0) devices(r);
        else if (tab == 1) around(r);
        else toolbox(r);
        int i;
        std::string t;
        if (ui.entered("range", &t) && !t.empty()) { range = t; find(); }
        if (ui.picked("dev", &i)) {
            const std::string ip = net::ntoa(open_ip);
            if (i == 0) { for (auto &h : v) if (h.ip == open_ip) { look(h, true); break; } }
            else if (i == 1) launch("terminal", "ping -c 10 " + ip, true);
            else if (i == 2) launch("terminal", "traceroute " + ip, true);
            else if (i == 3) launch("terminal", "curl -sL http://" + ip + "/ | sed 's/<[^>]*>//g' | grep -v '^[[:space:]]*$' | head -60", true);
            else clip_set(ip), toast("Copied " + ip, I_COPY);
        }
    }
    std::vector<Hint> hints() override
    {
        if (open_ip) return {{"M", "More to do with it"}, {"Del", "Back"}, {"arrows", "Move"}};
        return {{"Alt 1 2 3", "Pages"}, {"Enter", "Look closer"}, {"R", "Scan again"}, {"arrows", "Move"}};
    }
};
}  // namespace
TANDEM_APP(scan, "Network", I_SCAN, 0x19C2B4, Network, 16, 4, false, "Find devices and open ports, see the air, nmap")
