// Maps: cities on the card, with no network. The map is drawn by a process of its own into a picture bigger than the window
// (maps/draw.h) and moved about under it here, so fingers and keys never wait; another one looks things up on the card.
#include "wm.h"
#include "maps/draw.h"
#include "maps/find.h"
#include "maps/hike.h"
#include "core1.h"
#include "bus.h"
#include "gps/nmea.h"
#include "os.h"
#include "users.h"
#include "util.h"
#include "vfs.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <math.h>
#include <mutex>
#include <string.h>

using namespace wm;
using namespace maps;

namespace {
constexpr int MARGIN = 64;           // how much more than the window is drawn, on each side
constexpr int MW = 100, MH = 88;     // the overview on Core 1

struct City { std::string dir, name, region; uint32_t size = 0; Header h = {}; };

// ---------------------------------------------------------------- what the app and its two helpers share
struct Shared {
    std::mutex mx;
    std::condition_variable cv, find_cv;
    bool quit = false;
    std::atomic<uint32_t> news{0};    // counts what came in
    // ---- the picture: one shows, one is drawn
    struct Want { std::string dir; View v; int w = 0, h = 0; bool night = true; uint32_t n = 0; } want;
    struct Pic { Color *px = nullptr; int cap = 0, w = 0, h = 0; View v; bool night = true; std::string dir; std::vector<Mark> marks; } pic[2];
    int front = -1;
    uint32_t done = 0;                // the want it's finished with, tiles and all
    Header hdr = {}; std::string open_dir; float zmin_level = 9; bool bad = false;   // the pack that's open
    std::string street, area;
    Color *mini = nullptr; View mini_v; bool mini_ok = false;
    // ---- looking things up
    std::deque<std::function<void()>> todo;
    std::atomic<uint32_t> find_n{0};  // a newer question makes an older one stop
    std::vector<City> cities; bool cities_known = false;
    std::vector<Place> places; std::string places_for = "\1";
    std::vector<Trail> near[2]; bool near_known[2] = {}; bool has_trails = false;
    std::shared_ptr<Trail> trail;     // the one asked for, with its line
    ~Shared() { for (auto &p : pic) port::big_free(p.px); port::big_free(mini); }
};
using SharedP = std::shared_ptr<Shared>;

int draw_main(SharedP s)
{
    Pack pack;
    Tiles tiles;
    Painter big, small;
    small.labels = false;
    // what's free is for remembering tiles, up to 2 MB of it; when other apps want it, it goes back
    auto share = [&] {
        const size_t room = 1500 << 10, fr = port::mem_free() + tiles.bytes();
        tiles.budget = std::min<size_t>(2 << 20, std::max<size_t>(300 << 10, fr > room ? fr - room : 0));
        if (tiles.bytes() > tiles.budget) tiles.trim(tiles.budget);
    };
    uint32_t have = 0;
    for (;;) {
        Shared::Want w;
        {
            std::unique_lock<std::mutex> lk(s->mx);
            if (!s->quit && s->want.n == have) s->cv.wait_for(lk, std::chrono::milliseconds(200));
            if (s->quit) return 0;
            if (s->want.n == have) { lk.unlock(); if (os::check()) return 0; share(); continue; }
            w = s->want;
        }
        have = w.n;
        share();
        if (w.dir != pack.dir || !pack.ok()) {
            tiles.clear();
            const bool ok = pack.open(w.dir);
            tiles.use(&pack);
            std::lock_guard<std::mutex> lk(s->mx);
            s->hdr = pack.hdr, s->open_dir = w.dir, s->bad = !ok, s->news++;
            if (ok) s->zmin_level = pack.lv[0].zmin;
        }
        if (!pack.ok()) continue;
        auto newer = [&] { std::lock_guard<std::mutex> lk(s->mx); return s->quit || s->want.n != have; };
        // drawn with what's here, then again as tiles come
        bool gave_up = false;
        for (int round = 0;; round++) {
            gave_up |= round > 40;   // a view with more in it than there is memory for would go round for ever
            int back;
            {
                std::lock_guard<std::mutex> lk(s->mx);
                back = s->front == 0 ? 1 : 0;
                Shared::Pic &p = s->pic[back];
                if (p.cap < w.w * w.h) { port::big_free(p.px); p.px = (Color *)port::big_alloc((size_t)w.w * w.h * 2); p.cap = p.px ? w.w * w.h : 0; }
            }
            Shared::Pic &p = s->pic[back];   // nobody else looks at the one behind
            if (!p.px) break;
            big.night = w.night;
            big.paint(p.px, w.w, w.h, w.v, pack, tiles);
            p.w = w.w, p.h = w.h, p.v = w.v, p.night = w.night, p.dir = w.dir, p.marks = big.marks;
            { std::lock_guard<std::mutex> lk(s->mx); s->front = back; if (big.need.empty() || gave_up) s->done = have; s->news++; }
            if (big.need.empty() || gave_up || newer()) break;
            const uint32_t t0 = os::millis();
            for (auto &n : big.need) {
                if (!tiles.load(n.li, n.tx, n.ty)) { gave_up = true; break; }
                if (newer() || os::millis() - t0 > 350) break;
            }
            if (os::check()) return 0;
        }
        if (newer()) continue;
        // it stands still: where it is, and the overview
        std::string st, ar;
        big.names(pack, tiles, &st, &ar);
        View mv = w.v;
        mv.z = std::max((float)pack.lv[0].zmin - 1.5f, w.v.z - 3.2f);
        static_assert(MW * MH < 320 * 240, "");
        std::vector<Color> m((size_t)(MW * MH));
        small.night = w.night;
        for (int go = 0; go < 6; go++) {
            small.paint(m.data(), MW, MH, mv, pack, tiles);
            if (small.need.empty() || newer()) break;
            for (auto &n : small.need) if (newer() || !tiles.load(n.li, n.tx, n.ty)) break;
        }
        std::lock_guard<std::mutex> lk(s->mx);
        if (!s->mini) s->mini = (Color *)port::big_alloc(MW * MH * 2);
        if (s->mini) memcpy(s->mini, m.data(), MW * MH * 2), s->mini_v = mv, s->mini_ok = true;
        s->street = st, s->area = ar, s->news++;
    }
}
int find_main(SharedP s)
{
    for (;;) {
        std::function<void()> f;
        {
            std::unique_lock<std::mutex> lk(s->mx);
            if (!s->quit && s->todo.empty()) s->find_cv.wait_for(lk, std::chrono::milliseconds(300));
            if (s->quit) return 0;
            if (!s->todo.empty()) f = std::move(s->todo.front()), s->todo.pop_front();
        }
        if (f) f();
        if (os::check()) return 0;
    }
}

std::vector<City> list_cities()
{
    std::vector<City> v;
    for (const std::string &base : {std::string("/mnt/sd/maps"), std::string("/home/") + users::DEFAULT_USER + "/maps"}) {
        std::vector<std::string> n;
        if (vfs::list(base, n)) continue;
        for (auto &x : n) {
            City c;
            c.dir = base + "/" + x;
            In f;
            if (!f.open(c.dir + "/map.tdm") || f.at(0, &c.h, sizeof c.h) != sizeof c.h || c.h.magic != MAGIC || c.h.version != 1) continue;
            c.size = f.size, c.name = latin(c.h.name, strnlen(c.h.name, sizeof c.h.name));
            if (c.name.empty()) c.name = x;
            std::string info;
            if (!vfs::read_file(c.dir + "/info.txt", &info, 4096)) { const size_t p = info.find("region="); if (p != std::string::npos) c.region = info.substr(p + 7, info.find('\n', p) - p - 7); }
            v.push_back(c);
        }
    }
    std::sort(v.begin(), v.end(), [](const City &a, const City &b) { return a.name < b.name; });
    return v;
}

// ---------------------------------------------------------------- words for numbers
std::string far(float m, bool miles)
{
    if (miles) { const float ft = m * 3.28084f; return ft < 1000 ? os::format("%d ft", (int)(ft < 100 ? ft : roundf(ft / 10) * 10)) : os::format(m < 160934 ? "%.1f mi" : "%.0f mi", m / 1609.344f); }
    return m < 1000 ? os::format("%d m", (int)(m < 100 ? m : roundf(m / 10) * 10)) : os::format(m < 100000 ? "%.1f km" : "%.0f km", m / 1000);
}
std::string takes(uint32_t min) { return min < 60 ? os::format("%u min", (unsigned)min) : min % 60 ? os::format("%u h %02u", (unsigned)min / 60, (unsigned)min % 60) : os::format("%u h", (unsigned)min / 60); }
std::string clock_of(uint32_t s) { return s < 3600 ? os::format("%u:%02u", (unsigned)s / 60, (unsigned)s % 60) : os::format("%u:%02u:%02u", (unsigned)s / 3600, (unsigned)s / 60 % 60, (unsigned)s % 60); }
const char *toward(double dx, double dy)
{
    static const char *const N[] = {"north", "northeast", "east", "southeast", "south", "southwest", "west", "northwest"};
    return N[(int)floor(atan2(dx, -dy) * 4 / PI + 8.5) & 7];
}
struct KindLook { Icon icon; uint32_t color; const char *name; };
KindLook kind_look(uint8_t k)
{
    static const KindLook L[] = {{I_MAP, 0x7F8CA8, "Street"}, {I_HOME, 0x4F9BFF, "Place"}, {I_TRAIL, 0x3CCB5A, "Park"}, {I_GLOBE, 0x3E9BFF, "Water"}, {I_STAR, 0xFFB02E, "Place"},
                                 {I_LINK, 0x9B7BFF, "Station"}, {I_COMPASS, 0x19C2B4, "Airport"}, {I_USER, 0xFF5FA2, "Campus"}, {I_TRAIL, 0x2FA85C, "Trail"}, {I_TENT, 0xF07A34, "Camp"}};
    return L[k < 10 ? k : 1];
}

// ---------------------------------------------------------------- the app
struct Maps : App {
    enum Page : uint8_t { MAP, SEARCH, TRAILS, CITIES, ABOUT, HIKE } page = MAP;
    SharedP s = std::make_shared<Shared>();
    int draw_pid = 0, find_pid = 0;
    uint32_t seen = 0;                     // s->news, when it was last looked at

    // ---- where the map is, and where it's going
    std::string dir, city;
    bool ready = false, miles = false, trails_here = false;
    Header hdr = {};
    float zlow = 9;
    View v;
    float tz = 12;                         // the zoom it's on its way to, round a point that stays where it is
    double anchor_x = 0, anchor_y = 0; float anchor_sx = 0, anchor_sy = 0;
    float push_x = 0, push_y = 0;          // what the keys still have to move, pixels
    float vel_x = 0, vel_y = 0;            // let go while moving, pixels a millisecond
    struct { bool on = false, wait = false; View from, to; uint32_t t0 = 0; } fly;
    bool follow = false, touched_map = false;
    uint32_t step_at = 0, saved_at = 0;
    Shared::Want asked;
    int night_set = 0;                     // 0: as the system, 1 day, 2 night

    // ---- fingers
    struct { bool on = false, moved = false, two = false; int x0 = 0, y0 = 0, x = 0, y = 0; uint32_t at = 0, last = 0; float d0 = 1, z0 = 0; double wx = 0, wy = 0; bool held = false; } f;
    uint32_t tap_at = 0; int tap_x = 0, tap_y = 0;
    std::vector<Rect> solid;               // the controls: a finger there isn't on the map

    // ---- you
    std::mutex gmx;
    Gps gps = {};
    NmeaLine nline = {};
    int hgps = 0;
    uint32_t fix_seen = 0;
    struct { bool ok = false, fresh = false, first = true; double x = 0, y = 0, sx = 0, sy = 0; float acc = 0, kmh = 0, course = 0, alt = 0; bool has_alt = false; int sats = 0; } me;
    std::vector<uint32_t> crumbs;

    // ---- a place, a trail, a hike
    struct { bool on = false, dropped = false; Place p; } pin;
    std::shared_ptr<Trail> trail;
    bool trail_card = false, trail_show = false;
    Hike hike;
    uint32_t hike_at = 0;

    std::string typed;
    ListState res, tl[2], cl, ab;
    int ttab = 0;
    std::vector<Place> recent;
    std::string note;

    // ---------------------------------------------------------------- starting and stopping
    void opened(const std::string &arg) override
    {
        night_set = cfg::num("maps.look", 0);
        load_recent();
        auto sh = s;
        draw_pid = os::spawn("maps-draw", "maps-draw", 14 * 1024, 0, [sh] { return draw_main(sh); });
        find_pid = os::spawn("maps-find", "maps-find", 14 * 1024, 0, [sh] { return find_main(sh); });
        look_for_cities();
        hgps = c1::gps_open([this](const uint8_t *p, size_t n) {
            std::lock_guard<std::mutex> lk(gmx);
            char l[100];
            for (size_t i = 0; i < n; i++) if (nmea_feed(nline, (char)p[i], l, sizeof l) == 1) nmea_parse(gps, l, os::millis());
        });
        if (!arg.empty()) start_arg = arg;
    }
    std::string start_arg;                 // "maps Piedmont Park" from the terminal
    ~Maps() override
    {
        if (hgps) c1::gps_close(hgps);
        save_view();
        { std::lock_guard<std::mutex> lk(s->mx); s->quit = true; }
        s->find_n++;
        s->cv.notify_all(), s->find_cv.notify_all();
    }
    void ask(std::function<void()> fn) { { std::lock_guard<std::mutex> lk(s->mx); s->todo.push_back(std::move(fn)); } s->find_cv.notify_all(); }
    void look_for_cities()
    {
        auto sh = s;
        ask([sh] { auto v = list_cities(); std::lock_guard<std::mutex> lk(sh->mx); sh->cities = v, sh->cities_known = true, sh->news++; });
    }
    void open_city(const City &c, const View *at = nullptr)
    {
        save_view();
        dir = c.dir, city = c.name, hdr = c.h, miles = c.h.units == 1, ready = true;
        zlow = 9;
        v = {(double)hdr.cx, (double)hdr.cy, (float)hdr.zoom / 256};
        const std::string was = cfg::get(("maps.at." + util::lower(vfs::basename(dir))).c_str());
        double x, y; float z;
        if (sscanf(was.c_str(), "%lf %lf %f", &x, &y, &z) == 3) v = {x, y, z};
        if (at) v = *at;
        fly.on = false, vel_x = vel_y = push_x = push_y = 0;
        clamp(v), tz = v.z;
        pin.on = false;
        if (hike.state != Hike::ON) trail = nullptr, trail_card = false, hike.state = Hike::OFF;
        cfg::set("maps.city", dir);
        title(city);
        auto sh = s;
        const std::string d = dir;
        ask([sh, d] { Trails t; const bool h = t.open(d); std::lock_guard<std::mutex> lk(sh->mx); sh->has_trails = h, sh->near_known[0] = sh->near_known[1] = false, sh->news++; });
        page = MAP;
        ui.dirty = true;
    }
    void save_view()
    {
        if (!ready) return;
        cfg::set(("maps.at." + util::lower(vfs::basename(dir))).c_str(), os::format("%.0f %.0f %.2f", v.x, v.y, tz));
    }
    // the places found lately, kept in the settings: fields parted by a character no name has
    void load_recent()
    {
        std::string a = cfg::get("maps.recent");
        for (size_t i = 0; i < a.size();) {
            const size_t e = std::min(a.find('\x1e', i), a.size());
            std::vector<std::string> q;
            for (size_t j = i; j <= e;) { const size_t k = std::min(a.find('\x1f', j), e); q.push_back(a.substr(j, k - j)); j = k + 1; }
            if (q.size() == 6) { Place p; p.name = q[0], p.detail = q[1], p.kind = (uint8_t)atoi(q[2].c_str()), p.zoom = (uint8_t)atoi(q[3].c_str()), p.x = (uint32_t)strtoul(q[4].c_str(), nullptr, 10), p.y = (uint32_t)strtoul(q[5].c_str(), nullptr, 10); recent.push_back(p); }
            i = e + 1;
        }
    }
    void remember(const Place &p)
    {
        for (size_t i = 0; i < recent.size(); i++) if (recent[i].x == p.x && recent[i].y == p.y) { recent.erase(recent.begin() + (long)i); break; }
        recent.insert(recent.begin(), p);
        if (recent.size() > 8) recent.resize(8);
        std::string a;
        for (auto &q : recent) a += (a.empty() ? "" : "\x1e") + q.name + "\x1f" + q.detail + "\x1f" + std::to_string(q.kind) + "\x1f" + std::to_string(q.zoom) + "\x1f" + std::to_string(q.x) + "\x1f" + std::to_string(q.y);
        cfg::set("maps.recent", a);
    }

    // ---------------------------------------------------------------- moving about
    bool night() const { return night_set ? night_set == 2 : th.dark; }
    float lowest() const   // the whole city just fills the window
    {
        const double a = std::max(ui.w / (double)(hdr.x1 - hdr.x0), ui.h / (double)(hdr.y1 - hdr.y0));
        return std::max((float)(log2(a) + 24), zlow - 1.5f);
    }
    void clamp(View &q) const
    {
        q.z = std::max(lowest(), std::min(19.0f, q.z));
        const double k = scale_of(q.z), hw = ui.w / 2.0 / k, hh = ui.h / 2.0 / k;
        q.x = std::max(hdr.x0 + hw, std::min(hdr.x1 - hw, q.x)), q.y = std::max(hdr.y0 + hh, std::min(hdr.y1 - hh, q.y));
    }
    double wx_at(float sx) const { return v.x + (sx - (float)ui.w / 2) / scale_of(v.z); }
    double wy_at(float sy) const { return v.y + (sy - (float)ui.h / 2) / scale_of(v.z); }
    P on_screen(double x, double y) const { const double k = scale_of(v.z); return {(float)((x - v.x) * k + ui.w / 2.0), (float)((y - v.y) * k + ui.h / 2.0)}; }
    void zoom_to(float z, float sx, float sy)
    {
        if (!ready) return;
        fly.on = false, vel_x = vel_y = 0;
        anchor_sx = sx, anchor_sy = sy, anchor_x = wx_at(sx), anchor_y = wy_at(sy);
        tz = std::max(lowest(), std::min(19.0f, z));
        ui.anim = ui.dirty = true;
    }
    void zoom_by(float d) { zoom_to((d > 0 ? floorf(tz * 2 + 0.01f) : ceilf(tz * 2 - 0.01f)) / 2 + d, (float)ui.w / 2, (float)ui.h / 2); }
    void go(double x, double y, float z)
    {
        fly.from = v, fly.to = {x, y, z}, clamp(fly.to);
        const double k = scale_of(std::min(v.z, fly.to.z));
        const double px = hypot(fly.to.x - v.x, fly.to.y - v.y) * k;
        fly.on = true, fly.t0 = os::millis();
        fly.wait = px > ui.w * 1.2 || fabsf(fly.to.z - v.z) > 2.5f;   // far: it's drawn first, then shown
        vel_x = vel_y = push_x = push_y = 0;
        tz = fly.to.z;
        ui.anim = ui.dirty = true;
    }
    void moved_by_hand() { follow = false, touched_map = true; fly.on = false; }
    bool step(uint32_t now)   // a moment later; true: it's still moving
    {
        const float dt = (float)std::min<uint32_t>(now - step_at, 60);
        step_at = now;
        bool more = false;
        if (fly.on) {
            if (fly.wait) {
                std::lock_guard<std::mutex> lk(s->mx);
                const bool there = s->front >= 0 && s->pic[s->front].dir == dir && fabs(s->pic[s->front].v.x - fly.to.x) * scale_of(fly.to.z) < 2 && fabsf(s->pic[s->front].v.z - fly.to.z) < 0.01f;
                if (!there && now - fly.t0 < 2500) return true;
                v = fly.to, fly.on = false;
                return false;
            }
            const float t = std::min(1.0f, (float)(now - fly.t0) / 420), e = 1 - (1 - t) * (1 - t) * (1 - t);
            v.x = fly.from.x + (fly.to.x - fly.from.x) * e, v.y = fly.from.y + (fly.to.y - fly.from.y) * e, v.z = fly.from.z + (fly.to.z - fly.from.z) * e;
            if (t >= 1) v = fly.to, fly.on = false;
            return true;
        }
        if (fabsf(tz - v.z) > 0.002f && !f.two) {
            v.z += (tz - v.z) * (1 - expf(-dt / 65));
            if (fabsf(tz - v.z) < 0.01f) v.z = tz;
            if (follow && me.ok) v.x = me.sx, v.y = me.sy;
            else { const double k = scale_of(v.z); v.x = anchor_x - (anchor_sx - (float)ui.w / 2) / k, v.y = anchor_y - (anchor_sy - (float)ui.h / 2) / k; }
            more = true;
        }
        const double k = scale_of(v.z);
        if (fabsf(push_x) + fabsf(push_y) > 0.4f) {
            const float a = 1 - expf(-dt / 70), x = push_x * a, y = push_y * a;
            v.x += x / k, v.y += y / k, push_x -= x, push_y -= y, more = true;
        } else push_x = push_y = 0;
        if (vel_x != 0 || vel_y != 0) {
            v.x += vel_x * dt / k, v.y += vel_y * dt / k;
            const float a = expf(-dt / 260);
            vel_x *= a, vel_y *= a;
            if (hypotf(vel_x, vel_y) < 0.02f) vel_x = vel_y = 0;
            more = true;
        }
        if (me.ok) {   // the dot glides from fix to fix
            const float a = 1 - expf(-dt / 260);
            const double dx = me.x - me.sx, dy = me.y - me.sy;
            if (hypot(dx, dy) * k > 400) me.sx = me.x, me.sy = me.y;
            else if (hypot(dx, dy) * k > 0.3) me.sx += dx * a, me.sy += dy * a, more = true;
            if (follow && !f.on) {
                const double fx = me.sx - v.x, fy = me.sy - v.y;
                if (hypot(fx, fy) * k > 0.3) { const float b = 1 - expf(-dt / 120); v.x += fx * b, v.y += fy * b, more = true; }
            }
        }
        clamp(v);
        return more;
    }
    // Asks for a picture when the one there is won't do much longer.
    void order()
    {
        if (!ready || ui.w < 40 || ui.h < 40) return;
        Shared::Want w;
        w.dir = dir, w.night = night(), w.w = ui.w + 2 * MARGIN, w.h = ui.h + 2 * MARGIN;
        w.v = fly.on ? fly.to : v;
        if (!fly.on) {
            const double k = scale_of(v.z);
            if (!f.two) w.v.z = tz;
            if (fabsf(tz - v.z) > 0.002f && !f.two && !(follow && me.ok)) { const double kt = scale_of(tz); w.v.x = anchor_x - (anchor_sx - (float)ui.w / 2) / kt, w.v.y = anchor_y - (anchor_sy - (float)ui.h / 2) / kt; }
            w.v.x += (vel_x * 220 + push_x * 0.8f) / k, w.v.y += (vel_y * 220 + push_y * 0.8f) / k;   // where it will be by then
            clamp(w.v);
        }
        const double k = scale_of(w.v.z), dx = fabs(w.v.x - asked.v.x) * k, dy = fabs(w.v.y - asked.v.y) * k;
        const bool same = w.dir == asked.dir && w.night == asked.night && w.w == asked.w && w.h == asked.h && fabsf(w.v.z - asked.v.z) < (f.two ? 0.35f : 0.004f);
        const bool still = !fly.on && !f.on && vel_x == 0 && vel_y == 0 && push_x == 0 && push_y == 0;
        if (same && std::max(dx, dy) < (still && !follow ? 14 : 30)) return;
        w.n = asked.n + 1, asked = w;
        { std::lock_guard<std::mutex> lk(s->mx); s->want = w; }
        s->cv.notify_all();
    }

    // ---------------------------------------------------------------- once in a while
    int period() override { return 40; }
    bool tick() override
    {
        bool again = false;
        const uint32_t now = os::millis();
        if (const uint32_t n = s->news; n != seen) { seen = n, arrived(); again = true; }
        again |= look_at_gps(now);
        if (hike.state == Hike::ON && now - hike_at > 1000) hike.tick(now), hike_at = now, again = true;
        if (now - saved_at > 30000) saved_at = now, save_view();
        order();
        return again;
    }
    void arrived()   // something came from a helper
    {
        std::vector<City> c;
        bool known;
        {
            std::lock_guard<std::mutex> lk(s->mx);
            known = s->cities_known, c = s->cities, trails_here = s->has_trails;
            if (s->open_dir == dir) { zlow = s->zmin_level; if (s->bad && ready) note = "This map can't be read"; else note.clear(); }
            if (s->trail && s->trail != trail && s->trail->id != NO_TRAIL && trail_show) {
                trail = s->trail, trail_card = true, trail_show = false, pin.on = false;
                hike.state = Hike::OFF;
                fit_trail();
            }
        }
        if (!ready && known && !c.empty()) {
            const std::string last = cfg::get("maps.city");
            size_t i = 0;
            for (size_t j = 0; j < c.size(); j++) if (c[j].dir == last) i = j;
            open_city(c[i]);
            if (!start_arg.empty()) typed = start_arg, start_arg.clear(), page = SEARCH, search();
        }
    }
    bool look_at_gps(uint32_t now)
    {
        Gps g;
        { std::lock_guard<std::mutex> lk(gmx); g = gps; }
        me.sats = g.used;
        const bool fresh = g.have_pos && bus::within(now, g.fix_at, 4000) && (g.quality > 0 || g.rmc_valid);
        bool again = fresh != me.fresh;
        me.fresh = fresh;
        if (!fresh || g.fix_at == fix_seen) return again;
        fix_seen = g.fix_at;
        me.x = x_of(g.lon), me.y = y_of(g.lat), me.acc = std::max(3.0f, g.hdop * 2.5f), me.kmh = g.have_speed ? g.speed_kmh : 0, me.alt = g.alt, me.has_alt = g.have_alt;
        if (me.kmh > 2) me.course = g.course;
        if (!me.ok) me.ok = true, me.sx = me.x, me.sy = me.y;
        const double m = metres(me.y);
        if (crumbs.empty() || hypot(me.x - crumbs[crumbs.size() - 2], me.y - crumbs.back()) * m > std::max(6.0f, me.acc)) {
            if (crumbs.size() > 6000) for (size_t i = 0; i < crumbs.size() / 4; i++) crumbs[i * 2] = crumbs[i * 4], crumbs[i * 2 + 1] = crumbs[i * 4 + 1];   // long ones get coarser
            if (crumbs.size() > 6000) crumbs.resize(crumbs.size() / 4 * 2);
            crumbs.push_back((uint32_t)me.x), crumbs.push_back((uint32_t)me.y);
        }
        if (me.first && ready) {   // the first fix opens the city you're in, unless you're looking at something already
            me.first = false;
            if (!touched_map && !pin.on && !trail_card) {
                auto in = [&](const Header &h) { return me.x > h.x0 && me.x < h.x1 && me.y > h.y0 && me.y < h.y1; };
                if (!in(hdr)) { std::vector<City> c; { std::lock_guard<std::mutex> lk(s->mx); c = s->cities; } for (auto &q : c) if (in(q.h)) { const View at = {me.x, me.y, 15}; open_city(q, &at); break; } }
                if (in(hdr)) follow = true, go(me.x, me.y, std::max(tz, 15.0f));
            }
        }
        if (hike.state == Hike::ON) {
            hike.fix(now, me.x, me.y, me.acc, me.kmh, me.has_alt, me.alt), hike_at = now;
            if (hike.state == Hike::DONE) notify("You did it", trail->name + ", " + far(hike.walked, miles), I_FLAG, "maps", "hike"), page = HIKE;
        } else if (trail && trail_card && hike.state == Hike::OFF && !trail->e.camp() && trail->pt.size() > 3 && me.kmh > 1.5f && me.kmh < 9) {
            const size_t n = trail->pt.size();   // walking up to its start begins the hike (or to the far end: the other way round)
            if (hypot(me.x - trail->pt[0], me.y - trail->pt[1]) * m < 30) start_hike();
            else if (!(trail->e.flags & TF_LOOP) && hypot(me.x - trail->pt[n - 2], me.y - trail->pt[n - 1]) * m < 30) turn_round(), start_hike();
        }
        if (follow || page == HIKE) ui.anim = true;
        if (me.ok && focused() && (follow || page == HIKE)) hold_saver();
        return true;
    }

    // ---------------------------------------------------------------- places, trails, hikes
    void search()
    {
        const std::string q = typed, d = dir;
        const uint32_t n = ++s->find_n;
        const double x = follow && me.ok ? me.x : v.x, y = follow && me.ok ? me.y : v.y;
        auto sh = s;
        ask([sh, q, d, n, x, y] {
            if (sh->find_n != n) return;
            auto r = find_places(d, q, x, y, 24, [&] { return sh->find_n != n; });
            std::lock_guard<std::mutex> lk(sh->mx);
            if (sh->find_n == n) sh->places = r, sh->places_for = q, sh->news++;
        });
    }
    void show(const Place &p)
    {
        remember(p);
        page = MAP, typed.clear();
        if (p.kind == K_TRAIL || p.kind == K_CAMP) { show_trail(NO_TRAIL, &p); }
        pin.on = true, pin.dropped = false, pin.p = p, trail_card = false;
        follow = false, touched_map = true;
        go(p.x, p.y, std::max(12.0f, std::min(17.0f, (float)p.zoom)));
    }
    void show_trail(uint32_t id, const Place *at = nullptr)   // by its number, or the one that starts at a place found
    {
        const std::string d = dir;
        auto sh = s;
        trail_show = true;
        { std::lock_guard<std::mutex> lk(s->mx); s->trail = nullptr; }
        const Place p = at ? *at : Place();
        ask([sh, d, id, p] {
            Trails t;
            auto o = std::make_shared<Trail>();
            if (!t.open(d)) return;
            uint32_t k = id;
            if (k == NO_TRAIL) for (auto &q : t.near(p.x, p.y, p.kind == K_CAMP, 4, [] { return false; })) if (q.name == p.name && q.metres < 60) { k = q.id; break; }
            if (k == NO_TRAIL || !t.read(k, *o, true)) return;
            std::lock_guard<std::mutex> lk(sh->mx);
            sh->trail = o, sh->news++;
        });
    }
    void fit_trail()
    {
        page = MAP, follow = false, touched_map = true;
        if (trail->pt.size() < 4) { go(trail->e.sx, trail->e.sy, 15.5f); return; }
        double x0 = 1e12, y0 = 1e12, x1 = 0, y1 = 0;
        for (size_t i = 0; i < trail->pt.size(); i += 2) x0 = std::min(x0, (double)trail->pt[i]), x1 = std::max(x1, (double)trail->pt[i]), y0 = std::min(y0, (double)trail->pt[i + 1]), y1 = std::max(y1, (double)trail->pt[i + 1]);
        const double k = std::min((ui.w - 90) / std::max(1.0, x1 - x0), (ui.h - 130) / std::max(1.0, y1 - y0));
        const float z = std::min(16.5f, (float)(log2(k) + 24));
        go((x0 + x1) / 2, (y0 + y1) / 2 + 12 / scale_of(z), z);
    }
    void turn_round()
    {
        auto t = std::make_shared<Trail>(*trail);
        const size_t n = t->cum.size();
        const float all = t->total();
        for (size_t i = 0; i < n; i++) t->pt[i * 2] = trail->pt[(n - 1 - i) * 2], t->pt[i * 2 + 1] = trail->pt[(n - 1 - i) * 2 + 1], t->cum[i] = all - trail->cum[n - 1 - i];
        trail = t;
    }
    void start_hike()
    {
        hike.begin(trail.get(), os::millis());
        trail_card = false, page = MAP;
        if (me.ok) follow = true;
        toast("The hike has started", I_TRAIL);
    }
    void near_trails(int camps)
    {
        const std::string d = dir;
        auto sh = s;
        const double x = follow && me.ok ? me.x : v.x, y = follow && me.ok ? me.y : v.y;
        { std::lock_guard<std::mutex> lk(s->mx); s->near_known[camps] = false; }
        tl[camps] = ListState();
        ask([sh, d, camps, x, y] {
            Trails t;
            std::vector<Trail> r;
            if (t.open(d)) r = t.near(x, y, camps, 60, [&] { std::lock_guard<std::mutex> lk(sh->mx); return sh->quit; });
            std::lock_guard<std::mutex> lk(sh->mx);
            sh->near[camps] = r, sh->near_known[camps] = true, sh->news++;
        });
    }
    std::string facts(const Trail &t) const
    {
        if (t.e.camp()) return camp_has(t.has).empty() ? "Campground" : camp_has(t.has);
        return far((float)t.e.len_m, miles) + (t.e.flags & TF_LOOP ? " loop, " : " one way, ") + takes(t.e.est_min) + (*how_hard(t.e.diff) ? std::string(", ") + util::lower(how_hard(t.e.diff)) : "");
    }
    void drop_pin(float sx, float sy)
    {
        Place p;
        p.x = (uint32_t)wx_at(sx), p.y = (uint32_t)wy_at(sy), p.name = "Dropped pin", p.kind = K_PLACE;
        p.detail = os::format("%.5f, %.5f", lat_of(p.y), lon_of(p.x));
        pin.on = true, pin.dropped = true, pin.p = p, trail_card = false;
        c1::tone(1200, 15);
    }
    void locate()
    {
        if (me.ok && me.fresh) {
            touched_map = true;
            if (me.x < hdr.x0 || me.x > hdr.x1 || me.y < hdr.y0 || me.y > hdr.y1) { toast("You're outside this map", I_LOCATE); return; }
            const bool was = follow;
            follow = true;
            go(me.x, me.y, was ? 17 : std::max(tz, 14.5f));   // again: closer
            return;
        }
        const auto g = c1::gps_port();
        toast(!c1::status().online ? "Core 1 isn't answering" : g.locked ? os::format("Looking for satellites (%d so far)", me.sats) : "No GPS module on the Grove port", I_LOCATE);
    }

    // ---------------------------------------------------------------- fingers and keys on the map itself
    bool event(Event &e) override
    {
        if (e.t == Event::USER) { if (e.s == "hike") page = HIKE; else if (!e.s.empty() && ready) typed = e.s, page = SEARCH, search(); return true; }
        if (e.t == Event::BLUR) save_view();
        if (page != MAP || !ready || ui.modal()) return false;
        const uint32_t now = os::millis();
        const double k = scale_of(v.z);
        if (e.t == Event::DOWN) {
            for (auto &r : solid) if (r.has(e.x, e.y)) return false;
            ui.keys = false;
            f = {}, f.on = true, f.x0 = f.x = e.x, f.y0 = f.y = e.y, f.at = f.last = now;
            vel_x = vel_y = push_x = push_y = 0;
            if (!fly.wait) fly.on = false;
            if (fabsf(tz - v.z) > 0.002f && !fly.on) tz = v.z;
            ui.anim = true;
            return true;
        }
        if (!f.on) return false;
        if (e.t == Event::MOVE && e.x2 >= 0) {
            const float d = std::max(12.0f, hypotf((float)(e.x2 - e.x), (float)(e.y2 - e.y))), mx = (float)(e.x + e.x2) / 2, my = (float)(e.y + e.y2) / 2;
            if (!f.two) f.two = f.moved = true, f.d0 = d, f.z0 = v.z, f.wx = wx_at(mx), f.wy = wy_at(my), moved_by_hand();
            v.z = tz = std::max(lowest(), std::min(19.0f, f.z0 + log2f(d / f.d0)));
            const double kk = scale_of(v.z);
            v.x = f.wx - (mx - (float)ui.w / 2) / kk, v.y = f.wy - (my - (float)ui.h / 2) / kk;
            clamp(v);
            f.x = e.x, f.y = e.y, f.last = now, vel_x = vel_y = 0;
            return true;
        }
        if (e.t == Event::MOVE) {
            if (f.two) { f.two = false, f.x = e.x, f.y = e.y, f.last = now; return true; }   // one finger left
            if (!f.moved && abs(e.x - f.x0) < 6 && abs(e.y - f.y0) < 6) return true;
            if (!f.moved) f.moved = true, moved_by_hand();
            const float dt = (float)std::max<uint32_t>(1, now - f.last), dx = (float)(f.x - e.x), dy = (float)(f.y - e.y);
            v.x += dx / k, v.y += dy / k, clamp(v);
            vel_x = vel_x * 0.5f + dx / dt * 0.5f, vel_y = vel_y * 0.5f + dy / dt * 0.5f;
            f.x = e.x, f.y = e.y, f.last = now;
            return true;
        }
        if (e.t == Event::UP) {
            f.on = false;
            step_at = now;
            if (f.moved) {
                if (now - f.last > 70 || f.two || hypotf(vel_x, vel_y) < 0.08f) vel_x = vel_y = 0;
                f.two = false, ui.anim = true;
                return true;
            }
            if (f.held) return true;
            vel_x = vel_y = 0;
            if (now - tap_at < 320 && abs(e.x - tap_x) < 30 && abs(e.y - tap_y) < 30) { tap_at = 0; moved_by_hand(); zoom_to(floorf(tz + 1.01f), (float)e.x, (float)e.y); return true; }
            tap_at = now, tap_x = e.x, tap_y = e.y;
            tap(e.x, e.y);
            return true;
        }
        if (e.t == Event::TICK && !f.moved && !f.held && now - f.at > 520) { f.held = true; drop_pin((float)f.x0, (float)f.y0); return true; }
        return false;
    }
    void tap(int x, int y)
    {
        uint32_t id = NO_TRAIL;
        {
            std::lock_guard<std::mutex> lk(s->mx);
            if (s->front < 0) return;
            const auto &p = s->pic[s->front];
            float best = 20;
            for (auto &m : p.marks) {
                const double kp = scale_of(p.v.z);
                const P q = on_screen(p.v.x + (m.x - p.w / 2.0) / kp, p.v.y + (m.y - p.h / 2.0) / kp);
                const float d = hypotf(q.x - (float)x, q.y - (float)y);
                if (d < best) best = d, id = m.id;
            }
        }
        if (id != NO_TRAIL && hike.state != Hike::ON) show_trail(id);
        else if (pin.on && pin.dropped) pin.on = false;
    }
    void map_keys()
    {
        if (ui.ev.t != Event::KEY) return;
        const Key q = ui.ev.key;
        if (q.mods & (M_CTRL | M_ALT | M_OPT)) return;
        const float step = q.mods & M_SHIFT ? 90 : q.repeat ? 26 : 44;
        const uint16_t c = q.nav ? q.nav : q.code;
        const auto used = [&] { ui.ev.t = Event::NONE; ui.dirty = true; };
        if (c == K_LEFT || c == K_RIGHT || c == K_UP || c == K_DOWN) {
            moved_by_hand();
            push_x += c == K_LEFT ? -step : c == K_RIGHT ? step : 0, push_y += c == K_UP ? -step : c == K_DOWN ? step : 0;
            push_x = std::max(-160.0f, std::min(160.0f, push_x)), push_y = std::max(-160.0f, std::min(160.0f, push_y));
            ui.anim = true, used();
        } else if (q.code == '=') zoom_by(q.repeat ? 0.5f : 1), used();
        else if (q.code == '-') zoom_by(q.repeat ? -0.5f : -1), used();
        else if (q.code == ' ') locate(), used();
        else if (q.code == '\\') toggle_night(), used();
        else if (q.code == '[') open_trails(), used();
        else if (q.code == K_TAB) page = CITIES, look_for_cities(), ui.focus("cities"), used();
        else if (q.code == K_BKSP && (pin.on || trail_card || (trail && hike.state != Hike::ON))) { pin.on = false, trail_card = false; if (hike.state != Hike::ON) trail = nullptr, hike.state = Hike::OFF; used(); }
        else if (c == K_ESC) { if (pin.on || trail_card) pin.on = false, trail_card = false; used(); }
        else if (q.code == K_ENTER) { if (hike.state != Hike::OFF) page = HIKE; else if (trail_card) page = ABOUT, ab = ListState(); else if (pin.on) go(pin.p.x, pin.p.y, std::max(tz, 15.0f)); else open_search(""); used(); }
        else if (q.ch && isalnum((uint8_t)q.ch)) open_search(std::string(1, q.ch)), used();
    }
    void toggle_night() { night_set = night() ? 1 : 2; cfg::set("maps.look", night_set); ui.dirty = true; }
    void open_search(const std::string &t) { page = SEARCH, typed = t, res = ListState(); ui.focus("q"); if (!t.empty()) search(); ui.dirty = true; }
    void open_trails()
    {
        if (!trails_here) { toast("This map has no trails in it", I_TRAIL); return; }
        page = TRAILS, near_trails(0), near_trails(1);
        ui.focus("trails");
    }

    // ---------------------------------------------------------------- drawing
    void draw_map(Gfx &g)
    {
        std::lock_guard<std::mutex> lk(s->mx);
        const Color land = look(night()).land;
        if (s->front < 0 || s->pic[s->front].dir != dir) { g.fill(land); return; }
        const auto &p = s->pic[s->front];
        const double kp = scale_of(p.v.z);
        const float sc = exp2f(v.z - p.v.z);
        const double u0 = (v.x - p.v.x) * kp + p.w / 2.0 - ui.w / 2.0 / sc, w0 = (v.y - p.v.y) * kp + p.h / 2.0 - ui.h / 2.0 / sc;
        if (fabsf(sc - 1) < 0.0015f) {
            const int ox = (int)lround(u0), oy = (int)lround(w0), x0 = std::max(0, -ox), x1 = std::min(ui.w, p.w - ox);
            for (int y = 0; y < ui.h; y++) {
                Color *o = g.px + y * g.stride;
                const int sy = y + oy;
                if (sy < 0 || sy >= p.h || x1 <= x0) { std::fill(o, o + ui.w, land); continue; }
                if (x0) std::fill(o, o + x0, land);
                memcpy(o + x0, p.px + sy * p.w + x0 + ox, (size_t)(x1 - x0) * 2);
                if (x1 < ui.w) std::fill(o + x1, o + ui.w, land);
            }
            return;
        }
        if (fabs(u0) > 30000 || fabs(w0) > 30000 || sc < 0.02f) { g.fill(land); return; }
        const int32_t du = (int32_t)(65536 / sc);
        for (int y = 0; y < ui.h; y++) {   // on its way to another zoom: stretched until the new one's drawn
            Color *o = g.px + y * g.stride;
            const int sy = (int)floor(w0 + (y + 0.5) / sc);
            if (sy < 0 || sy >= p.h) { std::fill(o, o + ui.w, land); continue; }
            const Color *row = p.px + sy * p.w;
            int64_t u = (int64_t)(u0 * 65536) + du / 2;
            for (int x = 0; x < ui.w; x++, u += du) { const int i = (int)(u >> 16); o[x] = i >= 0 && i < p.w ? row[i] : land; }
        }
    }
    void draw_line(Canvas &c, const std::vector<uint32_t> &pt, size_t from, size_t to, float w, Color k)
    {
        const uint32_t x0 = (uint32_t)v.x, y0 = (uint32_t)v.y;   // doubles are slow here, and there are thousands of points
        const float k1 = (float)scale_of(v.z);
        P a = {};
        for (size_t i = from; i < to; i++) {
            const P b = {(float)(int32_t)(pt[i * 2] - x0) * k1 + (float)ui.w / 2, (float)(int32_t)(pt[i * 2 + 1] - y0) * k1 + (float)ui.h / 2};
            if (i > from) stroke(c, a, b, w, k);
            a = b;
        }
    }
    void draw_over(Gfx &g)
    {
        Canvas c;
        c.px = g.px, c.w = g.w, c.h = g.h, c.whole();
        if (trail && trail->pt.size() > 3) {
            const size_t n = trail->pt.size() / 2;
            draw_line(c, trail->pt, 0, n, 7, night() ? hex(0x10141F) : (Color)0xFFFF);
            draw_line(c, trail->pt, 0, n, 4, hex(0xFF8A2B));
            if (hike.state != Hike::OFF && hike.seg < (int)n) {
                draw_line(c, trail->pt, 0, (size_t)hike.seg + 1, 4, hex(0x4F9BFF));
                const P a = on_screen(trail->pt[(size_t)hike.seg * 2], trail->pt[(size_t)hike.seg * 2 + 1]);
                if ((size_t)hike.seg + 1 < n) { const P b = on_screen(trail->pt[(size_t)hike.seg * 2 + 2], trail->pt[(size_t)hike.seg * 2 + 3]); stroke(c, a, {a.x + (b.x - a.x) * hike.frac, a.y + (b.y - a.y) * hike.frac}, 4, hex(0x4F9BFF)); }
            }
            const P a = on_screen(trail->pt[0], trail->pt[1]), b = on_screen(trail->pt[n * 2 - 2], trail->pt[n * 2 - 1]);
            if (!(trail->e.flags & TF_LOOP)) disc(c, b.x, b.y, 6.5f, 0xFFFF), disc(c, b.x, b.y, 4.6f, hex(0xFF5A5A));
            disc(c, a.x, a.y, 6.5f, 0xFFFF), disc(c, a.x, a.y, 4.6f, hex(0x2FB566));
        }
        if (crumbs.size() > 3) draw_line(c, crumbs, 0, crumbs.size() / 2, 2.6f, mix(hex(0x4F9BFF), look(night()).land, 8));
        if (pin.on) {
            const P q = on_screen(pin.p.x, pin.p.y);
            const Color red = hex(0xFF4B4B), rim = 0xFFFF;
            if (q.x > -20 && q.y > -10 && q.x < (float)g.w + 20 && q.y < (float)g.h + 40) {
                for (int i = 0; i < 2; i++) { const Color k = i ? red : rim; const float o = i ? 0 : 1.8f; disc(c, q.x, q.y - 19, 8.4f + o, k); g.tri(q.x - 6.6f - o, q.y - 15, q.x + 6.6f + o, q.y - 15, q.x, q.y + o * 1.2f, k); }
                disc(c, q.x, q.y - 19, 3.2f, 0xFFFF);
            }
        }
        if (me.ok) {
            const P q = on_screen(me.sx, me.sy);
            const Color blue = me.fresh ? hex(0x2F7DFF) : hex(0x8A93A6);
            const float r = (float)(me.acc / metres(me.sy) * scale_of(v.z));
            if (r > 12 && r < 300) for (int y = std::max(0, (int)(q.y - r)); y < std::min(g.h, (int)(q.y + r) + 1); y++) { const float d = (float)y + 0.5f - q.y, w = r * r - d * d; if (w > 0) { const int a = (int)(q.x - sqrtf(w)); g.tint({a, y, (int)(2 * sqrtf(w)), 1}, blue, 5); } }
            if (me.fresh && me.kmh > 2) {   // the way you're going
                const float a = me.course * (float)PI / 180;
                auto at = [&](float d, float t) { return P{q.x + d * sinf(a + t), q.y - d * cosf(a + t)}; };
                const P tip = at(19, 0), l = at(10, -0.62f), rr = at(10, 0.62f);
                g.tri(tip.x, tip.y, l.x, l.y, rr.x, rr.y, blue);
            }
            disc(c, q.x, q.y + 1, 9.5f, mix(look(night()).land, 0, 10)), disc(c, q.x, q.y, 9, 0xFFFF), disc(c, q.x, q.y, 6.4f, blue);
        }
    }
    void scale_bar(Gfx &g, int x, int y)
    {
        const double mpp = metres(v.y) / scale_of(v.z);
        static const double M[] = {10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000};
        static const double I[] = {15.24, 30.48, 60.96, 152.4, 304.8, 804.672, 1609.344, 3218.688, 8046.72, 16093.44, 32186.88, 80467.2};
        static const char *const IN[] = {"50 ft", "100 ft", "200 ft", "500 ft", "1000 ft", "0.5 mi", "1 mi", "2 mi", "5 mi", "10 mi", "20 mi", "50 mi"};
        double best = 0;
        std::string t;
        if (miles) { for (int i = 0; i < 12; i++) if (I[i] / mpp <= 74) best = I[i], t = IN[i]; }
        else for (double m : M) if (m / mpp <= 74) best = m, t = m < 1000 ? os::format("%d m", (int)m) : os::format("%d km", (int)(m / 1000));
        if (best <= 0) return;
        const Look l = look(night());
        const int w = (int)(best / mpp + 0.5);
        for (int i = 0; i < 2; i++) {
            const int o = i ? 0 : 1;
            const Color k = i ? l.text : l.glow;
            g.fill({x - o, y - 2 - o, w + 2 * o, 2 + 2 * o}, k), g.fill({x - o, y - 6 - o, 2 + 2 * o, 6 + 2 * o}, k), g.fill({x + w - 2 - o, y - 6 - o, 2 + 2 * o, 6 + 2 * o}, k);
        }
        halo(g, x + 5, y - 17, t, F10, l.text, l.glow);
    }
    static void halo(Gfx &g, int x, int y, const std::string &t, const Font &f, Color ink, Color glow)
    {
        for (int d = 0; d < 4; d++) g.text(x + (d == 0) - (d == 1), y + (d == 2) - (d == 3), t, f, glow);
        g.text(x, y, t, f, ink);
    }

    // ---------------------------------------------------------------- the controls over the map
    Theme mt = {};                         // the controls wear the map's day or night, a little lifted off it
    void slab(Rect r, int rad = 10)
    {
        solid.push_back(r);
        if (!ui.drawing) return;
        ui.g.shadow(r, rad, 5);
        ui.g.round(r, rad, mt.line);
        ui.g.round(r.in(1), rad - 1, mt.panel);
    }
    bool knob(Rect r, Icon i, const char *id, bool on = false)
    {
        slab(r);
        const auto h = ui.hit(ui.id(id), r, false);
        if (ui.drawing) {
            if (on) ui.g.round_grad(r, 10, 0x6FA8FF, 0x3563E8); else if (h.down) ui.g.round(r, 10, mt.press);
            ui.g.icon_in(r, i, on ? (Color)0xFFFF : mt.text);
        }
        return h.click;
    }
    void view() override
    {
        const uint32_t now = os::millis();
        if (page != MAP) { pages(); return; }
        if (!ready) { nothing(); return; }
        if (!ui.drawing) map_keys();
        if (page != MAP) return;
        if (ui.drawing) {
            if (step(now)) ui.anim = true;
            if (f.on) ui.anim = true;
            order();
            draw_map(ui.g), draw_over(ui.g);
        }
        solid.clear();
        mt = theme_as(night());
        if (mt.dark) mt.panel = hex(0x202A43), mt.press = hex(0x3A4667), mt.line = hex(0x39456A); else mt.line = hex(0xD3D8E6);
        const bool wide = ui.w > 220;
        const int card = hike.state != Hike::OFF ? 0 : trail_card || pin.on ? 58 : 0;
        // ---- the top: search, or the hike
        const Rect top = {8, 8, ui.w - 16 - (wide ? 40 : 0), 32};
        if (hike.state != Hike::OFF && trail) { if (hike_bar({8, 6, ui.w - 16, 46})) { page = HIKE; return; } }
        else {
            slab(top);
            const auto h = ui.hit(ui.id("find"), top, false);
            if (ui.drawing) {
                if (h.down) ui.g.round(top, 10, mt.press);
                ui.g.icon(top.x + 9, top.y + 8, I_SEARCH, mt.accent);
                ui.g.text_in({top.x + 33, top.y, top.w - 40, top.h}, "Search " + city, F12, mt.dim);
            }
            if (h.click) { open_search(""); return; }
            if (wide && knob({ui.w - 40, 8, 32, 32}, I_MENU, "menu"))
                ui.open_menu("m", city, {"Cities", "Trails and camping", night() ? "Day map" : "Night map", "Clear the map"}, {I_GLOBE, I_TRAIL, night() ? I_SUN : I_MOON, I_CLOSE});
        }
        int pick;
        if (ui.picked("m", &pick)) {
            if (pick == 0) { page = CITIES, look_for_cities(), ui.focus("cities"); return; }
            if (pick == 1) { open_trails(); return; }
            if (pick == 2) toggle_night();
            if (pick == 3) pin.on = false, trail_card = false, trail = nullptr, crumbs.clear(), hike.state = Hike::OFF;
        }
        // ---- the right: closer, farther, where I am
        const int low = ui.h - (card ? card + 14 : 22);
        if (wide) {
            const int n = card ? 30 : 34, x = ui.w - 8 - n, y = low - 3 * n - 4;
            if (knob({x, y, n, n}, I_PLUS, "in")) moved_by_hand(), zoom_by(1);
            if (knob({x, y + n + 2, n, n}, I_MINUS, "out")) moved_by_hand(), zoom_by(-1);
            if (knob({x, y + 2 * n + 4, n, n}, I_LOCATE, "me", follow)) locate();
        }
        if (ui.drawing) {
            scale_bar(ui.g, 10, ui.h - (card ? card + 14 : 7));
            const std::string cr = "\xC2\xA9 OpenStreetMap";
            const Look l = look(night());
            const Rect q = {ui.w - text_w(cr, F10) - (card && wide ? 45 : 5), ui.h - (card ? card + 10 : 0) - 15, text_w(cr, F10), 14};
            ui.g.round({q.x - 4, q.y, q.w + 7, 14}, 4, l.land, 24);   // names of the map run under it
            halo(ui.g, q.x, q.y, cr, F10, mix(l.text, l.land, 10), l.glow);
            if (!note.empty()) ui.g.text_in({0, ui.h / 2 - 10, ui.w, 20}, note, F12B, l.text, CENTER);
        }
        // ---- the bottom: a place or a trail
        if (!card) return;
        const Rect b = {6, ui.h - card - 6, ui.w - 12, card};
        slab(b, 12);
        const auto hb = ui.hit(ui.id("card"), b, false);
        Rect in = b.in(9, 0);
        const Rect x = in.right(30);
        const bool close = ui.hit(ui.id("x"), {x.x, b.y, 39, b.h}, false).click;
        if (close) { pin.on = false, trail_card = false, trail = nullptr; return; }
        if (trail_card && trail) {
            const bool camp = trail->e.camp();
            const Rect go_r = wide && !camp ? Rect{in.r() - 62, b.y + 12, 58, 34} : Rect{};
            if (go_r.w) {
                const auto h = ui.hit(ui.id("hike"), go_r, false);
                if (ui.drawing) { ui.g.round_grad(go_r, 9, h.down ? 0x2A8C4C : 0x4BD67E, h.down ? 0x1D6E3A : 0x23A55A); ui.g.text_in(go_r, "Hike", F12B, 0xFFFF, CENTER); }
                if (h.click) { start_hike(); return; }
            }
            if (hb.click) { page = ABOUT, ab = ListState(); return; }
            if (!ui.drawing) return;
            ui.g.tile({in.x, b.y + 13, 32, 32}, camp ? I_TENT : I_TRAIL, camp ? 0xF07A34 : 0x2FA85C);
            const int tw = in.w - 40 - (go_r.w ? 66 : 0);
            ui.g.text(in.x + 41, b.y + 6, trail->name, F12B, mt.text, tw);
            ui.g.text(in.x + 41, b.y + 23, facts(*trail), F10, mt.dim, tw);
            ui.g.text(in.x + 41, b.y + 37, trail->detail, F10, mt.faint, tw);
        } else {
            if (hb.click) go(pin.p.x, pin.p.y, std::max(tz, 15.5f));
            if (!ui.drawing) return;
            const KindLook k = pin.dropped ? KindLook{I_FLAG, 0xFF4B4B, ""} : kind_look(pin.p.kind);
            ui.g.tile({in.x, b.y + 13, 32, 32}, k.icon, k.color);
            ui.g.text(in.x + 41, b.y + 6, pin.p.name, F12B, mt.text, in.w - 44);
            ui.g.text(in.x + 41, b.y + 23, pin.p.detail.empty() ? k.name : pin.p.detail, F10, mt.dim, in.w - 44);
            const double fx = me.ok ? me.x : v.x, fy = me.ok ? me.y : v.y, dx = pin.p.x - fx, dy = pin.p.y - fy;
            const float m = (float)(hypot(dx, dy) * metres(fy));
            ui.g.text(in.x + 41, b.y + 37, me.ok ? far(m, miles) + " " + toward(dx, dy) + " of you" : m < 30 ? os::format("%.5f, %.5f", lat_of(pin.p.y), lon_of(pin.p.x)) : far(m, miles) + " " + toward(dx, dy) + " of here", F10, mt.accent, in.w - 44);
        }
        if (ui.drawing) ui.g.icon(x.x + 9, b.y + 21, I_CLOSE, mt.dim);
    }
    bool hike_bar(Rect r)
    {
        slab(r, 12);
        const auto h = ui.hit(ui.id("hikebar"), r, false);
        if (ui.drawing) {
            const bool done = hike.state == Hike::DONE;
            ui.g.tile({r.x + 7, r.y + 7, 32, 32}, done ? I_FLAG : I_TRAIL, done ? 0xFFB02E : 0x2FA85C);
            const std::string a = done ? (hike.whole ? "You did it" : "The hike is over") : hike.lost ? (hike.reached ? "Off the trail" : "On the way to it") : far(hike.left(), miles) + " to go";
            ui.g.text(r.x + 48, r.y + 5, a, F12B, hike.lost && hike.reached ? mt.warn : mt.text, r.w - 130);
            ui.g.text_in({r.x + 48, r.y + 5, r.w - 58, 16}, done ? far(hike.walked, miles) : hike.lost ? far(hike.off, miles) + " away" : "about " + takes(std::max<uint32_t>(1, hike.left_s() / 60)), F10, mt.dim, RIGHT);
            const float p = trail && trail->total() > 0 ? std::min(1.0f, hike.along / trail->total()) : 0;
            const Rect bar = {r.x + 48, r.y + 28, r.w - 60, 7};
            ui.g.round(bar, 3, mt.press);
            ui.g.round_grad({bar.x, bar.y, std::max(7, (int)((float)bar.w * (done ? 1 : p))), bar.h}, 3, 0x6FA8FF, 0x3563E8);
        }
        return h.click;
    }
    void nothing()
    {
        bool known;
        { std::lock_guard<std::mutex> lk(s->mx); known = s->cities_known; }
        if (ui.button({ui.w / 2 - 60, ui.h - 46, 120, 34}, "Look again", I_REFRESH)) { { std::lock_guard<std::mutex> lk(s->mx); s->cities_known = false; } look_for_cities(); }
        if (!ui.drawing) return;
        ui.g.tile({ui.w / 2 - 22, 22, 44, 44}, I_MAP, 0xFF8A3C);
        ui.g.text_in({0, 74, ui.w, 22}, known ? "No maps on the card" : "Looking on the card", F16, th.text, CENTER);
        if (known) ui.g.wrap({24, 102, ui.w - 48, 60}, "Cities live in the card's maps folder, one folder each. tools/mkmap.py in microDeck's Maps app makes them on a PC, from OpenStreetMap.", F12, th.dim);
    }

    // ---------------------------------------------------------------- the pages
    bool head(Rect &r, const char *t)   // true: back to the map
    {
        Rect b = r.top(34);
        if (ui.drawing) { ui.g.fill(b, th.panel); ui.g.hline(0, b.b() - 1, ui.w, th.line); ui.g.text_in({44, b.y, ui.w - 60, b.h}, t, F12B, th.text); }
        return ui.icon_button(b.left(38), I_LEFT, "back") || ui.back();
    }
    void pages()
    {
        Rect r = ui.body();
        if (page == SEARCH) { page_search(r); return; }
        if (page == HIKE) { page_hike(r); return; }
        if (page == ABOUT) { page_about(r); return; }
        if (head(r, page == TRAILS ? "Trails and camping" : "Cities")) { page = MAP; return; }
        if (page == CITIES) {
            std::vector<City> c;
            { std::lock_guard<std::mutex> lk(s->mx); c = s->cities; }
            ui.first("cities");
            const int hit = ui.list("cities", r, (int)c.size(), 42, cl, [&](int i, Rect q, bool sel) {
                const City &k = c[(size_t)i];
                ui.row(q, sel, I_MAP, k.name, k.region.empty() ? os::human(k.size) : k.region + ", " + os::human(k.size), k.dir == dir ? "Open" : "", 0, 0xFF8A3C);
            });
            if (hit >= 0) { if (c[(size_t)hit].dir == dir) page = MAP; else follow = false, open_city(c[(size_t)hit]); }
            return;
        }
        ui.first("trails");
        ui.tabs(r.top(28), {"Trails", "Camping"}, &ttab);
        std::vector<Trail> t;
        bool known;
        { std::lock_guard<std::mutex> lk(s->mx); t = s->near[ttab], known = s->near_known[ttab]; }
        const int hit = ui.list("trails", r, (int)t.size(), 42, tl[ttab], [&](int i, Rect q, bool sel) {
            const Trail &k = t[(size_t)i];
            ui.row(q, sel, k.e.camp() ? I_TENT : I_TRAIL, k.name, facts(k), far(k.metres, miles), 0, k.e.camp() ? 0xF07A34 : 0x2FA85C);
        });
        if (t.empty() && ui.drawing) ui.g.text_in({0, r.y + 40, ui.w, 20}, !known ? "Looking" : ttab ? "No campgrounds on this map" : "No trails on this map", F12, th.dim, CENTER);
        if (hit >= 0) { if (hike.state == Hike::ON) toast("End the hike first", I_TRAIL); else show_trail(t[(size_t)hit].id); page = MAP; }
    }
    void page_search(Rect r)
    {
        Rect b = r.top(38);
        if (ui.drawing) { ui.g.fill(b, th.panel); ui.g.hline(0, b.b() - 1, ui.w, th.line); }
        ui.first("q");
        if (ui.icon_button(b.left(38), I_LEFT, "back") || ui.key(K_ESC) || (typed.empty() && ui.key(K_BKSP))) { page = MAP; s->find_n++; return; }
        if (!typed.empty() && ui.icon_button({b.r() - 34, b.y + 3, 30, 32}, I_CLOSE, "clear")) typed.clear(), ui.focus("q");
        if (ui.field({b.x, b.y + 4, b.w - (typed.empty() ? 8 : 38), 30}, "q", &typed, ("Search " + city).c_str())) { res = ListState(); if (!typed.empty()) search(); }
        const bool enter = ui.submitted;
        std::vector<Place> p;
        bool fresh;
        { std::lock_guard<std::mutex> lk(s->mx); fresh = s->places_for == typed; if (!typed.empty()) p = s->places; }
        if (typed.empty()) {
            p = recent, fresh = true;
            if (!p.empty()) { const Rect t = r.top(20); if (ui.drawing) ui.g.text_in(t.in(14, 0), "Lately", F10, th.dim); }
        }
        const int hit = ui.list("found", r, (int)p.size(), 40, res, [&](int i, Rect q, bool sel) {
            const Place &k = p[(size_t)i];
            const KindLook l = kind_look(k.kind);
            ui.row(q, sel, l.icon, k.name, k.detail.empty() ? l.name : k.detail, k.metres > 0 && !typed.empty() ? far(k.metres, miles) : "", 0, l.color);
        });
        if (p.empty() && ui.drawing) ui.g.text_in({0, r.y + 34, ui.w, 20}, typed.empty() ? "A street, a place, a park, a trail" : fresh ? "Nothing here is called that" : "Looking", F12, th.dim, CENTER);
        if (hit >= 0) show(p[(size_t)hit]);
        else if (enter && fresh && !p.empty()) show(p[0]);
    }
    void page_about(Rect r)
    {
        if (!trail) { page = MAP; return; }
        if (head(r, trail->name.c_str())) { page = MAP; return; }
        const bool camp = trail->e.camp();
        Rect foot = r.bottom(44);
        ui.first(camp ? "back" : "Start the hike");
        if (!camp && ui.button(Rect{foot.x + 8, foot.y + 5, foot.w - 16, 34}, "Start the hike", I_TRAIL, true)) { start_hike(); return; }
        if (camp) r.h += 44;
        std::vector<std::pair<const char *, std::string>> v;
        if (!camp) {
            v.push_back({"Length", far((float)trail->e.len_m, miles) + (trail->e.flags & TF_LOOP ? ", a loop" : ", one way")});
            v.push_back({"Takes about", takes(trail->e.est_min)});
            if (*how_hard(trail->e.diff)) v.push_back({"How hard", how_hard(trail->e.diff)});
            if (trail->surface) v.push_back({"Underfoot", trail->surface == 1 ? "Paved" : "Dirt and gravel"});
        } else if (trail->has) v.push_back({"Has", camp_has(trail->has)});
        if (trail->dogs) v.push_back({"Dogs", trail->dogs == 1 ? "Welcome" : "Not allowed"});
        if (!trail->detail.empty()) v.push_back({"Where", trail->detail});
        if (me.ok) v.push_back({"From you", far((float)(hypot(trail->e.sx - me.x, trail->e.sy - me.y) * metres(me.y)), miles) + " " + toward((double)trail->e.sx - me.x, (double)trail->e.sy - me.y)});
        const int text_h = trail->about.empty() ? 0 : ui.g.wrap({14, 0, ui.w - 28, 2000}, trail->about, F12, th.text, false) + 12, all = (int)v.size() * 24 + text_h + 14;
        if (ui.key(K_DOWN)) ab.off += 50;
        if (ui.key(K_UP)) ab.off -= 50;
        ui.wheel(ab, r, all);
        if (!ui.drawing) return;
        ui.g.clip = r;
        int y = r.y + 7 - (int)ab.off;
        for (auto &q : v) { ui.g.text_in({14, y, 90, 24}, q.first, F12, th.dim); ui.g.text_in({106, y, ui.w - 118, 24}, q.second, F12, th.text); y += 24; }
        if (text_h) ui.g.wrap({14, y + 4, ui.w - 28, 2000}, trail->about, F12, th.text);
        ui.scrollbar(r, ab.off, all);
        ui.g.clip = ui.body();
    }
    void page_hike(Rect r)
    {
        if (!trail || hike.state == Hike::OFF) { page = MAP; return; }
        const bool done = hike.state == Hike::DONE;
        if (head(r, done ? hike.whole ? "You did it" : "The hike is over" : trail->name.c_str())) { page = MAP; if (done) hike.state = Hike::OFF; return; }
        Rect foot = r.bottom(44);
        ui.first(done ? "Put it away" : "back");   // Enter goes back and forth between this and the map
        if (ui.button(Rect{foot.x + 8, foot.y + 5, foot.w - 16, 34}, done ? "Put it away" : "End the hike", done ? I_CHECK : I_STOP, done)) {
            if (done) { hike.state = Hike::OFF, page = MAP; trail = nullptr; return; }
            ui.ask("end", "End this hike?", far(hike.walked, miles) + " so far.", "End it", true);
        }
        if (ui.agreed("end")) { hike.state = Hike::DONE; return; }
        if (!ui.drawing) return;
        const std::string h = hike.alt != 0 ? miles ? os::format("%d ft", (int)(hike.alt * 3.28084f)) : os::format("%d m", (int)hike.alt) : "-";
        const std::string up = miles ? os::format("%d ft", (int)(hike.up * 3.28084f)) : os::format("%d m", (int)hike.up);
        auto fast = [&](float k) { return miles ? os::format("%.1f mph", k / 1.609344f) : os::format("%.1f km/h", k); };
        const std::pair<const char *, std::string> v[] = {{"Walked", far(hike.walked, miles)}, {done ? "Trail" : "To go", far(done ? trail->total() : hike.left(), miles)}, {"Time", clock_of(hike.ms / 1000)}, {"Moving", clock_of(hike.moving_ms / 1000)},
                                                          {done ? "Average" : "Speed", fast(done ? hike.pace() : hike.speed)}, {"Fastest", fast(hike.fastest)}, {"Height", h}, {"Climbed", up}};
        const int cw = (ui.w - 24) / 4, ch = (r.h - 14) / 2;
        for (int i = 0; i < 8; i++) {
            const Rect c = Rect{12 + i % 4 * cw, r.y + 6 + i / 4 * ch, cw, ch}.in(3);
            ui.g.round(c, 9, th.card);
            ui.g.text_in({c.x, c.y + 8, c.w, 14}, v[i].first, F10, th.dim, CENTER);
            ui.g.text_in({c.x, c.y + 24, c.w, 22}, v[i].second, F12B, i < 2 ? th.accent : th.text, CENTER);
        }
    }

    // ---------------------------------------------------------------- Core 1: the overview, where the middle is, you
    uint32_t low_at = 0;
    std::vector<Color> low_was;
    bool lower(Gfx &g) override
    {
        if (page != MAP || !ready) return false;
        const uint32_t now = os::millis();
        if (ui.anim && now - low_at < 140 && low_was.size() == (size_t)(LW * LH)) { memcpy(g.px, low_was.data(), LW * LH * 2); return true; }
        low_at = now;
        g.fill(th.bg);
        std::string street, area;
        const Rect m = {6, 6, MW, MH};
        {
            std::lock_guard<std::mutex> lk(s->mx);
            if (v.z >= 12) street = s->street, area = s->area;   // farther out it's the whole city
            g.round(m, 8, th.card);
            if (s->mini_ok && s->mini) {
                std::vector<Color> pic(s->mini, s->mini + MW * MH);
                const double k = scale_of(s->mini_v.z);
                Canvas c;
                c.px = pic.data(), c.w = MW, c.h = MH, c.whole();
                auto at = [&](double x, double y) { return P{(float)((x - s->mini_v.x) * k) + MW / 2, (float)((y - s->mini_v.y) * k) + MH / 2}; };
                const double kv = scale_of(v.z);
                const P a = at(v.x - ui.w / 2.0 / kv, v.y - ui.h / 2.0 / kv), b = at(v.x + ui.w / 2.0 / kv, v.y + ui.h / 2.0 / kv);
                const Color blue = hex(0x4F9BFF);
                stroke(c, a, {b.x, a.y}, 1.6f, blue), stroke(c, {b.x, a.y}, b, 1.6f, blue), stroke(c, b, {a.x, b.y}, 1.6f, blue), stroke(c, {a.x, b.y}, a, 1.6f, blue);
                if (pin.on) { const P q = at(pin.p.x, pin.p.y); disc(c, q.x, q.y, 4, 0xFFFF), disc(c, q.x, q.y, 2.8f, hex(0xFF4B4B)); }
                if (me.ok) { const P q = at(me.sx, me.sy); disc(c, q.x, q.y, 4.2f, 0xFFFF), disc(c, q.x, q.y, 3, blue); }
                std::vector<Color> all((size_t)(LW * LH));   // rounded: laid in through a picture the size of the screen
                for (int y = 0; y < MH; y++) memcpy(&all[(size_t)((m.y + y) * LW + m.x)], &pic[(size_t)(y * MW)], MW * 2);
                g.round_blit(m, 8, all.data(), LW);
            }
        }
        const int x = m.r() + 10, w = LW - x - 6;
        g.text(x, 6, street.empty() ? area.empty() ? city : area : street, F12B, th.text, w);
        g.text(x, 24, street.empty() || area.empty() ? city : area, F10, th.dim, w);
        const double la = lat_of(v.y), lo = lon_of(v.x);
        g.text(x, 42, os::format("%.4f %c", fabs(la), la < 0 ? 'S' : 'N'), F10, th.faint, w);
        g.text(x, 56, os::format("%.4f %c", fabs(lo), lo < 0 ? 'W' : 'E'), F10, th.faint, w);
        const auto port = c1::gps_port();
        g.icon(x - 1, 75, I_LOCATE, me.fresh ? hex(0x4F9BFF) : th.faint);
        const std::string me1 = me.fresh ? me.kmh > 2 ? (miles ? os::format("%.0f mph", me.kmh / 1.609344f) : os::format("%.0f km/h", me.kmh)) : "Good to " + far(me.acc, miles) : port.locked ? os::format("%d satellites", me.sats) : "No GPS";
        g.text(x + 20, 76, me1, F10, me.fresh ? th.text : th.dim, w - 20);
        const std::pair<const char *, const char *> K[] = {{"= -", "Zoom"}, {"a-z", "Search"}, {"Space", "Me"}, {"[", "Trails"}, {"Tab", "Cities"}, {"\\", night() ? "Day" : "Night"}};
        for (int i = 0; i < 6; i++) {
            const int kx = 6 + i % 3 * 78, ky = 100 + i / 3 * 17, kw = text_w(K[i].first, F10) + 8;
            g.round({kx, ky, kw, 14}, 4, th.card);
            g.text_in({kx, ky, kw, 14}, K[i].first, F10, th.accent, CENTER);
            g.text(kx + kw + 4, ky, K[i].second, F10, th.dim, 76 - kw - 4);
        }
        low_was.assign(g.px, g.px + LW * LH);
        return true;
    }
    std::vector<Hint> hints() override
    {
        if (page == SEARCH) return {{"letters", "What you're looking for"}, {"Enter", "Go to the first"}, {"Fn arrows", "Choose another"}, {"Fn Esc", "Back to the map"}};
        if (page == TRAILS) return {{"arrows", "Choose"}, {"Enter", "Show it"}, {"Alt 1 2", "Trails, camping"}, {"Del", "Back to the map"}};
        if (page == ABOUT || page == HIKE) return {{"arrows", "Move"}, {"Enter", "Choose"}, {"Del", "Back to the map"}};
        return {{"arrows", "Choose"}, {"Enter", "Open"}, {"Del", "Back to the map"}};
    }
};
}  // namespace
TANDEM_APP(maps, "Maps", I_MAP, 0xFF8A3C, Maps, 20, 6, false, "City maps without a network: search, trails, hikes, where you are")
