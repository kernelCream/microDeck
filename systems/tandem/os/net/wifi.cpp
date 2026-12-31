#include "wifi.h"
#include "os.h"
#include "port.h"
#include "users.h"
#include "util.h"
#include "vfs.h"
#include <string.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>

namespace wm { void refresh(); }

namespace nm {
static std::mutex s_mx;
static std::condition_variable s_cv;
static Status s_st;
static std::vector<net::Ap> s_aps;
static uint32_t s_aps_at;
static bool s_want_scan, s_want_join, s_stay_off, s_changed = true;
static Saved s_join;
static uint32_t s_joined_no;   // counts finished attempts
static int s_join_res;
static const char *const DIR = "/etc/NetworkManager/system-connections";

static std::string file(const std::string &ssid)
{
    std::string n = ssid;
    for (auto &c : n) if (c == '/') c = '_';
    return std::string(DIR) + "/" + n + ".nmconnection";
}
static bool parse(const std::string &d, Saved *s)
{
    *s = Saved();
    for (auto &l : util::split(d, '\n')) {
        if (!l.compare(0, 5, "ssid=")) s->ssid = l.substr(5);
        else if (!l.compare(0, 4, "psk=")) s->psk = l.substr(4);
        else if (l == "autoconnect=false") s->autoconnect = false;
    }
    return !s->ssid.empty();
}
std::vector<Saved> saved()
{
    std::vector<std::string> names;
    std::vector<Saved> v;
    users::AsRoot r;
    vfs::list(DIR, names);
    for (auto &n : names) {
        std::string d;
        Saved s;
        if (vfs::read_file(std::string(DIR) + "/" + n, &d) == 0 && parse(d, &s)) v.push_back(s);
    }
    return v;
}
bool find(const std::string &ssid, Saved *s) { for (auto &k : saved()) if (k.ssid == ssid) { *s = k; return true; } return false; }

void save(const Saved &s)
{
    users::AsRoot r;
    vfs::mkdir("/etc/NetworkManager", 0755);
    vfs::mkdir(DIR, 0700);
    std::string uuid, old;
    if (vfs::read_file(file(s.ssid), &old) == 0) { const size_t p = old.find("uuid="); if (p != std::string::npos) uuid = old.substr(p + 5, 36); }
    if (uuid.empty()) vfs::read_file("/proc/sys/kernel/random/uuid", &uuid);
    const std::string f = "[connection]\nid=" + s.ssid + "\nuuid=" + util::trim(uuid) + "\ntype=wifi\ninterface-name=wlan0\nautoconnect=" + (s.autoconnect ? "true" : "false") +
                          "\n\n[wifi]\nmode=infrastructure\nssid=" + s.ssid + "\n\n" + (s.psk.empty() ? "" : "[wifi-security]\nkey-mgmt=wpa-psk\npsk=" + s.psk + "\n\n") + "[ipv4]\nmethod=auto\n\n[ipv6]\nmethod=auto\n";
    if (f != old) { vfs::write_file(file(s.ssid), f, false, 0600); vfs::chmod(file(s.ssid), 0600); }
}
void forget(const std::string &ssid)
{
    { users::AsRoot r; vfs::unlink(file(ssid)); }
    if (status().ssid == ssid) leave();
}

static void set(State st, const std::string &ssid = "", const std::string *why = nullptr)
{
    {
        std::lock_guard<std::mutex> lk(s_mx);
        if (st != s_st.state) s_st.since = os::millis();
        s_st.state = st, s_st.ssid = ssid;
        if (why) s_st.why = *why;
    }
    wm::refresh();
}
Status status() { std::lock_guard<std::mutex> lk(s_mx); return s_st; }

static bool scan_now()
{
    std::vector<net::Ap> v;
    if (net::wifi_scan(&v, 7000)) return false;
    std::sort(v.begin(), v.end(), [](const net::Ap &a, const net::Ap &b) { return a.rssi > b.rssi; });
    { std::lock_guard<std::mutex> lk(s_mx); s_aps = v; s_aps_at = os::millis() | 1; }
    wm::refresh();
    return true;
}

static int join_now(const Saved &s, bool by_hand)
{
    std::string why;
    set(JOINING, s.ssid, &why);
    const int e = net::wifi_connect(s.ssid, s.psk, 20000, &why);
    if (e) { if (why.empty()) why = os::errstr(e); set(net::wifi_status().enabled ? IDLE : OFF, "", &why); }
    else { set(ONLINE, s.ssid, &why); if (by_hand) save(s); }
    return e;
}

static void manager(void *)
{
    uint32_t wait = 1200, tried = 0;
    bool was_online = false;
    for (;;) {
        bool scan, join;
        Saved js;
        {
            std::unique_lock<std::mutex> lk(s_mx);
            s_cv.wait_for(lk, std::chrono::milliseconds(1000), [] { return s_want_scan || s_want_join || s_changed; });
            scan = s_want_scan, join = s_want_join, js = s_join;
            s_want_scan = s_want_join = false;
            if (s_changed) s_changed = false, wait = 0;
        }
        const auto w = net::wifi_status();
        if (join) {
            const int e = join_now(js, true);
            { std::lock_guard<std::mutex> lk(s_mx); s_join_res = e, s_joined_no++, s_stay_off = false; }
            s_cv.notify_all();
            tried = os::millis(), wait = 8000;
            was_online = !e;
            continue;
        }
        if (scan) { const State b = status().state; if (b == IDLE) set(SEARCHING); scan_now(); if (b == IDLE) set(IDLE); }
        if (!w.enabled) { if (status().state != OFF) set(OFF); was_online = false; continue; }
        if (w.connected) { if (status().state != ONLINE || status().ssid != w.ssid) set(ONLINE, w.ssid); was_online = true; wait = 0; continue; }
        if (was_online || status().state == ONLINE || status().state == OFF) { set(IDLE); if (was_online) wait = 500, tried = os::millis(); was_online = false; }
        bool stay;
        { std::lock_guard<std::mutex> lk(s_mx); stay = s_stay_off; }
        if (stay || os::millis() - tried < wait) continue;
        // the strongest network we know
        const auto known = saved();
        tried = os::millis();
        wait = wait < 5000 ? 5000 : wait < 60000 ? wait * 2 : 60000;
        if (known.empty()) continue;
        set(SEARCHING);
        if (!scan_now()) { set(IDLE); continue; }
        std::vector<net::Ap> aps;
        { std::lock_guard<std::mutex> lk(s_mx); aps = s_aps; }
        std::vector<std::string> done;
        bool ok = false;
        for (auto &a : aps) {
            for (auto &k : known)
                if (!ok && k.autoconnect && k.ssid == a.ssid && std::find(done.begin(), done.end(), k.ssid) == done.end()) {
                    done.push_back(k.ssid);
                    { std::lock_guard<std::mutex> lk(s_mx); if (s_want_join) break; }
                    ok = join_now(k, false) == 0;
                }
        }
        if (ok) wait = 0, was_online = true;
        else if (status().state != IDLE) set(IDLE);
    }
}

void start() { port::thread_start(manager, nullptr, 8 * 1024, "NetworkManager"); }
static void poke() { s_cv.notify_all(); }

void join(const std::string &ssid, const std::string &pass)
{
    Saved s;
    if (pass.empty() && find(ssid, &s)) {} else s.ssid = ssid, s.psk = pass;
    { std::lock_guard<std::mutex> lk(s_mx); s_join = s; s_want_join = true; s_st.why.clear(); s_st.state = JOINING, s_st.ssid = ssid; }
    poke();
    wm::refresh();
}
int join_wait(const std::string &ssid, const std::string &pass, std::string *why)
{
    uint32_t no;
    { std::lock_guard<std::mutex> lk(s_mx); no = s_joined_no; }
    join(ssid, pass);
    for (int i = 0; i < 300; i++) {
        {
            std::unique_lock<std::mutex> lk(s_mx);
            if (s_joined_no != no) { *why = s_st.why; return s_join_res; }
            s_cv.wait_for(lk, std::chrono::milliseconds(100));
        }
        if (os::fatal_pending()) return -EINTR;
    }
    *why = "it took too long";
    return -ETIMEDOUT;
}
void leave() { { std::lock_guard<std::mutex> lk(s_mx); s_stay_off = true; } net::wifi_disconnect(); poke(); }
void enable(bool on)
{
    { std::lock_guard<std::mutex> lk(s_mx); s_stay_off = false; s_changed = true; }
    net::wifi_enable(on);
    if (on) set(IDLE); else set(OFF);
    poke();
}
void search() { { std::lock_guard<std::mutex> lk(s_mx); s_want_scan = true; } poke(); }
std::vector<net::Ap> all_aps() { std::lock_guard<std::mutex> lk(s_mx); return s_aps; }
std::vector<Seen> results(uint32_t *at)
{
    const auto k = saved();
    std::lock_guard<std::mutex> lk(s_mx);
    if (at) *at = s_aps_at;
    std::vector<Seen> v;
    for (auto &a : s_aps) {
        if (a.ssid.empty() || std::any_of(v.begin(), v.end(), [&](const Seen &s) { return s.ap.ssid == a.ssid; })) continue;
        v.push_back({a, std::any_of(k.begin(), k.end(), [&](const Saved &s) { return s.ssid == a.ssid; }), s_st.state == ONLINE && s_st.ssid == a.ssid});
    }
    std::stable_sort(v.begin(), v.end(), [](const Seen &a, const Seen &b) { return a.current != b.current ? a.current : a.known != b.known ? a.known : false; });
    return v;
}

int need_admin(const char *what)
{
    if (os::self()->euid == 0) return 0;
    for (int g : os::self()->groups) if (users::gname(g) == "netdev" || users::gname(g) == "sudo") return 0;   // as desktop distributions allow
    os::eprintf("Error: %s: Not authorized to control networking.\n", what);
    return 1;
}
}  // namespace nm
