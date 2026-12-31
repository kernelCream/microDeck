// X-Ray, Memory: what's in memory right now, two bytes a pixel, as the screens have them. Windows, icons and wallpapers can be seen
// lying about in it; Find looks for the next one and lines it up.
#include "xray/xr.h"
#include "wm_int.h"
#include "os.h"
#include <algorithm>

using namespace xr;

namespace {
// Is there a picture at p, n pixels long, and how wide? A row of one looks like the row before it. Returns the width, 0 for none.
inline int bright(uint16_t c) { return (c >> 11) * 2 + (c >> 5 & 63) + (c & 31); }   // 0..156
int picture_at(const uint16_t *p, size_t n)
{
    static const uint16_t W[] = {320, 240, 160, 100, 66, 40, 32, 24, 18};
    constexpr int K = 96;
    if (n < 320 * 3 + 97 * 9) return 0;
    int32_t some = 0, busy = 0;           // how much it changes from place to place
    int same = 0;
    uint16_t was = p[0];
    for (int i = 0; i < K; i++) { const uint16_t a = p[i * 9]; busy += abs(bright(a) - bright(p[i * 9 + 331])); some += bright(a); same += a == was; was = a; }
    if (busy < K * 5 || same > K * 3 / 4) return 0;      // one colour, or nothing
    int best = 0;
    int32_t least = busy;
    for (int w : W) {
        int32_t d = 0;
        for (int i = 0; i < K; i++) d += abs(bright(p[i * 9]) - bright(p[i * 9 + w])) + abs(bright(p[i * 9 + w]) - bright(p[i * 9 + 2 * w]));
        d /= 2;
        if (d * 100 < least * 88) least = d, best = w;   // a narrower one has to be clearly better
    }
    return least * 7 < busy * 2 ? best : 0;
}
// Where a row of it begins: the column with the hardest edge is where one row ends and the next starts
int seam_of(const uint16_t *p, int w, int rows)
{
    int best = 0;
    int32_t most = -1;
    for (int x = 0; x < w; x++) {
        int32_t d = 0;
        for (int y = 1; y < rows; y++) { const uint16_t *q = p + y * w + x; d += abs(bright(q[0]) - bright(q[-1])); }
        if (d > most) most = d, best = x;
    }
    return best;
}

struct Memory : Page {
    std::vector<port::Span> spans = port::memory_map();
    int span = 0, wide = 320;
    size_t at = 0;                        // bytes, even
    float slide = 0;                      // the finger's, in rows
    bool raw = false, hunting = false, dragging = false, on_map = false;
    int fy = 0, vh = 150, cols = 1, z = 1, map_x = 300;
    float fling = 0;
    uint32_t last = 0, found_at = 0;
    size_t hunt_from = 0;
    int hunted = 0;                       // steps of this hunt
    size_t past = 0;                      // where the picture that was found ends
    uint8_t map[200] = {};                // the bar at the side: what kind of thing lies there
    uint8_t mapc[200] = {};
    int map_at = 0;
    struct Mark { uintptr_t at; size_t n; std::string what; };
    std::vector<Mark> marks;
    std::string here;

    explicit Memory(wm::App &a) : Page(a) { if (spans.empty()) spans.push_back({"Memory", (const uint8_t *)this, sizeof *this}); landmarks(); }
    const port::Span &S() const { return spans[(size_t)span]; }
    size_t row() const { return (size_t)wide * 2; }
    int rows() const { return std::max(1, vh / z); }
    void go(int64_t to)
    {
        const int64_t most = (int64_t)S().n - (int64_t)row() * rows() * cols;
        at = (size_t)std::max<int64_t>(0, std::min(most, to)) & ~(size_t)1;
    }
    void landmarks()   // whose is it? What's known: the windows' pictures and the threads' stacks
    {
        marks.clear();
        uint64_t t;
        for (auto &k : port::tasks(&t)) if (k.stack) marks.push_back({k.stack, 0, "Near the stack of " + k.name});
        std::lock_guard<std::recursive_mutex> lk(wm::g_wins);
        for (auto *w : wm::g_z) {
            std::lock_guard<std::mutex> l(w->mx);
            const std::string n = w->info ? w->info->name : "A window";
            if (w->front) marks.push_back({(uintptr_t)w->front, (size_t)w->fw * (size_t)w->fh * 2, n + "'s window"});
            if (w->back) marks.push_back({(uintptr_t)w->back, (size_t)w->bw * (size_t)w->bh * 2, n + "'s window, being drawn"});
            for (auto *p : {w->low_front, w->low_back}) if (p) marks.push_back({(uintptr_t)p, wm::LW * wm::LH * 2, n + ", the lower screen"});
        }
    }
    std::string whose(size_t off) const
    {
        const uintptr_t p = (uintptr_t)S().p + off;
        const Mark *near = nullptr;
        for (auto &m : marks) {
            if (m.n) { if (p + row() * 8 >= m.at && p < m.at + m.n) return m.what; }
            else if (p >= m.at && p < m.at + 24 * 1024 && (!near || m.at > near->at)) near = &m;
        }
        return near ? near->what : "";
    }
    void tick(uint32_t now) override
    {
        for (int k = 0; k < 6; k++) {      // the map, a little at a time, over and over
            const size_t step = S().n / sizeof map;
            const uint8_t *p = S().p + step * (size_t)map_at;
            int zero = 0, text = 0, diff = 0;
            const size_t gap = std::max<size_t>(1, step / 64);
            for (int i = 0; i < 64; i++) { const uint8_t c = p[(size_t)i * gap]; zero += !c, text += (c >= 32 && c < 127) || c == 10; diff += abs(c - p[(size_t)i * gap / 2]); }
            map[map_at] = (uint8_t)(zero > 52 ? 0 : text > 50 ? 1 : 2), mapc[map_at] = (uint8_t)std::min(32, 6 + diff / 200);
            map_at = (map_at + 1) % (int)sizeof map;
        }
        if (now / 1000 % 2 == 0 && now % 1000 < 50) landmarks();
        const std::string h = whose(at);
        if (h != here) here = h;
        app.lower_dirty();
    }
    int lower_every() override { return 160; }

    void hunt()
    {
        hunting = !hunting;
        if (hunting) hunt_from = at, hunted = 0, past = found_at ? past : 0, landmarks();
    }
    void hunt_on()   // a stretch of it each picture: you see it race by
    {
        constexpr size_t STEP = 6 * 1024;
        for (int k = 0; k < 22; k++) {
            size_t o = !hunted && past > at ? past : at + STEP;
            if (o + 8192 >= S().n) o = 0;
            at = o & ~(size_t)1;
            if ((size_t)++hunted * STEP > S().n + STEP) { hunting = false; at = hunt_from; app.lower_dirty(); wm::toast("No picture found in here", I_SEARCH); return; }
            const uint16_t *p = (const uint16_t *)(S().p + at);
            const int w = picture_at(p, (S().n - at) / 2);
            if (!w) continue;
            // a second look further on: a stripe of something isn't a picture
            const size_t on = at + (size_t)w * 2 * (size_t)(w > 90 ? 9 : 5);
            if (on + 8192 < S().n && w > 90 && picture_at((const uint16_t *)(S().p + on), (S().n - on) / 2) != w) continue;
            wide = w, hunting = false, found_at = ui.now | 1;
            at += (size_t)seam_of(p, w, std::min(24, (int)((S().n - at) / 2 / (size_t)w) - 1)) * 2;
            // and up to where it begins
            const uint16_t *q = (const uint16_t *)(S().p + at);
            int plain = 0;
            for (int up = 0; up < 240 && (size_t)((const uint8_t *)q - S().p) > row() * 2; up++) {
                int32_t d = 0;
                for (int i = 0; i < w; i += 1 + w / 40) d += abs(bright(q[i]) - bright(q[i - w]));
                if (d > 40 * 26) break;
                q -= w;
                bool flat = true;
                for (int i = 1; flat && i < w; i++) flat = q[i] == q[0];
                plain = flat ? plain + 1 : 0;
                if (plain == 12) { q += 12 * w; break; }     // nothing above it but emptiness
            }
            at = (size_t)((const uint8_t *)q - S().p);
            const uint16_t *e = (const uint16_t *)(S().p + S().n) - 2 * w;
            for (int down = 0; down < 260 && q < e; down++, q += w) {
                int32_t d = 0;
                for (int i = 0; i < w; i += 1 + w / 40) d += abs(bright(q[i]) - bright(q[i + w]));
                if (down > 3 && d > 40 * 26) break;
            }
            past = (size_t)((const uint8_t *)q - S().p) + 512;
            app.lower_dirty();
            return;
        }
    }

    void view(Rect r) override
    {
        Rect b = r.h > 120 ? r.bottom(40) : r.bottom(0);
        const int page = rows() * 2 / 3;
        if (ui.key(K_DOWN)) go((int64_t)at + (int64_t)row() * std::max(1, page / 4)), hunting = false;
        if (ui.key(K_UP)) go((int64_t)at - (int64_t)row() * std::max(1, page / 4)), hunting = false;
        if (ui.key(K_RIGHT)) wide = std::min(320, wide + 1), found_at = 0;
        if (ui.key(K_LEFT)) wide = std::max(8, wide - 1), found_at = 0;
        bool find = ui.key(K_ENTER), other = ui.plain(' '), col = ui.plain('c');
        if (!ui.drawing && b.h) {
            Rect q[3];
            places(b, q);
            other |= press(q[0], "span", ""), col |= press(q[1], "raw", ""), find |= press(q[2], "find", "");
        }
        if (find) hunt();
        if (other) span = (span + 1) % (int)spans.size(), at = 0, hunting = false, found_at = 0, memset(map, 0, sizeof map), app.lower_dirty();
        if (col) raw = !raw;
        if (!ui.drawing) return;
        const float dt = last ? std::min(0.1f, (float)(ui.now - last) / 1000) : 0;
        last = ui.now;
        if (!dragging && fabsf(fling) > 2) { go((int64_t)at - (int64_t)(fling * dt) * (int64_t)row()); fling *= expf(-dt * 2.2f); }
        const int mapw = 16, area = r.w - mapw - 4;
        vh = r.h, map_x = r.r() - mapw;
        z = std::max(1, std::min(4, area / wide));
        cols = std::max(1, (area + 2) / (wide * z + 2));
        if (z > 1 && cols > 6) cols = 6;
        if (hunting) hunt_on();
        go((int64_t)at);
        picture(r, area);
        minimap({map_x, r.y, mapw, r.h});
        if (b.h) buttons(b);
    }
    void picture(Rect r, int area)
    {
        const uint8_t *base = S().p, *end = base + S().n;
        const int shown = std::min(wide, area / z), left = r.x + std::max(0, (area - cols * (wide * z + 2) + 2) / 2);
        Color line[322];
        ui.g.fill({r.x, r.y, r.w, r.h}, BG);
        const float lit = found_at ? std::max(0.0f, 1 - (float)(ui.now - found_at) / 700) : 0;
        for (int c = 0; c < cols; c++)
            for (int y = 0; y < rows(); y++) {
                const uint8_t *p = base + at + row() * (size_t)(c * rows() + y);
                if (p + row() > end) return;
                if (raw) for (int x = 0; x < shown; x++) { const int v = p[x * 2] + p[x * 2 + 1]; line[x] = v < 256 ? mix(BG, BLUE, v >> 3) : mix(BLUE, 0xFFFF, (v - 256) >> 3); }
                else memcpy(line, p, (size_t)shown * 2);
                if (lit > 0) { const float d = fabsf((float)y / (float)rows() - (1 - lit)); if (d < 0.08f) for (int x = 0; x < shown; x++) line[x] = mix(line[x], BLUE, (int)((0.08f - d) * 300)); }
                const int x0 = left + c * (wide * z + 2), y0 = r.y + y * z;
                Color *o = ui.g.px + y0 * ui.g.stride + x0;
                const int n = std::min(shown * z, r.x + area - x0);
                if (n <= 0) continue;
                if (z == 1) memcpy(o, line, (size_t)n * 2);
                else for (int x = 0; x < n; x++) o[x] = line[x / z];
                for (int k = 1; k < z && y0 + k < r.b(); k++) memcpy(o + k * ui.g.stride, o, (size_t)n * 2);
            }
    }
    void minimap(Rect r)
    {
        static const Color C[] = {LINE, GREEN, BLUE};
        for (int y = 0; y < r.h; y++) { const int i = y * (int)sizeof map / r.h; ui.g.hline(r.x, r.y + y, r.w, map[i] ? grey(C[map[i]], mapc[i]) : mix(BG, LINE, 16)); }
        const int y = r.y + (int)((uint64_t)at * (uint64_t)r.h / S().n), h = std::max(4, (int)((uint64_t)(row() * (size_t)rows() * (size_t)cols) * (uint64_t)r.h / S().n));
        ui.g.box({r.x - 2, std::min(y - 1, r.b() - h - 1), r.w + 2, h + 2}, 0xFFFF);
    }
    void buttons(Rect b)
    {
        ui.g.fill(b, BG);
        Rect q[3];
        places(b, q);
        press(q[0], "span", q[0].w < 80 ? std::string(S().name).substr(0, std::string(S().name).find(' ')) : S().name);
        press(q[1], "raw", q[1].w < 60 ? "" : raw ? "Bytes" : "Colours", q[1].w < 60 ? raw ? I_CHIP : I_IMAGE : I_NONE);
        press(q[2], "find", hunting ? "Stop" : q[2].w > 90 ? "Find a picture" : "Find", hunting ? I_STOP : I_SEARCH, hunting);
    }
    static void places(Rect b, Rect *q)
    {
        b = b.in(6, 3);
        q[0] = b.left(b.w * 32 / 100), b.left(6), q[1] = b.left(b.w * 38 / 100), b.left(6), q[2] = b;
    }
    bool touch(const Event &e) override
    {
        if (e.t == Event::DOWN) {
            if (e.y >= 28 + vh) return false;
            dragging = true, on_map = e.x >= map_x - 14, fy = e.y, fling = 0, hunting = false;
        } else if (e.t == Event::MOVE && !on_map) {
            const float d = (float)(e.y - fy) / (float)z + slide;
            const int n = (int)d;
            slide = d - (float)n, fy = e.y;
            go((int64_t)at - (int64_t)n * (int64_t)row());
            fling = fling * 0.5f + d * 30;
        } else if (e.t == Event::UP) dragging = false;
        if (on_map && e.t != Event::UP) go((int64_t)((uint64_t)S().n * (uint64_t)std::max(0, e.y - 28) / (uint64_t)vh) / (int64_t)row() * (int64_t)row());
        app.lower_dirty();
        return true;
    }
    void lower(Gfx &g) override
    {
        const uintptr_t a = (uintptr_t)S().p + at;
        head(g, I_SEARCH, S().name, os::human(S().n), BLUE);
        g.text(8, 24, os::format("%08lX", (unsigned long)(a & 0xFFFFFFFF)), F20, TEXT);
        g.text_in({120, 26, 112, 20}, std::to_string(wide) + " pixels wide", F12, DIM, RIGHT);
        const uint8_t *p = S().p + at;
        const size_t n = std::min<size_t>(S().n - at, 2048);
        int zero = 0, text = 0;
        for (size_t i = 0; i < n; i++) zero += !p[i], text += (p[i] >= 32 && p[i] < 127) || p[i] == 10;
        const bool pic = found_at || picture_at((const uint16_t *)p, (S().n - at) / 2);
        const std::string what = hunting ? "Looking\xE2\x80\xA6" : !here.empty() ? here : (size_t)zero > n * 9 / 10 ? "Empty" : (size_t)text > n * 8 / 10 ? "Words" : pic ? "A picture" : "Numbers, or a program";
        g.text(8, 48, what, F12B, hunting ? AMBER : pic || !here.empty() ? GREEN : BLUE, 224);
        // How often each value occurs: pictures have peaks, a program is spread out, packed things are flat
        uint16_t h[60] = {};
        for (size_t i = 0; i < n; i++) h[p[i] * 60 / 256]++;
        int most = 1;
        for (int i = 1; i < 60; i++) most = std::max<int>(most, h[i]);
        for (int i = 0; i < 60; i++) { const int k = std::min(38, h[i] * 38 / most); g.fill({i * 4, 110 - k, 3, k + 1}, mix(BLUE, PINK, i * 32 / 60)); }
        g.hline(0, 112, 240, LINE);
        g.text(8, 117, "00", F10, FAINT), g.text_in({40, 117, 160, 13}, "how often each byte is there", F10, FAINT, CENTER), g.text_in({200, 117, 32, 13}, "FF", F10, FAINT, RIGHT);
    }
    std::vector<wm::Hint> hints() override { return {{"Enter", "Find a picture"}, {"; .", "Through memory"}, {", /", "Narrower, wider"}, {"Space", "Another memory"}, {"C", "Colours or bytes"}}; }
};
}  // namespace
xr::Page *xr::make_memory(wm::App &a) { return new Memory(a); }
