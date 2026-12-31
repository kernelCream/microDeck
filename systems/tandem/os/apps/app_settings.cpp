// Settings: everything about the system in one place. What's here is what nmcli, passwd, timedatectl and hostname do too.
#include "wm.h"
#include "wall.h"
#include "art.h"
#include "wifi.h"
#include "core1.h"
#include "os.h"
#include "port.h"
#include "procfs.h"
#include "users.h"
#include "util.h"
#include "vfs.h"
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

using namespace wm;

namespace {
enum Page { P_HOME, P_WIFI, P_LOOK, P_SCREEN, P_SOUND, P_KEYS, P_TIME, P_USER, P_DISK, P_ABOUT, P_COUNT };
struct PageInfo { const char *id, *name, *what; Icon icon; uint32_t color; };
const PageInfo PAGES[P_COUNT] = {{"", "Settings", "", I_SETTINGS, 0x98A4B8}, {"wifi", "Wi-Fi", "", I_WIFI3, 0x4F9BFF}, {"look", "Look", "Dark, colour, wallpaper", I_MOON, 0x9B7BFF}, {"screens", "Screens", "Light, screensaver, sleep", I_SUN, 0xFFB02E}, {"sound", "Sound", "", I_VOLUME, 0xFF5FA2},
    {"keys", "Keys", "Home, repeat, the tour", I_KEYS, 0x5A6884}, {"time", "Date and time", "", I_CLOCK, 0xFF6B5E}, {"user", "Account", "Password, name, lock", I_USER, 0x19C2B4}, {"disk", "Storage", "", I_CARD, 0xFF9340}, {"about", "About", "", I_DEVICE, 0x3CCB5A}};
struct Zone { const char *city, *name, *tz; };
const Zone ZONES[] = {
    {"UTC", "Etc/UTC", "UTC0"}, {"London, Lisbon, Dublin", "Europe/London", "GMT0BST,M3.5.0/1,M10.5.0"}, {"Paris, Berlin, Rome, Madrid", "Europe/Paris", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Athens, Helsinki, Kyiv", "Europe/Athens", "EET-2EEST,M3.5.0/3,M10.5.0/4"}, {"Istanbul, Moscow, Riyadh", "Europe/Istanbul", "<+03>-3"}, {"Dubai", "Asia/Dubai", "<+04>-4"}, {"Karachi", "Asia/Karachi", "PKT-5"},
    {"India", "Asia/Kolkata", "IST-5:30"}, {"Dhaka", "Asia/Dhaka", "<+06>-6"}, {"Bangkok, Jakarta, Hanoi", "Asia/Bangkok", "<+07>-7"}, {"Singapore, Beijing, Perth", "Asia/Singapore", "<+08>-8"}, {"Tokyo, Seoul", "Asia/Tokyo", "JST-9"},
    {"Sydney, Melbourne", "Australia/Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"}, {"Brisbane", "Australia/Brisbane", "AEST-10"}, {"Auckland", "Pacific/Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"}, {"Sao Paulo, Buenos Aires", "America/Sao_Paulo", "<-03>3"},
    {"Halifax", "America/Halifax", "AST4ADT,M3.2.0,M11.1.0"}, {"New York, Toronto", "America/New_York", "EST5EDT,M3.2.0,M11.1.0"}, {"Chicago, Dallas, Winnipeg", "America/Chicago", "CST6CDT,M3.2.0,M11.1.0"}, {"Denver, Calgary", "America/Denver", "MST7MDT,M3.2.0,M11.1.0"},
    {"Phoenix", "America/Phoenix", "MST7"}, {"Los Angeles, Vancouver", "America/Los_Angeles", "PST8PDT,M3.2.0,M11.1.0"}, {"Anchorage", "America/Anchorage", "AKST9AKDT,M3.2.0,M11.1.0"}, {"Honolulu", "Pacific/Honolulu", "HST10"},
    {"Johannesburg, Cairo", "Africa/Johannesburg", "SAST-2"}, {"Lagos", "Africa/Lagos", "WAT-1"}, {"Nairobi", "Africa/Nairobi", "EAT-3"}, {"Bogota, Lima", "America/Bogota", "<-05>5"}, {"Mexico City", "America/Mexico_City", "CST6"}};
const int ZONE_N = sizeof ZONES / sizeof *ZONES;

struct Settings : App {
    Page page = P_HOME;
    ListState st, aps, zst;
    std::string pick, pw_old, pw_new;     // the network or password being asked about
    std::vector<nm::Seen> seen;
    uint32_t seen_at = 0, asked = 0;
    std::string was_why;
    std::vector<std::string> known;
    bool zones = false, tune = false;
    int was_vcom = 0;
    int menu_kind = 0;

    void opened(const std::string &arg) override { ui.focus("pages"); event_arg(arg); }
    void event_arg(const std::string &a)
    {
        for (int i = 1; i < P_COUNT; i++) if (a == PAGES[i].id) go((Page)i);
    }
    bool event(Event &e) override { if (e.t == Event::USER) { event_arg(e.s); return true; } return false; }
    void go(Page p)
    {
        if (tune) disp::vcom(was_vcom);
        page = p, zones = tune = false;
        title(PAGES[p].name);
        ui.unfocus();
        ui.focus(p == P_HOME ? "pages" : p == P_WIFI ? "aps" : "");
        if (p == P_WIFI) nm::search(), asked = os::millis();
        ui.dirty = true;
    }
    int period() override { return page == P_WIFI ? 300 : 1000; }
    bool tick() override
    {
        if (page == P_WIFI) {
            uint32_t at;
            auto s = nm::results(&at);
            if (at != seen_at) seen = s, seen_at = at;
            else for (auto &x : seen) for (auto &y : s) if (x.ap.ssid == y.ap.ssid) x.known = y.known, x.current = y.current;
            if (os::millis() - asked > 15000 && nm::status().state != nm::JOINING) nm::search(), asked = os::millis();
            return true;
        }
        return page == P_TIME || page == P_ABOUT || page == P_DISK || page == P_HOME;
    }

    static bool strong(const net::Ap &a) { return a.security != "--" && a.security != "OWE" && !a.security.empty(); }

    void home()
    {
        const auto w = nm::status();
        const auto c = c1::status();
        const int hit = ui.list("pages", ui.body(), P_COUNT - 1, 36, st, [&](int i, Rect r, bool sel) {
            const PageInfo &p = PAGES[i + 1];
            std::string v = p.what;
            if (i + 1 == P_WIFI) v = w.state == nm::ONLINE ? w.ssid : w.state == nm::OFF ? "Off" : w.state == nm::JOINING ? "Joining " + w.ssid : "Not connected";
            if (i + 1 == P_SOUND) v = std::to_string(cfg::num("sound.volume", 60)) + "%";
            if (i + 1 == P_DISK) { uint64_t t, f; v = !c.card ? "No card" : c1::card_info(&t, &f) ? os::human(f) + " free on the card" : "Card ready"; }
            if (i + 1 == P_TIME) { std::string z; vfs::read_file("/etc/timezone", &z); v = z.empty() ? "UTC" : util::trim(z); }
            if (i + 1 == P_ABOUT) v = "Tandem 1.0";
            ui.row(r, sel, p.icon, p.name, "", v, 0, p.color);
        });
        if (hit >= 0) go((Page)(hit + 1));
    }

    void wifi()
    {
        Rect r = ui.body();
        const auto s = nm::status();
        bool on = s.state != nm::OFF;
        if (ui.toggle(r.top(36).in(6, 2), "Wi-Fi", &on)) nm::enable(on);
        if (ui.drawing) ui.g.hline(0, 36, ui.w, th.line);
        if (!on) { if (ui.drawing) ui.g.text_in(r, "Wi-Fi is off", F12, th.dim, CENTER); return; }
        if (!s.why.empty() && s.state != nm::JOINING) {
            Rect b = r.top(24);
            if (ui.drawing) ui.g.text_in(b.in(12, 0), s.why, F10, th.bad);
        }
        const int n = (int)seen.size() + 1;
        int held = -1;
        const int hit = ui.list("aps", r, n, 34, aps, [&](int i, Rect q, bool sel) {
            if (i == (int)seen.size()) { ui.row(q, sel, I_PLUS, "Another network", "", s.state == nm::SEARCHING || !seen_at ? "Searching..." : ""); return; }
            const auto &a = seen[(size_t)i];
            const bool joining = s.state == nm::JOINING && s.ssid == a.ap.ssid;
            const Icon ic = a.ap.rssi > -60 ? I_WIFI3 : a.ap.rssi > -72 ? I_WIFI2 : I_WIFI1;
            ui.row(q, sel, ic, a.ap.ssid, "", a.current ? "Connected" : joining ? "Joining..." : a.known ? "Saved" : strong(a.ap) ? "" : "Open", a.current ? th.accent : (Color)0);
            if (ui.drawing && strong(a.ap) && !a.current && !joining && !a.known) ui.g.icon(q.r() - 28, q.cy() - 8, I_LOCK, th.faint);
        }, &held);
        const int which = hit >= 0 ? hit : held;
        if (which >= 0 && which == (int)seen.size()) ui.prompt("other", "The network's name", "", "Next");
        else if (which >= 0) {
            const auto &a = seen[(size_t)which];
            pick = a.ap.ssid;
            if (a.known || held >= 0) {
                known = a.current ? std::vector<std::string>{"Disconnect", "Forget"} : a.known ? std::vector<std::string>{"Join", "New password", "Forget"} : std::vector<std::string>{"Join"};
                if (hit >= 0 && !a.current) nm::join(pick, "");
                else ui.open_menu("ap", pick, known);
            } else if (strong(a.ap)) ui.prompt("pass", "Password for " + pick, "", "Join", true);
            else nm::join(pick, "");
        }
        int i;
        std::string t;
        if (ui.picked("ap", &i) && i < (int)known.size()) {
            const std::string &k = known[(size_t)i];
            if (k == "Disconnect") nm::leave();
            else if (k == "Forget") nm::forget(pick), nm::search();
            else if (k == "Join") nm::join(pick, "");
            else ui.prompt("pass", "Password for " + pick, "", "Join", true);
        }
        if (ui.entered("pass", &t)) { if (t.size() < 8) toast("A Wi-Fi password has 8 letters or more", I_WARNING); else nm::join(pick, t); }
        if (ui.entered("other", &t) && !t.empty()) { pick = t; ui.prompt("pass2", "Password for " + t, "", "Join", true, "Leave it empty for an open network."); }
        if (ui.entered("pass2", &t)) nm::join(pick, t);
    }

    // Fine stripes flicker when the panel's middle voltage is off: with them on the screen it's easy to see which is right.
    void steady()
    {
        Rect r = ui.body();
        if (ui.back()) { disp::vcom(was_vcom), tune = false; ui.unfocus(); return; }
        Rect low = r.bottom(84);
        if (ui.drawing) for (int x = r.x; x < r.r(); x += 2) ui.g.vline(x, r.y, r.h, hex(0x9098A0)), ui.g.vline(x + 1, r.y, r.h, 0);
        Rect t = low.top(22), s = low.top(28);
        if (ui.drawing) ui.g.text_in(t.in(10, 0), "Slide until the stripes stand still", F12, th.text);
        int v = disp::vcom();
        ui.first("vcom");
        if (ui.slider(s.in(12, 0), "vcom", &v, 20, 110, 1)) disp::vcom(v);
        Rect b = low.in(10, 2);
        if (ui.button(b.left(b.w / 2 - 4), "As it was")) { disp::vcom(was_vcom), tune = false; ui.unfocus(); return; }
        b.left(8);
        if (ui.button(b, "Keep it", I_CHECK)) { disp::vcom(0), tune = false; toast("Kept", I_CHECK); ui.unfocus(); }
    }

    // "2026-12-28 4:30 pm", or a time alone
    static bool set_clock(const std::string &s)
    {
        time_t now = time(nullptr);
        struct tm tm;
        localtime_r(&now, &tm);
        int y = tm.tm_year + 1900, mo = tm.tm_mon + 1, d = tm.tm_mday, h, mi;
        char ap[4] = "";
        if (sscanf(s.c_str(), " %d-%d-%d %d:%d %2s", &y, &mo, &d, &h, &mi, ap) < 5) {
            y = tm.tm_year + 1900, mo = tm.tm_mon + 1, d = tm.tm_mday;
            if (sscanf(s.c_str(), " %d:%d %2s", &h, &mi, ap) < 2 || now < 1700000000) return false;
        }
        const char c = (char)tolower(ap[0]);
        if (c && ((c != 'a' && c != 'p') || h < 1 || h > 12)) return false;
        if (c) h = h % 12 + (c == 'p' ? 12 : 0);
        if (y < 2024 || y > 2099 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59) return false;
        tm = {};
        tm.tm_year = y - 1900, tm.tm_mon = mo - 1, tm.tm_mday = d, tm.tm_hour = h, tm.tm_min = mi, tm.tm_isdst = -1;
        const struct timeval tv = {mktime(&tm), 0};
        if (tm.tm_mday != d) return false;   // the 31st of a month that has 30
        users::AsRoot r;
        return settimeofday(&tv, nullptr) == 0;
    }

    void time_zone(const Zone &z)
    {
        users::AsRoot r;
        vfs::write_file("/etc/TZ", std::string(z.tz) + "\n");
        vfs::write_file("/etc/timezone", std::string(z.name) + "\n");
        setenv("TZ", z.tz, 1);
        tzset();
        refresh();
    }

    void view() override
    {
        if (page == P_HOME) { home(); return; }
        if (tune) { steady(); return; }
        if (ui.back()) { if (zones) zones = false; else go(P_HOME); return; }
        if (page == P_WIFI) { wifi(); return; }
        if (zones) {
            const int hit = ui.list("zones", ui.body(), ZONE_N, 32, zst, [&](int i, Rect r, bool sel) {
                const int off = -atoi(strpbrk(ZONES[i].tz + (*ZONES[i].tz == '<' ? strcspn(ZONES[i].tz, ">") : 0), "-0123456789"));
                ui.row(r, sel, I_GLOBE, ZONES[i].city, "", std::string("UTC") + (off ? (off > 0 ? "+" : "") + std::to_string(off) : "") + (strstr(ZONES[i].tz, ":30") ? ":30" : ""));
            });
            if (hit >= 0) { time_zone(ZONES[hit]); zones = false; }
            return;
        }
        Ui::Form f;
        ui.form_begin(f, PAGES[page].id, ui.body());
        std::string t;
        switch (page) {
            case P_LOOK: {
                bool dark = cfg::num("look.dark", 1);
                if (ui.form_toggle(f, "Dark", &dark)) cfg::set("look.dark", (int)dark), refresh();
                int a = cfg::num("look.accent", 0), w = cfg::num("look.wallpaper", 0);
                std::vector<const char *> n;
                for (int i = 0; i < ACCENT_N; i++) n.push_back(ACCENTS[i].name);
                if (ui.form_choice(f, "Colour", &a, n)) cfg::set("look.accent", a);
                Rect r = ui.form_row(f, 38).in(8, 4);
                for (int i = 0; i < ACCENT_N; i++) {
                    const Rect c = {r.x + i * (r.w / ACCENT_N), r.y, r.w / ACCENT_N - 4, r.h};
                    if (ui.hit(ui.id(ACCENTS[i].name), c, false).click) cfg::set("look.accent", i);
                    if (ui.drawing) { const Color k = hex(th.dark ? ACCENTS[i].dark : ACCENTS[i].light); ui.g.round(c, RAD, k); if (i == a) ui.g.icon_in(c, I_CHECK, th.on_accent); }
                }
                ui.form_title(f, "Wallpaper");
                w = w < 0 || w >= wall::count() ? 0 : w;
                for (int i = 0; i < wall::count(); i += 4) {
                    r = ui.form_row(f, SMALL_H + 22).in(5, 0);
                    for (int k = i; k < std::min(i + 4, wall::count()); k++) {
                        const Rect c = {r.x + (k - i) * (r.w / 4), r.y + 1, r.w / 4, r.h - 2};
                        const auto h = ui.hit(ui.id((std::string("wall") + wall::name(k)).c_str()), c);
                        if (h.click) cfg::set("look.wallpaper", w = k), refresh();
                        if (!ui.drawing) continue;
                        if (h.focus || h.down) ui.g.round(c, 10, th.sel);
                        const Rect p = {c.cx() - SMALL_W / 2, c.y + 3, SMALL_W, SMALL_H};
                        wall::little(ui.g, p, k, ACCENTS[a % ACCENT_N].dark);
                        ui.g.text_in({c.x, p.b() + 1, c.w, 15}, wall::name(k), F10, k == w ? th.accent : th.dim, CENTER);
                        if (k == w) { ui.g.circle((float)p.r() - 9, (float)p.b() - 9, 7, th.accent); ui.g.icon(p.r() - 17, p.b() - 17, I_CHECK, th.on_accent); }
                    }
                }
                if (ui.form_item(f, I_DOCK, "Apps in the dock")) edit_dock();
                break;
            }
            case P_SCREEN: {
                int a = cfg::num("display.top", 75), b = cfg::num("display.lower", 70);
                if (ui.form_slider(f, "Core 2", &a, 5, 100, 5, "%")) cfg::set("display.top", a), disp::light(a, b);
                if (ui.form_slider(f, "Core 1", &b, 5, 100, 5, "%")) cfg::set("display.lower", b), disp::light(a, b);
                static const int V[] = {15, 30, 60, 120, 300, 0}, M[] = {1, 2, 3, 5, 10, 30, 0};
                int v = 5, s = 6;
                for (int i = 0; i < 5; i++) if (V[i] == cfg::num("display.saver", 30)) v = i;
                for (int i = 0; i < 6; i++) if (M[i] == cfg::num("display.sleep", 10)) s = i;
                if (ui.form_choice(f, "Screensaver", &v, {"After 15 seconds", "After 30 seconds", "After 1 minute", "After 2 minutes", "After 5 minutes", "Never"})) cfg::set("display.saver", V[v]);
                if (ui.form_choice(f, "Screens off", &s, {"After 1 minute", "After 2 minutes", "After 3 minutes", "After 5 minutes", "After 10 minutes", "After 30 minutes", "Never"})) cfg::set("display.sleep", M[s]);
                if (ui.form_item(f, I_SUN, "Steady the picture")) { tune = true, was_vcom = disp::vcom(); ui.unfocus(); return; }
                ui.form_text(f, "The screensaver shows the time and what's come in, and turns Core 1's screen off. A touch or any key brings everything back. Opt with [ and ] changes the light from anywhere; Opt with L turns the screens off.");
                break;
            }
            case P_SOUND: {
                int v = cfg::num("sound.volume", 60);
                if (ui.form_slider(f, "Volume", &v, 0, 100, 5, "%")) cfg::set("sound.volume", v), c1::volume(v);
                if (ui.form_button(f, "Play a note")) port::beep(660, 180, 100);
                ui.form_text(f, "Opt with - and = changes it from anywhere.");
                break;
            }
            case P_KEYS: {
                int d = cfg::num("keys.delay", 1), r = cfg::num("keys.rate", 1);
                bool l = cfg::num("keys.latch", 1);
                int hm = cfg::num("keys.esc", 0);
                if (ui.form_choice(f, "Esc while typing", &hm, {"Hold for 0.6 s", "Hold for 1 s", "Hold for 2 s"})) cfg::set("keys.esc", hm);
                ui.form_text(f, "Esc goes home. While you're typing, hold it.");
                if (ui.form_choice(f, "Repeat starts", &d, {"Soon", "Normal", "Late"})) cfg::set("keys.delay", d);
                if (ui.form_choice(f, "Repeat speed", &r, {"Slow", "Normal", "Fast"})) cfg::set("keys.rate", r);
                if (ui.form_toggle(f, "Tapped keys wait", &l, "Tap Ctrl, Fn, Shift or Alt, then the key")) cfg::set("keys.latch", (int)l);
                if (ui.form_item(f, I_HELP, "All the keys")) launch("help", "keys");
                if (ui.form_item(f, I_STAR, "The tour again")) open_tour();
                break;
            }
            case P_TIME: {
                const time_t now = time(nullptr);
                struct tm tm;
                localtime_r(&now, &tm);
                char b[64];
                const bool h24 = cfg::num("clock.24h", 0);
                ui.form_info(f, "Date", now < 1700000000 ? "Not set" : day_text(now, true));
                strftime(b, sizeof b, "  %Z", &tm);
                ui.form_info(f, "Time", clock_text(now, 's') + b);
                std::string z = "UTC";
                { std::string s; if (vfs::read_file("/etc/timezone", &s) == 0) z = util::trim(s); }
                if (ui.form_item(f, I_GLOBE, "Time zone", z)) { zones = true; ui.unfocus(); }
                bool h = h24;
                if (ui.form_toggle(f, "24-hour clock", &h)) cfg::set("clock.24h", (int)h), refresh();
                if (ui.form_item(f, I_CLOCK, "Set it by hand")) {
                    strftime(b, sizeof b, "%Y-%m-%d ", &tm);
                    ui.prompt("clock", "Date and time", now < 1700000000 ? h24 ? "2027-01-01 12:00" : "2027-01-01 12:00 PM" : b + clock_text(now), "Set", false, "Year-month-day, then the time.");
                }
                if (ui.form_item(f, I_REFRESH, "Set it from the network", net::time_synced() ? "Set" : "")) launch("terminal", "ntpdate pool.ntp.org", true);
                ui.form_text(f, "The clock sets itself when Wi-Fi connects, or from the satellites in GPS, and then keeps going by itself: through a restart, and after Power off. Only with the battery empty or switched off does it stop.");
                break;
            }
            case P_USER: {
                const bool has = users::has_password(users::DEFAULT_USER);
                ui.form_info(f, "User", users::DEFAULT_USER);
                if (ui.form_item(f, I_KEY, has ? "Change the password" : "Choose a password")) ui.prompt(has ? "oldpw" : "newpw", has ? "The password now" : "New password", "", "Next", true);
                bool l = cfg::num("lock.on", 0);
                if (has && ui.form_toggle(f, "Lock when the screens sleep", &l)) cfg::set("lock.on", (int)l);
                if (ui.form_item(f, I_DEVICE, "This microDeck's name", procfs::hostname())) ui.prompt("host", "Name on the network", procfs::hostname(), "Save");
                ui.form_text(f, has ? "sudo asks for this password in the terminal." : "Without a password, sudo in the terminal doesn't ask for one, and the screens can't be locked.");
                break;
            }
            case P_DISK: {
                port::FsInfo fi;
                auto bar = [&](const char *name, uint64_t used, uint64_t total) {
                    ui.form_info(f, name, os::human(total - used) + " free of " + os::human(total));
                    Rect r = ui.form_row(f, 14).in(8, 3);
                    if (ui.drawing) { ui.g.round(r, 3, th.card); ui.g.round({r.x, r.y, (int)(r.w * (total ? used * 1000 / total : 0) / 1000), r.h}, 3, th.accent); }
                };
                if (port::fs_info(port::root_dir(), &fi)) bar("The system", fi.used, fi.total);
                uint64_t tot = 0, fr = 0;
                if (c1::status().card && c1::card_info(&tot, &fr)) {
                    bar("The card", tot - fr, tot);
                    if (ui.form_item(f, I_FILES, "Look at the card")) launch("files", "/mnt/sd", true);
                    if (ui.form_button(f, "Eject the card")) { users::AsRoot r; const int e = vfs::umount_sd(); toast(e ? "The card is in use" : "The card can come out now", I_CARD); }
                } else {
                    ui.form_info(f, "The card", c1::status().card ? "Measuring" : "None");
                    if (ui.form_button(f, "Look for a card")) { users::AsRoot r; if (vfs::mount_sd()) toast("There's no card, or it isn't FAT32", I_CARD); }
                }
                break;
            }
            case P_ABOUT: {
                const auto c = c1::status();
                const auto m = port::mem();
                const auto ch = port::chip();
                ui.form_title(f, "Tandem 1.0");
                ui.form_info(f, "System", os::KERNEL_RELEASE);
                ui.form_info(f, "Running for", util::trim(procfs::uptime_text().substr(0, procfs::uptime_text().find('.'))) + " s");
                ui.form_title(f, "Core 2, the computer");
                ui.form_info(f, "Chip", ch.model + os::format(", %d cores, %d MHz", ch.cores, ch.mhz));
                ui.form_info(f, "Memory", os::human(m.total - m.free) + " of " + os::human(m.total) + " in use");
                ui.form_info(f, "Flash", os::human(ch.flash));
                ui.form_info(f, "Wi-Fi address", net::mac_str(ch.mac));
                ui.form_title(f, "Core 1, keys and sound");
                ui.form_info(f, "Link", c.online ? "5 Mbit/s, " + std::to_string(c.bad) + " bad, " + std::to_string(c.resent) + " asked again" : "Not answering");
                if (c.online) {
                    ui.form_info(f, "Free memory", os::human(c.free_ram));
                    ui.form_info(f, "Battery", c.batt_pct < 0 ? "?" : os::format("%d%%, %.2f V%s", c.batt_pct, c.batt_mv / 1000.0, c.charging ? ", charging" : ""));
                }
                break;
            }
            default: break;
        }
        ui.form_end(f);
        if (ui.entered("clock", &t)) { if (set_clock(t)) toast("The clock is set", I_CLOCK), refresh(); else toast("Write it as 2026-12-28 4:30 PM", I_WARNING); }
        if (ui.entered("oldpw", &t)) { users::AsRoot r; if (users::check_password(users::DEFAULT_USER, t)) ui.prompt("newpw", "New password", "", "Next", true, "Leave it empty for none."); else toast("That isn't the password", I_WARNING); }
        if (ui.entered("newpw", &t)) { pw_new = t; ui.prompt("newpw2", "The new password again", "", "Save", true); }
        if (ui.entered("newpw2", &t)) {
            users::AsRoot r;
            if (t != pw_new) toast("They aren't the same", I_WARNING);
            else if (t.empty()) { std::string d; vfs::read_file("/etc/shadow", &d); const size_t p = d.find("\ndeck:"); if (p != std::string::npos) { const size_t q = d.find(':', p + 6); d.replace(p + 6, q - p - 6, ""); vfs::write_file("/etc/shadow", d); } cfg::set("lock.on", 0); toast("No password from now on", I_KEY); }
            else if (users::set_password(users::DEFAULT_USER, t)) toast("It couldn't be saved", I_WARNING);
            else toast("The password is changed", I_KEY);
            pw_new.clear();
        }
        if (ui.entered("host", &t) && !t.empty()) {
            std::string n;
            for (char c : util::lower(t)) n += isalnum((uint8_t)c) || c == '-' ? c : '-';
            users::AsRoot r;
            procfs::set_hostname(n);
            vfs::write_file("/etc/hostname", n + "\n");
        }
    }
    std::vector<Hint> hints() override
    {
        if (page == P_HOME) return {{"arrows", "Move"}, {"Enter", "Open"}};
        if (page == P_WIFI) return {{"arrows", "Move"}, {"Enter", "Join"}, {"M", "Forget, password"}, {"Del", "Back"}};
        return {{"arrows", "Move, change"}, {"Enter", "Choose"}, {"Del", "Back"}};
    }
};
}  // namespace
TANDEM_APP(settings, "Settings", I_SETTINGS, 0x98A4B8, Settings, 14, 9, false, "Wi-Fi, look, screens, sound, keys, time, account")
