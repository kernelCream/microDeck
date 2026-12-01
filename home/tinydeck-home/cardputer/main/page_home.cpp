#include "esp_log.h"
// The home screen: every firmware and tool in one carousel (the CYD shows the same choice, big).
#include "app.h"
#include "view_home.h"
#include "esp_timer.h"
#include <ctype.h>
#include <math.h>

namespace {

class Home : public Page {
public:
    uint8_t page_id() override { return P_HOME; }
    void enter() override { sync_now_ = true; }
    void key(const kbd::Event &e) override
    {
        int n = A_COUNT;
        switch (e.nav) {
            case kbd::N_LEFT: case kbd::N_UP: move(-1); return;
            case kbd::N_RIGHT: case kbd::N_DOWN: move(1); return;
            case kbd::N_OK: open(); return;
            default: break;
        }
        // Tab jumps to the next group; a letter to the next app that starts with it
        if (e.key == kbd::K_TAB) {
            int c = APPS[sel_].cat;
            for (int k = 1; k < n; k++) { int i = (sel_ + k) % n; if (APPS[i].cat != c) { sel_ = i; changed(); return; } }
        }
        if (e.ch && isalnum((unsigned char)e.ch)) {
            for (int k = 1; k <= n; k++) {
                int i = (sel_ + k) % n;
                if (tolower((unsigned char)APPS[i].name[0]) == tolower((unsigned char)e.ch)) { sel_ = i; changed(); return; }
            }
        }
    }
    void touch(uint8_t action, uint8_t index) override
    {
        if (index >= A_COUNT) return;
        if (action == TA_SELECT) { sel_ = index; changed(); }
        else if (action == TA_OK) { sel_ = index; changed(); open(); }
    }
    void tick(float dt) override { pos_ = th::approach(pos_, (float)sel_, 14, dt); }
    bool animating() override { return fabsf(pos_ - sel_) > 0.002f; }
    void draw(Gfx &g) override { cp_draw_home(g, g_st, pos_, sel_); }
    void sync(bool all) override
    {
        if (all || sync_now_) { lnk::page(P_HOME, (uint8_t)sel_); sync_now_ = false; }
    }

private:
    void move(int d) { sel_ = (sel_ + d + A_COUNT) % A_COUNT; changed(); }
    void changed() { sync_now_ = true; lnk::page(P_HOME, (uint8_t)sel_); sync_now_ = false; }
    void open()
    {
        const AppInfo &a = APPS[sel_];
        sound::chime(0);
        if (a.kind == K_FIRMWARE) { nav::push(make_launching(sel_)); return; }
        Page *p = nullptr;
        switch (a.id) {
            case A_WIFI: p = make_wifi_lab(); break;
            case A_BLE: p = make_bluetooth(); break;
            case A_IR: p = make_ir(); break;
            case A_SSH: p = make_ssh(); break;
            case A_LEVEL: p = make_level(); break;
            case A_SYSMON: p = make_sysmon(); break;
            case A_SETTINGS: p = make_settings(); break;
            case A_SDAPPS: p = make_sdapps(); break;
            default: break;
        }
        if (p) nav::push(p);
    }
    int sel_ = 0;
    float pos_ = 0;
    bool sync_now_ = true;
};

// the moment before a restart: the tile grows, both screens say where they're going. An app whose CYD
// half lives on the card has it sent to the CYD first (at once when the CYD already holds it).
class Launching : public Page {
public:
    explicit Launching(int app) : app_(app) {}
    ~Launching() override { if (job_ && job_->done) delete job_; }   // a running copy keeps its memory
    uint8_t page_id() override { return P_LAUNCH; }
    void enter() override { t_ = 0; }
    bool heavy() override { return launch::cyd_file(app_) != nullptr; }
    void key(const kbd::Event &e) override { if (e.nav == kbd::N_BACK && (!job_ || job_->done)) nav::pop(); }
    void tick(float dt) override
    {
        t_ += dt;
        if (t_ <= 0.9f || went_) return;
        if (!launch::installed(app_)) { went_ = true; toast(2, "Not installed on this TinyDeck"); nav::pop(); return; }
        const char *f = launch::cyd_file(app_);
        if (!f || !lnk::cyd_alive()) { went_ = true; launch::app(app_, f == nullptr); nav::pop(); return; }
        if (!job_) {
            job_ = new Job();
            snprintf(job_->path, sizeof job_->path, "/sd/tinydeck/cyd/%s.bin", f);
            if (xTaskCreatePinnedToCore(copy_task, "cydcopy", 6144, job_, 3, nullptr, 1) != pdPASS) job_->done = true;
            return;
        }
        if (!job_->done) return;
        went_ = true;
        if (!job_->ok) {
            ESP_LOGW("launch", "%s: CYD half not sent (%s): starting without it", APPS[app_].name, job_->msg);
            toast(2, "The CYD half isn't on the card");
        }
        launch::app(app_, job_->ok);
        nav::pop();   // only if it failed
    }
    bool animating() override { return true; }
    void sync(bool all) override { if (all) lnk::page(P_LAUNCH, (uint8_t)app_); }
    void draw(Gfx &g) override
    {
        const AppInfo &a = APPS[app_];
        float k = th::ease_out(t_ / 0.6f);
        g.fill(0, 0, 240, 135, th::mix(th::BG, th::dim(a.accent, 0.35f), k * 0.6f));
        draw_tile(g, app_, 120, 58, (int)(56 + 24 * k), a.accent, 1);
        g.text(120, 110, a.name, th::f_head(), th::TEXT, lgfx::middle_center);
        if (job_ && !job_->done && job_->pct < 100) {
            g.fill(60, 124, 120, 3, th::mix(th::BG, th::TEXT, 0.15f));
            g.fill(60, 124, 120 * job_->pct / 100, 3, a.accent);
        } else g.text(120, 127, "Opening...", th::f_small(), th::DIM, lgfx::middle_center);
    }

private:
    struct Job {
        char path[48];
        char msg[64] = "";
        volatile int pct = 0;
        volatile bool done = false, ok = false;
    };
    static void copy_task(void *arg)
    {
        Job &j = *(Job *)arg;
        j.ok = sdapps::send_cyd_half(j.path, &j.pct, j.msg, sizeof j.msg);
        j.done = true;
        vTaskDelete(nullptr);
    }
    int app_;
    float t_ = 0;
    bool went_ = false;
    Job *job_ = nullptr;
};
}  // namespace

Page *make_home() { return new Home(); }
Page *make_launching(int app) { return new Launching(app); }
