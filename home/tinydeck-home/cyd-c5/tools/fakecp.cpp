// The Cardputer's side of the link, on the PC: writes the frames that put the CYD on a page to stdout
// (c5link.py sends them to the CYD-C5 over USB). Real structs from link.h / model.h, so the sizes and
// layout are the ones the chips use.
//   fakecp <page> [sel]     page: home, menu, saver, sys, text
#include "link.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void out(uint8_t type, const void *p, int n)
{
    static uint8_t b[LINK_MAX + 8];
    int len = link_frame(b, type, p, n);
    fwrite(b, 1, len, stdout);
}

int main(int argc, char **argv)
{
    const char *page = argc > 1 ? argv[1] : "home";
    int sel = argc > 2 ? atoi(argv[2]) : 0;
    uint8_t proto = LINK_PROTO;
    out(L_HELLO, &proto, 1);
    Status st = {};
    st.epoch = (uint32_t)time(nullptr) + 3600;
    st.battery = 76;
    st.wifi = 2;
    st.rssi = -58;
    snprintf(st.ssid, sizeof st.ssid, "deck-test");
    snprintf(st.ip, sizeof st.ip, "192.168.1.42");
    st.accent = 0;
    st.brightness_cyd = 80;
    st.volume = 50;
    st.cp = {{12, 3}, 180000, 150000, 412, 3600, 0};
    st.cyd.temp_c10 = -1000;
    st.link_ok = 1;
    st.wx = {WX_OK, 2, 1, 0, 184, 221, 120, "Lisbon"};
    out(L_STATUS, &st, sizeof st);
    PageMsg pm = {};
    pm.sel = (uint8_t)sel;
    if (!strcmp(page, "menu")) {
        pm.page = P_MENU;
        snprintf(pm.title, sizeof pm.title, "Settings");
        out(L_PAGE, &pm, sizeof pm);
        MenuView m = {};
        snprintf(m.title, sizeof m.title, "Settings");
        const char *L[][2] = {{"Wi-Fi", "deck-test"}, {"Brightness", "80%"}, {"Volume", "50%"}, {"Accent", "Violet"},
                              {"Weather", "Lisbon"}, {"Screensaver", "2 min"}, {"About", ""}};
        m.n = 7;
        m.sel = (uint8_t)sel;
        m.flags = 1;
        for (int i = 0; i < m.n; i++) { snprintf(m.items[i].label, sizeof m.items[i].label, "%s", L[i][0]); snprintf(m.items[i].value, sizeof m.items[i].value, "%s", L[i][1]); }
        uint8_t b[LINK_MAX];
        out(L_MENU, b, menu_pack(m, b, sizeof b));
    } else if (!strcmp(page, "saver")) {
        pm.page = P_SAVER;
        out(L_PAGE, &pm, sizeof pm);
    } else if (!strcmp(page, "sys")) {
        pm.page = P_SYSMON;
        snprintf(pm.title, sizeof pm.title, "System");
        out(L_PAGE, &pm, sizeof pm);
    } else if (!strcmp(page, "text")) {
        pm.page = P_TEXT;
        snprintf(pm.title, sizeof pm.title, "About");
        out(L_PAGE, &pm, sizeof pm);
        const char t[] = "\x00#About\nTinyDeck Home on the CYD-C5\nESP32-C5, 8 MB PSRAM, 16 MB flash\nST7789 + CST816D";
        out(L_TEXT, t, sizeof t - 1);
    } else {
        pm.page = P_HOME;
        out(L_PAGE, &pm, sizeof pm);
    }
    return 0;
}
