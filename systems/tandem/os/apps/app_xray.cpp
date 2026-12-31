// X-Ray: see inside the microDeck while it runs. The pages are in xray_*.cpp; everything they show is measured.
#include "xray/xr.h"
#include "os.h"
#include "util.h"

using namespace wm;

namespace {
struct Entry { const char *name, *word; xr::Page *(*make)(App &); };
const Entry PAGES[] = {{"Inside", "inside", xr::make_inside}, {"Link", "link", xr::make_link}, {"Threads", "threads", xr::make_threads},
                       {"Memory", "memory", xr::make_memory}, {"Air", "air", xr::make_air}, {"Fractal", "fractal", xr::make_fractal}};
constexpr int N = sizeof PAGES / sizeof *PAGES, TABS = 28;

struct XRay : App {
    int tab = 0, live = -1;
    std::unique_ptr<xr::Page> page;
    bool below = true, finger = false;     // Core 1's screen is the page's; a finger is on the picture

    void opened(const std::string &arg) override { covers = true; tab = std::min(N - 1, std::max(0, cfg::num("xray.page", 0))); wanted(arg); }
    void wanted(const std::string &a) { for (int i = 0; i < N; i++) if (!a.empty() && util::lower(a) == PAGES[i].word) tab = i; turn(); }
    void turn()
    {
        if (tab == live) return;
        page.reset();                      // first: two of them may want the same radio
        page.reset(PAGES[live = tab].make(*this));
        cfg::set("xray.page", tab);
        lower_every = page->lower_every(), finger = false;
        lower_dirty(), ui.dirty = true;
    }
    int period() override { return 50; }
    bool tick() override
    {
        page->tick(os::millis());
        return !focused();                 // beside another window it goes on, at a walk
    }
    bool event(Event &e) override
    {
        if (e.t == Event::USER) { wanted(e.s); return true; }
        if (ui.modal() || (e.t != Event::DOWN && e.t != Event::MOVE && e.t != Event::UP)) return false;
        if (e.t == Event::DOWN) finger = e.y >= TABS && page->touch(e);
        else if (finger) { page->touch(e); if (e.t == Event::UP) finger = false; return true; }
        return finger;
    }
    bool page_button(Rect r, const char *id, Icon ic)
    {
        const auto h = ui.hit(ui.id(id), r, false);
        if (ui.drawing) { if (h.down) ui.g.round(r.in(3), 6, xr::PRESS); ui.g.icon_in(r, ic, xr::DIM); }
        return h.click;
    }
    void tabs(Rect r)
    {
        if (ui.drawing) ui.g.fill(r, xr::PANEL);
        if (r.w < 270) {                   // half a screen: one name, and the next to either side
            const Rect a = r.left(44), b = r.right(44);
            int d = page_button(a, "before", I_LEFT) ? N - 1 : page_button(b, "after", I_RIGHT) ? 1 : 0;
            for (int i = 0; i < N; i++) if (ui.key((uint16_t)('1' + i), M_ALT)) d = i - tab + N;
            tab = (tab + d) % N;
            if (ui.drawing) ui.g.text_in(r, PAGES[tab].name, F12B, xr::TEXT, CENTER); else turn();
            return;
        }
        for (int i = 0; i < N; i++) {
            const Rect t = {r.w * i / N, r.y, r.w * (i + 1) / N - r.w * i / N, r.h};
            const auto h = ui.hit(ui.id(PAGES[i].word), t, false);
            if (h.click || ui.key((uint16_t)('1' + i), M_ALT)) tab = i;
            if (!ui.drawing) continue;
            if (h.down) ui.g.round(t.in(2, 3), 6, xr::PRESS);
            ui.g.text_in(t.in(1, 0), PAGES[i].name, i == tab ? F12B : F12, i == tab ? xr::TEXT : xr::DIM, CENTER);
            if (i == tab) ui.g.fill({t.x + 8, r.b() - 2, t.w - 16, 2}, xr::BLUE);
        }
        if (!ui.drawing) turn();
    }
    void view() override
    {
        Rect r = ui.body();
        const Rect t = r.top(TABS);
        page->view(r);
        tabs(t);
        if (ui.drawing) ui.anim = focused();
    }
    bool lower(Gfx &g) override
    {
        if (!below) return false;
        g.fill(xr::BG);
        page->lower(g);
        return true;
    }
    bool has_page() override { return true; }
    void turn_page() override { below = !below; lower_dirty(); }
    std::vector<Hint> hints() override
    {
        auto h = page->hints();
        h.push_back({"Alt 1-6", "Pages"});
        return h;
    }
};
}  // namespace
TANDEM_APP(xray, "X-Ray", I_XRAY, 0x3CC4F0, XRay, 24, 9, false, "See inside the deck: its parts, threads, memory, link and the air")
