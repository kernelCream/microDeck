// TinyDeck: what the CYD shows. The Cardputer keeps its own screen as it was; the CYD gets a panel for
// whatever deserves the big screen: the selected order in full (address, items, notes, tracking,
// payment), a tab's dashboard, the open document, the tools. Panels are rebuilt when the selection
// settles, and every 1.5 s in case the data moved; only a panel that differs is sent.
// For touch, the CYD also gets what is on show (ET_VIEW) and the list being browsed, a window of rows
// around the pick (or where the CYD asks); its taps come back as keys and picks (nextTouch).
#include "deck.h"
#include <M5Cardputer.h>
#include <WiFi.h>
#include <esp_rom_crc.h>
#include <vector>
#include "app.h"
#include "config.h"
#include "etsy_link.h"
#include "insta.h"
#include "store.h"
#include "tdk_return.h"
#include "text.h"
#include "tools.h"
#include "ui.h"
#include "usps.h"

namespace deck {

static HardwareSerial& Link = Serial1;
constexpr int PIN_TX = 3, PIN_RX = 4;   // EXT header: G3 -> CYD RXD, G4 <- CYD TXD

static bool up = false;
static bool forced = true;     // the CYD asked for everything
static bool dimmedNow = false;

// ---------------------------------------------------------------- text the CYD's fonts can show
// They have printable ASCII only: accents come off, quotes and dashes go plain, money keeps its code.
static String asc(const String& s) {
    String o;
    o.reserve(s.length());
    const uint8_t* p = (const uint8_t*)s.c_str();
    int n = s.length();
    for (int i = 0; i < n;) {
        uint32_t c = p[i];
        int k = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (k > 1 && i + k <= n) {
            c &= 0x3F >> (k - 1);
            for (int j = 1; j < k; j++) c = c << 6 | (p[i + j] & 0x3F);
        }
        i += k;
        if (c == '\t') { o += ' '; continue; }
        if (c == '\n' || (c >= 0x20 && c < 0x7F)) { o += (char)c; continue; }
        if (c >= 0xC0 && c <= 0x17F) {
            // Latin-1 and Latin Extended-A: the letter without its mark
            static const char L1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
            static const char LA[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
            if (c == 0xC6) o += "AE";
            else if (c == 0xE6) o += "ae";
            else if (c == 0xDF) o += "ss";
            else if (c == 0x152) o += "OE";
            else if (c == 0x153) o += "oe";
            else if (c < 0x100) o += L1[c - 0xC0];
            else if (c - 0x100 < sizeof(LA) - 1) o += LA[c - 0x100];
            else o += '?';
            continue;
        }
        switch (c) {
            case 0xA0: case 0x2009: case 0x202F: o += ' '; break;
            case 0x2018: case 0x2019: case 0x201A: case 0x2032: o += '\''; break;
            case 0x201C: case 0x201D: case 0x201E: case 0x2033: o += '"'; break;
            case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2212: o += '-'; break;
            case 0x2022: case 0xB7: o += '-'; break;
            case 0x2026: o += "..."; break;
            case 0xA3: o += "GBP"; break;
            case 0x20AC: o += "EUR"; break;
            case 0xA5: o += "JPY"; break;
            case 0xA9: o += "(c)"; break;
            case 0xAE: o += "(R)"; break;
            case 0x2122: o += "TM"; break;
            case 0xB0: o += " deg"; break;
            case 0xD7: o += 'x'; break;
            case 0xFE0F: case 0x200D: break;   // emoji joiners: nothing
            default: if (c >= 0x2000) { if (!o.endsWith(" ")) o += ' '; } else o += '?';   // emoji and the like
        }
    }
    return o;
}

static uint8_t ec(uint16_t c) {
    if (c == ui::DIM) return EC_DIM;
    if (c == ui::FAINT) return EC_FAINT;
    if (c == ui::GREEN) return EC_GOOD;
    if (c == ui::AMBER) return EC_WARN;
    if (c == ui::RED) return EC_BAD;
    if (c == ui::BLUE) return EC_INFO;
    if (c == ui::PURPLE) return EC_PURPLE;
    if (c == ui::ORANGE) return EC_DIM;   // the Cardputer's headings: grey up there
    return EC_TEXT;
}

// ---------------------------------------------------------------- a panel being built
struct P {
    uint8_t style, color, indent;
    String text;
};
struct Out {
    String title, sub, right;
    uint8_t rc = EC_TEXT;
    std::vector<P> paras;
    void add(uint8_t style, const String& text, uint8_t color = EC_TEXT, uint8_t indent = 0) {
        paras.push_back({style, color, indent, text});
    }
    void kv(const String& k, const String& v, uint8_t color = EC_TEXT) {
        if (v.length()) add(ES_KV, k + "\t" + v, color);
    }
    void head(const String& t) { add(ES_HEAD, t); }
};

static String u64s(uint64_t v) {
    char b[24];
    snprintf(b, sizeof b, "%llu", (unsigned long long)v);
    return b;
}
static String num(long v) {
    if (v < 0) return "--";
    String d = String(v), o;
    for (int i = 0; i < (int)d.length(); i++) {
        if (i && (d.length() - i) % 3 == 0) o += ',';
        o += d[i];
    }
    return o;
}
static String signedNum(long v) { return v > 0 ? "+" + num(v) : v < 0 ? "-" + num(-v) : String("0"); }
static String plural(int n, const char* one, const char* many) { return String(n) + " " + (n == 1 ? one : many); }

// ---------------------------------------------------------------- orders
static void orderPanel(Out& o, const Order& d, const ShipRow* row) {
    o.title = d.buyer.length() ? d.buyer : String("(no name)");
    o.right = d.total;
    o.sub = "#" + u64s(d.receiptId) + "  -  " + (d.isShipped ? "shipped " + fmtDate(d.shippedAt) : "ordered " + fmtDate(d.created));
    if (d.isShipped) {
        uint8_t st = row ? row->state : SS_SHIPPED;
        String s = shipStateLabel(st);
        if (st == SS_DELIVERED && row && row->eventAt) s += " " + fmtDate(row->eventAt);
        o.add(ES_STATE, s, st == SS_SHIPPED || st == SS_UNKNOWN ? EC_GOOD : ec(ui::shipStateColor(st)));
        if (row && row->trackText[0]) {
            String w = row->trackText;
            if (row->where[0]) w += String("  -  ") + row->where;
            if (row->eventAt && row->checkedAt) w += "  -  " + fmtDateTime(row->eventAt);
            o.add(ES_SMALL, w);
        }
    } else {
        int urg;
        String lbl = shipByLabel(d.shipBy, urg);
        o.add(ES_STATE, lbl.length() ? lbl : String("To ship"), urg == 3 ? EC_BAD : urg >= 1 ? EC_WARN : EC_TEXT);
    }
    if (!d.isPaid) o.add(ES_STATE, "Not paid yet", EC_BAD);

    o.head("SHIP TO");
    o.add(ES_BODY, d.address.length() ? d.address : d.buyer);

    o.head("ITEMS (" + String(d.itemCount()) + ")");
    for (auto& it : d.items) {
        o.add(ES_BOLD, String(it.qty) + " x  " + it.title);
        int start = 0;
        while (it.options.length()) {
            int nl = it.options.indexOf('\n', start);
            String opt = it.options.substring(start, nl < 0 ? it.options.length() : nl);
            o.add(ES_BODY, opt, opt.indexOf("ersonali") >= 0 ? EC_WARN : EC_TEXT, 2);
            if (nl < 0) break;
            start = nl + 1;
        }
        String note;
        if (it.sku.length()) note = "SKU " + it.sku;
        if (it.price.length()) note += (note.length() ? "  -  " : "") + it.price + " each";
        if (note.length()) o.add(ES_SMALL, note, EC_DIM, 2);
        if (it.digital) o.add(ES_SMALL, "Digital download", EC_INFO, 2);
    }
    if (d.buyerMsg.length()) {
        o.head("NOTE FROM BUYER");
        o.add(ES_BODY, d.buyerMsg, EC_INFO);
    }
    if (d.isGift) {
        o.head("GIFT");
        o.add(ES_BODY, d.giftMsg.length() ? d.giftMsg : "Marked as a gift (no message)", EC_PURPLE);
    }
    if (d.shipMethod.length()) {
        o.head("SHIPPING");
        o.add(ES_BODY, d.shipMethod);
    }
    if (d.isShipped || d.tracking.length()) {
        o.head("TRACKING");
        o.kv("Carrier", d.carrier);
        o.kv("Number", d.tracking);
        if (!d.tracking.length()) o.add(ES_SMALL, "No tracking number");
        if (row && row->state != SS_DIGITAL) {
            bool uspsParcel = usps::isUsps(row->carrier, row->tracking) && row->tracking[0];
            if (row->checkedAt) o.add(ES_SMALL, "Checked with USPS " + fmtDateTime(row->checkedAt), EC_FAINT);
            else if (row->state == SS_DELIVERED) o.add(ES_SMALL, "Delivered according to Etsy", EC_FAINT);
            else if (uspsParcel && cfg.hasUsps() && !usps::blockedReason.length()) o.add(ES_SMALL, "Waiting for USPS lookup", EC_FAINT);
            else if (uspsParcel && usps::blockedReason.length()) o.add(ES_SMALL, usps::blockedReason, EC_BAD);
        }
    }
    o.head("PAYMENT");
    o.kv("Items", d.subtotal);
    o.kv("Shipping", d.shipping);
    o.kv("Tax", d.tax);
    if (d.discount.length()) o.kv("Discount", "-" + d.discount, EC_GOOD);
    o.kv("Total", d.total);
    o.add(ES_GAP, "");
    o.add(ES_SMALL, "Etsy status: " + d.status, EC_FAINT);
}

// a shipped order that isn't on the card yet: what the list knows
static void shipRowPanel(Out& o, const ShipRow& r) {
    o.title = r.buyer[0] ? r.buyer : "(no name)";
    o.right = r.total;
    o.sub = "#" + u64s(r.id) + "  -  shipped " + fmtDate(r.shippedAt ? r.shippedAt : r.created);
    uint8_t st = r.state;
    o.add(ES_STATE, shipStateLabel(st), st == SS_SHIPPED || st == SS_UNKNOWN ? EC_GOOD : ec(ui::shipStateColor(st)));
    if (r.trackText[0]) o.add(ES_SMALL, String(r.trackText) + (r.where[0] ? String("  -  ") + r.where : String("")));
    o.head("ITEMS (" + String(r.items) + ")");
    o.add(ES_BOLD, r.item);
    if (r.tracking[0]) {
        o.head("TRACKING");
        o.kv("Carrier", r.carrier);
        o.kv("Number", r.tracking);
    }
    o.add(ES_GAP, "");
    o.add(ES_SMALL, "Enter on the Cardputer loads the whole order.", EC_FAINT);
}

static uint64_t cachedId = 0;
static time_t cachedSync = 0;
static bool cachedOk = false;
static Order cached;

static void shippedPanel(Out& o, int idx) {
    ShipRow r;
    if (!app.shipped.get(idx, r)) return;
    if (r.id != cachedId || app.lastSync != cachedSync || !cachedOk) {
        cachedId = r.id;
        cachedSync = app.lastSync;
        cached = Order();
        cachedOk = store::loadOrder(r.id, cached);   // the card only: no network from here
    }
    if (cachedOk) orderPanel(o, cached, &r);
    else shipRowPanel(o, r);
}

// ---------------------------------------------------------------- the tabs
static void listState(Out& o, const char* title, const char* loading, const char* empty1, const char* empty2, int n) {
    o.title = title;
    if (!app.loaded[app.tab]) {
        if (app.lastError.length()) {
            o.sub = "Couldn't load orders";
            o.add(ES_BODY, app.lastError, EC_BAD);
            o.add(ES_SMALL, "R on the Cardputer tries again.");
        } else o.sub = loading;
    } else if (!n) {
        o.title = empty1;
        o.sub = empty2;
    }
}

static int ycacheN = -1;
static int64_t ycacheTotal = 0;
struct Yr { int year, n; int64_t sum; };
static std::vector<Yr> years;

static void payoutsPanel(Out& o) {
    const PayoutSummary& s = app.paySum;
    int n = app.payouts.size();
    o.title = "Payouts";
    o.right = n ? fmtMinor(s.total, s.cur.c_str()) : String("");
    o.rc = EC_GOOD;
    o.sub = plural(s.count, "payout", "payouts") + " to your bank" + (app.ledgerCaughtUp ? "" : " so far");
    if (!n) {
        o.add(ES_BODY, app.ledgerCaughtUp ? "Etsy hasn't sent money to your bank yet." : "Reading the payout history...", EC_DIM);
        if (app.ledgerStatus.length()) o.add(ES_SMALL, app.ledgerStatus, app.ledgerStatus.startsWith("Payouts:") ? EC_BAD : EC_FAINT);
        return;
    }
    Payout p;
    if (app.payouts.get(n - 1 - app.sel[TAB_PAYOUTS], p)) {
        time_t t = p.created;
        struct tm tm;
        localtime_r(&t, &tm);
        char date[24];
        strftime(date, sizeof date, "%a %b %d %Y", &tm);
        int64_t a = p.amount < 0 ? -(int64_t)p.amount : p.amount;
        o.head("SELECTED");
        o.kv(date, (p.returned ? "returned " : "") + fmtMinor(a, p.cur), p.returned ? EC_BAD : EC_GOOD);
    }
    if (n != ycacheN || s.total != ycacheTotal) {   // by year: read once per change of the table
        ycacheN = n;
        ycacheTotal = s.total;
        years.clear();
        for (int i = 0; i < n; i++) {
            Payout q;
            if (!app.payouts.get(i, q)) break;
            time_t t = q.created;
            int y = 1900 + localtime(&t)->tm_year;
            if (years.empty() || years.back().year != y) years.push_back({y, 0, 0});
            int64_t a = q.amount < 0 ? -(int64_t)q.amount : q.amount;
            if (q.returned) years.back().sum -= a;
            else { years.back().sum += a; years.back().n++; }
        }
    }
    o.head("BY YEAR");
    for (auto it = years.rbegin(); it != years.rend(); ++it)
        o.kv(String(it->year) + "  (" + String(it->n) + ")", fmtMinor(it->sum, s.cur.c_str()));
    if (s.returned) o.add(ES_SMALL, plural(s.returned, "payout was", "payouts were") + " returned by the bank (subtracted)", EC_BAD);
    if (s.first) o.add(ES_SMALL, fmtDate(s.first) + " " + String(1900 + localtime(&s.first)->tm_year) + " to " + fmtDate(s.last) + " " +
                                     String(1900 + localtime(&s.last)->tm_year));
    if (!app.ledgerCaughtUp && app.ledgerStatus.length()) o.add(ES_SMALL, app.ledgerStatus, EC_WARN);
}

static void accountPanel(Out& o) {
    const AccountInfo& a = app.account;
    o.title = "Account";
    o.sub = cfg.shopName.length() ? cfg.shopName : String("Your Etsy shop");
    o.right = a.hasBalance ? fmtMinor(a.balance, a.cur.c_str()) : String("--");
    o.rc = a.balance < 0 ? EC_BAD : EC_GOOD;
    if (a.balanceAt) o.add(ES_SMALL, "Balance, pending included  -  last change " + fmtDateTime(a.balanceAt));
    const char* pcur = a.pendingCur.length() ? a.pendingCur.c_str() : a.cur.c_str();
    bool pendingKnown = app.loaded[TAB_TOSHIP] && (a.pendingOrders || !a.pendingWaiting);
    o.kv("Pending (" + plural(a.pendingOrders, "order", "orders") + ")", pendingKnown ? fmtMinor(a.pending, pcur) : String("--"), EC_WARN);
    if (a.pendingWaiting) o.add(ES_SMALL, "Checking " + String(a.pendingWaiting) + " more unshipped orders...", EC_FAINT);
    if (a.hasBalance && !a.pendingWaiting) o.kv("Balance minus pending", fmtMinor(a.balance - a.pending, a.cur.c_str()), EC_GOOD);
    const PayoutSummary& ps = app.paySum;
    if (app.loaded[TAB_PAYOUTS])
        o.kv("Paid to bank (" + String(ps.count) + ")", fmtMinor(ps.total, ps.cur.length() ? ps.cur.c_str() : a.cur.c_str()), EC_GOOD);
    o.head("ORDERS");
    o.kv("Received", a.received >= 0 ? num(a.received) : String("--"));
    if (a.canceled > 0) o.kv("Canceled", num(a.canceled));
    if (a.itemsSold >= 0) o.kv("Items sold", num(a.itemsSold));
    if (a.error.length()) o.add(ES_SMALL, a.error, EC_BAD);
    o.add(ES_GAP, "");
    o.add(ES_SMALL, "Pending is what paid, unshipped orders add to the balance, after card fees, sales tax and Etsy's 6.5% "
                    "transaction fee. Etsy can hold some of the rest back; the API doesn't say how much.");
}

static void instaPanel(Out& o) {
    const insta::Stats& s = app.ig;
    o.title = "Instagram";
    if (!cfg.hasInstagram()) {
        o.sub = "Not set up";
        o.add(ES_BODY, "On the PC: python tools/etsy_setup.py --instagram", EC_DIM);
        return;
    }
    if (!s.profileAt) {
        o.sub = s.error.length() ? "Couldn't load Instagram" : "Loading...";
        if (s.error.length()) o.add(ES_BODY, s.error, EC_BAD);
        return;
    }
    o.title = "@" + s.username;
    o.sub = s.name.length() ? s.name : String("Instagram");
    o.right = num(s.followers);
    o.add(ES_SMALL, "followers  -  " + num(s.follows) + " following  -  " + num(s.media) + " posts");
    if (s.haveGained) {
        o.kv("Followers today", signedNum(s.gainedToday), s.gainedToday < 0 ? EC_BAD : EC_GOOD);
        o.kv("Followers, 7 days", signedNum(s.gainedWeek), s.gainedWeek < 0 ? EC_BAD : EC_GOOD);
    }
    if (s.error.length()) o.add(ES_SMALL, s.error, EC_BAD);
    o.head("TODAY  /  LAST 7 DAYS");
    bool any = false;
    for (int i = 0; i < insta::M_COUNT; i++) {
        if (s.today[i] < 0 && s.week[i] < 0) continue;
        any = true;
        o.kv(insta::METRIC_LABELS[i], num(s.today[i]) + "  /  " + num(s.week[i]));
    }
    if (!any) o.add(ES_BODY, s.insightsAt ? "Instagram returned no stats" : "Loading...", EC_DIM);
    o.head("LATEST POSTS");
    if (s.posts.empty()) o.add(ES_BODY, s.postsAt ? "No posts yet" : "Loading...", EC_DIM);
    for (const insta::Post& p : s.posts) {
        o.kv(fmtDate(p.at), num(p.likes) + " likes  " + num(p.comments) + " comments");
        if (p.caption.length()) o.add(ES_SMALL, p.caption, EC_DIM, 1);
    }
}

// the open document (help, info, totals...), as written
static void docPanel(Out& o) {
    o.title = app.docTitle;
    o.sub = app.docRight;
    for (const RawPara& r : app.docRaw) {
        if (r.style == 4) { o.add(ES_GAP, ""); continue; }
        uint8_t style = r.style == 1 ? ES_HEAD : r.style == 2 ? ES_SMALL : r.style == 3 ? ES_BOLD : ES_BODY;
        String t = r.text;
        // help-style lines ("R          sync now") become two columns
        int gap = t.indexOf("   ");
        if (style == ES_BODY && gap > 0 && gap < 14) {
            String k = t.substring(0, gap), v = t.substring(gap);
            v.trim();
            o.add(ES_KV, k + "\t" + v, ec(r.color));
            continue;
        }
        if (style == ES_BODY && t.startsWith("      ")) {   // the second line of such a pair
            t.trim();
            o.add(ES_KV, " \t" + t, ec(r.color));
            continue;
        }
        o.add(style, t, ec(r.color), r.indent ? 2 : 0);
    }
}

static void build(Out& o) {
    switch (app.screen) {
        case Screen::Splash:
            o.title = "Etsy Orders";
            o.sub = app.splashTitle;
            if (app.splashSub.length()) o.add(ES_BODY, app.splashSub, EC_DIM);
            o.add(ES_GAP, "");
            o.add(ES_SMALL, "Hold G0 on the Cardputer for 2 seconds to go back to TinyDeck Home.", EC_FAINT);
            break;
        case Screen::NeedSetup:
            o.title = "Connect your Etsy shop";
            o.sub = WiFi.status() == WL_CONNECTED ? "Wi-Fi: " + cfg.wifiSsid : String("Wi-Fi not connected");
            o.add(ES_KV, "1\tPlug the Cardputer into your PC (USB)");
            o.add(ES_KV, "2\tOn the PC: python tools/etsy_setup.py");
            o.add(ES_KV, "3\tLog in to Etsy in the browser");
            o.add(ES_GAP, "");
            o.add(ES_SMALL, "W on the Cardputer changes the Wi-Fi network.", EC_FAINT);
            break;
        case Screen::WifiScan:
            o.title = "Wi-Fi";
            o.sub = app.scanning ? "Scanning..." : "Pick a network on the Cardputer";
            if (!app.scanning && !app.nets.empty()) {
                for (int i = 0; i < (int)app.nets.size() && i < 9; i++) {
                    const WifiNet& n = app.nets[i];
                    bool sel = i == app.wifiSel;
                    o.add(ES_KV, n.ssid + "\t" + String(n.rssi) + " dBm" + (n.open ? "  open" : ""), sel ? EC_TEXT : EC_FAINT);
                }
            }
            break;
        case Screen::WifiPass:
            o.title = "Wi-Fi password";
            o.sub = app.wifiSsid;
            o.add(ES_BODY, "Type it on the Cardputer, then Enter.", EC_DIM);
            if (app.wifiMsg.length()) o.add(ES_STATE, app.wifiMsg, app.wifiMsg.startsWith("Conn") ? EC_WARN : EC_BAD);
            break;
        case Screen::Tools:
        case Screen::Tool: {
            const char* open = tools::openName();
            o.title = open ? open : "Tools";
            o.sub = open ? "Esc goes back to the tools" : "Etsy keeps syncing while this menu is open";
            if (open) {
                o.add(ES_BODY, "This tool is on the Cardputer's screen.", EC_DIM);
                o.add(ES_SMALL, "Etsy and Instagram pause while a tool is open.", EC_FAINT);
            } else
                for (int i = 0; i < tools::count(); i++)
                    o.add(i == tools::selected() ? ES_BOLD : ES_BODY, String(i + 1) + "   " + tools::name(i), i == tools::selected() ? EC_TEXT : EC_FAINT);
            break;
        }
        case Screen::Doc: docPanel(o); break;
        case Screen::Detail:
        case Screen::List: {
            int idx = app.screen == Screen::Detail ? app.detailIdx : app.sel[app.tab];
            if (app.tab == TAB_TOSHIP) {
                int n = app.toShip.size();
                listState(o, "To ship", "Loading orders...", "All caught up", "No orders waiting to ship", n);
                if (app.loaded[TAB_TOSHIP] && idx < n) { o = Out(); orderPanel(o, app.toShip[idx], nullptr); }
            } else if (app.tab == TAB_SHIPPED) {
                int n = app.shipped.size();
                listState(o, "Shipped", "Loading shipped orders...", "No shipped orders yet", "", n);
                if (n && idx < n) { o = Out(); shippedPanel(o, idx); }
            } else if (app.tab == TAB_PAYOUTS) payoutsPanel(o);
            else if (app.tab == TAB_ACCOUNT) accountPanel(o);
            else instaPanel(o);
            break;
        }
    }
}

// what the status line says on the left
static String where() {
    static const char* NAMES[TAB_COUNT] = {"To ship", "Shipped", "Payouts", "Account", "Instagram"};
    switch (app.screen) {
        case Screen::List:
        case Screen::Detail: {
            String s = NAMES[app.tab];
            int n = app.listSize(app.tab);
            int idx = app.screen == Screen::Detail ? app.detailIdx : app.sel[app.tab];
            if (app.tab <= TAB_SHIPPED && n) s += "   " + String(idx + 1) + " of " + String(app.tab == TAB_TOSHIP ? max(n, app.toShipTotal) : n);
            return s;
        }
        case Screen::Doc: return app.docTitle;
        case Screen::Tools: case Screen::Tool: return "Tools";
        case Screen::WifiScan: case Screen::WifiPass: return "Wi-Fi";
        case Screen::NeedSetup: return "Setup";
        default: return cfg.shopName.length() ? cfg.shopName : String("Etsy");
    }
}

// ---------------------------------------------------------------- sending
static void send(uint8_t type, const void* p, int n) {
    static uint8_t buf[ET_MAX + 8];
    if (!up || n > ET_MAX) return;
    int len = et_frame(buf, type, p, n);
    Link.write(buf, len);
}

static uint16_t rev = 0;
static uint32_t lastHash = 0;

static void sendPanel(const Out& o) {
    rev++;
    uint8_t b[ET_MAX];
    int n = 0;
    auto put16 = [&](uint16_t v) { b[n++] = (uint8_t)v; b[n++] = (uint8_t)(v >> 8); };
    auto putStr = [&](const String& s, int cap) {
        String a = asc(s);
        int k = min((int)a.length(), cap);
        memcpy(b + n, a.c_str(), k);
        n += k;
        b[n++] = 0;
    };
    put16(rev);
    put16((uint16_t)o.paras.size());
    b[n++] = o.rc;
    putStr(o.title, 120);
    putStr(o.sub, 160);
    putStr(o.right, 60);
    send(ET_BEGIN, b, n);
    for (size_t i = 0; i < o.paras.size(); i++) {
        const P& p = o.paras[i];
        n = 0;
        put16(rev);
        put16((uint16_t)i);
        b[n++] = p.style;
        b[n++] = p.color;
        b[n++] = p.indent;
        String a = asc(p.text);
        int k = min((int)a.length(), ET_MAX - n);
        memcpy(b + n, a.c_str(), k);
        n += k;
        send(ET_PARA, b, n);
    }
    uint8_t e[2] = {(uint8_t)rev, (uint8_t)(rev >> 8)};
    send(ET_END, e, 2);
}

static uint32_t hashOf(const Out& o) {
    uint32_t h = 0;
    auto mix = [&](const String& s) { h = esp_rom_crc32_le(h, (const uint8_t*)s.c_str(), s.length() + 1); };
    mix(o.title); mix(o.sub); mix(o.right);
    h = esp_rom_crc32_le(h, &o.rc, 1);
    for (auto& p : o.paras) {
        uint8_t m[3] = {p.style, p.color, p.indent};
        h = esp_rom_crc32_le(h, m, 3);
        mix(p.text);
    }
    return h;
}

static int lastScroll = -2;
static void sendScroll(bool force) {
    int pos = 0xFFFF;
    if (app.screen == Screen::Detail || app.screen == Screen::Doc) {
        int maxScroll = max(0, (int)app.doc.size() - ui::DOC_LINES);
        pos = maxScroll ? app.docScroll * 1000 / maxScroll : 0;
    }
    if (pos == lastScroll && !force) return;
    lastScroll = pos;
    uint8_t b[4] = {(uint8_t)rev, (uint8_t)(rev >> 8), (uint8_t)pos, (uint8_t)(pos >> 8)};
    send(ET_SCROLL, b, 4);
}

static EtStatus lastStatus;
static uint32_t statusAt = 0;
static void sendStatus(bool force) {
    static int battery = -1;
    static uint32_t batteryAt = 0;
    uint32_t now = millis();
    if (battery < 0 || now - batteryAt > 10000) {   // the fuel gauge is slow to ask: now and then
        battery = M5Cardputer.Power.getBatteryLevel();
        batteryAt = now;
    }
    EtStatus s;
    memset(&s, 0, sizeof s);
    s.flags = (app.syncing ? EF_SYNCING : 0) | (WiFi.status() != WL_CONNECTED ? EF_OFFLINE : 0) |
              (app.lastError.length() ? EF_ERROR : 0) | (dimmedNow ? EF_DIMMED : 0);
    s.battery = battery >= 0 && battery <= 100 ? battery : 255;
    if (timeIsSet()) {
        time_t t = time(nullptr);
        struct tm tm;
        localtime_r(&t, &tm);
        s.hour = tm.tm_hour;
        s.minute = tm.tm_min;
        s.flags |= EF_TIME;
    }
    String w = asc(where());
    strncpy(s.where, w.c_str(), sizeof s.where - 1);
    if (!force && !memcmp(&s, &lastStatus, sizeof s) && now - statusAt < 5000) return;
    lastStatus = s;
    statusAt = now;
    send(ET_STATUS, &s, sizeof s);
}

// ---------------------------------------------------------------- what is on show (for the CYD's pages)
static void sendView(bool force) {
    EtView v;
    memset(&v, 0, sizeof v);
    v.screen = (uint8_t)app.screen;   // the same order as EV_*
    v.tab = app.tab;
    switch (app.screen) {
        case Screen::List:
        case Screen::Detail: v.sel = app.sel[app.tab]; v.count = app.listSize(app.tab); break;
        case Screen::WifiScan: v.sel = app.wifiSel; v.count = app.scanning ? 0 : app.nets.size(); break;
        case Screen::Tools:
        case Screen::Tool: v.sel = tools::selected(); v.count = tools::count(); break;
        default: break;
    }
    v.total = app.tab == TAB_TOSHIP ? max(app.listSize(TAB_TOSHIP), app.toShipTotal) : app.listSize(app.tab);
    v.detail = app.detailIdx;
    v.flags = (app.loaded[app.tab] ? EVF_LOADED : 0) | (cfg.hasWifi() ? EVF_CAN_BACK : 0) | (app.scanning ? EVF_SCANNING : 0);
    static EtView last;
    static uint32_t at = 0;
    if (!force && !memcmp(&v, &last, sizeof v) && millis() - at < 3000) return;
    last = v;
    at = millis();
    send(ET_VIEW, &v, sizeof v);
}

// ---------------------------------------------------------------- the list being browsed, a window at a time
static uint8_t rowsKind() {
    if (app.screen == Screen::List && app.tab <= TAB_PAYOUTS) return app.tab;   // RK_TOSHIP .. RK_PAYOUTS
    if (app.screen == Screen::WifiScan) return RK_WIFI;
    if (app.screen == Screen::Tools) return RK_TOOLS;
    return RK_NONE;
}

static int rowsTotal(uint8_t k) {
    if (k <= RK_PAYOUTS) return app.listSize(k);
    if (k == RK_WIFI) return app.scanning ? 0 : app.nets.size();
    return tools::count();
}

struct RowOut {
    uint8_t color = EC_DIM, flags = 0;
    String a, b, c, d;
};

static void rowFor(uint8_t k, int i, RowOut& r) {
    switch (k) {
        case RK_TOSHIP: {
            const Order& o = app.toShip[i];
            r.flags = (o.isGift ? RF_GIFT : 0) | (o.buyerMsg.length() ? RF_MSG : 0) | (o.hasPersonalization() ? RF_PERS : 0) |
                      (o.colorFlags() & (RF_BLACK | RF_PURPLE));
            int urg;
            r.d = shipByLabel(o.shipBy, urg);
            r.color = urg == 3 ? EC_BAD : urg >= 1 ? EC_WARN : EC_DIM;
            r.a = o.buyer;
            r.b = o.total;
            r.c = ui::itemsSummary(o.itemCount(), o.items.empty() ? "" : ui::firstLine(o.items[0].title));
            break;
        }
        case RK_SHIPPED: {
            ShipRow row;
            if (!app.shipped.get(i, row)) return;
            r.flags = row.flags & (RF_GIFT | RF_MSG | RF_PERS | RF_BLACK | RF_PURPLE);
            r.a = row.buyer;
            r.b = row.total;
            r.c = ui::itemsSummary(row.items, row.item);
            r.d = ui::shipStateShort(row);
            r.color = row.state == SS_SHIPPED || row.state == SS_UNKNOWN ? EC_DIM : ec(ui::shipStateColor(row.state));
            break;
        }
        case RK_PAYOUTS: {
            Payout p;
            if (!app.payouts.get(app.payouts.size() - 1 - i, p)) return;   // newest first, as the Cardputer lists them
            time_t t = p.created;
            struct tm tm;
            localtime_r(&t, &tm);
            char date[24];
            strftime(date, sizeof date, "%a %b %d %Y", &tm);
            int64_t a = p.amount < 0 ? -(int64_t)p.amount : p.amount;
            r.a = date;
            r.b = (p.returned ? "returned " : "") + fmtMinor(a, p.cur);
            r.color = p.returned ? EC_BAD : EC_GOOD;
            break;
        }
        case RK_WIFI: {
            const WifiNet& n = app.nets[i];
            r.a = n.ssid;
            r.b = String(n.rssi) + " dBm";
            r.c = n.open ? "Open network" : "";
            r.color = EC_DIM;
            break;
        }
        default: r.a = tools::name(i); r.color = EC_TEXT; break;
    }
}

static uint8_t rk = RK_NONE;           // the list the CYD has
static int wStart = 0;                 // and the window of it
static int wantStart = -1;             // the CYD asked for the rows from here
static uint32_t rowsHash = 0, rowsAt = 0;

static void sendRows(bool force) {
    uint8_t k = rowsKind();
    if (k == RK_NONE) { rk = RK_NONE; return; }
    int total = rowsTotal(k);
    int sel = k <= RK_PAYOUTS ? app.sel[k] : k == RK_WIFI ? app.wifiSel : tools::selected();
    int ws = wStart;
    if (k != rk) ws = max(0, sel - 8), force = true;
    if (wantStart >= 0) ws = wantStart, wantStart = -1, force = true;
    else if (sel < ws || sel >= ws + ET_WIN) ws = max(0, sel - 8), force = true;
    ws = max(0, min(ws, total - ET_WIN));
    uint32_t now = millis();
    // the rows themselves are read (the shipped ones from the card) only when something may have moved
    static int lastTotal = -1;
    static time_t lastSync = 0;
    if (!force && total == lastTotal && app.lastSync == lastSync && now - rowsAt < 8000) return;
    lastTotal = total;
    lastSync = app.lastSync;
    rowsAt = now;
    std::vector<RowOut> rows;
    for (int i = ws; i < total && i < ws + ET_WIN; i++) {
        rows.emplace_back();
        rowFor(k, i, rows.back());
    }
    uint32_t h = esp_rom_crc32_le(k, (const uint8_t*)&total, sizeof total);
    h = esp_rom_crc32_le(h, (const uint8_t*)&ws, sizeof ws);
    for (auto& r : rows) {
        uint8_t m[2] = {r.color, r.flags};
        h = esp_rom_crc32_le(h, m, 2);
        for (const String* s : {&r.a, &r.b, &r.c, &r.d}) h = esp_rom_crc32_le(h, (const uint8_t*)s->c_str(), s->length() + 1);
    }
    if (!force && h == rowsHash) return;
    rk = k;
    wStart = ws;
    rowsHash = h;
    // a few rows a frame
    static uint8_t b[ET_MAX];
    size_t i = 0;
    bool first = true;
    do {
        int n = 0, len = 7;
        b[0] = k, b[1] = (uint8_t)total, b[2] = (uint8_t)(total >> 8);
        b[3] = (uint8_t)(ws + i), b[4] = (uint8_t)((ws + i) >> 8);
        while (i < rows.size()) {
            const RowOut& r = rows[i];
            String s[4] = {asc(r.a), asc(r.b), asc(r.c), asc(r.d)};
            int caps[4] = {40, 24, 60, 32}, need = 2;
            for (int q = 0; q < 4; q++) need += min((int)s[q].length(), caps[q]) + 1;
            if (len + need > ET_MAX) break;
            b[len++] = r.color;
            b[len++] = r.flags;
            for (int q = 0; q < 4; q++) {
                int m = min((int)s[q].length(), caps[q]);
                memcpy(b + len, s[q].c_str(), m);
                len += m;
                b[len++] = 0;
            }
            n++, i++;
        }
        b[5] = (uint8_t)n;
        b[6] = first;
        send(ET_ROWS, b, len);
        first = false;
    } while (i < rows.size());
}

// ---------------------------------------------------------------- the CYD's touches, for the loop
static Touch queue[8];
static int qHead = 0, qTail = 0;
static void pushTouch(const Touch& t) {
    int next = (qTail + 1) % 8;
    if (next == qHead) return;   // full: a tap too many
    queue[qTail] = t;
    qTail = next;
}
bool nextTouch(Touch& t) {
    if (qHead == qTail) return false;
    t = queue[qHead];
    qHead = (qHead + 1) % 8;
    return true;
}

// ---------------------------------------------------------------- the loop's side
void begin() {
    Link.setRxBufferSize(512);
    Link.setTxBufferSize(8192);   // a whole panel goes out without waiting
    Link.begin(ET_BAUD, SERIAL_8N1, PIN_RX, PIN_TX);
    up = true;
    tdk_return_start();   // hold G0 for 2 s: TinyDeck Home (the CYD is told too)
}

void poll() {
    static et_parser_t ps;
    if (!up) return;
    int n = Link.available();
    while (n-- > 0) {
        uint8_t type;
        const uint8_t* p;
        int len;
        if (!et_feed(&ps, (uint8_t)Link.read(), &type, &p, &len)) continue;
        uint16_t b = len >= 3 ? (uint16_t)(p[1] | p[2] << 8) : 0;
        switch (type) {
            case ET_REQ: forced = true; break;
            case ET_KEY: if (len >= 1) pushTouch({T_KEY, p[0], 0}); break;
            case ET_OPEN: if (len >= 3) pushTouch({T_OPEN, p[0], b}); break;
            case ET_PICK: if (len >= 3) pushTouch({T_PICK, p[0], b}); break;
            case ET_WANT: if (len >= 3 && p[0] == rk) wantStart = b; break;
        }
    }
}

static uint32_t viewKey() {
    uint32_t k[10] = {(uint32_t)app.screen, (uint32_t)app.tab, (uint32_t)app.sel[app.tab], (uint32_t)app.detailIdx,
                      (uint32_t)app.docRaw.size(), (uint32_t)app.wifiSel, (uint32_t)tools::selected(),
                      (uint32_t)(uintptr_t)tools::openName(), (uint32_t)app.scanning, (uint32_t)app.nets.size()};
    uint32_t h = esp_rom_crc32_le(0, (const uint8_t*)k, sizeof k);
    h = esp_rom_crc32_le(h, (const uint8_t*)app.docTitle.c_str(), app.docTitle.length());
    return esp_rom_crc32_le(h, (const uint8_t*)app.splashTitle.c_str(), app.splashTitle.length());
}

void update(bool dimmed) {
    if (!up) return;
    dimmedNow = dimmed;
    uint32_t now = millis();
    static uint32_t key = 0, settleAt = 0, builtAt = 0;
    uint32_t k = viewKey();
    if (k != key) {
        key = k;
        // let a held key run before building: the panel follows when the selection rests
        bool quick = app.screen == Screen::Splash || app.screen == Screen::WifiPass || app.screen == Screen::NeedSetup;
        settleAt = now + (quick ? 0 : 120);
    }
    bool due = (settleAt && (int32_t)(now - settleAt) >= 0) || now - builtAt > 1500 || forced;
    if (due) {
        settleAt = 0;
        builtAt = now;
        Out o;
        build(o);
        uint32_t h = hashOf(o);
        if (h != lastHash || forced) {
            lastHash = h;
            sendPanel(o);
            sendScroll(true);
        }
        sendRows(forced);
    } else if (wantStart >= 0) sendRows(true);   // the CYD scrolled past its rows
    sendView(forced);
    sendScroll(forced);
    sendStatus(forced);
    forced = false;
}

void pushStatus() {
    if (!up) return;
    poll();
    update(dimmedNow);
}

}  // namespace deck
