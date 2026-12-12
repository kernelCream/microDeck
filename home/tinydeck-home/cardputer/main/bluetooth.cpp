// Bluetooth: BLE devices around you (this chip, NimBLE, passive scan), Classic devices (the CYD's
// radio), trackers, a proximity finder, and a detector for pop-up spam floods. Listen only.
#include "menu.h"
#include "net.h"
#include "esp_log.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_gap.h"
#include <algorithm>
#include <string.h>

namespace {
uint16_t ACC() { return APPS[A_BLE].accent; }

// ---------------------------------------------------------------- the scanner
volatile bool s_ble_on, s_synced;
uint32_t s_start_ms;
int s_spam_count;
uint32_t s_spam_window;

uint8_t classify(const ble_hs_adv_fields &f, uint8_t *flags)
{
    // manufacturer data: the first two bytes are the company
    if (f.mfg_data && f.mfg_data_len >= 2) {
        uint16_t co = f.mfg_data[0] | f.mfg_data[1] << 8;
        if (co == 0x004C) {
            uint8_t type = f.mfg_data_len >= 3 ? f.mfg_data[2] : 0;
            if (type == 0x12) { *flags |= BD_TRACKER; return BK_AIRTAG; }   // Find My (AirTag, or a lost Apple device)
            if (type == 0x07 || type == 0x0F) {                              // proximity pairing / nearby action: pop-ups
                uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
                if (now - s_spam_window > 3000) { s_spam_window = now; s_spam_count = 0; }
                if (++s_spam_count == 40) net::alert(net::AL_BLE_SPAM, 0, 0, nullptr, "BLE spam: pop-up flood nearby");
            }
            return BK_APPLE;
        }
        if (co == 0x0006) return BK_MICROSOFT;
        if (co == 0x0075) return BK_SAMSUNG;
        if (co == 0x00E0) return BK_GOOGLE;
    }
    for (int i = 0; i < f.num_uuids16; i++) {
        uint16_t u = f.uuids16[i].value;
        if (u == 0xFEED || u == 0xFEEC) { *flags |= BD_TRACKER; return BK_TILE; }
        if (u == 0xFD5A) { *flags |= BD_TRACKER; return BK_SMARTTAG; }
        if (u == 0xFE33 || u == 0xFE65) { *flags |= BD_TRACKER; return BK_CHIPOLO; }
        if (u == 0xFD44 || u == 0xFD59) { *flags |= BD_TRACKER; return BK_AIRTAG; }
        if (u == 0x110B || u == 0x111E || u == 0x184E) return BK_AUDIO;
        if (u == 0x180D) return BK_WATCH;
    }
    // service data UUIDs carry the same tracker IDs
    if (f.svc_data_uuid16 && f.svc_data_uuid16_len >= 2) {
        uint16_t u = f.svc_data_uuid16[0] | f.svc_data_uuid16[1] << 8;
        if (u == 0xFEED || u == 0xFEEC) { *flags |= BD_TRACKER; return BK_TILE; }
        if (u == 0xFD5A) { *flags |= BD_TRACKER; return BK_SMARTTAG; }
        if (u == 0xFE33) { *flags |= BD_TRACKER; return BK_CHIPOLO; }
    }
    if (f.appearance_is_present) {
        uint16_t cat = f.appearance >> 6;
        if (cat == 3) return BK_WATCH;
        if (cat == 0x29 || cat == 0x2A || cat == 0x21) return BK_AUDIO;
    }
    return BK_UNKNOWN;
}

int gap_event(struct ble_gap_event *ev, void *)
{
    if (ev->type != BLE_GAP_EVENT_DISC) return 0;
    BleDev d = {};
    // NimBLE gives the address least significant byte first
    for (int i = 0; i < 6; i++) d.addr[i] = ev->disc.addr.val[5 - i];
    d.rssi = ev->disc.rssi;
    if (ev->disc.addr.type == BLE_ADDR_RANDOM) d.flags |= BD_RANDOM;
    ble_hs_adv_fields f;
    if (ble_hs_adv_parse_fields(&f, ev->disc.data, ev->disc.length_data) == 0) {
        if (f.name && f.name_len) { int n = f.name_len < 19 ? f.name_len : 19; memcpy(d.name, f.name, n); d.name[n] = 0; }
        d.kind = classify(f, &d.flags);
    }
    d.seen_s = (uint16_t)((esp_timer_get_time() / 1000 - s_start_ms) / 1000);
    net::ble_put(d);
    return 0;
}

void start_scan()
{
    ble_gap_disc_params p = {};
    p.passive = 1;
    p.filter_duplicates = 0;
    p.itvl = BLE_GAP_SCAN_ITVL_MS(60);
    p.window = BLE_GAP_SCAN_WIN_MS(30);
    ble_gap_disc(BLE_OWN_ADDR_PUBLIC, BLE_HS_FOREVER, &p, gap_event, nullptr);
}
void on_sync() { s_synced = true; start_scan(); }
void host_task(void *) { nimble_port_run(); nimble_port_freertos_deinit(); }

void ble_start()
{
    if (s_ble_on) return;
    size_t fr = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), big = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    esp_err_t e = nimble_port_init();
    ESP_LOGI("ble", "start: %s (internal RAM before: %u free, largest block %u; after: %u free)", esp_err_to_name(e), (unsigned)fr, (unsigned)big,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    if (e != ESP_OK) {
        char b[64];
        if (e == ESP_ERR_NO_MEM) snprintf(b, sizeof b, "Bluetooth: not enough memory (%u KB free)", (unsigned)(fr / 1024));
        else snprintf(b, sizeof b, "Bluetooth failed to start (%s)", esp_err_to_name(e));
        toast(2, b);
        return;
    }
    ble_hs_cfg.sync_cb = on_sync;
    s_start_ms = (uint32_t)(esp_timer_get_time() / 1000);
    nimble_port_freertos_init(host_task);
    s_ble_on = true;
}

void ble_stop()
{
    if (!s_ble_on) return;
    if (s_synced) ble_gap_disc_cancel();
    nimble_port_stop();
    nimble_port_deinit();
    s_ble_on = s_synced = false;
}

const char *kind_name(int k)
{
    static const char *const N[] = {"device", "Apple", "Microsoft", "Samsung", "Google", "AirTag / Find My", "Tile", "SmartTag", "Chipolo", "audio", "watch", "Classic"};
    return N[k < 0 || k > 11 ? 0 : k];
}

std::vector<BleDev> sorted()
{
    auto v = net::ble_devs();
    std::sort(v.begin(), v.end(), [](const BleDev &a, const BleDev &b) {
        if ((a.flags & BD_TRACKER) != (b.flags & BD_TRACKER)) return (a.flags & BD_TRACKER) != 0;   // trackers first
        return a.rssi_avg > b.rssi_avg;
    });
    return v;
}

void send_list(const std::vector<BleDev> &v, int sel, uint8_t page)
{
    lnk::page(page, (uint8_t)sel);
    int total = (int)(v.size() < 40 ? v.size() : 40);
    uint8_t buf[2 + 12 * sizeof(BleDev)];
    if (!total) { buf[0] = buf[1] = 0; lnk::send(L_BLE, buf, 2); return; }
    for (int i = 0; i < total; i += 12) {
        int k = total - i < 12 ? total - i : 12;
        buf[0] = (uint8_t)i, buf[1] = (uint8_t)total;
        memcpy(buf + 2, &v[i], k * sizeof(BleDev));
        lnk::send(L_BLE, buf, 2 + k * sizeof(BleDev));
    }
}

// ---------------------------------------------------------------- the finder: one device, a meter
class Finder : public Page {
public:
    Finder(const uint8_t *addr, int idx) : idx_(idx) { memcpy(addr_, addr, 6); }
    uint8_t page_id() override { return P_BLE_FIND; }
    int icon() override { return I_BT; }
    uint16_t accent() override { return ACC(); }
    void key(const kbd::Event &e) override { if (e.nav == kbd::N_BACK || e.nav == kbd::N_LEFT) nav::pop(); }
    void touch(uint8_t a, uint8_t) override { if (a == TA_BACK) nav::pop(); }
    void tick(float dt) override
    {
        t_ += dt;
        if (t_ < 0.25f) return;
        t_ = 0;
        auto v = sorted();
        for (size_t i = 0; i < v.size(); i++)
            if (!memcmp(v[i].addr, addr_, 6)) { dev_ = v[i]; idx_ = (int)i; have_ = true; break; }
        // a tick that speeds up as you get closer
        int r = have_ ? dev_.rssi_avg : -100;
        beep_t_ += 0.25f;
        float period = 0.15f + (-(float)r - 35) / 65.0f * 1.2f;
        if (have_ && beep_t_ >= period) { beep_t_ = 0; sound::beep(700 + (r + 100) * 12, 0.03f, 0.25f); }
    }
    bool animating() override { return true; }
    void draw(Gfx &g) override
    {
        g.fill(0, 0, 240, 135, th::BG);
        cp_status_bar(g, g_st, nullptr, ACC());
        draw_icon(g, I_BT, 15, 25, 13, ACC(), th::BG);
        g.text(26, 25, have_ && dev_.name[0] ? dev_.name : have_ ? kind_name(dev_.kind) : "Finder", th::f_body(), th::TEXT, lgfx::middle_left);
        int r = have_ ? dev_.rssi_avg : -100;
        float k = (r + 100) / 60.0f;
        k = k < 0 ? 0 : k > 1 ? 1 : k;
        uint16_t c = th::mix(th::INFO, th::BAD, k);
        g.arc(70, 82, 34, 42, 135, 405, th::CARD);
        g.arc(70, 82, 34, 42, 135, 135 + 270 * k, c);
        char b[12];
        snprintf(b, sizeof b, "%d", r);
        g.text(70, 80, b, th::f_title(), th::TEXT, lgfx::middle_center);
        g.text(70, 96, "dBm", th::f_small(), th::DIM, lgfx::middle_center);
        const char *w = k > 0.8f ? "right here" : k > 0.6f ? "very close" : k > 0.4f ? "close" : k > 0.2f ? "in the room" : "far";
        g.text(170, 62, w, th::f_title(), c, lgfx::middle_center);
        g.text(170, 84, "walk around:", th::f_small(), th::DIM, lgfx::middle_center);
        g.text(170, 96, "the ring fills as", th::f_small(), th::DIM, lgfx::middle_center);
        g.text(170, 108, "you get closer", th::f_small(), th::DIM, lgfx::middle_center);
    }
    void sync(bool all) override
    {
        static int n;
        if (!all && ++n % 2) return;
        send_list(sorted(), idx_, P_BLE_FIND);
    }

private:
    uint8_t addr_[6];
    BleDev dev_ = {};
    bool have_ = false;
    int idx_;
    float t_ = 0, beep_t_ = 0;
};

// ---------------------------------------------------------------- the list
class BlePage : public Page {
public:
    bool heavy() override { return true; }
    uint8_t page_id() override { return P_BLE; }
    int icon() override { return I_BT; }
    uint16_t accent() override { return ACC(); }
    void enter() override
    {
        net::ble_clear();
        ble_start();
        if (lnk::cyd_alive()) lnk::radio(RC_BT_SCAN);   // Classic Bluetooth from the CYD
    }
    void leave() override
    {
        // the finder keeps the scan going; leaving to home stops it
    }
    ~BlePage() override { ble_stop(); lnk::radio(RC_OFF); }
    void key(const kbd::Event &e) override
    {
        int n = (int)devs_.size();
        if (e.nav == kbd::N_BACK || e.nav == kbd::N_LEFT) { nav::pop(); return; }
        if (e.nav == kbd::N_UP && sel_ > 0) sel_--;
        if (e.nav == kbd::N_DOWN && sel_ < n - 1) sel_++;
        if (e.nav == kbd::N_OK && sel_ < n) nav::push(new Finder(devs_[sel_].addr, sel_));
        if (e.key == kbd::K_C) { net::ble_clear(); toast(0, "List cleared"); }
    }
    void touch(uint8_t a, uint8_t i) override
    {
        if (a == TA_BACK) { nav::pop(); return; }
        if (i < devs_.size()) { sel_ = i; if (a == TA_OK) nav::push(new Finder(devs_[i].addr, i)); }
    }
    void tick(float dt) override
    {
        t_ += dt;
        if (t_ > 0.4f) {
            t_ = 0;
            devs_ = sorted();
            if (sel_ >= (int)devs_.size()) sel_ = devs_.empty() ? 0 : (int)devs_.size() - 1;
            // a tracker that's been with you a long time
            for (auto &d : devs_)
                if ((d.flags & BD_TRACKER) && d.seen_s > 600 && d.rssi_avg > -75 && !(d.flags & BD_FOLLOWING)) {
                    d.flags |= BD_FOLLOWING;
                    BleDev u = d;
                    net::ble_put(u);
                    char t[48];
                    snprintf(t, sizeof t, "%s near you for 10+ min", kind_name(d.kind));
                    net::alert(net::AL_TRACKER, 0, d.rssi, d.addr, t);
                }
        }
    }
    bool animating() override { return false; }
    void draw(Gfx &g) override
    {
        g.fill(0, 0, 240, 135, th::BG);
        cp_status_bar(g, g_st, nullptr, ACC());
        draw_icon(g, I_BT, 15, 25, 13, ACC(), th::BG);
        int tr = 0;
        for (auto &d : devs_) tr += (d.flags & BD_TRACKER) ? 1 : 0;
        char r[32];
        snprintf(r, sizeof r, tr ? "%d, %d trackers" : "%d nearby", (int)devs_.size(), tr);
        g.text(26, 25, "Bluetooth", th::f_body(), th::TEXT, lgfx::middle_left);
        g.text(232, 25, r, th::f_small(), tr ? th::BAD : th::DIM, lgfx::middle_right);
        int top = sel_ > 4 ? sel_ - 4 : 0;
        for (int i = 0; i < 6 && top + i < (int)devs_.size(); i++) {
            const BleDev &d = devs_[top + i];
            int y = 36 + i * 15;
            bool on = top + i == sel_;
            if (on) g.sround(4, y, 232, 14, 6, th::mix(th::CARD, ACC(), 0.18f));
            uint16_t dot = (d.flags & BD_TRACKER) ? th::BAD : (d.flags & BD_CLASSIC) ? th::WARN : ACC();
            g.scircle(11, y + 7, 3, dot);
            char nm[40];
            if (d.name[0]) snprintf(nm, sizeof nm, "%s", d.name);
            else snprintf(nm, sizeof nm, "%s  %02X:%02X:%02X", kind_name(d.kind), d.addr[3], d.addr[4], d.addr[5]);
            g.text(20, y + 7, nm, th::f_small(), (d.flags & BD_TRACKER) ? th::BAD : th::TEXT, lgfx::middle_left);
            char rs[12];
            snprintf(rs, sizeof rs, "%d", d.rssi);
            g.text(232, y + 7, rs, th::f_small(), th::DIM, lgfx::middle_right);
        }
        if (devs_.empty()) g.text(120, 80, "listening...", th::f_body(), th::DIM, lgfx::middle_center);
        int x = 6;
        x += key_hint(g, x, 124, "Enter", "find it", ACC());
        key_hint(g, x, 124, "C", "clear", ACC());
    }
    void sync(bool all) override
    {
        static int n;
        if (!all && ++n % 3) return;
        send_list(devs_, sel_, P_BLE);
    }

private:
    std::vector<BleDev> devs_;
    int sel_ = 0;
    float t_ = 0;
};
}  // namespace

Page *make_bluetooth() { return new BlePage(); }
