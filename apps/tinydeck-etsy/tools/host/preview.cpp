// The CYD's screens on the PC, drawn band by band exactly as the CYD does.
//   ./build.sh            -> out/<name>.ppm for each sample panel (scrolled ones get _s<px>)
#include <LovyanGFX.hpp>
#include "etsy_view.h"
#include <stdio.h>
#include <string.h>

using namespace etv;

static void save(const char *name, View &v, const Status &st, int scroll)
{
    LGFX_Sprite band, full;
    band.setColorDepth(16);
    band.createSprite(W, 16);
    full.setColorDepth(16);
    full.createSprite(W, H);
    for (int y0 = 0; y0 < H; y0 += 16) {
        v.drawBand(band, y0, st, scroll);
        for (int y = 0; y < 16 && y0 + y < H; y++)
            for (int x = 0; x < W; x++) full.drawPixel(x, y0 + y, (uint16_t)band.readPixel(x, y));
    }
    char path[128];
    snprintf(path, sizeof path, scroll ? "out/%s_s%d.ppm" : "out/%s.ppm", name, scroll);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint16_t c = (uint16_t)full.readPixel(x, y);
            uint8_t rgb[3] = {(uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3)};
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
    printf("%s  (content %d px, scroll up to %d)\n", path, v.contentH, v.maxScroll());
}

static void add(Panel &p, uint8_t style, const char *text, uint8_t color = EC_TEXT, uint8_t indent = 0)
{
    Para a;
    a.style = style; a.color = color; a.indent = indent; a.text = text;
    p.paras.push_back(a);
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

    {   // an order to ship
        View v;
        v.have = true;
        Panel &p = v.panel;
        p.title = "Maya Lindqvist"; p.sub = "#3291847562  -  ordered Nov 25, 9:14 PM"; p.right = "$64.80"; p.rightColor = EC_TEXT;
        add(p, ES_STATE, "Ship by Fri, Nov 28  -  tomorrow", EC_WARN);
        add(p, ES_HEAD, "SHIP TO");
        add(p, ES_BODY, "Maya Lindqvist\n2214 Alder Creek Rd Apt 5\nPortland, OR 97214\nUnited States");
        add(p, ES_HEAD, "ITEMS (3)");
        add(p, ES_BOLD, "2 x  Hand-thrown stoneware mug, speckled glaze");
        add(p, ES_BODY, "Color: Black", EC_TEXT, 2);
        add(p, ES_BODY, "Personalization: \"Mornings\" on the base", EC_WARN, 2);
        add(p, ES_SMALL, "SKU MUG-BLK-12  -  $24.00 each", EC_DIM, 2);
        add(p, ES_BOLD, "1 x  Ceramic spoon rest");
        add(p, ES_SMALL, "$11.00 each", EC_DIM, 2);
        add(p, ES_HEAD, "NOTE FROM BUYER");
        add(p, ES_BODY, "It's a birthday present, could you leave the price off the packing slip? Thank you!", EC_INFO);
        add(p, ES_HEAD, "SHIPPING");
        add(p, ES_BODY, "USPS Ground Advantage");
        add(p, ES_HEAD, "PAYMENT");
        add(p, ES_KV, "Items\t$59.00");
        add(p, ES_KV, "Shipping\t$5.80");
        add(p, ES_KV, "Tax\t$0.00");
        add(p, ES_KV, "Total\t$64.80");
        v.layout(meas);
        strcpy(st.s.where, "To ship  1 of 3");
        save("order", v, st, 0);
        save("order", v, st, v.maxScroll());
    }
    {   // a shipped one, on its way
        View v;
        v.have = true;
        Panel &p = v.panel;
        p.title = "Jonas Becker"; p.sub = "#3279001234  -  shipped Nov 20"; p.right = "$38.50";
        add(p, ES_STATE, "In transit", EC_INFO);
        add(p, ES_SMALL, "Arrived at USPS Regional Facility  -  MEMPHIS TN  -  Nov 24, 6:02 AM");
        add(p, ES_HEAD, "TRACKING");
        add(p, ES_KV, "Carrier\tUSPS");
        add(p, ES_KV, "Number\t9400 1112 0206 2345 6789 01");
        add(p, ES_HEAD, "SHIP TO");
        add(p, ES_BODY, "Jonas Becker\n81 Wren St\nAsheville, NC 28801");
        add(p, ES_HEAD, "ITEMS (1)");
        add(p, ES_BOLD, "1 x  Ceramic planter, white");
        v.layout(meas);
        st.s.flags |= EF_SYNCING;
        strcpy(st.s.where, "Shipped  4 of 212");
        save("shipped", v, st, 0);
        st.s.flags &= ~EF_SYNCING;
    }
    {   // the Account tab
        View v;
        v.have = true;
        Panel &p = v.panel;
        p.title = "Account"; p.sub = "StudioWren  -  balance includes pending"; p.right = "$1,284.16"; p.rightColor = EC_GOOD;
        add(p, ES_KV, "Pending (3 orders)\t$162.40", EC_WARN);
        add(p, ES_KV, "Balance minus pending\t$1,121.76", EC_GOOD);
        add(p, ES_KV, "Paid to bank (41)\t$9,870.25", EC_GOOD);
        add(p, ES_HEAD, "ORDERS");
        add(p, ES_KV, "Received\t512");
        add(p, ES_KV, "Canceled\t6");
        add(p, ES_KV, "Items sold\t734");
        add(p, ES_SMALL, "Pending is what paid, unshipped orders add to the balance, after card fees, sales tax and Etsy's 6.5% fee.");
        v.layout(meas);
        strcpy(st.s.where, "Account");
        save("account", v, st, 0);
    }
    {   // nothing yet
        View v;
        Status none;
        save("waiting", v, none, 0);
    }
    return 0;
}
