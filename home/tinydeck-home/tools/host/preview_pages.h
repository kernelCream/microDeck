// The pages the preview knows, with made-up data.
#pragma once
#include "view_home.h"
#include "view_cyd.h"
#include "view_sys.h"
#include "view_saver.h"
#include <stdlib.h>
#include <time.h>

inline Status demo_status()
{
    Status st = {};
    st.epoch = 1795437120 + 3600;   // a Sunday afternoon
    st.battery = 78;
    st.wifi = 2;
    st.rssi = -58;
    strcpy(st.ssid, "Home-5G");
    strcpy(st.ip, "192.168.1.42");
    st.accent = 0;
    st.cp = {{12, 30}, 182000, 150000, 384, 3600, 0};
    st.cyd = {{55, 61}, 96000, 80000, 452, 3600, 31};
    st.link_ok = 1;
    st.wx.state = WX_OK; st.wx.code = 2; st.wx.is_day = 1; st.wx.t10 = 184; st.wx.hi10 = 221; st.wx.lo10 = 129;
    strcpy(st.wx.city, "Springfield");
    return st;
}

inline SysBoard &demo_sys()
{
    static SysBoard b;
    static bool done = false;
    if (done) return b;
    done = true;
    memset(&b, 0, sizeof b);
    SysStatic &a = b.st[0], &c = b.st[1];
    strcpy(a.model, "ESP32-S3"); strcpy(a.board, "M5Stack Cardputer ADV"); a.rev_major = 0; a.rev_minor = 2; a.cores = 2; a.features = FEAT_WIFI | FEAT_BLE;
    uint8_t m1[6] = {0x34, 0x85, 0x18, 0x7A, 0x1C, 0x44}; memcpy(a.mac, m1, 6); a.reset_reason = 3; a.flash_mode = 0;
    a.cpu_mhz = 240; a.apb_mhz = 80; a.xtal_mhz = 40; a.flash_mhz = 80; a.flash_size = 8 << 20; a.flash_id = 0xEF4017; a.ram_total = 352000;
    a.app_size = 1310720; a.display_hz = 40000000; a.display_w = 240; a.display_h = 135; strcpy(a.sdk, "ESP-IDF v5.5"); strcpy(a.built, "Nov 25 2026 18:40"); strcpy(a.app, "TinyDeck Home");
    strcpy(c.model, "ESP32-D0WD-V3"); strcpy(c.board, "CYD ESP32-2432S028"); c.rev_major = 3; c.cores = 2; c.features = FEAT_WIFI | FEAT_BT | FEAT_BLE;
    uint8_t m2[6] = {0x08, 0xD1, 0xF9, 0x2E, 0x51, 0x90}; memcpy(c.mac, m2, 6); c.reset_reason = 1; c.flash_mode = 0;
    c.cpu_mhz = 240; c.apb_mhz = 80; c.xtal_mhz = 40; c.flash_mhz = 80; c.flash_size = 4 << 20; c.flash_id = 0x204016; c.ram_total = 290000;
    c.app_size = 1150000; c.display_hz = 80000000; c.display_w = 320; c.display_h = 240; strcpy(c.sdk, "Arduino 2.0.17 / IDF 4.4.7"); strcpy(c.built, "Nov 25 2026 18:41"); strcpy(c.app, "TinyDeck Home");
    b.have_st[0] = b.have_st[1] = true;
    struct P { const char *n; uint8_t t, s; uint32_t o, z; const char *app; uint8_t f; };
    const P pa[] = {{"nvs", 1, 2, 0x9000, 0x5000, "", 0}, {"otadata", 1, 0, 0xe000, 0x2000, "", 0}, {"factory", 0, 0, 0x10000, 0x160000, "tinydeck_home", PF_RUNNING | PF_APP},
                    {"sd", 0, 0x10, 0x170000, 0x2D0000, "dark116", PF_APP}, {"snakebyte", 0, 0x11, 0x440000, 0x1B0000, "snakebyte", PF_APP},
                    {"groove", 0, 0x12, 0x5F0000, 0x80000, "groove", PF_APP}, {"flight", 0, 0x13, 0x670000, 0x70000, "flight", PF_APP}, {"vfs", 1, 0x83, 0x6E0000, 0x80000, "", 0},
                    {"rootfs", 1, 0x83, 0x760000, 0x60000, "", 0}, {"ghosts", 1, 0x40, 0x7C0000, 0x40000, "", 0}};
    const P pc[] = {{"nvs", 1, 2, 0x9000, 0x5000, "", 0}, {"otadata", 1, 0, 0xe000, 0x2000, "", 0}, {"factory", 0, 0, 0x10000, 0x1A0000, "home_cyd", PF_RUNNING | PF_APP},
                    {"flight", 0, 0x10, 0x1B0000, 0x70000, "flight_cyd", PF_APP}, {"groove", 0, 0x11, 0x220000, 0x60000, "groove_cyd", PF_APP}, {"dark116", 0, 0x12, 0x280000, 0x60000, "dark116_cyd", PF_APP},
                    {"mirror", 0, 0x13, 0x2E0000, 0x60000, "", 0}, {"sd", 0, 0x14, 0x340000, 0xC0000, "wiki_cyd", PF_APP}};
    auto fillp = [&](int ch, const P *ps, int n) { for (int i = 0; i < n; i++) { SysPart &q = b.parts[ch][i]; strcpy(q.name, ps[i].n); q.type = ps[i].t; q.subtype = ps[i].s; q.off = ps[i].o; q.size = ps[i].z; strcpy(q.app, ps[i].app); q.flags = ps[i].f; } b.nparts[ch] = n; };
    fillp(0, pa, 10); fillp(1, pc, 8);
    const char *tn[] = {"main", "link", "input", "sound", "net", "tdkhome", "esp_timer", "ipc0", "ipc1", "IDLE0", "IDLE1"};
    const uint8_t tc[] = {38, 6, 2, 9, 0, 0, 0, 0, 0, 55, 62}, tco[] = {1, 0, 0, 1, 2, 2, 0, 0, 1, 0, 1}, tp[] = {1, 14, 15, 19, 5, 3, 22, 24, 24, 0, 0};
    const uint16_t ts[] = {3120, 1480, 2200, 1650, 2400, 1900, 2100, 380, 420, 760, 800};
    for (int i = 0; i < 11; i++) { SysTask &t = b.tasks[0][i]; strcpy(t.name, tn[i]); t.cpu = tc[i]; t.core = tco[i]; t.prio = tp[i]; t.state = i == 0 ? 0 : 2; t.stack_free = ts[i]; }
    b.ntasks[0] = 11;
    const char *yn[] = {"loopTask", "esp_timer", "ipc0", "ipc1", "IDLE0", "IDLE1"};
    for (int i = 0; i < 6; i++) { SysTask &t = b.tasks[1][i]; strcpy(t.name, yn[i]); t.cpu = i == 0 ? 47 : i == 4 ? 97 : i == 5 ? 53 : 255; t.core = i == 0 ? 1 : i == 2 || i == 4 ? 0 : i == 3 || i == 5 ? 1 : 0; t.prio = i == 0 ? 1 : i < 4 ? 22 : 0; t.state = 2; t.stack_free = 2800 - i * 300; }
    b.ntasks[1] = 6;
    for (int k = 0; k < SYS_HIST; k++) {
        for (int ch = 0; ch < 2; ch++) {
            SysDyn d = {};
            d.cpu[0] = (uint8_t)(ch ? 4 + 3 * sinf(k * 0.3f) : 20 + 15 * sinf(k * 0.11f) + (k % 17 == 0 ? 30 : 0));
            d.cpu[1] = (uint8_t)(ch ? 45 + 10 * sinf(k * 0.2f) : 35 + 20 * sinf(k * 0.07f + 1));
            d.temp_c10 = (int16_t)(ch ? 520 + 10 * sinf(k * 0.05f) : 418 + 15 * sinf(k * 0.04f));
            d.uptime_s = 3725 + k;
            d.heap_total = ch ? 290000 : 352000;
            d.heap_free = (uint32_t)(ch ? 96000 + 2000 * sinf(k * 0.1f) : 182000 + 9000 * sinf(k * 0.08f));
            d.heap_min = ch ? 80000 : 150000;
            d.heap_largest = ch ? 64000 : 110000;
            d.dma_free = ch ? 90000 : 160000; d.dma_total = ch ? 200000 : 300000; d.rtc_free = ch ? 0 : 7000; d.rtc_total = ch ? 0 : 8000;
            d.fps = ch ? 31 : 22; d.frame_us = ch ? 14200 : 6100; d.link_rx = ch ? 3400 : 900; d.link_tx = ch ? 900 : 3400; d.link_frames = ch ? 12 : 9; d.link_errors = ch ? 2 : 0;
            d.tasks = ch ? 14 : 19; d.batt_mv = (uint16_t)(3950 - k); d.batt_pct = 78; d.charging = 0; d.light = (uint16_t)(1800 + 600 * sinf(k * 0.2f));
            d.radio = ch ? 0 : 1; d.rssi = -58;
            d.accel[0] = ch ? 0x7FFF : 120; d.accel[1] = ch ? 0x7FFF : -310; d.accel[2] = ch ? 0x7FFF : 940;
            d.sd_total_mb = ch ? 0 : 120000; d.sd_free_mb = ch ? 0 : 117000; d.sd_type = 2;
            b.add(ch, d);
        }
    }
    return b;
}

inline bool draw_pages(const char *page, int sel, Gfx &gc, Gfx &gy, Status &st)
{
    if (!strncmp(page, "sys", 3) && page[3] >= '0' && page[3] <= '5') {
        int tab = page[3] - '0';
        cp_draw_sys(gc, st, demo_sys(), tab, sel, 0, th::ACCENTS[0]);
        cyd_draw_sys(gy, st, demo_sys(), tab, th::ACCENTS[0]);
        return true;
    }
    if (!strcmp(page, "home") || !strcmp(page, "homemove")) {
        float pos = !strcmp(page, "homemove") ? sel - 0.4f : (float)sel;
        if (getenv("WX")) { st.wx.state = (uint8_t)atoi(getenv("WX")); st.wx.code = getenv("CODE") ? (uint8_t)atoi(getenv("CODE")) : 2; }
        cp_draw_home(gc, st, pos, sel);
        CydHomeAnim an;
        an.pos = pos;
        an.t = 3;
        cyd_draw_home(gy, st, sel, an);
        return true;
    }
    static CydData d;
    d.t = 2.3f;
    uint16_t acc = th::ACCENTS[0];
    // made-up radio data
    const char *names[] = {"Home-5G", "Home-5G", "NETGEAR42", "", "CoffeeShop", "TP-Link_8812", "Linksys", "DIRECT-HP", "Starlink", "BT-Hub6"};
    int chs[] = {6, 6, 1, 11, 6, 3, 11, 9, 1, 13};
    int rs[] = {-48, -71, -62, -80, -66, -74, -83, -58, -77, -88};
    int au[] = {AU_WPA2, AU_OPEN, AU_WPA2, AU_WPA2, AU_OPEN, AU_WPA3, AU_WPA2, AU_WPA2, AU_WPA2, AU_WEP};
    d.naps = 10;
    for (int i = 0; i < 10; i++) {
        WifiAp &a = d.aps[i];
        memset(&a, 0, sizeof a);
        snprintf(a.ssid, sizeof a.ssid, "%s", names[i]);
        a.ch = chs[i], a.rssi = rs[i], a.auth = au[i];
        for (int k = 0; k < 6; k++) a.bssid[k] = (uint8_t)(i * 17 + k * 31);
        if (i < 2) a.flags |= AP_TWIN;
        if (i == 3) a.flags |= AP_HIDDEN;
        if (i % 3 == 2) a.flags |= AP_CYD;
    }
    for (int ch = 1; ch <= 13; ch++) {
        for (int i = 0; i < 60; i++) d.hist[ch][i] = (uint16_t)((ch == 6 ? 400 : ch == 1 ? 220 : ch == 11 ? 260 : 30) * (0.5f + 0.5f * sinf(i * 0.3f + ch)) + rand() % 40);
        d.chan[ch] = {(uint16_t)(ch * 9), (uint16_t)(ch == 6 ? 300 : 40), 20, (uint16_t)(ch == 11 ? 34 : 0), 10, 3, -50};
    }
    d.nalerts = 2;
    d.alerts[0] = {0, 11, -61, {0xA4, 0x2B, 0xB0, 0x11, 0x22, 0x33}, "Deauth flood: 68/s on ch 11"};
    d.alerts[1] = {2, 6, -71, {0x02, 0x1A, 0x2B, 0x3C, 0x4D, 0x5E}, "Open copy of \"Home-5G\""};
    const char *bn[] = {"", "Galaxy Buds2", "", "JBL Flip 5", "MX Keys", "", "Pixel 8", "Apple Watch", "LE-Bose QC45", ""};
    int bk[] = {BK_AIRTAG, BK_SAMSUNG, BK_APPLE, BK_AUDIO, BK_UNKNOWN, BK_MICROSOFT, BK_GOOGLE, BK_WATCH, BK_AUDIO, BK_TILE};
    d.nble = 10;
    for (int i = 0; i < 10; i++) {
        BleDev &b = d.ble[i];
        memset(&b, 0, sizeof b);
        snprintf(b.name, sizeof b.name, "%s", bn[i]);
        b.kind = bk[i];
        b.rssi = b.rssi_avg = (int8_t)(-45 - i * 5);
        for (int k = 0; k < 6; k++) b.addr[k] = (uint8_t)(i * 41 + k * 13);
        if (bk[i] == BK_AIRTAG || bk[i] == BK_TILE) b.flags |= BD_TRACKER;
        if (i == 3) b.flags |= BD_CLASSIC;
    }
    d.pitch = 1.8f, d.roll = -3.4f;
    for (int i = 0; i < 90; i++)
        for (int c = 0; c < 2; c++) {
            d.cpu_hist[c][0][i] = (uint8_t)(20 + 15 * sinf(i * 0.2f + c) + c * 30);
            d.cpu_hist[c][1][i] = (uint8_t)(10 + 8 * sinf(i * 0.13f) + c * 20);
            d.heap_hist[c][i] = (uint16_t)(c ? 96 + 5 * sinf(i * 0.1f) : 182);
            d.temp_hist[c][i] = (int16_t)(c ? 450 + i / 3 : 380);
        }
    d.hist_n = 90;
    MenuView m = {};
    snprintf(m.title, sizeof m.title, "Settings");
    const char *L[][2] = {{"CONNECTIONS", ""}, {"Wi-Fi", "Home-5G"}, {"DISPLAY", ""}, {"Cardputer brightness", "70%"}, {"CYD brightness", "70%"}, {"Theme colour", "Sky"}, {"SOUND", ""}, {"Volume", "60%"}, {"Key clicks", "\x01"}};
    m.n = 9;
    for (int i = 0; i < m.n; i++) {
        snprintf(m.items[i].label, 28, "%s", L[i][0]);
        snprintf(m.items[i].value, 24, "%s", L[i][1]);
        if (!L[i][1][0] && i != 1) m.items[i].flags = MI_HEADER;
    }
    m.sel = 3, m.top = 0;
    auto cp_blank = [&]() { cp_draw_home(gc, st, 5, 5); };
    if (!strcmp(page, "menu")) { cp_draw_menu(gc, st, m, 3, acc, I_GEAR); cyd_draw_menu(gy, st, m, 3, acc, I_GEAR, 0); return true; }
    acc = APPS[A_WIFI].accent;
    if (!strcmp(page, "aps")) { d.page.sel = (uint8_t)sel; cp_blank(); cyd_draw_aps(gy, st, d, acc); return true; }
    if (!strcmp(page, "chan")) { cp_blank(); cyd_draw_channels(gy, st, d, acc); return true; }
    if (!strcmp(page, "mon")) { cp_blank(); cyd_draw_monitor(gy, st, d, acc); return true; }
    if (!strcmp(page, "alerts")) { cp_blank(); cyd_draw_alerts(gy, st, d, acc); return true; }
    acc = APPS[A_BLE].accent;
    if (!strcmp(page, "ble")) { d.page.sel = (uint8_t)sel; cp_blank(); cyd_draw_ble(gy, st, d, acc); return true; }
    if (!strcmp(page, "find")) { d.page.sel = (uint8_t)sel; cp_blank(); cyd_draw_finder(gy, st, d, acc); return true; }
    if (!strcmp(page, "ir")) { d.ir_sent = 1; d.ir_flash = 0.4f; cp_blank(); cyd_draw_ir(gy, st, d, APPS[A_IR].accent); return true; }
    if (!strcmp(page, "level")) { d.level_edge = sel; cp_blank(); cyd_draw_level(gy, st, d, APPS[A_LEVEL].accent); return true; }
    if (!strcmp(page, "sys")) { cp_blank(); cyd_draw_sysmon(gy, st, d, APPS[A_SYSMON].accent); return true; }
    if (!strcmp(page, "text")) { snprintf(d.text, sizeof d.text, "#About\n#TinyDeck Home 1.0\nbuilt Nov 23 2026\n#Cardputer ADV\nESP32-S3, 2 cores\nRAM free 182 KB"); cp_blank(); cyd_draw_text(gy, st, d, th::ACCENTS[0], I_GEAR); return true; }
    if (!strcmp(page, "input")) { snprintf(d.text, sizeof d.text, "Home-5G\nPassword\n********"); cp_blank(); cyd_draw_input(gy, st, d, th::ACCENTS[0]); return true; }
    // saver <sel>: 0 as it is, 1 charging, 2 battery low, 3 no clock yet, HHMM (>= 100): that time
    if (!strcmp(page, "saver")) {
        gc.fill(0, 0, 240, 135, 0);   // the Cardputer's screen is off
        if (sel == 1) st.charging = 1;
        if (sel == 2) st.battery = 12;
        if (sel == 3) st.epoch = 0;
        if (sel >= 100) st.epoch = st.epoch / 86400 * 86400 + (sel / 100) * 3600 + (sel % 100) * 60;
        cyd_draw_saver(gy, st);
        return true;
    }
    if (!strcmp(page, "launch")) { cp_blank(); cyd_draw_launch(gy, sel, 0.4f); return true; }
    return false;
}
