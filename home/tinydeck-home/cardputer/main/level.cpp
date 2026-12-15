// A spirit level from the motion sensor. Flat on a table it's a bubble (two angles); stood on its
// long edge it's a single angle. Enter sets zero, Space holds the reading.
#include "app.h"
#include "view_sys.h"
#include "view_home.h"
#include "imu.h"
#include <math.h>
#include <string.h>

namespace {
class Level : public Page {
public:
    uint8_t page_id() override { return P_LEVEL; }
    int icon() override { return I_LEVEL; }
    uint16_t accent() override { return APPS[A_LEVEL].accent; }
    void key(const kbd::Event &e) override
    {
        if (e.nav == kbd::N_BACK) { nav::pop(); return; }
        if (e.key == kbd::K_ENTER) { zp_ = rp_ + zp_, zr_ = rr_ + zr_; toast(1, "Zero set here"); }
        if (e.key == kbd::K_SPACE) hold_ = !hold_;
        if (e.key == kbd::K_BS) { zp_ = zr_ = 0; toast(0, "Zero cleared"); }
    }
    void tick(float dt) override
    {
        float ax, ay, az;
        if (!imu::read(&ax, &ay, &az)) { ok_ = false; return; }
        ok_ = true;
        if (hold_) return;
        // flat: tilt about the two screen axes; on edge: the angle of the long edge
        edge_ = fabsf(az) < 0.55f;
        float p, r;
        if (!edge_) {
            p = atan2f(ay, az) * 57.29578f;
            r = atan2f(-ax, az) * 57.29578f;
        } else {
            p = 0;
            r = atan2f(ax, -ay) * 57.29578f;
            if (r > 90) r -= 180;
            if (r < -90) r += 180;
        }
        // a gentle filter: steady numbers, quick enough to follow a hand
        fp_ += (p - fp_) * fminf(1, dt * 8);
        fr_ += (r - fr_) * fminf(1, dt * 8);
        rp_ = fp_ - zp_;
        rr_ = fr_ - zr_;
    }
    bool animating() override { return true; }
    void draw(Gfx &g) override
    {
        uint16_t acc = accent();
        g.fill(0, 0, 240, 135, th::BG);
        cp_status_bar(g, g_st, nullptr, acc);
        if (!ok_) { g.text(120, 70, "No motion sensor", th::f_title(), th::DIM, lgfx::middle_center); return; }
        bool level = fabsf(rp_) < 0.3f && fabsf(rr_) < 0.3f;
        uint16_t c = level ? th::GOOD : acc;
        char b[16];
        if (!edge_) {
            // a small bubble on the left, the numbers on the right
            g.ring(60, 76, 44, 2, th::LINE);
            g.ring(60, 76, 12, 1, th::mix(th::BG, c, 0.6f));
            g.hline(16, 76, 88, th::CARD2);
            g.vline(60, 32, 88, th::CARD2);
            float bx = fmaxf(-36, fminf(36, rr_ * 3.5f)), by = fmaxf(-36, fminf(36, -rp_ * 3.5f));
            g.scircle(60 + (int)bx, 76 + (int)by, 9, c);
            snprintf(b, sizeof b, "%+.1f", rr_);
            g.text(132, 52, "X", th::f_small(), th::DIM, lgfx::middle_left);
            g.text(230, 52, b, th::f_big(), th::TEXT, lgfx::middle_right);
            snprintf(b, sizeof b, "%+.1f", rp_);
            g.text(132, 86, "Y", th::f_small(), th::DIM, lgfx::middle_left);
            g.text(230, 86, b, th::f_big(), th::TEXT, lgfx::middle_right);
        } else {
            snprintf(b, sizeof b, "%+.1f", rr_);
            g.text(120, 66, b, th::f_huge(), level ? th::GOOD : th::TEXT, lgfx::middle_center);
            g.sround(20, 96, 200, 10, 5, th::CARD);
            float bx = fmaxf(-92, fminf(92, rr_ * 6));
            g.sround(120 + (int)bx - 12, 96, 24, 10, 5, c);
        }
        int x = 8;
        x += key_hint(g, x, 118, "Enter", "zero", acc);
        x += key_hint(g, x, 118, "Space", hold_ ? "release" : "hold", acc);
        if (hold_) g.text(232, 124, "HELD", th::f_small(), th::WARN, lgfx::middle_right);
    }
    // Core 2 draws the bubble from what it is sent: every frame (~60 a second; 17 bytes each, nothing at 5 Mbaud),
    // not the menus' 5 a second, which made it step behind the hand
    float sync_every() override { return 0; }
    void sync(bool all) override
    {
        uint8_t b[10];
        memcpy(b, &rp_, 4);
        memcpy(b + 4, &rr_, 4);
        b[8] = hold_;
        b[9] = edge_;
        if (!all && !memcmp(b, last_, 10) && (sent_t_ += 1) < 30) return;   // unchanged: now and then only
        sent_t_ = 0;
        memcpy(last_, b, 10);
        lnk::send(L_LEVEL, b, 10);
    }

private:
    float fp_ = 0, fr_ = 0, rp_ = 0, rr_ = 0, zp_ = 0, zr_ = 0;
    bool hold_ = false, ok_ = true, edge_ = false;
    uint8_t last_[10] = {};
    int sent_t_ = 0;
};

// ---- System: everything both chips can tell (shared/view_sys.h draws it; sysx.cpp gathers it)
class SysMon : public Page {
public:
    uint8_t page_id() override { return P_SYSMON; }
    int icon() override { return I_CHART; }
    uint16_t accent() override { return APPS[A_SYSMON].accent; }
    void enter() override { sysx::reset(); }
    void key(const kbd::Event &e) override
    {
        using namespace kbd;
        if (e.nav == N_BACK) { nav::pop(); return; }
        int rows = cp_sys_rows(g_sys, tab_, chip_), vis = tab_ == SYS_CPU ? 7 : 8;
        if (e.key == K_COMMA || e.nav == N_LEFT) { set_tab((tab_ + SYS_TABS - 1) % SYS_TABS); return; }
        if (e.key == K_SLASH || e.nav == N_RIGHT) { set_tab((tab_ + 1) % SYS_TABS); return; }
        if (e.key >= K_1 && e.key <= K_6) { set_tab(e.key - K_1); return; }
        if (e.key == K_TAB || e.nav == N_OK || e.key == K_SPACE) { chip_ ^= 1; scroll_ = 0; sync(true); return; }
        if (e.key == K_SEMI || e.nav == N_UP) { if (scroll_ > 0) scroll_--; return; }
        if (e.key == K_DOT || e.nav == N_DOWN) { if (scroll_ < rows - vis) scroll_++; return; }
    }
    void touch(uint8_t action, uint8_t index) override
    {
        if (action == TA_BACK) nav::pop();
        else if (action == TA_SELECT && index < SYS_TABS) set_tab(index);
        else if (action == TA_OK) set_tab((tab_ + 1) % SYS_TABS);
    }
    void sync(bool) override { lnk::page(P_SYSMON, (uint8_t)tab_, (uint8_t)chip_); }
    void tick(float dt) override { sysx::tick(dt); }
    void draw(Gfx &g) override { cp_draw_sys(g, g_st, g_sys, tab_, chip_, scroll_, accent()); }
    bool animating() override { return false; }

private:
    void set_tab(int t) { tab_ = t; scroll_ = 0; sync(true); }
    int tab_ = 0, chip_ = 0, scroll_ = 0;
};
}  // namespace

Page *make_level() { return new Level(); }
Page *make_sysmon() { return new SysMon(); }
