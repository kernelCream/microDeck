// The CYD's screens on the PC: each page drawn whole (as the CYD-S3 does) and in 40-row bands (as the
// classic CYD does), checked against each other.
//   ./build.sh            -> out/<name>.ppm (and .png)
#include <LovyanGFX.hpp>
#include "etsy_view.h"
#include <stdio.h>
#include <string.h>

using namespace etv;

static void save(const char *name, const Ui &u)
{
    LGFX_Sprite band, full;
    band.setColorDepth(16);
    band.createSprite(W, 40);
    full.setColorDepth(16);
    full.createSprite(W, H);
    G gf{full, 0};
    draw(gf, u);
    int diff = 0;
    for (int y0 = 0; y0 < H; y0 += 40) {
        G gb{band, y0};
        draw(gb, u);
        for (int y = 0; y < 40 && y0 + y < H; y++)
            for (int x = 0; x < W; x++) diff += band.readPixel(x, y) != full.readPixel(x, y0 + y);
    }
    char path[128];
    snprintf(path, sizeof path, "out/%s.ppm", name);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint16_t c = (uint16_t)full.readPixel(x, y);
            uint8_t rgb[3] = {(uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3)};
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
    printf("%s%s\n", path, diff ? "" : "  (bands match)");
    if (diff) printf("  %d pixels differ between bands and the whole frame\n", diff);
}

static void add(Panel &p, uint8_t style, const char *text, uint8_t color = EC_TEXT, uint8_t indent = 0)
{
    Para a;
    a.style = style; a.color = color; a.indent = indent; a.text = text;
    p.paras.push_back(a);
}

static void row(List &l, int i, const char *a, const char *b, const char *c, const char *d, uint8_t color, uint8_t flags = 0)
{
    ListRow &r = l.rows[i - l.start];
    r.have = true, r.a = a, r.b = b, r.c = c, r.d = d, r.color = color, r.flags = flags;
}

int main()
{
    LGFX_Sprite meas;
    meas.setColorDepth(16);
    meas.createSprite(8, 8);
    Status st;
    st.have = true;
    st.s.flags = EF_TIME;
    st.s.battery = 78;
    st.s.hour = 14; st.s.minute = 32;

    View order;
    {
        order.have = true;
        Panel &p = order.panel;
        p.title = "Maya Lindqvist"; p.sub = "#3291847562  -  ordered Nov 25, 9:14 PM"; p.right = "$64.80"; p.rightColor = EC_TEXT;
        add(p, ES_STATE, "Ship by Fri, Nov 28  -  tomorrow", EC_WARN);
        add(p, ES_HEAD, "SHIP TO");
        add(p, ES_BODY, "Maya Lindqvist\n2214 Alder Creek Rd Apt 5\nPortland, OR 97214\nUnited States");
        add(p, ES_HEAD, "ITEMS (3)");
        add(p, ES_BOLD, "2 x  Hand-thrown stoneware mug, speckled glaze");
        add(p, ES_BODY, "Color: Black", EC_TEXT, 2);
        add(p, ES_HEAD, "PAYMENT");
        add(p, ES_KV, "Items\t$59.00");
        add(p, ES_KV, "Total\t$64.80");
        order.layout(meas);
    }
    List orders;
    orders.clear(RK_TOSHIP, 5, 0);
    row(orders, 0, "Maya Lindqvist", "$64.80", "3 items - Hand-thrown stoneware mug", "Ship by tomorrow", EC_WARN, RF_PERS | RF_MSG | RF_BLACK);
    row(orders, 1, "Jonas Becker", "$38.50", "1 item - Ceramic planter, white", "Ship by Dec 2", EC_DIM);
    row(orders, 2, "Priya Raman", "$112.00", "2 items - Serving bowl set", "Overdue", EC_BAD, RF_GIFT);
    row(orders, 3, "Tomas Ortega", "$22.00", "1 item - Spoon rest", "Ship by Dec 4", EC_DIM, RF_PURPLE);
    row(orders, 4, "Lea Novak", "$47.25", "1 item - Bud vase", "Ship by Dec 5", EC_DIM);

    Ui u;
    u.linked = true; u.haveView = true; u.st = st; u.panel = &order; u.list = &orders;
    u.v.screen = EV_LIST; u.v.tab = RK_TOSHIP; u.v.sel = 0; u.v.count = 5; u.v.total = 5; u.v.flags = EVF_LOADED;
    strcpy(u.st.s.where, "To ship   1 of 5");
    save("toship", u);
    u.pressedRow = 2;
    save("toship_press", u);
    u.pressedRow = -1;
    u.menu = true;
    u.pressed = C_MENU0;
    save("menu", u);
    u.menu = false; u.pressed = C_NONE;

    {   // shipped, scrolled into rows not here yet
        List l;
        l.clear(RK_SHIPPED, 212, 0);
        for (int i = 0; i < 3; i++) row(l, i, "Jonas Becker", "$38.50", "1 item - Ceramic planter", i ? "Delivered Nov 22" : "In transit", i ? EC_GOOD : EC_INFO);
        Ui s = u;
        s.list = &l; s.v.tab = RK_SHIPPED; s.v.count = 212; s.v.total = 212; s.v.sel = 1;
        s.lscroll = ROW_H * 2;
        save("shipped", s);
    }
    {   // payouts
        View pv;
        pv.have = true;
        pv.panel.title = "Payouts"; pv.panel.right = "$9,870.25"; pv.panel.sub = "41 payouts to your bank";
        List l;
        l.clear(RK_PAYOUTS, 41, 0);
        row(l, 0, "Mon Nov 24 2025", "$412.80", "", "", EC_GOOD);
        row(l, 1, "Mon Nov 17 2025", "$289.15", "", "", EC_GOOD);
        row(l, 2, "Mon Nov 10 2025", "returned $120.00", "", "", EC_BAD);
        row(l, 3, "Mon Nov 03 2025", "$501.00", "", "", EC_GOOD);
        Ui s = u;
        s.panel = &pv; s.list = &l; s.v.tab = RK_PAYOUTS; s.v.count = 41; s.v.sel = 0;
        save("payouts", s);
    }
    {   // the Account tab
        View v;
        v.have = true;
        Panel &p = v.panel;
        p.title = "Account"; p.sub = "StudioWren"; p.right = "$1,284.16"; p.rightColor = EC_GOOD;
        add(p, ES_KV, "Pending (3 orders)\t$162.40", EC_WARN);
        add(p, ES_KV, "Balance minus pending\t$1,121.76", EC_GOOD);
        add(p, ES_KV, "Paid to bank (41)\t$9,870.25", EC_GOOD);
        add(p, ES_HEAD, "ORDERS");
        add(p, ES_KV, "Received\t512");
        add(p, ES_KV, "Items sold\t734");
        v.layout(meas);
        Ui s = u;
        s.panel = &v; s.v.tab = 3; s.v.count = 0;
        save("account", s);
    }
    {   // an order open
        Ui s = u;
        s.v.screen = EV_DETAIL; s.v.detail = 1; s.v.count = 5;
        strcpy(s.st.s.where, "To ship   2 of 5");
        save("detail", s);
        s.scroll = (float)order.maxScroll(bodyHeight(s));
        save("detail_scrolled", s);
    }
    {   // the tools
        List l;
        l.clear(RK_TOOLS, 9, 0);
        static const char *const N[9] = {"Level", "Calc", "Notes", "Timer", "WiFi", "Sound", "Remote", "Dice", "Light"};
        for (int i = 0; i < 9; i++) row(l, i, N[i], "", "", "", EC_TEXT);
        Ui s = u;
        s.list = &l; s.v.screen = EV_TOOLS; s.v.count = 9; s.v.sel = 4;
        s.pressedRow = 1;
        save("tools", s);
    }
    {   // Wi-Fi networks
        List l;
        l.clear(RK_WIFI, 4, 0);
        row(l, 0, "StudioWren", "-48 dBm", "", "", EC_DIM);
        row(l, 1, "Neighbours-5G", "-67 dBm", "", "", EC_DIM);
        row(l, 2, "CafeGuest", "-71 dBm", "Open network", "", EC_DIM);
        row(l, 3, "Printer-Direct", "-80 dBm", "", "", EC_DIM);
        Ui s = u;
        s.list = &l; s.v.screen = EV_WIFI_SCAN; s.v.count = 4; s.v.sel = 0; s.v.flags = EVF_CAN_BACK;
        save("wifi", s);
    }
    {   // setup
        View v;
        v.have = true;
        v.panel.title = "Connect your Etsy shop"; v.panel.sub = "Wi-Fi: StudioWren";
        add(v.panel, ES_KV, "1\tPlug the Cardputer into your PC (USB)");
        add(v.panel, ES_KV, "2\tOn the PC: python tools/etsy_setup.py");
        add(v.panel, ES_KV, "3\tLog in to Etsy in the browser");
        v.layout(meas);
        Ui s = u;
        s.panel = &v; s.v.screen = EV_SETUP;
        strcpy(s.st.s.where, "Setup");
        save("setup", s);
    }
    {   // nothing yet
        View v;
        Ui s;
        s.panel = &v;
        save("waiting", s);
    }
    return 0;
}
