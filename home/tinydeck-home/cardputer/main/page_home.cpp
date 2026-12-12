// The home screen: a carousel, the CYD showing the same choice, big. The first page has the main apps
// from the SD card (Maps, Notes, Etsy), a "More Apps" key and the tools built into Home; More Apps opens
// a second carousel, the same to look at and use, with every other app on the card. Each page keeps its
// own list and sends it to the CYD (L_HOMEAPPS) when it comes on screen, so the CYD draws its dock and
// tiles from what is showing.
#include "app.h"
#include "view_home.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <ctype.h>
#include <math.h>
#include <string.h>
#include <strings.h>

// the apps on the first page, in this order (the rest are under More Apps)
static const char *const MAIN_APPS[] = {"Maps", "Notes", "Etsy"};
static bool is_main(const char *dir)
{
    for (const char *m : MAIN_APPS) if (!strcasecmp(dir, m)) return true;
    return false;
}

void home_send_list()
{
    HomeList &l = home_list();
    const int PER = 7;   // 7 rows a frame (well within the link's 512 bytes)
    static uint8_t buf[2 + PER * sizeof(HomeApp)];
    for (int first = 0; first < l.n || first == 0; first += PER) {
        int n = l.n - first < PER ? l.n - first : PER;
        buf[0] = (uint8_t)l.n, buf[1] = (uint8_t)first;
        memcpy(buf + 2, &l.a[first], n * sizeof(HomeApp));
        lnk::send(L_HOMEAPPS, buf, 2 + n * (int)sizeof(HomeApp));
        if (l.n == 0) break;
    }
}

namespace {

class Home : public Page {
public:
    explicit Home(bool more) : more_(more) { make_list(); use(); }
    uint8_t page_id() override { return more_ ? P_MORE : P_HOME; }
    void enter() override
    {
        if (gen_ != sdapps::generation()) remake();   // the card was read again while we were away
        use();
        sync_now_ = list_now_ = true;
    }
    void key(const kbd::Event &e) override
    {
        int n = list_.n;
        switch (e.nav) {
            case kbd::N_LEFT: case kbd::N_UP: move(-1); return;
            case kbd::N_RIGHT: case kbd::N_DOWN: move(1); return;
            case kbd::N_OK: open(); return;
            case kbd::N_BACK: if (more_) nav::pop(); return;
            default: break;
        }
        // Tab jumps to the next group; a letter to the next app that starts with it
        if (e.key == kbd::K_TAB) {
            int c = list_.a[sel_].cat;
            for (int k = 1; k < n; k++) { int i = (sel_ + k) % n; if (list_.a[i].cat != c) { sel_ = i; changed(); return; } }
        }
        if (e.ch && isalnum((unsigned char)e.ch)) {
            for (int k = 1; k <= n; k++) {
                int i = (sel_ + k) % n;
                if (tolower((unsigned char)list_.a[i].name[0]) == tolower((unsigned char)e.ch)) { sel_ = i; changed(); return; }
            }
        }
    }
    void touch(uint8_t action, uint8_t index) override
    {
        if (action == TA_BACK) { if (more_) nav::pop(); return; }
        if (index >= list_.n) return;
        if (action == TA_SELECT) { sel_ = index; changed(); }
        else if (action == TA_OK) { sel_ = index; changed(); open(); }
    }
    void tick(float dt) override
    {
        pos_ = th::approach(pos_, (float)sel_, 14, dt);
        if (sdapps::changed()) { sdapps::rescan(); remake(); use(); list_now_ = sync_now_ = true; }   // apps came from the PC
    }
    bool animating() override { return fabsf(pos_ - sel_) > 0.002f; }
    void draw(Gfx &g) override { cp_draw_home(g, g_st, pos_, sel_); }
    void sync(bool all) override
    {
        if (all || list_now_) { home_send_list(); list_now_ = false; }
        if (all || sync_now_) { lnk::page(page_id(), (uint8_t)sel_); sync_now_ = false; }
    }

private:
    // the page's apps, from the card as last read (the first page reads it at start)
    void make_list()
    {
        if (!more_) sdapps::rescan();
        gen_ = sdapps::generation();
        list_.n = 0;
        int others = 0;
        if (!more_) {
            for (const char *m : MAIN_APPS)
                for (int i = 0; i < sdapps::count(); i++)
                    if (!strcasecmp(sdapps::dir_of(i), m)) sdapps::describe(i, &list_.a[list_.n++]);
            for (int i = 0; i < sdapps::count(); i++) others += !is_main(sdapps::dir_of(i));
            if (others) {   // the key to the rest
                HomeApp &h = list_.a[list_.n++];
                memset(&h, 0, sizeof h);
                snprintf(h.name, sizeof h.name, "More Apps");
                snprintf(h.tagline, sizeof h.tagline, "%d more on the SD card", others);
                h.icon = I_GRID, h.cat = CAT_APPS, h.tool = HOME_MORE, h.accent = th::c565(142, 142, 150);
            }
            for (int i = 0; i < A_COUNT && list_.n < HOME_MAX; i++) list_.a[list_.n++] = home_tool(i);
        } else {
            for (int i = 0; i < sdapps::count() && list_.n < HOME_MAX; i++) {
                if (is_main(sdapps::dir_of(i))) continue;
                sdapps::describe(i, &list_.a[list_.n]);
                list_.a[list_.n++].cat = CAT_MORE;
            }
        }
        if (sel_ >= list_.n) sel_ = list_.n ? list_.n - 1 : 0;
    }
    // again, keeping the one chosen
    void remake()
    {
        char was[20];
        snprintf(was, sizeof was, "%s", list_.n ? list_.a[sel_].name : "");
        make_list();
        for (int i = 0; i < list_.n; i++) if (!strcmp(list_.a[i].name, was)) sel_ = i;
        pos_ = (float)sel_;
    }
    void use()   // this page's list is the one drawn (and the CYD's)
    {
        static int gen;
        home_list() = list_;
        home_list().gen = ++gen;   // (the icons for it get made ahead)
    }
    void move(int d)
    {
        int n = list_.n;
        if (n) sel_ = (sel_ + d + n) % n;
        changed();
    }
    void changed() { sync_now_ = true; lnk::page(page_id(), (uint8_t)sel_); sync_now_ = false; }
    void open()
    {
        if (!list_.n) return;
        const HomeApp &a = list_.a[sel_];
        sound::chime(0);
        Page *p = nullptr;
        if (a.tool == HOME_MORE) p = new Home(true);
        else if (a.tool == HOME_SD) p = sdapps::open(a.sd);
        else switch (a.tool) {
                case A_WIFI: p = make_wifi_lab(); break;
                case A_BLE: p = make_bluetooth(); break;
                case A_IR: p = make_ir(); break;
                case A_SSH: p = make_ssh(); break;
                case A_LEVEL: p = make_level(); break;
                case A_FILES: p = make_files(); break;
                case A_SYSMON: p = make_sysmon(); break;
                case A_SETTINGS: p = make_settings(); break;
                default: break;
            }
        if (p) nav::push(p);
    }
    bool more_;
    HomeList list_;
    int sel_ = 0, gen_ = -1;
    float pos_ = 0;
    bool sync_now_ = true, list_now_ = true;
};
}  // namespace

Page *make_home() { return new Home(false); }
