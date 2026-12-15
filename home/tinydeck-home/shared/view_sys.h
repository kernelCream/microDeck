// System: both chips in detail. The CYD shows the big picture (gauges, graphs, the flash maps, the
// sensors), the Cardputer the lists (tasks, partitions, the chip's facts). Six tabs, the same on both.
#pragma once
#include "ui_common.h"
#include "icons.h"
#include "view_home.h"
#include "view_cyd.h"
#include "sysinfo.h"
#include <stdio.h>
#include <math.h>
#include <stdarg.h>
#include <utility>

// ---------------------------------------------------------------- pieces
namespace sv {
inline uint16_t heat(float t01)   // green -> amber -> red
{
    if (t01 < 0.5f) return th::mix(th::GOOD, th::WARN, t01 * 2);
    return th::mix(th::WARN, th::BAD, (t01 - 0.5f) * 2);
}
// a gauge: 270 degrees, open at the bottom
inline void ring(Gfx &g, int cx, int cy, int r, int w, float frac, uint16_t c, uint16_t bg)
{
    frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
    auto arc = [&](float a0, float a1, uint16_t col) {
        if (a1 <= a0) return;
        if (a1 <= 360) g.arc(cx, cy, r - w, r, a0, a1, col);
        else if (a0 >= 360) g.arc(cx, cy, r - w, r, a0 - 360, a1 - 360, col);
        else { g.arc(cx, cy, r - w, r, a0, 360, col); g.arc(cx, cy, r - w, r, 0, a1 - 360, col); }
    };
    arc(135, 405, bg);
    arc(135, 135 + 270 * frac, c);
    // rounded ends
    float a0 = 135 * 3.14159f / 180, a1 = (135 + 270 * frac) * 3.14159f / 180, rm = r - w / 2.0f;
    g.scircle(cx + (int)lroundf(cosf(a0) * rm), cy + (int)lroundf(sinf(a0) * rm), w / 2, frac > 0.001f ? c : bg);
    if (frac > 0.001f) g.scircle(cx + (int)lroundf(cosf(a1) * rm), cy + (int)lroundf(sinf(a1) * rm), w / 2, c);
}
inline void bar(Gfx &g, int x, int y, int w, int h, float frac, uint16_t c, uint16_t bg = th::CARD2)
{
    frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
    g.sround(x, y, w, h, h / 2, bg);
    int fw = (int)lroundf(w * frac);
    if (fw > 0) g.sround(x, y, fw < h ? h : fw, h, h / 2, c);
}
// a line graph of the last samples (get(i): 0..1 for sample i of n), with a soft fill under it
template <typename Get>
inline void graph(Gfx &g, int x, int y, int w, int h, int n, Get get, uint16_t c, bool fill = true, int slots = SYS_HIST)
{
    if (n < 2) return;
    float px = 0, py = 0;
    uint16_t fc = th::mix(th::CARD, c, 0.22f);
    for (int i = 0; i < n; i++) {
        float v = get(i);
        v = v < 0 ? 0 : v > 1 ? 1 : v;
        float fx = x + w - 1 - (n - 1 - i) * (w - 1) / (float)(slots - 1), fy = y + h - 1 - v * (h - 2);
        if (fill && i)
            for (int xx = (int)px; xx <= (int)fx; xx++) {
                float k = fx > px ? (xx - px) / (fx - px) : 1;
                int yy = (int)(py + (fy - py) * k);
                g.vline(xx, yy, y + h - yy, fc);
            }
        if (i) g.wline(px, py, fx, fy, 1.3f, c);
        px = fx, py = fy;
    }
}
inline void grid(Gfx &g, int x, int y, int w, int h)
{
    for (int k = 1; k < 4; k++) g.hline(x, y + h * k / 4, w, th::mix(th::CARD, th::LINE, 0.5f));
}
inline void kv(Gfx &g, int x, int y, int w, const char *k, const char *v, uint16_t vc = th::TEXT, const IFont *f = nullptr)
{
    if (!f) f = th::f_small();
    g.text(x, y, k, f, th::DIM, lgfx::middle_left);
    g.text(x + w, y, v, f, vc, lgfx::middle_right);
}
inline float temp01(int16_t c10) { return c10 <= -1000 ? 0 : (c10 / 10.0f - 20) / 65.0f; }
inline const char *chip_name(int c) { return c == CHIP_CP ? "Core 1" : "Core 2"; }
}  // namespace sv

// ---------------------------------------------------------------- the CYD (320 x 240)
inline void cyd_sys_tabs(Gfx &g, int tab, uint16_t acc)
{
    const int y = 52, h = 16, w = 50, x0 = 160 - SYS_TABS * w / 2;
    for (int i = 0; i < SYS_TABS; i++) {
        int x = x0 + i * w;
        if (i == tab) g.sround(x + 2, y, w - 4, h, 8, acc);
        g.text(x + w / 2, y + h / 2, SYS_TAB_NAME[i], th::f_small(), i == tab ? 0xFFFF : th::DIM, lgfx::middle_center);
    }
}
inline void cyd_sys_wait(Gfx &g, int x, int y, int w, int h, const char *who)
{
    g.sround(x, y, w, h, 10, th::CARD);
    char b[48];
    snprintf(b, sizeof b, "waiting for the %s...", who);
    g.text(x + w / 2, y + h / 2, b, th::f_small(), th::FAINT, lgfx::middle_center);
}

inline void cyd_sys_overview(Gfx &g, const SysBoard &b, uint16_t acc)
{
    for (int c = 0; c < 2; c++) {
        int x = 6 + c * 157, y = 72, w = 151, h = 164;
        if (!b.have_dyn[c]) { cyd_sys_wait(g, x, y, w, h, sv::chip_name(c)); continue; }
        const SysDyn &d = b.dyn[c];
        const SysStatic &s = b.st[c];
        g.sround(x, y, w, h, 10, th::CARD);
        g.text(x + 10, y + 12, sv::chip_name(c), th::f_body(), th::TEXT, lgfx::middle_left);
        char t[48];
        snprintf(t, sizeof t, "%s  %u MHz", b.have_st[c] ? s.model : "", (unsigned)s.cpu_mhz);
        if (g.textw(t, th::f_small()) > w - 20) snprintf(t, sizeof t, "%s", s.model);
        g.text(x + 10, y + 26, t, th::f_small(), th::DIM, lgfx::middle_left);
        // the big gauge: the cores' load
        int avg = (d.cpu[0] <= 100 && d.cpu[1] <= 100) ? (d.cpu[0] + d.cpu[1]) / 2 : d.cpu[0] <= 100 ? d.cpu[0] : 0;
        int cx = x + 44, cy = y + 72;
        sv::ring(g, cx, cy, 33, 8, avg / 100.0f, avg > 85 ? th::BAD : avg > 60 ? th::WARN : acc, th::CARD2);
        snprintf(t, sizeof t, "%d%%", avg);
        g.text(cx, cy - 3, t, th::f_title(), th::TEXT, lgfx::middle_center);
        g.text(cx, cy + 14, "CPU", th::f_small(), th::DIM, lgfx::middle_center);
        snprintf(t, sizeof t, "%d%% | %d%%", d.cpu[0] <= 100 ? d.cpu[0] : 0, d.cpu[1] <= 100 ? d.cpu[1] : 0);
        g.text(cx, cy + 40, t, th::f_small(), th::FAINT, lgfx::middle_center);
        // three bars: memory, heat, the firmware in its slot
        float ram = d.heap_total ? 1 - d.heap_free / (float)d.heap_total : 0;
        float tf = sv::temp01(d.temp_c10);
        float fl = 0;
        for (int i = 0; i < b.nparts[c]; i++) if (b.parts[c][i].flags & PF_RUNNING) fl = s.app_size / (float)(b.parts[c][i].size ? b.parts[c][i].size : 1);
        struct { float v; uint16_t col; const char *lab; char val[12]; } m[3] = {{ram, th::INFO, "RAM", ""}, {tf, sv::heat(tf), "heat", ""}, {fl, th::GOOD, "app", ""}};
        snprintf(m[0].val, sizeof m[0].val, "%d%%", (int)(ram * 100));
        if (d.temp_c10 > -1000) snprintf(m[1].val, sizeof m[1].val, "%dC", d.temp_c10 / 10); else snprintf(m[1].val, sizeof m[1].val, "-");
        if (s.app_size) snprintf(m[2].val, sizeof m[2].val, "%d%%", (int)(fl * 100)); else snprintf(m[2].val, sizeof m[2].val, "-");
        for (int k = 0; k < 3; k++) {
            int bx = x + 90, yy = y + 42 + k * 26;
            g.text(bx, yy, m[k].lab, th::f_small(), th::DIM, lgfx::middle_left);
            g.text(x + w - 9, yy, m[k].val, th::f_small(), th::TEXT, lgfx::middle_right);
            sv::bar(g, bx, yy + 8, w - 99, 5, m[k].v, m[k].col);
        }
        // the last minute of load, and how long it has run
        int n = b.hn[c] < 60 ? b.hn[c] : 60;
        g.sround(x + 8, y + 122, w - 16, 22, 6, th::BG2);
        sv::graph(g, x + 10, y + 124, w - 20, 18, n, [&](int i) { int k = SYS_HIST - n + i; return (b.h_cpu[c][0][k] + b.h_cpu[c][1][k]) / 200.0f; }, acc, true, 60);
        char up[24];
        fmt_uptime(up, sizeof up, d.uptime_s);
        snprintf(t, sizeof t, "up %s  |  %d tasks", up, d.tasks);
        g.text(x + w / 2, y + 154, t, th::f_small(), th::DIM, lgfx::middle_center);
    }
}

inline void cyd_sys_cpu(Gfx &g, const SysBoard &b, uint16_t acc)
{
    for (int c = 0; c < 2; c++) {
        int x = 6, y = 72 + c * 84, w = 308, h = 80;
        if (!b.have_dyn[c]) { cyd_sys_wait(g, x, y, w, h, sv::chip_name(c)); continue; }
        const SysDyn &d = b.dyn[c];
        const SysStatic &s = b.st[c];
        g.sround(x, y, w, h, 10, th::CARD);
        char t[64];
        snprintf(t, sizeof t, "%s  %u MHz", sv::chip_name(c), (unsigned)s.cpu_mhz);
        g.text(x + 10, y + 11, t, th::f_small(), th::TEXT, lgfx::middle_left);
        uint16_t c1 = th::mix(acc, 0xFFFF, 0.45f);
        // the two cores: a dot of each colour and the number
        int lx = x + w - 10;
        for (int k = 1; k >= 0; k--) {
            snprintf(t, sizeof t, "core %d %d%%", k, d.cpu[k] <= 100 ? d.cpu[k] : 0);
            int tw = g.textw(t, th::f_small());
            g.text(lx, y + 11, t, th::f_small(), th::TEXT, lgfx::middle_right);
            g.scircle(lx - tw - 6, y + 11, 3, k ? c1 : acc);
            lx -= tw + 18;
        }
        int gx = x + 8, gy = y + 21, gw = w - 16, gh = h - 27;
        g.sround(gx, gy, gw, gh, 6, th::BG2);
        sv::grid(g, gx + 2, gy, gw - 4, gh);
        int n = b.hn[c];
        sv::graph(g, gx + 2, gy + 2, gw - 4, gh - 4, n, [&](int i) { return b.h_cpu[c][1][SYS_HIST - n + i] / 100.0f; }, c1, false);
        sv::graph(g, gx + 2, gy + 2, gw - 4, gh - 4, n, [&](int i) { return b.h_cpu[c][0][SYS_HIST - n + i] / 100.0f; }, acc, true);
    }
}

inline void cyd_sys_memory(Gfx &g, const SysBoard &b, uint16_t acc)
{
    for (int c = 0; c < 2; c++) {
        int x = 6, y = 72 + c * 84, w = 308, h = 80;
        if (!b.have_dyn[c]) { cyd_sys_wait(g, x, y, w, h, sv::chip_name(c)); continue; }
        const SysDyn &d = b.dyn[c];
        g.sround(x, y, w, h, 10, th::CARD);
        char t[64], a[16], tot[16];
        fmt_bytes(a, sizeof a, d.heap_free);
        fmt_bytes(tot, sizeof tot, d.heap_total);
        float used = d.heap_total ? 1 - d.heap_free / (float)d.heap_total : 0;
        g.text(x + 10, y + 11, sv::chip_name(c), th::f_small(), th::TEXT, lgfx::middle_left);
        snprintf(t, sizeof t, "%d%% used", (int)(used * 100));
        g.text(x + 186, y + 11, t, th::f_small(), th::DIM, lgfx::middle_right);
        // used | free, with the biggest free piece marked under it
        int bx = x + 10, bw = 176, by = y + 20;
        sv::bar(g, bx, by, bw, 9, used, used > 0.85f ? th::BAD : used > 0.65f ? th::WARN : th::INFO);
        if (d.heap_total) {
            int lx = bx + (int)(bw * used), lw = (int)(bw * d.heap_largest / (float)d.heap_total);
            g.fill(lx, by + 10, lw > 1 ? lw : 1, 2, th::GOOD);
        }
        snprintf(t, sizeof t, "%s free of %s", a, tot);
        g.text(bx, y + 40, t, th::f_small(), th::TEXT, lgfx::middle_left);
        char lg[16], mn[16], dm[16], rt[16];
        fmt_bytes(lg, sizeof lg, d.heap_largest);
        fmt_bytes(mn, sizeof mn, d.heap_min);
        fmt_bytes(dm, sizeof dm, d.dma_free);
        fmt_bytes(rt, sizeof rt, d.rtc_free);
        int frag = d.heap_free ? 100 - (int)(d.heap_largest * 100.0 / d.heap_free) : 0;
        snprintf(t, sizeof t, "biggest %s | %d%% split", lg, frag);
        g.text(bx, y + 53, t, th::f_small(), th::DIM, lgfx::middle_left);
        snprintf(t, sizeof t, "lowest %s | DMA %s", mn, dm);
        g.text(bx, y + 66, t, th::f_small(), th::FAINT, lgfx::middle_left);
        // two minutes of free RAM
        int gx = x + 196, gw = w - 204;
        g.sround(gx, y + 20, gw, h - 26, 6, th::BG2);
        int n = b.hn[c];
        float top = d.heap_total ? d.heap_total / 1024.0f : 320;
        sv::graph(g, gx + 2, y + 22, gw - 4, h - 30, n, [&](int i) { return b.h_heap[c][SYS_HIST - n + i] / top; }, th::GOOD, true);
        g.text(gx + gw - 4, y + h - 12, "free", th::f_small(), th::FAINT, lgfx::middle_right);
    }
}

inline uint16_t part_colour(const SysPart &p, uint16_t acc, int i)
{
    if (p.type == 0) return th::mix(acc, i % 2 ? 0x0000 : 0xFFFF, 0.18f);
    switch (p.subtype) {
        case 0x02: return th::WARN;                  // NVS
        case 0x00: return th::mix(th::WARN, 0, 0.4f); // OTA data
        case 0x01: return th::FAINT;
        default: return th::mix(th::GOOD, 0, 0.15f);
    }
}
inline void cyd_sys_storage(Gfx &g, const SysBoard &b, const Status &st, uint16_t acc)
{
    for (int c = 0; c < 2; c++) {
        int x = 6, y = 72 + c * 62, w = 308, h = 58;
        if (!b.have_st[c]) { cyd_sys_wait(g, x, y, w, h, sv::chip_name(c)); continue; }
        const SysStatic &s = b.st[c];
        g.sround(x, y, w, h, 10, th::CARD);
        char t[80], fs[16];
        fmt_bytes(fs, sizeof fs, s.flash_size);
        snprintf(t, sizeof t, "%s  flash %s  %s  %s %u MHz", sv::chip_name(c), fs, flash_maker(s.flash_id), flash_mode_name(s.flash_mode), (unsigned)s.flash_mhz);
        g.text(x + 10, y + 10, t, th::f_small(), th::TEXT, lgfx::middle_left);
        // the map: every partition where it lies, the running one outlined
        int mx = x + 8, mw = w - 16, my = y + 20, mh = 16;
        g.sround(mx, my, mw, mh, 4, th::BG2);
        float k = s.flash_size ? mw / (float)s.flash_size : 0;
        const char *run_name = "";
        for (int i = 0; i < b.nparts[c]; i++) {
            const SysPart &p = b.parts[c][i];
            int px = mx + (int)(p.off * k), pw = (int)(p.size * k);
            if (pw < 1) pw = 1;
            g.fill(px, my + 1, pw, mh - 2, part_colour(p, acc, i));
            if (pw > g.textw(p.name, th::f_small()) + 4) g.text(px + pw / 2, my + mh / 2, p.name, th::f_small(), 0x0000, lgfx::middle_center);
            if (p.flags & PF_RUNNING) { g.frame(px - 1, my - 1, pw + 2, mh + 2, 2, 0xFFFF); run_name = p.name; }
        }
        // under it: what runs, and how full the firmware's slot is
        uint32_t used = 0;
        for (int i = 0; i < b.nparts[c]; i++) used += b.parts[c][i].size;
        char us[16], ap[16];
        fmt_bytes(us, sizeof us, used);
        fmt_bytes(ap, sizeof ap, s.app_size);
        snprintf(t, sizeof t, "runs %s (%s)  |  %d partitions", run_name, s.app_size ? ap : "?", b.nparts[c]);
        g.text(x + 10, y + 46, t, th::f_small(), th::DIM, lgfx::middle_left);
    }
    // the SD card (in the Cardputer)
    int x = 6, y = 198, w = 308, h = 38;
    g.sround(x, y, w, h, 10, th::CARD);
    const SysDyn &d = b.dyn[CHIP_CP];
    if (!b.have_dyn[CHIP_CP] || !d.sd_total_mb) { g.text(x + w / 2, y + h / 2, "SD card: none", th::f_small(), th::FAINT, lgfx::middle_center); return; }
    float used = 1 - d.sd_free_mb / (float)d.sd_total_mb;
    sv::ring(g, x + 22, y + 19, 14, 5, used, th::INFO, th::CARD2);
    char t[80];
    snprintf(t, sizeof t, "%d%%", (int)(used * 100));
    g.text(x + 22, y + 19, t, th::f_small(), th::TEXT, lgfx::middle_center);
    snprintf(t, sizeof t, "SD card  %s  %.1f GB", d.sd_type == 2 ? "SDHC/SDXC" : "SD", d.sd_total_mb / 1024.0f);
    g.text(x + 44, y + 12, t, th::f_body(), th::TEXT, lgfx::middle_left);
    snprintf(t, sizeof t, "%.1f GB free  |  in Core 1", d.sd_free_mb / 1024.0f);
    g.text(x + 44, y + 28, t, th::f_small(), th::DIM, lgfx::middle_left);
}

inline void cyd_sys_sensors(Gfx &g, const SysBoard &b, const Status &st, uint16_t acc)
{
    const int TW = 100, TH = 80;
    auto tile = [&](int i, const char *title) {
        int x = 6 + (i % 3) * (TW + 4), y = 72 + (i / 3) * (TH + 4);
        g.sround(x, y, TW, TH, 10, th::CARD);
        g.text(x + 8, y + 10, title, th::f_small(), th::DIM, lgfx::middle_left);
        return std::pair<int, int>(x, y);
    };
    char t[48];
    // the two chips' heat
    for (int c = 0; c < 2; c++) {
        auto p = tile(c, c ? "Core 2 heat" : "Core 1 heat");
        const SysDyn &d = b.dyn[c];
        int16_t v = b.have_dyn[c] ? d.temp_c10 : -1000;
        if (v > -1000) snprintf(t, sizeof t, "%.1fC", v / 10.0f); else snprintf(t, sizeof t, "-");
        g.text(p.first + 8, p.second + 28, t, th::f_title(), sv::heat(sv::temp01(v)), lgfx::middle_left);
        int n = b.hn[c];
        sv::graph(g, p.first + 6, p.second + 42, TW - 12, 32, n, [&](int i) { return sv::temp01(b.h_temp[c][SYS_HIST - n + i]); }, sv::heat(sv::temp01(v)), true);
    }
    // the battery
    {
        auto p = tile(2, "Battery");
        const SysDyn &d = b.dyn[CHIP_CP];
        if (b.have_dyn[CHIP_CP] && d.batt_pct >= 0) {
            snprintf(t, sizeof t, "%d%%", d.batt_pct);
            g.text(p.first + 8, p.second + 28, t, th::f_title(), d.batt_pct < 20 ? th::BAD : th::GOOD, lgfx::middle_left);
            snprintf(t, sizeof t, "%.2f V%s", d.batt_mv / 1000.0f, d.charging ? " USB" : "");
            g.text(p.first + TW - 8, p.second + 29, t, th::f_small(), th::DIM, lgfx::middle_right);
            int n = b.hn[CHIP_CP];
            sv::graph(g, p.first + 6, p.second + 42, TW - 12, 32, n, [&](int i) { return (b.h_batt[SYS_HIST - n + i] - 3300) / 1000.0f; }, th::GOOD, true);
        } else g.text(p.first + TW / 2, p.second + 44, "-", th::f_title(), th::FAINT, lgfx::middle_center);
    }
    // the CYD's light sensor (the reading falls as the light grows)
    {
        auto p = tile(3, "Light (Core 2)");
        const SysDyn &d = b.dyn[CHIP_CYD];
        if (b.have_dyn[CHIP_CYD] && d.light != 0xFFFF) {
            float lux = 1 - d.light / 4095.0f;
            snprintf(t, sizeof t, "%d%%", (int)(lux * 100));
            g.text(p.first + 8, p.second + 28, t, th::f_title(), th::TEXT, lgfx::middle_left);
            // a little sun that grows with it
            int cx = p.first + TW - 22, cy = p.second + 28, r = 4 + (int)(5 * lux);
            g.scircle(cx, cy, r, th::mix(th::FAINT, th::WARN, lux));
            int n = b.hn[CHIP_CYD];
            sv::graph(g, p.first + 6, p.second + 42, TW - 12, 32, n, [&](int i) { return 1 - b.h_light[SYS_HIST - n + i] / 4095.0f; }, th::WARN, true);
        } else g.text(p.first + TW / 2, p.second + 44, "-", th::f_title(), th::FAINT, lgfx::middle_center);
    }
    // the accelerometer: which way is down
    {
        auto p = tile(4, "Motion");
        const SysDyn &d = b.dyn[CHIP_CP];
        int cx = p.first + 28, cy = p.second + 48, R = 19;
        g.ring(cx, cy, R, 2, th::CARD2);
        g.hline(cx - R, cy, 2 * R, th::CARD2);
        g.vline(cx, cy - R, 2 * R, th::CARD2);
        if (b.have_dyn[CHIP_CP] && d.accel[0] != 0x7FFF) {
            float ax = d.accel[0] / 1000.0f, ay = d.accel[1] / 1000.0f, az = d.accel[2] / 1000.0f;
            float bx = fmaxf(-1, fminf(1, -ay)), by = fmaxf(-1, fminf(1, ax));
            g.scircle(cx + (int)(bx * (R - 5)), cy + (int)(by * (R - 5)), 5, acc);
            snprintf(t, sizeof t, "%.2f g", sqrtf(ax * ax + ay * ay + az * az));
            g.text(p.first + TW - 8, p.second + 36, t, th::f_small(), th::TEXT, lgfx::middle_right);
            float tilt = acosf(fmaxf(-1, fminf(1, az / fmaxf(0.01f, sqrtf(ax * ax + ay * ay + az * az))))) * 57.3f;
            snprintf(t, sizeof t, "tilt %.0f", tilt);
            g.text(p.first + TW - 8, p.second + 52, t, th::f_small(), th::DIM, lgfx::middle_right);
        } else g.text(p.first + TW - 8, p.second + 44, "no sensor", th::f_small(), th::FAINT, lgfx::middle_right);
    }
    // the radios
    {
        auto p = tile(5, "Radios");
        const SysDyn &a = b.dyn[CHIP_CP], &c = b.dyn[CHIP_CYD];
        g.text(p.first + 8, p.second + 25, "Core 1", th::f_small(), th::FAINT, lgfx::middle_left);
        if (st.wifi == 2) snprintf(t, sizeof t, "Wi-Fi %d dBm", st.rssi);
        else snprintf(t, sizeof t, "%s", st.wifi == 1 ? "joining Wi-Fi" : "Wi-Fi off");
        g.text(p.first + 8, p.second + 38, t, th::f_small(), th::TEXT, lgfx::middle_left);
        g.text(p.first + 8, p.second + 54, "Core 2", th::f_small(), th::FAINT, lgfx::middle_left);
        g.text(p.first + 8, p.second + 67, b.have_dyn[CHIP_CYD] ? radio_name(c.radio) : "-", th::f_small(), th::TEXT, lgfx::middle_left);
        (void)a;
    }
}

inline void cyd_sys_chip(Gfx &g, const SysBoard &b)
{
    int x = 6, y = 72, w = 308, h = 164;
    g.sround(x, y, w, h, 10, th::CARD);
    const int C1 = 204, C2 = 306;
    g.text(C1, y + 10, "Core 1", th::f_small(), th::TEXT, lgfx::middle_right);
    g.text(C2, y + 10, "Core 2", th::f_small(), th::TEXT, lgfx::middle_right);
    struct Row { const char *k; char v[2][24]; } rows[13];
    for (int c = 0; c < 2; c++) {
        const SysStatic &s = b.st[c];
        const SysDyn &d = b.dyn[c];
        char a[16];
        int n = 0;
        auto put = [&](const char *k, const char *fmt, ...) {
            rows[n].k = k;
            va_list ap;
            va_start(ap, fmt);
            if (b.have_st[c]) vsnprintf(rows[n].v[c], sizeof rows[n].v[c], fmt, ap); else snprintf(rows[n].v[c], sizeof rows[n].v[c], "-");
            va_end(ap);
            n++;
        };
        put("chip", "%s", s.model);
        put("revision", "%d.%d", s.rev_major, s.rev_minor);
        put("cores", "%d x %u MHz", s.cores, (unsigned)s.cpu_mhz);
        put("crystal / bus", "%u / %u MHz", (unsigned)s.xtal_mhz, (unsigned)s.apb_mhz);
        fmt_bytes(a, sizeof a, s.flash_size);
        put("flash", "%s %s", a, flash_maker(s.flash_id));
        put("flash bus", "%s %u MHz", flash_mode_name(s.flash_mode), (unsigned)s.flash_mhz);
        fmt_bytes(a, sizeof a, s.ram_total);
        put("RAM", "%s%s", a, s.psram_size ? " +PSRAM" : "");
        put("radios", "%s%s%s", (s.features & FEAT_WIFI) ? "WiFi " : "", (s.features & FEAT_BT) ? "BT " : "", (s.features & FEAT_BLE) ? "BLE" : "");
        put("MAC", "%02x%02x.%02x%02x.%02x%02x", s.mac[0], s.mac[1], s.mac[2], s.mac[3], s.mac[4], s.mac[5]);
        put("display SPI", "%u MHz", (unsigned)(s.display_hz / 1000000));
        put("drawing", "%d fps, %.1f ms", d.fps, d.frame_us / 1000.0f);
        put("link speed", "%.1f Mbaud", d.link_baud / 1e6f);
        put("link in/out", "%.1f/%.1f KB/s", d.link_rx / 1024.0f, d.link_tx / 1024.0f);
        put("last reset", "%s", reset_name(s.reset_reason));
    }
    for (int r = 0; r < 13; r++) {
        int yy = y + 22 + r * 11;
        if (r % 2 == 0) g.fill(x + 4, yy - 5, w - 8, 11, th::mix(th::CARD, th::CARD2, 0.35f));
        g.text(x + 8, yy, rows[r].k, th::f_small(), th::DIM, lgfx::middle_left);
        g.text(C1, yy, rows[r].v[0], th::f_small(), th::TEXT, lgfx::middle_right);
        g.text(C2, yy, rows[r].v[1], th::f_small(), th::TEXT, lgfx::middle_right);
    }
}

inline void cyd_draw_sys(Gfx &g, const Status &st, const SysBoard &b, int tab, uint16_t acc)
{
    static const char *const SUB[SYS_TABS] = {"both chips, live", "the cores, two minutes", "RAM: what is free, what is in pieces",
                                              "the flash, partition by partition", "heat, power, light, motion, radios", "what each chip is"};
    tab = tab < 0 || tab >= SYS_TABS ? 0 : tab;
    cyd_header(g, st, I_CHART, acc, "System", SUB[tab]);
    cyd_sys_tabs(g, tab, acc);
    switch (tab) {
        case SYS_OVERVIEW: cyd_sys_overview(g, b, acc); break;
        case SYS_CPU: cyd_sys_cpu(g, b, acc); break;
        case SYS_MEMORY: cyd_sys_memory(g, b, acc); break;
        case SYS_STORAGE: cyd_sys_storage(g, b, st, acc); break;
        case SYS_SENSORS: cyd_sys_sensors(g, b, st, acc); break;
        case SYS_CHIP: cyd_sys_chip(g, b); break;
    }
}

// ---------------------------------------------------------------- the Cardputer (240 x 135)
// the rows of the list a tab shows on the Cardputer (for scrolling: how many)
inline int cp_sys_rows(const SysBoard &b, int tab, int chip)
{
    switch (tab) {
        case SYS_CPU: return b.ntasks[chip];
        case SYS_STORAGE: return b.nparts[chip];
        case SYS_CHIP: return 16;
        default: return 0;
    }
}
inline void cp_sys_tabs(Gfx &g, int tab, uint16_t acc)
{
    const int y = 15, h = 13, w = 40;
    for (int i = 0; i < SYS_TABS; i++) {
        int x = i * w;
        if (i == tab) g.sround(x + 1, y, w - 2, h, 6, acc);
        g.text(x + w / 2, y + h / 2, SYS_TAB_SHORT[i], th::f_small(), i == tab ? 0xFFFF : th::DIM, lgfx::middle_center);
    }
}
inline void cp_sys_chip_switch(Gfx &g, int chip, uint16_t acc, const char *what)
{
    char t[48];
    snprintf(t, sizeof t, "%s  |  %s", what, chip ? "Core 2" : "Core 1");
    g.text(6, 37, t, th::f_small(), th::TEXT, lgfx::middle_left);
    g.text(234, 37, "Tab: other chip", th::f_small(), th::FAINT, lgfx::middle_right);
}
inline void cp_draw_sys(Gfx &g, const Status &st, const SysBoard &b, int tab, int chip, int scroll, uint16_t acc)
{
    g.fill(0, 0, 240, 135, th::BG);
    cp_status_bar(g, st, "System", acc);
    cp_sys_tabs(g, tab, acc);
    char t[64], a[16], c2[16];
    switch (tab) {
        case SYS_OVERVIEW: {
            for (int c = 0; c < 2; c++) {
                int x = 4 + c * 118, y = 32, w = 114, h = 72;
                g.sround(x, y, w, h, 8, th::CARD);
                g.text(x + 7, y + 9, sv::chip_name(c), th::f_small(), th::TEXT, lgfx::middle_left);
                if (!b.have_dyn[c]) { g.text(x + w / 2, y + 40, "waiting...", th::f_small(), th::FAINT, lgfx::middle_center); continue; }
                const SysDyn &d = b.dyn[c];
                if (d.temp_c10 > -1000) { snprintf(t, sizeof t, "%dC", d.temp_c10 / 10); g.text(x + w - 7, y + 9, t, th::f_small(), sv::heat(sv::temp01(d.temp_c10)), lgfx::middle_right); }
                for (int k = 0; k < 2; k++) {
                    int yy = y + 22 + k * 11;
                    snprintf(t, sizeof t, "core %d", k);
                    g.text(x + 7, yy, t, th::f_small(), th::FAINT, lgfx::middle_left);
                    int v = d.cpu[k] <= 100 ? d.cpu[k] : 0;
                    sv::bar(g, x + 47, yy - 3, 40, 6, v / 100.0f, v > 85 ? th::BAD : acc);
                    snprintf(t, sizeof t, "%d%%", v);
                    g.text(x + w - 7, yy, t, th::f_small(), th::DIM, lgfx::middle_right);
                }
                float used = d.heap_total ? 1 - d.heap_free / (float)d.heap_total : 0;
                g.text(x + 7, y + 44, "RAM", th::f_small(), th::FAINT, lgfx::middle_left);
                sv::bar(g, x + 47, y + 41, 40, 6, used, th::INFO);
                snprintf(t, sizeof t, "%d%%", (int)(used * 100));
                g.text(x + w - 7, y + 44, t, th::f_small(), th::DIM, lgfx::middle_right);
                fmt_uptime(c2, sizeof c2, d.uptime_s);
                fmt_bytes(a, sizeof a, d.heap_free);
                snprintf(t, sizeof t, "up %s | %s", c2, a);
                g.text(x + 7, y + 60, t, th::f_small(), th::FAINT, lgfx::middle_left);
            }
            // the battery and the link between them
            const SysDyn &d = b.dyn[CHIP_CP];
            int y = 108;
            g.sround(4, y, 232, 24, 8, th::CARD);
            if (b.have_dyn[CHIP_CP]) {
                snprintf(t, sizeof t, "battery %d%%  %.2f V%s", d.batt_pct, d.batt_mv / 1000.0f, d.charging ? "  USB" : "");
                g.text(10, y + 12, t, th::f_small(), th::TEXT, lgfx::middle_left);
                snprintf(t, sizeof t, "link %.0fM  %.1f KB/s", d.link_baud / 1e6f, (d.link_rx + d.link_tx) / 1024.0f);
                g.text(230, y + 12, t, th::f_small(), st.link_ok ? th::GOOD : th::BAD, lgfx::middle_right);
            }
            break;
        }
        case SYS_CPU: {
            cp_sys_chip_switch(g, chip, acc, "Tasks");
            g.text(6, 49, "task", th::f_small(), th::FAINT, lgfx::middle_left);
            g.text(78, 49, "c", th::f_small(), th::FAINT, lgfx::middle_center);
            g.text(96, 49, "pri", th::f_small(), th::FAINT, lgfx::middle_center);
            g.text(130, 49, "CPU", th::f_small(), th::FAINT, lgfx::middle_center);
            g.text(234, 49, "stack", th::f_small(), th::FAINT, lgfx::middle_right);
            int n = b.ntasks[chip];
            for (int r = 0; r < 7 && scroll + r < n; r++) {
                const SysTask &k = b.tasks[chip][scroll + r];
                int y = 61 + r * 10;
                char nm[11];
                snprintf(nm, sizeof nm, "%s", k.name);
                g.text(6, y, nm, th::f_small(), k.state == 0 ? acc : th::TEXT, lgfx::middle_left);
                g.text(78, y, k.core == 2 ? "-" : k.core ? "1" : "0", th::f_small(), th::DIM, lgfx::middle_center);
                snprintf(t, sizeof t, "%d", k.prio);
                g.text(96, y, t, th::f_small(), th::DIM, lgfx::middle_center);
                if (k.cpu <= 100) {
                    sv::bar(g, 110, y - 3, 40, 6, k.cpu / 100.0f, k.cpu > 70 ? th::WARN : acc);
                    snprintf(t, sizeof t, "%d%%", k.cpu);
                    g.text(180, y, t, th::f_small(), th::TEXT, lgfx::middle_right);
                } else g.text(130, y, "-", th::f_small(), th::FAINT, lgfx::middle_center);
                fmt_bytes(a, sizeof a, k.stack_free);
                g.text(234, y, a, th::f_small(), k.stack_free < 512 ? th::BAD : th::DIM, lgfx::middle_right);
            }
            if (!n) g.text(120, 90, "waiting...", th::f_small(), th::FAINT, lgfx::middle_center);
            if (chip == CHIP_CYD && n) g.text(120, 131, "Core 2: only idle and loop timed", th::f_small(), th::FAINT, lgfx::middle_center);
            break;
        }
        case SYS_MEMORY: {
            g.text(6, 37, "RAM", th::f_small(), th::TEXT, lgfx::middle_left);
            g.text(150, 37, "Core 1", th::f_small(), th::DIM, lgfx::middle_right);
            g.text(234, 37, "Core 2", th::f_small(), th::DIM, lgfx::middle_right);
            struct R { const char *k; uint32_t v[2]; } rows[8] = {};
            const SysDyn &p = b.dyn[0], &q = b.dyn[1];
            rows[0] = {"free now", {p.heap_free, q.heap_free}};
            rows[1] = {"lowest ever", {p.heap_min, q.heap_min}};
            rows[2] = {"biggest piece", {p.heap_largest, q.heap_largest}};
            rows[3] = {"in all", {p.heap_total, q.heap_total}};
            rows[4] = {"DMA-able free", {p.dma_free, q.dma_free}};
            rows[5] = {"RTC RAM free", {p.rtc_free, q.rtc_free}};
            rows[6] = {"PSRAM free", {p.psram_free, q.psram_free}};
            for (int r = 0; r < 7; r++) {
                int y = 50 + r * 11;
                g.text(6, y, rows[r].k, th::f_small(), th::DIM, lgfx::middle_left);
                for (int c = 0; c < 2; c++) {
                    if (!b.have_dyn[c]) continue;
                    fmt_bytes(a, sizeof a, rows[r].v[c]);
                    g.text(c ? 234 : 150, y, (r >= 5 && !rows[r].v[c]) ? "-" : a, th::f_small(), th::TEXT, lgfx::middle_right);
                }
            }
            int y = 128;
            g.text(6, y, "in pieces", th::f_small(), th::DIM, lgfx::middle_left);
            for (int c = 0; c < 2; c++) {
                if (!b.have_dyn[c] || !b.dyn[c].heap_free) continue;
                snprintf(t, sizeof t, "%d%%", 100 - (int)(b.dyn[c].heap_largest * 100.0 / b.dyn[c].heap_free));
                g.text(c ? 234 : 150, y, t, th::f_small(), th::TEXT, lgfx::middle_right);
            }
            break;
        }
        case SYS_STORAGE: {
            cp_sys_chip_switch(g, chip, acc, "Flash");
            int n = b.nparts[chip];
            for (int r = 0; r < 8 && scroll + r < n; r++) {
                const SysPart &p = b.parts[chip][scroll + r];
                int y = 50 + r * 11;
                if (p.flags & PF_RUNNING) g.scircle(4, y, 2, acc);
                g.text(9, y, p.name, th::f_small(), (p.flags & PF_RUNNING) ? acc : th::TEXT, lgfx::middle_left);
                fmt_bytes(a, sizeof a, p.size);
                g.text(112, y, a, th::f_small(), th::DIM, lgfx::middle_right);
                g.text(120, y, p.type == 0 ? ((p.flags & PF_APP) ? p.app : "(empty)") : part_type_name(p.type, p.subtype), th::f_small(),
                       p.type == 0 ? th::TEXT : th::FAINT, lgfx::middle_left);
            }
            if (!n) g.text(120, 90, "waiting...", th::f_small(), th::FAINT, lgfx::middle_center);
            break;
        }
        case SYS_SENSORS: {
            const SysDyn &p = b.dyn[0], &q = b.dyn[1];
            int y = 38;
            auto row = [&](const char *k, const char *v) { sv::kv(g, 6, y, 228, k, v); y += 11; };
            if (p.temp_c10 > -1000) snprintf(t, sizeof t, "%.1f C", p.temp_c10 / 10.0f); else snprintf(t, sizeof t, "-");
            row("Core 1 heat", b.have_dyn[0] ? t : "-");
            if (q.temp_c10 > -1000) snprintf(t, sizeof t, "%.1f C (rough on this chip)", q.temp_c10 / 10.0f); else snprintf(t, sizeof t, "-");
            row("Core 2 heat", b.have_dyn[1] ? t : "-");
            snprintf(t, sizeof t, "%d%%  %.2f V%s", p.batt_pct, p.batt_mv / 1000.0f, p.charging ? "  on USB" : "");
            row("battery", b.have_dyn[0] ? t : "-");
            snprintf(t, sizeof t, "%d%%  (reading %d)", (int)((1 - q.light / 4095.0f) * 100), q.light);
            row("light (Core 2)", b.have_dyn[1] && q.light != 0xFFFF ? t : "-");
            if (p.accel[0] != 0x7FFF) snprintf(t, sizeof t, "%.2f  %.2f  %.2f g", p.accel[0] / 1000.0f, p.accel[1] / 1000.0f, p.accel[2] / 1000.0f);
            else snprintf(t, sizeof t, "no sensor");
            row("acceleration", b.have_dyn[0] ? t : "-");
            snprintf(t, sizeof t, "%s%s", st.wifi == 2 ? "connected " : st.wifi ? "joining" : "off", st.wifi == 2 ? st.ssid : "");
            row("Wi-Fi", t);
            if (st.wifi == 2) { snprintf(t, sizeof t, "%d dBm  %s", st.rssi, st.ip); row("signal", t); }
            row("Core 2 radio", b.have_dyn[1] ? radio_name(q.radio) : "-");
            break;
        }
        case SYS_CHIP: {
            cp_sys_chip_switch(g, chip, acc, "Chip");
            if (!b.have_st[chip]) { g.text(120, 90, "waiting...", th::f_small(), th::FAINT, lgfx::middle_center); break; }
            const SysStatic &s = b.st[chip];
            const SysDyn &d = b.dyn[chip];
            struct KV { const char *k; char v[48]; } rows[16];
            int n = 0;
            auto add = [&](const char *k, const char *fmt, ...) {
                rows[n].k = k;
                va_list ap;
                va_start(ap, fmt);
                vsnprintf(rows[n].v, sizeof rows[n].v, fmt, ap);
                va_end(ap);
                n++;
            };
            add("board", "%s", s.board);
            add("chip", "%s rev %d.%d, %d cores", s.model, s.rev_major, s.rev_minor, s.cores);
            add("clocks", "CPU %u  bus %u  xtal %u MHz", (unsigned)s.cpu_mhz, (unsigned)s.apb_mhz, (unsigned)s.xtal_mhz);
            fmt_bytes(a, sizeof a, s.flash_size);
            add("flash", "%s %s, id %06X", a, flash_maker(s.flash_id), (unsigned)(s.flash_id & 0xFFFFFF));
            add("flash bus", "%s at %u MHz", flash_mode_name(s.flash_mode), (unsigned)s.flash_mhz);
            fmt_bytes(a, sizeof a, s.ram_total);
            fmt_bytes(c2, sizeof c2, s.psram_size);
            add("RAM", "%s inside%s%s", a, s.psram_size ? ", PSRAM " : ", no PSRAM", s.psram_size ? c2 : "");
            add("radios", "%s%s%s", (s.features & FEAT_WIFI) ? "Wi-Fi 2.4 GHz  " : "", (s.features & FEAT_BT) ? "Bluetooth  " : "", (s.features & FEAT_BLE) ? "BLE" : "");
            add("MAC", "%02X:%02X:%02X:%02X:%02X:%02X", s.mac[0], s.mac[1], s.mac[2], s.mac[3], s.mac[4], s.mac[5]);
            add("software", "%s", s.sdk);
            add("firmware", "%s, built %s", s.app, s.built);
            fmt_bytes(a, sizeof a, s.app_size);
            add("its size", "%s", s.app_size ? a : "?");
            add("display", "%dx%d, SPI %u MHz", s.display_w, s.display_h, (unsigned)(s.display_hz / 1000000));
            add("drawing", "%d fps, %.1f ms a frame (no GPU)", d.fps, d.frame_us / 1000.0f);
            add("link speed", "%.1f Mbaud (it can carry about %u KB/s)", d.link_baud / 1e6f, (unsigned)(d.link_baud / 10 / 1024));
            add("link", "in %.1f  out %.1f KB/s, %d frames/s", d.link_rx / 1024.0f, d.link_tx / 1024.0f, d.link_frames);
            add("link errors", "%d", d.link_errors);
            add("last reset", "%s", reset_name(s.reset_reason));
            for (int r = 0; r < 8 && scroll + r < n; r++) {
                int y = 50 + r * 11;
                g.text(6, y, rows[scroll + r].k, th::f_small(), th::DIM, lgfx::middle_left);
                g.text(234, y, rows[scroll + r].v, th::f_small(), th::TEXT, lgfx::middle_right);
            }
            break;
        }
    }
}
