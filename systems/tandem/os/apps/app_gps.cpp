// GPS: a module on Core 1's Grove port. Where you are, the satellites, a compass, the trip, and the raw sentences.
// Core 1 finds the module and passes on its bytes and the motion sensor's; everything is worked out here.
#include "wm.h"
#include "core1.h"
#include "bus.h"
#include "gps/compass.h"
#include "gps/fun.h"
#include "gps/nmea.h"
#include "net.h"
#include "os.h"
#include "users.h"
#include "vfs.h"
#include <math.h>
#include <sys/time.h>
#include <time.h>
#include <algorithm>
#include <mutex>

using namespace wm;

namespace {
const char *const SYS_WORD[SYS_N] = {"GPS", "BeiDou", "GLONASS", "Galileo"};
struct Trip {
    bool start = false, last = false, alt = false;
    double sla = 0, slo = 0, la = 0, lo = 0, m = 0;
    float top = 0, lo_alt = 0, hi_alt = 0;
    uint32_t at = 0, first_ms = 0;
};

struct GpsApp : App {
    std::mutex mx;                    // the link's thread fills these
    Gps g = {};
    NmeaLine line = {};
    Compass cmp = {};
    Trip t;
    std::string raw[48];
    uint32_t raw_n = 0, imu_at = 0, since = 0;
    int hg = 0, hi = 0;               // what's open on the link

    int tab = 0;
    ListState rs;
    bool rec = false, clock_done = false;
    std::string track, pend;
    uint32_t rec_at = 0;
    int rec_n = 0;
    double rla = 0, rlo = 0;

    void opened(const std::string &) override { listen(); }
    ~GpsApp() override { quiet(); rec_stop(); }
    void listen()
    {
        since = os::millis();
        hg = c1::gps_open([this](const uint8_t *p, size_t n) { feed(p, n); });
        hi = c1::imu_open([this](const c1::Imu &i) {
            std::lock_guard<std::mutex> lk(mx);
            const float dt = imu_at ? std::min(0.1f, (float)(i.at - imu_at) / 1000.0f) : 0.01f;
            imu_at = i.at;
            cmp_imu(cmp, i.a, i.g, dt);
        });
    }
    void quiet() { if (hg) c1::gps_close(hg); if (hi) c1::imu_close(hi); hg = hi = 0; }

    static bool fix_of(const Gps &p, uint32_t now) { return bus::within(now, p.fix_at, 3000) && (p.quality > 0 || p.rmc_valid) && p.have_pos; }
    void feed(const uint8_t *p, size_t n)
    {
        std::lock_guard<std::mutex> lk(mx);
        const uint32_t now = os::millis();
        char s[100];
        for (size_t i = 0; i < n; i++) {
            const int r = nmea_feed(line, (char)p[i], s, sizeof s);
            if (r < 0) { g.bad++; continue; }
            if (!r) continue;
            g.good++;
            nmea_parse(g, s, now);
            raw[raw_n++ % 48] = s;
            if (!fix_of(g, now) || now - t.at < 900) continue;
            t.at = now;
            if (!t.first_ms) t.first_ms = std::max<uint32_t>(1, now - since);
            if (!t.start) t.start = true, t.sla = t.la = g.lat, t.slo = t.lo = g.lon;
            const double d = fun_dist(t.la, t.lo, g.lat, g.lon);   // a step counts once it's more than a fix wanders standing still
            if (d > std::max(5.0, g.hdop * 4.0)) t.m += d, t.la = g.lat, t.lo = g.lon;
            if (g.have_speed && g.hdop < 5 && g.speed_kmh < 500) t.top = std::max(t.top, g.speed_kmh);
            cmp_gps(cmp, g.have_speed, g.speed_kmh, g.course, g.hdop, imu_at != 0, now);
            if (g.have_alt && g.quality > 0 && g.fix_type != 2) {
                if (!t.alt) t.alt = true, t.lo_alt = t.hi_alt = g.alt;
                t.lo_alt = std::min(t.lo_alt, g.alt), t.hi_alt = std::max(t.hi_alt, g.alt);
            }
        }
    }

    // ---- what the views draw from
    Gps G = {};
    Compass K = {};
    Trip T = {};
    uint32_t now = 0;
    bool fix = false;
    int inview = 0, heard = 0, best = 0;
    bool sun_ok = false, polar = false;
    double sun_el = 0, sun_az = 0;
    time_t utc = 0, rise = 0, set = 0;
    void look()
    {
        { std::lock_guard<std::mutex> lk(mx); G = g, K = cmp, T = t; }
        now = os::millis();
        fix = fix_of(G, now);
        inview = heard = best = 0;
        for (auto &s : G.sys) {
            if (!s.at || !bus::within(now, s.at, 5000)) continue;
            inview += s.n;
            for (int i = 0; i < s.n; i++) if (s.sat[i].snr > 0) heard++, best = std::max(best, (int)s.sat[i].snr);
        }
        sun_ok = false, utc = 0;
        if (G.have_time && G.have_date) {
            const int32_t days = fun_days(2000 + G.yy, G.mo, G.dd);
            utc = (time_t)days * 86400 + G.hh * 3600 + G.mm * 60 + G.ss;
            if (G.have_pos) {
                const int doy = days - fun_days(2000 + G.yy, 1, 1) + 1;
                double r, s;
                sun_ok = true;
                polar = !fun_sun_times(doy, G.lat, G.lon, &r, &s);
                if (!polar) rise = (time_t)days * 86400 + (time_t)(r * 60), set = (time_t)days * 86400 + (time_t)(s * 60);
                fun_sun_now(doy, G.hh * 60 + G.mm + G.ss / 60.0, G.lat, G.lon, &sun_el, &sun_az);
            }
        }
    }

    int period() override { return tab == 1 ? 60 : 500; }
    bool tick() override
    {
        look();
        if (fix && focused()) hold_saver();
        if (!clock_done && fix && utc > 1700000000) {   // the satellites know the time better than anyone
            clock_done = true;
            if (llabs((long long)time(nullptr) - (long long)utc) > 2) {
                users::AsRoot r;
                struct timeval tv = {utc, 0};
                if (settimeofday(&tv, nullptr) == 0) toast("The clock is set from the satellites", I_CLOCK), refresh();
            }
        }
        if (rec && fix && now - rec_at >= 1000 && (rec_n == 0 || fun_dist(rla, rlo, G.lat, G.lon) > 3)) {
            char b[200], w[32];
            struct tm tm;
            gmtime_r(&utc, &tm);
            strftime(w, sizeof w, "%Y-%m-%dT%H:%M:%SZ", &tm);
            snprintf(b, sizeof b, "<trkpt lat=\"%.6f\" lon=\"%.6f\"><ele>%.1f</ele><time>%s</time></trkpt>\n", G.lat, G.lon, G.alt, w);
            pend += b, rec_n++, rec_at = now, rla = G.lat, rlo = G.lon;
            if (pend.size() > 1500) put(pend), pend.clear();
        }
        lower_dirty();
        return true;
    }
    void put(const std::string &s) { if (vfs::write_file(track, s, true)) { rec = false; toast("The way can't be written", I_WARNING); } }
    static std::string folder() { const std::string d = vfs::isdir("/mnt/sd") ? "/mnt/sd/GPS" : os::self()->getenv("HOME") + "/GPS"; vfs::mkdir(d); return d; }
    void rec_start()
    {
        char b[64];
        const time_t n = time(nullptr);
        struct tm tm;
        localtime_r(&n, &tm);
        strftime(b, sizeof b, "/Way %Y-%m-%d %H.%M.gpx", &tm);
        track = folder() + b;
        rec_n = 0, pend.clear();
        if (vfs::write_file(track, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"Tandem GPS\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n<trk><trkseg>\n")) { toast("There's no room to write it", I_WARNING); return; }
        rec = true;
        toast("Recording the way", I_RECORD);
    }
    void rec_stop()
    {
        if (!rec) return;
        put(pend + "</trkseg></trk>\n</gpx>\n");
        pend.clear(), rec = false;
        toast(std::to_string(rec_n) + " points in " + vfs::basename(track), I_SAVE);
    }
    std::string where() const { char b[64]; snprintf(b, sizeof b, "%.6f, %.6f", G.lat, G.lon); return b; }
    static std::string far(double m) { char b[32]; snprintf(b, sizeof b, m < 1000 ? "%.0f m" : "%.2f km", m < 1000 ? m : m / 1000); return b; }
    static std::string clock(time_t u, bool sec = false) { return clock_text(u, sec ? 's' : 'p'); }

    // ---- the sky: north up, the horizon outside, the middle overhead
    void sky(Rect r)
    {
        const bool wide = r.w > 240;
        const int R = std::min(wide ? r.w * 11 / 20 : r.w, r.h - (wide ? 0 : 60)) / 2 - 15;
        const int cx = wide ? r.x + R + 22 : r.cx(), cy = r.y + R + 15;
        Gfx &d = ui.g;
        d.circle((float)cx, (float)cy, (float)R, th.panel);
        for (int k = 1; k <= 3; k++) d.ring((float)cx, (float)cy, (float)R * (float)k / 3, 1, th.line);
        d.line((float)cx, (float)(cy - R), (float)cx, (float)(cy + R), 1, th.line);
        d.line((float)(cx - R), (float)cy, (float)(cx + R), (float)cy, 1, th.line);
        static const char *const N[] = {"N", "E", "S", "W"};
        for (int k = 0; k < 4; k++) d.text_in({cx + (int)((float)(R + 8) * sinf((float)k * 1.5708f)) - 8, cy - (int)((float)(R + 8) * cosf((float)k * 1.5708f)) - 7, 16, 14}, N[k], F10, k ? th.faint : th.text, CENTER);
        for (int pass = 0; pass < 2; pass++)   // the strong ones last, on top
            for (auto &s : G.sys) {
                if (!s.at || !bus::within(now, s.at, 5000)) continue;
                for (int i = 0; i < s.n; i++) {
                    const GpsSat &q = s.sat[i];
                    const bool used = gps_used(G, q.sys, q.prn, now);
                    if (used != (pass == 1) || q.elev < 0) continue;
                    const float a = (float)q.az * 0.0174533f, rr = (float)R * (float)(90 - q.elev) / 90;
                    const float x = (float)cx + rr * sinf(a), y = (float)cy - rr * cosf(a);
                    if (q.snr <= 0) { d.ring(x, y, 3, 1.2f, th.faint); continue; }
                    d.circle(x, y, 3 + (float)std::min<int>(q.snr, 50) / 14, used ? th.accent : th.dim);
                    d.text((int)x + 8, (int)y - 6, std::string(1, SYS_LETTER[q.sys]) + std::to_string(q.prn), F10, used ? th.text : th.faint);
                }
            }
        if (!wide) return;
        const int x = cx + R + 24, w = r.r() - x - 6;
        int y = r.y + 10;
        const auto p = c1::gps_port();
        if (!p.locked) {
            d.text(x, y, "Listening", F16, th.text);
            d.wrap({x, y + 24, w, 120}, !c1::status().online ? "Core 1 isn't answering." : p.bytes ? "Something is there, but it isn't NMEA yet. Trying other speeds." : "Nothing on the Grove port yet. Module TX to G1 or G2, 5V and GND.", F12, th.dim);
            d.text(x, r.b() - 22, os::format("G%d, %d baud", p.pin, p.baud), F10, th.faint);
            return;
        }
        d.text(x, y, fix ? (G.fix_type == 2 ? "2D fix" : "3D fix") : "No fix yet", F16, fix ? th.text : th.dim);
        y += 25;
        if (fix) {
            d.text(x, y, os::format("%.6f %c", fabs(G.lat), G.lat < 0 ? 'S' : 'N'), F12B, th.text);
            d.text(x, y + 16, os::format("%.6f %c", fabs(G.lon), G.lon < 0 ? 'W' : 'E'), F12B, th.text);
            y += 38;
            const std::string a[] = {G.have_alt ? os::format("%.0f m high", G.alt) : "", G.have_speed ? os::format("%.1f km/h", G.speed_kmh) : "", os::format("good to about %.0f m", std::max(2.0f, G.hdop * 2.5f))};
            for (auto &s : a) if (!s.empty()) d.text(x, y, s, F12, th.dim, w), y += 16;
        } else {
            y += d.wrap({x, y, w, 60}, heard ? "Keep it under open sky. The first fix takes a minute or so." : "Take it outside, with the antenna up.", F12, th.dim) + 6;
        }
        y += 5;
        d.text(x, y, fix ? std::to_string(G.used) + " of " + std::to_string(inview) + " satellites" : std::to_string(heard) + " heard, best " + std::to_string(best) + " dB", F10, th.dim, w);
        if (!strncmp(G.antenna, "OPEN", 4) || !strncmp(G.antenna, "SHORT", 5)) d.text(x, y + 14, "The antenna isn't connected", F10, th.warn, w);
        if (rec) { d.circle((float)x + 4, (float)r.b() - 14, 4, th.bad); d.text(x + 14, r.b() - 21, std::to_string(rec_n) + " points", F10, th.text); }
        else if (utc) d.text(x, r.b() - 21, clock(utc, true), F12, th.dim);
    }

    void needle(Rect r)
    {
        Gfx &d = ui.g;
        const int R = std::min(r.w * 11 / 20, r.h - 6) / 2 - 8, cx = r.x + R + 12, cy = r.cy() + 4;
        const float h = K.have ? K.heading : 0, rad = 0.0174533f;
        d.circle((float)cx, (float)cy, (float)R, th.panel);
        for (int a = 0; a < 360; a += 10) {
            const float s = sinf(((float)a - h) * rad), c = cosf(((float)a - h) * rad), r0 = (float)(R - (a % 90 == 0 ? 10 : a % 30 == 0 ? 8 : 4));
            d.line((float)cx + r0 * s, (float)cy - r0 * c, (float)cx + (float)(R - 1) * s, (float)cy - (float)(R - 1) * c, a % 30 ? 1 : 1.6f, !K.have ? th.line : a % 90 ? th.faint : th.text);
        }
        static const char *const N[] = {"N", "E", "S", "W"};
        for (int k = 0; k < 4; k++) {
            const float a = ((float)k * 90 - h) * rad;
            d.text_in({cx + (int)((float)(R - 20) * sinf(a)) - 10, cy - (int)((float)(R - 20) * cosf(a)) - 9, 20, 18}, N[k], F16, !K.have ? th.faint : k ? th.dim : th.accent, CENTER);
        }
        auto mark = [&](double az, Color c, Icon ic) { const float a = ((float)az - h) * rad; d.icon(cx + (int)((float)(R - 42) * sinf(a)) - 8, cy - (int)((float)(R - 42) * cosf(a)) - 8, ic, c); };
        const double sm = T.start ? fun_dist(T.sla, T.slo, G.lat, G.lon) : 0, sb = T.start ? fmod(fun_bearing(T.sla, T.slo, G.lat, G.lon) + 180, 360) : 0;
        if (K.have && sun_ok && sun_el > 0) mark(sun_az, th.warn, I_SUN);
        if (K.have && sm > 15) mark(sb, th.good, I_FLAG);
        d.tri((float)cx - 6, (float)(cy - R - 9), (float)cx + 6, (float)(cy - R - 9), (float)cx, (float)(cy - R + 1), th.text);
        const int x = cx + R + 24, w = r.r() - x - 6;
        int y = r.y + 6;
        if (!K.have) {
            d.text(x, y, "No north yet", F16, th.text);
            d.wrap({x, y + 26, w, 120}, "Walk a few steps with the deck facing ahead. Or face north and press N, or point it at the sun and press S.", F12, th.dim);
            return;
        }
        d.text(x, y, os::format("%d\xC2\xB0", (int)lroundf(K.heading) % 360), F34, th.text);
        d.text(x + 84, y + 14, fun_compass(K.heading), F16, th.dim);
        y += 48;
        const uint32_t age = (now - K.set_at) / 1000;
        d.text(x, y, K.moving_gps ? "From your way" : std::string("From ") + (K.src == HS_GPS ? "your way" : K.src == HS_SUN ? "the sun" : "you") + ", " + (age < 60 ? std::to_string(age) + " s ago" : std::to_string(age / 60) + " min ago"), F10, th.dim, w);
        d.text(x, y + 13, "Good to " + std::to_string(cmp_error(K, now)) + "\xC2\xB0", F10, th.faint, w);
        y += 34;
        if (sun_ok) { d.icon(x, y, I_SUN, sun_el > 0 ? th.warn : th.faint); d.text(x + 22, y + 1, sun_el > 0 ? std::string("The sun: ") + cmp_rel((float)sun_az, K.heading) : "The sun is down", F12, th.text, w - 22); y += 21; }
        if (sm > 15) { d.icon(x, y, I_FLAG, th.good); d.text(x + 22, y + 1, "Start: " + far(sm) + " " + cmp_rel((float)sb, K.heading), F12, th.text, w - 22); }
    }

    void trip(Rect r)
    {
        Ui::Form f;
        ui.form_begin(f, "trip", r);
        const std::string none = "After the first fix";
        ui.form_info(f, "Gone", T.start ? far(T.m) : none);
        ui.form_info(f, "Fastest", T.start ? os::format("%.1f km/h", T.top) : "");
        if (T.start) { const double m = fun_dist(T.sla, T.slo, G.lat, G.lon); ui.form_info(f, "From the start", far(m) + (m > 5 ? std::string(" ") + fun_compass(fun_bearing(T.sla, T.slo, G.lat, G.lon)) : "")); }
        if (T.alt) ui.form_info(f, "Height", os::format("%.0f m, seen %.0f to %.0f", G.alt, T.lo_alt, T.hi_alt));
        if (sun_ok) ui.form_info(f, "The sun", polar ? "Doesn't rise or set today" : "Up " + clock(rise) + ", down " + clock(set));
        if (sun_ok) ui.form_info(f, "", os::format("%.0f\xC2\xB0 %s, %s", fabs(sun_el), sun_el >= 0 ? "high" : "under", fun_compass(sun_az)));
        if (G.have_pos) { char q[7]; fun_grid(G.lat, G.lon, q); ui.form_info(f, "Grid square", q); }
        if (T.first_ms) ui.form_info(f, "First fix after", std::to_string(T.first_ms / 1000) + " s");
        std::string s;
        for (int k = 0; k < SYS_N; k++) {
            if (!G.sys[k].at || !bus::within(now, G.sys[k].at, 5000) || !G.sys[k].n) continue;
            int u = 0;
            for (int i = 0; i < G.sys[k].n; i++) u += gps_used(G, k, G.sys[k].sat[i].prn, now);
            ui.form_info(f, SYS_WORD[k], std::to_string(u) + " used of " + std::to_string(G.sys[k].n));
        }
        if (ui.form_button(f, "Start the trip again")) { std::lock_guard<std::mutex> lk(mx); const uint32_t was = t.first_ms; t = Trip(), t.first_ms = was; }
        ui.form_end(f);
    }

    void sentences(Rect r)
    {
        std::vector<std::string> v;
        uint32_t ok, bad;
        { std::lock_guard<std::mutex> lk(mx); for (uint32_t i = raw_n > 48 ? raw_n - 48 : 0; i < raw_n; i++) v.push_back(raw[i % 48]); ok = g.good, bad = g.bad; }
        if (!ui.drawing) return;
        const auto p = c1::gps_port();
        ui.g.text(8, r.y + 4, p.locked ? os::format("G%d at %d baud, %u sentences, %u damaged", p.pin, p.baud, (unsigned)ok, (unsigned)bad) : os::format("Trying G%d at %d baud, %u bytes", p.pin, p.baud, (unsigned)p.bytes), F10, th.dim);
        const int lh = 9, n = (r.h - 24) / lh;
        ui.g.clip = r.meet(ui.body());
        for (int i = 0; i < n && i < (int)v.size(); i++) ui.g.mono(8, r.b() - 6 - (i + 1) * lh, v[v.size() - 1 - (size_t)i], mono_font(0), i ? th.dim : th.text);
        ui.g.clip = ui.body();
    }

    void view() override
    {
        Rect r = ui.body();
        Rect b = r.top(30);
        if (ui.drawing) ui.g.fill(b, th.panel);
        if (ui.icon_button(b.right(36), I_MORE, "more", rec) || ui.plain('m')) ui.open_menu("m", fix ? where() : "GPS", {"Copy the position", "Save this place", rec ? "Stop recording" : "Record the way", "Look for the module again"}, {I_COPY, I_FLAG, rec ? I_STOP : I_RECORD, I_REFRESH});
        if (tab != 2 && !ui.modal()) ui.keys = false;   // nothing here to move among
        ui.tabs(b, {"Sky", "Compass", "Trip", "Raw"}, &tab);
        if (tab == 2) trip(r);
        else if (tab == 3) sentences(r);
        else if (ui.drawing) { if (tab == 0) sky(r); else needle(r); }
        int i;
        std::string s;
        if (ui.picked("m", &i)) {
            if (i < 2 && !fix) toast("There's no fix yet", I_INFO);
            else if (i == 0) clip_set(where()), toast("Copied " + where(), I_COPY);
            else if (i == 1) ui.prompt("place", "Name of this place", "", "Save");
            else if (i == 2) { if (rec) rec_stop(); else rec_start(); }
            else { quiet(); { std::lock_guard<std::mutex> lk(mx); g = Gps(); } listen(); }
        }
        if (ui.entered("place", &s) && !s.empty()) {
            const std::string p = folder() + "/Places.gpx", foot = "</gpx>\n";
            std::string all, name;
            for (char c : s) name += c == '<' ? "&lt;" : c == '&' ? "&amp;" : std::string(1, c);
            if (vfs::read_file(p, &all) || all.size() < foot.size()) all = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"Tandem GPS\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n" + foot;
            if (all.size() >= foot.size() && all.compare(all.size() - foot.size(), foot.size(), foot) == 0) all.resize(all.size() - foot.size());
            all += os::format("<wpt lat=\"%.6f\" lon=\"%.6f\"><ele>%.1f</ele><name>%s</name></wpt>\n", G.lat, G.lon, G.alt, name.c_str()) + foot;
            const int e = vfs::write_file(p, all);
            toast(e ? std::string("Not saved: ") + os::errstr(e) : "Saved in Places.gpx", e ? I_WARNING : I_FLAG);
        }
    }
    bool event(Event &e) override
    {
        if (e.t != Event::KEY || e.key.mods || ui.modal() || tab != 1) return false;
        if (e.key.code == 'n') { std::lock_guard<std::mutex> lk(mx); cmp_set(cmp, 0, HS_NORTH, os::millis()); toast("This way is north", I_COMPASS); return true; }
        if (e.key.code == 's') {
            if (!sun_ok || sun_el <= 0) { toast(sun_ok ? "The sun is down" : "It needs a fix first, to know where the sun is", I_SUN); return true; }
            std::lock_guard<std::mutex> lk(mx);
            cmp_set(cmp, (float)sun_az, HS_SUN, os::millis());
            return true;
        }
        return false;
    }

    // below: every satellite's signal
    bool lower(Gfx &d) override
    {
        if (tab == 1 || !inview) return false;
        d.fill(th.bg);
        d.fill({0, 0, LW, 20}, th.panel);
        d.icon(6, 2, I_SAT, th.accent);
        d.text_in({26, 0, 130, 20}, fix ? where() : "No fix yet", F12B, th.text);
        d.text_in({LW - 70, 0, 64, 20}, std::to_string(G.used) + "/" + std::to_string(inview), F10, th.dim, RIGHT);
        std::vector<GpsSat> v;
        for (auto &s : G.sys) if (s.at && bus::within(now, s.at, 5000)) for (int i = 0; i < s.n; i++) v.push_back(s.sat[i]);
        std::stable_sort(v.begin(), v.end(), [](const GpsSat &a, const GpsSat &b) { return a.snr > b.snr; });
        const int n = std::min(18, (int)v.size()), w = n ? std::min(20, (LW - 12) / n) : 12, base = 110;
        for (int db = 20; db <= 40; db += 20) { d.hline(6, base - db * 2, LW - 12, th.line); }
        for (int i = 0; i < n; i++) {
            const bool u = gps_used(G, v[(size_t)i].sys, v[(size_t)i].prn, now);
            const int h = std::max(1, std::min(42, (int)v[(size_t)i].snr) * 2), x = 6 + i * w;
            d.round({x + 1, base - h, w - 3, h}, 2, u ? th.accent : th.press);
            const std::string id = std::string(1, SYS_LETTER[v[(size_t)i].sys]) + std::to_string(v[(size_t)i].prn);
            d.mono(x + (w - (int)id.size() * 4) / 2, base + 4, id, mono_font(0), u ? th.text : th.faint);
        }
        d.text(6, 120, "Signal of each. The bright ones make the fix.", F10, th.faint);
        return true;
    }
    std::vector<Hint> hints() override
    {
        if (tab == 1) return {{"N", "I'm facing north"}, {"S", "I'm facing the sun"}, {"M", "Save, record"}, {"Alt 1-4", "Pages"}};
        return {{"Alt 1-4", "Pages"}, {"M", "Save, record"}};
    }
};
}  // namespace
TANDEM_APP(gps, "GPS", I_GPS, 0x3CCB5A, GpsApp, 16, 6, false, "Position, satellites, compass, record your way")
