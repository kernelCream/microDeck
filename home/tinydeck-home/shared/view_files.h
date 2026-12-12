// Files: both screens (the PC preview draws them too).
//   a folder   rows from a MenuView: a window of the folder around the pick, each row's kind (FK_*) in the
//              high nibble of its flags; the Cardputer keeps compact rows, the CYD big touchable ones with
//              the whole path above them
//   a file     its lines (text, or a hex dump in a fixed-width font), scrolled
// Grey until picked: the picked row, and its icon, take the accent.
#pragma once
#include "view_home.h"
#include "link.h"
#include <string.h>
#include <stdio.h>

inline int fk_icon(uint8_t flags)
{
    switch (flags >> 4) {
        case FK_DIR: return I_FOLDER;
        case FK_SD: return I_SD;
        case FK_SNAKE: return I_SNAKE;
        case FK_TERM: return I_TERM;
        case FK_FLASH: case FK_PART: return I_CHIP;
        case FK_APP: return I_CODE;
        default: return I_DOC;
    }
}

// where a folder's window sits in the whole folder (sent with its page: base in sub + flags, total in arg)
struct FilesPos { int base, total; };

// ================================================================ the Cardputer (240 x 135)
inline void cp_draw_files(Gfx &g, const Status &st, const MenuView &m, float hl, uint16_t acc, FilesPos pos, const char *note)
{
    g.fill(0, 0, 240, 135, th::BG);
    cp_status_bar(g, st, nullptr, acc);
    draw_icon(g, I_FOLDER, 15, 25, 13, acc, th::BG);
    // the folder's name, cut to leave room for the count
    char b[32], cnt[16] = "";
    if (pos.total > 6) snprintf(cnt, sizeof cnt, "%d/%d", pos.base + m.sel + 1, pos.total);
    int room = 206 - (cnt[0] ? g.textw(cnt, th::f_small()) + 8 : 0);
    snprintf(b, sizeof b, "%s", m.title);
    while (strlen(b) > 1 && g.textw(b, th::f_body()) > room) b[strlen(b) - 1] = 0;
    g.text(26, 25, b, th::f_body(), th::TEXT, lgfx::middle_left);
    if (cnt[0]) g.text(232, 25, cnt, th::f_small(), th::FAINT, lgfx::middle_right);
    const int Y0 = 36, RH = 16, ROWS = 6;
    if (m.n == 0) {
        g.text(120, 76, note && note[0] ? note : "Nothing here", th::f_body(), th::DIM, lgfx::middle_center);
        return;
    }
    float hy = Y0 + (hl - m.top) * RH;
    if (hy > Y0 - RH && hy < Y0 + ROWS * RH) g.sround(4, (int)hy, 232, RH - 1, 6, th::mix(th::CARD, acc, 0.28f));
    for (int r = 0; r < ROWS && m.top + r < m.n; r++) {
        const MenuView::Item &it = m.items[m.top + r];
        int y = Y0 + r * RH + RH / 2;
        bool on = m.top + r == m.sel;
        if (it.flags & MI_HEADER) {
            g.text(10, y, it.label, th::f_small(), th::mix(th::FAINT, acc, 0.45f), lgfx::middle_left);
            continue;
        }
        bool faint = (it.flags & MI_DISABLED) || it.label[0] == '.';
        uint16_t c = faint ? th::FAINT : on ? th::TEXT : th::mix(th::DIM, th::TEXT, 0.4f);
        draw_icon(g, fk_icon(it.flags), 16, y, 11, on ? acc : th::FAINT, th::BG);
        int vw = it.value[0] ? g.textw(it.value, th::f_small()) + 8 : 0;
        snprintf(b, sizeof b, "%s", it.label);
        bool cut = false;
        while (strlen(b) > 1 && g.textw(b, th::f_body()) > 232 - vw - 31) { b[strlen(b) - 1] = 0; cut = true; }
        if (cut && strlen(b) > 2) { b[strlen(b) - 2] = 0; strcat(b, ".."); }
        g.text(27, y, b, th::f_body(), c, lgfx::middle_left);
        if (it.value[0]) g.text(232, y, it.value, th::f_small(), on ? acc : th::FAINT, lgfx::middle_right);
    }
    if (pos.total > ROWS) {   // where this is in the whole folder
        int h = ROWS * RH * ROWS / pos.total;
        if (h < 6) h = 6;
        int at = pos.base + m.top, y = Y0 + (ROWS * RH - h) * at / (pos.total - ROWS > 0 ? pos.total - ROWS : 1);
        g.fill(238, y, 2, h, th::LINE);
    }
}

// a file's lines: lines[i] is the i-th line on show (first: the number of the first), n of them
inline void cp_draw_fview(Gfx &g, const Status &st, const char *name, const char *info, const char *const *lines, const int *lens, int n, bool mono,
                          int pct, uint16_t acc)
{
    g.fill(0, 0, 240, 135, th::BG);
    cp_status_bar(g, st, nullptr, acc);
    draw_icon(g, I_DOC, 15, 25, 13, acc, th::BG);
    char b[64];
    snprintf(b, sizeof b, "%s", name);
    char pc[8];
    snprintf(pc, sizeof pc, "%d%%", pct);
    while (strlen(b) > 1 && g.textw(b, th::f_body()) > 200 - g.textw(pc, th::f_small())) b[strlen(b) - 1] = 0;
    g.text(26, 25, b, th::f_body(), th::TEXT, lgfx::middle_left);
    g.text(232, 25, pc, th::f_small(), th::FAINT, lgfx::middle_right);
    const IFont *f = mono ? (const IFont *)&F::Font0 : th::f_small();
    int lh = mono ? 11 : 11, y = 40;
    for (int i = 0; i < n && y < 134; i++, y += lh) {
        int k = lens[i] < 63 ? lens[i] : 63;
        memcpy(b, lines[i], k);
        b[k] = 0;
        g.text(6, y, b, f, mono ? th::mix(th::DIM, th::TEXT, 0.5f) : th::TEXT, lgfx::middle_left);
    }
    if (n == 0) g.text(120, 80, info, th::f_small(), th::DIM, lgfx::middle_center);
}

// ================================================================ the CYD (320 x 240)
inline void files_header(Gfx &g, const Status &st, int icon, uint16_t acc, const char *title, const char *sub)
{
    g.vgrad(0, 0, 320, 240, th::mix(th::BG, acc, 0.06f), th::BG);
    g.text(14, 26, "<", th::f_title(), th::FAINT, lgfx::middle_center);
    g.sround(26, 10, 32, 32, 9, acc);
    draw_icon(g, icon, 42, 26, 20, 0xFFFF, acc);
    char hm[8];
    fmt_clock(st, hm, sizeof hm, nullptr, 0);
    int tw = 236 - g.textw(hm, th::f_body());
    char b[48];
    snprintf(b, sizeof b, "%s", title);
    while (strlen(b) > 1 && g.textw(b, th::f_title()) > tw) b[strlen(b) - 1] = 0;
    g.text(66, sub && sub[0] ? 19 : 27, b, th::f_title(), th::TEXT, lgfx::middle_left);
    if (sub && sub[0]) {
        // a long path keeps its end: where you are matters more than where it starts
        const char *s = sub;
        while (strlen(s) > 4 && g.textw(s, th::f_small()) > tw) s++;
        g.text(66, 37, s, th::f_small(), th::DIM, lgfx::middle_left);
    }
    g.text(306, 26, hm, th::f_body(), th::DIM, lgfx::middle_right);
}

constexpr int FILES_Y0 = 56, FILES_RH = 29, FILES_ROWS = 6;
inline int files_cyd_top(const MenuView &m)   // the first row on show (the CYD's touch uses it too)
{
    int top = m.sel - 1 > 0 ? m.sel - 1 : 0;
    if (top > m.n - FILES_ROWS) top = m.n - FILES_ROWS > 0 ? m.n - FILES_ROWS : 0;
    return top;
}

inline void cyd_draw_files(Gfx &g, const Status &st, const MenuView &m, float hl, uint16_t acc, const char *path, FilesPos pos)
{
    files_header(g, st, I_FOLDER, acc, m.title, path);
    if (m.n == 0) {
        g.text(160, 130, "This folder is empty", th::f_body(), th::DIM, lgfx::middle_center);
        return;
    }
    int top = files_cyd_top(m);
    float hy = FILES_Y0 + (hl - top) * FILES_RH;
    if (hy > FILES_Y0 - FILES_RH && hy < FILES_Y0 + FILES_ROWS * FILES_RH) g.sround(10, (int)hy + 1, 300, FILES_RH - 3, 9, th::mix(th::CARD, acc, 0.3f));
    char b[40];
    for (int r = 0; r < FILES_ROWS && top + r < m.n; r++) {
        const MenuView::Item &it = m.items[top + r];
        int y = FILES_Y0 + r * FILES_RH + FILES_RH / 2;
        bool on = top + r == m.sel;
        if (it.flags & MI_HEADER) {
            g.text(20, y + 2, it.label, th::f_small(), th::mix(th::FAINT, acc, 0.45f), lgfx::middle_left);
            g.hline(20 + g.textw(it.label, th::f_small()) + 8, y + 2, 270 - g.textw(it.label, th::f_small()), th::LINE);
            continue;
        }
        if (!on) g.hline(48, y + FILES_RH / 2, 250, th::mix(th::BG2, th::LINE, 0.5f));
        bool faint = (it.flags & MI_DISABLED) || it.label[0] == '.';
        uint16_t c = faint ? th::FAINT : on ? th::TEXT : th::DIM;
        draw_icon(g, fk_icon(it.flags), 32, y, 17, on ? acc : th::mix(th::FAINT, th::DIM, 0.5f), th::BG);
        int vw = it.value[0] ? g.textw(it.value, th::f_small()) + 12 : 0;
        snprintf(b, sizeof b, "%s", it.label);
        bool cut = false;
        while (strlen(b) > 1 && g.textw(b, th::f_body()) > 246 - vw) { b[strlen(b) - 1] = 0; cut = true; }
        if (cut && strlen(b) > 2) { b[strlen(b) - 2] = 0; strcat(b, ".."); }
        g.text(50, y, b, th::f_body(), c, lgfx::middle_left);
        if (it.value[0]) g.text(298, y, it.value, th::f_small(), on ? acc : th::FAINT, lgfx::middle_right);
    }
    if (pos.total > FILES_ROWS) {
        int h = FILES_ROWS * FILES_RH * FILES_ROWS / pos.total;
        if (h < 8) h = 8;
        int at = pos.base + top, y = FILES_Y0 + (FILES_ROWS * FILES_RH - h) * at / (pos.total - FILES_ROWS > 0 ? pos.total - FILES_ROWS : 1);
        g.sround(313, y, 3, h, 1, th::LINE);
    }
}

// text: "#name\n#details\n" then the lines on show
inline void cyd_draw_fview(Gfx &g, const Status &st, const char *text, uint16_t acc, bool mono, int pct)
{
    char name[48] = "", info[64] = "";
    const char *p = text;
    for (int k = 0; k < 2 && *p == '#'; k++) {
        const char *e = strchr(p, '\n');
        int n = e ? (int)(e - p - 1) : (int)strlen(p + 1);
        char *dst = k == 0 ? name : info;
        int cap = k == 0 ? (int)sizeof name : (int)sizeof info;
        snprintf(dst, cap, "%.*s", n < cap - 1 ? n : cap - 1, p + 1);
        p = e ? e + 1 : p + strlen(p);
    }
    files_header(g, st, I_DOC, acc, name, info);
    const IFont *f = mono ? (const IFont *)&F::Font0 : th::f_small();
    int lh = mono ? 12 : 13, y = 60;
    while (*p && y < 236) {
        const char *e = strchr(p, '\n');
        int n = e ? (int)(e - p) : (int)strlen(p);
        char b[96];
        snprintf(b, sizeof b, "%.*s", n < 95 ? n : 95, p);
        g.text(14, y, b, f, mono ? th::mix(th::DIM, th::TEXT, 0.5f) : th::TEXT, lgfx::middle_left);
        y += lh;
        if (!e) break;
        p = e + 1;
    }
    // how far through
    if (pct >= 0) {
        int h = 178, k = h * (pct > 100 ? 100 : pct) / 100;
        g.sround(313, 54, 3, h, 1, th::mix(th::BG, th::LINE, 0.5f));
        g.sround(313, 54 + (k > 12 ? k - 12 : 0), 3, 12, 1, th::LINE);
    }
}
