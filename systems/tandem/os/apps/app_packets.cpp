// Packets as they pass, in the manner of Wireshark: a list, a filter, every field of one, its bytes, and who talks most.
#include "wm.h"
#include "capture.h"
#include "net.h"
#include "os.h"
#include "users.h"
#include "util.h"
#include "vfs.h"
#include <string.h>
#include <time.h>
#include <algorithm>
#include <map>

using namespace wm;

namespace {
struct Line { uint32_t no; uint64_t us; pkt::Kind kind; std::string src, dst, proto, info; uint16_t len; int8_t rssi; uint8_t ch; };

struct Packets : App {
    cap::Capture c;
    int tab = 0, source = 0, channel = 0;
    std::vector<Line> v;
    uint32_t at = 0;
    pkt::Filter f;
    std::string filter, ferr;
    ListState st, ls, tree, talk;
    bool follow = true, opened_one = false, as_bytes = false;
    uint32_t one = 0;
    std::vector<pkt::Field> fields;
    std::vector<uint8_t> bytes;
    cap::Packet pk;
    std::map<std::string, std::pair<uint32_t, uint64_t>> protos, talkers;
    struct Net { std::string name, sec; int ch = 0, rssi = -100; uint32_t n = 0; };
    std::map<std::string, Net> nets;
    uint64_t t0 = 0, total = 0;

    void opened(const std::string &arg) override
    {
        ui.focus("list");
        if (!arg.empty()) load(arg);
    }
    bool event(Event &e) override { if (e.t == Event::USER) { load(e.s); return true; } return false; }
    void load(const std::string &p)
    {
        std::string e;
        const int n = c.load(vfs::abspath(p), &e);
        if (n < 0) { toast(vfs::basename(p) + ": " + e, I_WARNING); return; }
        reset(), take(100000);
        title(vfs::basename(p));
        follow = false;
    }
    void reset() { v.clear(), at = c.first(), protos.clear(), talkers.clear(), nets.clear(), t0 = total = 0, st = ListState(), opened_one = false; }
    void start()
    {
        if (c.running()) { c.stop(); return; }
        users::AsRoot r;   // the desktop's user is in netdev, as Wireshark's group works on Linux
        c.clear(), reset();
        const int e = c.start(source ? "mon0" : "wlan0", source ? 256 : 1514, channel);
        if (e) toast(e == -ENODEV ? "Core 1 isn't answering" : e == -EBUSY ? "Something else is capturing" : os::errstr(e), I_WARNING);
        follow = true;
        title(source ? "Packets, the air" : "Packets, wlan0");
    }
    int period() override { return c.running() ? 150 : 1000; }
    bool tick() override { return take(400) > 0; }

    int take(int most)
    {
        int n = 0;
        cap::Packet p;
        std::vector<uint8_t> d;
        if (at < c.first()) at = c.first();
        while (n < most && c.get(at, &p, &d)) {
            at++, n++;
            pkt::Info k;
            pkt::dissect(c.link, d.data(), d.size(), p.len, &k);
            if (!t0) t0 = p.us;
            total++;
            auto &q = protos[k.proto];
            q.first++, q.second += p.len;
            if (!k.src.empty() && talkers.size() < 300) { auto &w = talkers[k.src]; w.first++, w.second += p.len; }
            if (k.beacon && nets.size() < 200) { Net &w = nets[net::mac_str(k.bssid)]; w.name = k.ssid, w.ch = k.wifi_ch ? k.wifi_ch : p.channel, w.rssi = std::max(w.rssi - 1, (int)p.rssi), w.n++; const size_t s = k.info.rfind(", "); w.sec = s == std::string::npos ? "" : k.info.substr(s + 2); }
            if (!f.match(k, p.len)) continue;
            v.push_back({p.no, p.us, k.kind, k.src, k.dst, k.proto, k.info, p.len, p.rssi, p.channel});
        }
        const uint32_t first = c.first();
        size_t old = 0;
        while (old < v.size() && v[old].no < first) old++;
        if (old > 200 || (old && v.size() > 6000)) { v.erase(v.begin(), v.begin() + (long)old); st.sel = std::max(0, st.sel - (int)old); st.off = std::max(0.0f, st.off - (float)old * 20); st.shown = st.sel; }
        if (follow && n && !v.empty()) st.sel = (int)v.size() - 1;
        return n;
    }
    void refilter()
    {
        pkt::Filter n;
        if (!n.compile(filter, &ferr)) { toast(ferr, I_FILTER); return; }
        f = n;
        const bool fo = follow;
        reset();
        while (take(4000)) {}
        follow = fo;
    }
    Color tint(pkt::Kind k)
    {
        switch (k) {
            case pkt::K_ARP: return th.warn; case pkt::K_ICMP: return hex(0xD98AE8); case pkt::K_TCP: return th.dim; case pkt::K_UDP: return hex(0x6FA8DC); case pkt::K_DNS: return th.accent; case pkt::K_DHCP: return th.warn;
            case pkt::K_HTTP: return th.good; case pkt::K_TLS: return hex(0x3CC8B4); case pkt::K_WIFI_MGMT: return th.accent; case pkt::K_WIFI_DATA: return th.good; case pkt::K_EAPOL: return th.bad; case pkt::K_BAD: return th.bad; default: return th.faint;
        }
    }
    void open(int i)
    {
        one = v[(size_t)i].no;
        if (!c.get(one, &pk, &bytes)) { toast("That one is gone already", I_INFO); return; }
        pkt::Info k;
        pkt::dissect(c.link, bytes.data(), bytes.size(), pk.len, &k, &fields);
        opened_one = true, tree = ListState(), as_bytes = false, follow = false;
        ui.focus("tree");
    }
    void step(int d) { const int i = st.sel + d; if (i >= 0 && i < (int)v.size()) { st.sel = i; open(i); } }
    std::string when(uint64_t us)
    {
        const time_t t = (time_t)(us / 1000000);
        struct tm tm;
        localtime_r(&t, &tm);
        return os::format("%02d:%02d:%02d.%03d", tm.tm_hour, tm.tm_min, tm.tm_sec, (int)(us / 1000 % 1000));
    }

    void packet(Rect r)
    {
        Rect b = r.top(32);
        if (ui.drawing) { ui.g.fill(b, th.panel); ui.g.hline(0, b.b() - 1, ui.w, th.line); }
        if (ui.icon_button(b.left(36), I_LEFT, "back") || ui.back()) { opened_one = false; ui.focus("list"); return; }
        if (ui.icon_button(b.right(34), I_DOWN, "nextp") || ui.plain('n')) { step(1); return; }
        if (ui.icon_button(b.right(34), I_UP, "prevp") || ui.plain('p')) { step(-1); return; }
        if (ui.button(b.right(64).in(2, 3), as_bytes ? "Fields" : "Bytes") || ui.plain('b')) as_bytes = !as_bytes;
        if (ui.drawing) ui.g.text_in(b.in(4, 0), "Packet " + std::to_string(one + 1), F12B, th.text);
        if (as_bytes) {
            const TermFont &m = mono_font(1);
            const int per = 8, rows = (int)(bytes.size() + 7) / per, lh = 12;
            const Rect a = r.in(8, 2);
            ui.wheel(ls, r, rows * lh);
            if (!ui.drawing) return;
            const int sel0 = tree.sel < (int)fields.size() ? fields[(size_t)tree.sel].off : -1, sel1 = sel0 + (tree.sel < (int)fields.size() ? fields[(size_t)tree.sel].len : 0);
            ui.g.clip = r.meet(ui.body());
            for (int i = (int)ls.off / lh; i < rows; i++) {
                const int y = a.y + i * lh - (int)ls.off;
                if (y > r.b()) break;
                ui.g.mono(a.x, y, os::format("%04x", i * per), m, th.faint);
                for (int k = 0; k < per && i * per + k < (int)bytes.size(); k++) {
                    const int o = i * per + k;
                    const uint8_t x = bytes[(size_t)o];
                    const Color cc = o >= sel0 && o < sel1 ? th.accent : th.text;
                    ui.g.mono(a.x + 30 + k * 18 + (k > 3 ? 4 : 0), y, os::format("%02x", x), mono_font(2), cc);
                    ui.g.mono(a.x + 190 + k * 8, y, std::string(1, x >= 0x20 && x < 0x7F ? (char)x : '.'), mono_font(2), x >= 0x20 && x < 0x7F ? cc : th.faint);
                }
            }
            ui.g.clip = ui.body();
            return;
        }
        const int was = tree.sel;
        ui.list("tree", r, (int)fields.size() + 1, 21, tree, [&](int i, Rect q, bool sel) {
            if (!ui.drawing) return;
            if (i == (int)fields.size()) { ui.g.text_in(q.in(12, 0), when(pk.us) + ", " + std::to_string(pk.len) + " bytes" + (pk.cap < pk.len ? " (" + std::to_string(pk.cap) + " kept)" : "") + (c.link == pkt::WIFI ? os::format(", %d dBm, channel %d", pk.rssi, pk.channel) : ""), F10, th.faint); return; }
            const auto &x = fields[(size_t)i];
            if (sel) ui.g.round(q.in(4, 1), RAD, th.sel);
            const int in = 12 + x.depth * 14;
            const int w = ui.g.text(q.x + in, q.y + (x.depth ? 4 : 3), x.name, x.depth ? F10 : F12B, x.depth ? th.dim : th.text);
            ui.g.text(q.x + in + w + 8, q.y + (x.depth ? 4 : 5), x.value, F10, x.depth ? th.text : th.dim, q.w - in - w - 18);
        });
        if (was != tree.sel) lower_dirty();
    }

    void list(Rect r)
    {
        Rect b = r.top(32);
        if (ui.drawing) { ui.g.fill(b, th.panel); ui.g.hline(0, b.b() - 1, ui.w, th.line); }
        if (ui.icon_button(b.left(38), c.running() ? I_STOP : I_RECORD, "go", c.running()) || ui.plain('g')) start();
        if (ui.button(b.left(64).in(2, 3), source ? (channel ? ("Ch " + std::to_string(channel)).c_str() : "The air") : "wlan0") || ui.plain('i'))
            ui.open_menu("source", "Listen to", {"wlan0, my own traffic", "The air, hopping", "The air, one channel"}, {I_WIFI3, I_EYE, I_EYE});
        if (ui.icon_button(b.right(34), I_MORE, "pmore")) ui.open_menu("pm", "", {"Save to the card", "Open a file", "Clear", follow ? "Stop following" : "Follow the newest"}, {I_SAVE, I_FILES, I_TRASH, I_DOWN});
        {
            const Rect q = b.in(2, 3);
            const auto h = ui.hit(ui.id("filter"), q);
            if (ui.drawing) { ui.g.round(q, RAD, h.focus ? th.sel : th.card); ui.g.icon(q.x + 6, q.y + 5, I_FILTER, filter.empty() ? th.faint : th.accent); ui.g.text_in({q.x + 26, q.y, q.w - 30, q.h}, filter.empty() ? "Filter" : filter, F12, filter.empty() ? th.faint : th.text); }
            if (h.click || ui.plain('f')) ui.prompt("flt", "Show only", filter, "Filter", false, "As in tcpdump: dns, port 443, host 192.168.1.5, not arp, tcp and syn, beacon");
        }
        const int was = st.sel;
        const int hit = ui.list("list", r, (int)v.size(), 20, st, [&](int i, Rect q, bool sel) {
            if (!ui.drawing) return;
            const Line &l = v[(size_t)i];
            if (sel) ui.g.round(q.in(3, 0), 4, th.sel);
            ui.g.fill({q.x + 8, q.y + 4, 3, 12}, tint(l.kind));
            ui.g.text_in({q.x + 16, q.y, 42, q.h}, l.proto, F10, tint(l.kind) == th.dim ? th.text : tint(l.kind));
            const std::string to = l.dst.empty() ? l.src : l.dst;
            ui.g.text_in({q.x + 60, q.y, 84, q.h}, l.src.empty() ? to : l.src, F10, th.dim);
            ui.g.text_in({q.x + 148, q.y, q.w - 156, q.h}, l.info, F10, th.text);
        });
        if (hit >= 0) open(hit);
        if (st.sel != was) { follow = st.sel == (int)v.size() - 1 && c.running(); lower_dirty(); }
        if (ui.plain('e')) follow = true, st.sel = (int)v.size() - 1;
        if (v.empty() && ui.drawing) ui.g.text_in(r, c.running() ? "Waiting for packets..." : filter.empty() ? "Press the red button, or G, to listen" : "Nothing fits the filter", F12, th.dim, CENTER);
    }

    void stats(Rect r)
    {
        struct S { std::string a, b; float share; };
        std::vector<S> rows;
        auto put = [&](const char *head, std::map<std::string, std::pair<uint32_t, uint64_t>> &m, size_t most) {
            std::vector<std::pair<uint64_t, std::string>> s;
            uint64_t sum = 0;
            for (auto &x : m) s.push_back({x.second.second, x.first}), sum += x.second.second;
            std::sort(s.rbegin(), s.rend());
            rows.push_back({head, "", -1});
            for (size_t i = 0; i < s.size() && i < most; i++) rows.push_back({s[i].second, std::to_string(m[s[i].second].first) + "   " + os::human(s[i].first), sum ? (float)s[i].first / (float)sum : 0});
        };
        if (c.link == pkt::WIFI && !nets.empty()) {
            rows.push_back({"Networks heard", "", -1});
            std::vector<std::pair<int, std::string>> s;
            for (auto &x : nets) s.push_back({x.second.rssi, x.first});
            std::sort(s.rbegin(), s.rend());
            for (size_t i = 0; i < s.size() && i < 20; i++) { const Net &n = nets[s[i].second]; rows.push_back({(n.name.empty() ? s[i].second : n.name), "ch " + std::to_string(n.ch) + "   " + std::to_string(n.rssi) + " dBm   " + n.sec, (float)(n.rssi + 100) / 70}); }
        }
        put("Protocols", protos, 14), put("Who sends most", talkers, 12);
        ui.list("talk", r, (int)rows.size(), 24, talk, [&](int i, Rect q, bool sel) {
            if (!ui.drawing) return;
            const S &s = rows[(size_t)i];
            if (s.share < 0) { ui.g.text(q.x + 12, q.y + 8, s.a, F10, th.accent); return; }
            if (sel) ui.g.round(q.in(4, 1), RAD, th.sel);
            ui.g.round({q.x + 12, q.b() - 4, (int)(std::min(1.0f, s.share) * (float)(q.w - 24)), 2}, 1, th.accent);
            ui.g.text_in({q.x + 12, q.y, q.w - 150, q.h - 3}, s.a, F12, th.text);
            ui.g.text_in({q.r() - 160, q.y, 148, q.h - 3}, s.b, F10, th.dim, RIGHT);
        });
    }

    void view() override
    {
        Rect r = ui.body();
        ui.first("tree");
        if (opened_one && tab == 0) packet(r);
        else {
            ui.tabs(r.top(28), {"Packets", "Summary"}, &tab);
            ui.first(tab ? "talk" : "list");
            if (tab == 0) list(r); else stats(r);
        }
        int i;
        std::string t;
        if (ui.entered("flt", &t)) { filter = util::trim(t); refilter(); }
        if (ui.picked("source", &i)) {
            const bool was = c.running();
            if (was) c.stop();
            source = i > 0, channel = 0;
            if (i == 2) ui.prompt("chan", "Channel, 1 to 13", "6", "Listen"); else if (was) start();
        }
        if (ui.entered("chan", &t)) { channel = std::max(1, std::min(13, atoi(t.c_str()))); if (c.running()) c.channel(channel); else start(); }
        if (ui.picked("pm", &i)) {
            char b[64];
            const time_t n = time(nullptr);
            struct tm tm;
            localtime_r(&n, &tm);
            strftime(b, sizeof b, "Capture %Y-%m-%d %H.%M.pcap", &tm);
            if (i == 0) ui.prompt("save", "Save as", (vfs::isdir("/mnt/sd") ? std::string("/mnt/sd/") : os::self()->getenv("HOME") + "/") + b, "Save", false, filter.empty() ? "Wireshark opens these files." : "Only what the filter shows is saved.");
            if (i == 1) ui.prompt("load", "Open a capture", "/mnt/sd/", "Open");
            if (i == 2) c.clear(), reset();
            if (i == 3) { follow = !follow; if (follow && !v.empty()) st.sel = (int)v.size() - 1; }
        }
        if (ui.entered("save", &t) && !t.empty()) { const int n = c.save(t, &f); toast(n < 0 ? std::string("Not saved: ") + os::errstr(n) : std::to_string(n) + " packets saved", n < 0 ? I_WARNING : I_SAVE); }
        if (ui.entered("load", &t)) load(t);
    }

    bool lower(Gfx &g) override
    {
        if (v.empty() || st.sel >= (int)v.size()) return false;
        const Line &l = v[(size_t)st.sel];
        g.fill(th.bg);
        g.fill({0, 0, LW, 20}, th.panel);
        g.fill({8, 4, 3, 12}, tint(l.kind));
        g.text_in({16, 0, 120, 20}, l.proto + "  " + std::to_string(l.no + 1), F12B, th.text);
        g.text_in({LW - 110, 0, 103, 20}, when(l.us), F10, th.dim, RIGHT);
        g.text(8, 24, l.src, F10, th.dim, LW - 16);
        g.text(8, 37, l.dst.empty() ? "" : "to " + l.dst, F10, th.dim, LW - 16);
        const int h = g.wrap({8, 52, LW - 16, 44}, l.info, F10, th.text);
        (void)h;
        cap::Packet p;
        std::vector<uint8_t> d;
        if (c.get(l.no, &p, &d))
            for (int r = 0; r < 4; r++)
                for (int k = 0; k < 16 && r * 16 + k < (int)d.size(); k++) g.mono(8 + k * 14, 96 + r * 9, os::format("%02x", d[(size_t)(r * 16 + k)]), mono_font(1), th.faint);
        return true;
    }
    std::vector<Hint> hints() override
    {
        if (opened_one) return {{"N  P", "Next, previous"}, {"B", "Bytes or fields"}, {"Del", "Back"}};
        return {{"G", "Start, stop"}, {"F", "Filter"}, {"I", "Which radio"}, {"Enter", "Open a packet"}, {"E", "To the newest"}, {"Alt 1 2", "Pages"}};
    }
};
}  // namespace
TANDEM_APP(packets, "Packets", I_PACKETS, 0x6C78FF, Packets, 16, 5, false, "Watch network traffic: capture, filter, look inside, pcap")
