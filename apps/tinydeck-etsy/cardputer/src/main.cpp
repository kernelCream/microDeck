// Etsy order monitor for the M5Stack Cardputer ADV.
#include <ArduinoJson.h>
#include <M5Cardputer.h>
#include <WiFi.h>
#include <algorithm>
#include <esp_rom_crc.h>
#include <set>
#include "app.h"
#include "config.h"
#include "data.h"
#include "deck.h"
#include "etsy.h"
#include "etsy_link.h"
#include "insta.h"
#include "store.h"
#include "text.h"
#include "tools.h"
#include "ui.h"
#include "usps.h"

AppState app;

static const uint32_t SYNC_INTERVAL_MS = 5 * 60 * 1000;
static const uint32_t RETRY_INTERVAL_MS = 60 * 1000;
static const uint32_t DIM_AFTER_MS = 2 * 60 * 1000;
static const uint8_t DIM_LEVEL = 8;
static const int MAX_TOSHIP = 75;
static const uint32_t BG_IDLE_MS = 3000;  // background work waits for a pause in typing
static const uint8_t BRIGHTNESS_STEPS[] = {30, 70, 120, 180, 255};

static uint32_t nextSyncMs = 0;
static uint32_t lastInputMs = 0;
static bool dimmed = false;
static bool needRedraw = true;
static std::set<uint64_t> knownOpen;
static bool haveBaseline = false;
static int lastMinute = -1;
static String serialBuf;
static Order shippedDetail;  // shipped order open in the detail view

static void handleSerialLine(String line);

// ---------- helpers ----------

static void toast(const String& msg, uint16_t color, uint32_t ms = 3500) {
    app.toast = msg;
    app.toastColor = color;
    app.toastUntil = millis() + ms;
    needRedraw = true;
}

static void pollSerial() {
    while (Serial.available()) {
        char c = Serial.read();
        if (c == '\n') {
            handleSerialLine(serialBuf);
            serialBuf = "";
        } else if (c != '\r' && serialBuf.length() < 4096) {
            serialBuf += c;
        }
    }
}

static void wake() {
    lastInputMs = millis();
    if (dimmed) {
        dimmed = false;
        ui::setBrightness(cfg.brightness);
    }
}

static void splash(const String& title, const String& sub = "") {
    app.screen = Screen::Splash;
    app.splashTitle = title;
    app.splashSub = sub;
    ui::render();
}

static bool connectWifi(const String& ssid, const String& pass, uint32_t timeoutMs) {
    WiFi.disconnect();
    WiFi.begin(ssid.c_str(), pass.c_str());
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeoutMs) {
        pollSerial();
        delay(50);
    }
    return WiFi.status() == WL_CONNECTED;
}

static void startTime() {
    configTzTime(cfg.tz.c_str(), "pool.ntp.org", "time.google.com", "time.cloudflare.com");
}

static void waitForTime(uint32_t timeoutMs) {
    uint32_t t0 = millis();
    while (!timeIsSet() && millis() - t0 < timeoutMs) {
        pollSerial();
        delay(100);
    }
}

static void enterMain() {
    app.screen = cfg.hasEtsy() ? Screen::List : Screen::NeedSetup;
    nextSyncMs = millis();
    needRedraw = true;
}

// ---------- WiFi setup ----------

static void startWifiScan() {
    app.screen = Screen::WifiScan;
    app.scanning = true;
    app.nets.clear();
    ui::render();
    // A scan can't run while the radio keeps trying to join the saved network (it fails with
    // WIFI_SCAN_FAILED, which looked like "no networks"): stop trying first, scan, then let it go on.
    WiFi.setAutoReconnect(false);
    if (WiFi.getMode() != WIFI_STA && WiFi.getMode() != WIFI_AP_STA) WiFi.mode(WIFI_STA);
    WiFi.disconnect(false, false);
    delay(150);
    int n = WIFI_SCAN_FAILED;
    for (int attempt = 0; attempt < 3 && n < 0; attempt++) {
        WiFi.scanDelete();
        n = WiFi.scanNetworks(false, true);
        Serial.printf("[wifi] scan %d: %d networks\n", attempt + 1, n);
        if (n < 0) { WiFi.disconnect(false, false); delay(400); }
    }
    for (int i = 0; i < n; i++) {
        String ssid = WiFi.SSID(i);
        if (!ssid.length()) continue;
        bool dup = false;
        for (auto& e : app.nets)
            if (e.ssid == ssid) dup = true;
        if (!dup) app.nets.push_back({ssid, WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
    }
    WiFi.scanDelete();
    WiFi.setAutoReconnect(true);
    std::sort(app.nets.begin(), app.nets.end(), [](const WifiNet& a, const WifiNet& b) { return a.rssi > b.rssi; });
    app.scanning = false;
    app.wifiSel = app.wifiTop = 0;
    needRedraw = true;
}

static void tryWifi(const String& ssid, const String& pass) {
    app.wifiMsg = "Connecting...";
    app.screen = Screen::WifiPass;
    ui::render();
    if (connectWifi(ssid, pass, 15000)) {
        cfg.wifiSsid = ssid;
        cfg.wifiPass = pass;
        configSave();
        app.wifiMsg = "";
        startTime();
        waitForTime(8000);
        toast("Connected to " + ssid, ui::GREEN);
        enterMain();
    } else {
        app.wifiMsg = "Couldn't connect - check password";
        needRedraw = true;
    }
}

// ---------- syncing ----------

static void clampList(int tab) {
    int n = app.listSize(tab);
    int rows = ui::rowsFor(tab);
    app.sel[tab] = constrain(app.sel[tab], 0, max(0, n - 1));
    if (app.sel[tab] < app.top[tab]) app.top[tab] = app.sel[tab];
    if (app.sel[tab] >= app.top[tab] + rows) app.top[tab] = app.sel[tab] - rows + 1;
    app.top[tab] = max(0, min(app.top[tab], n - rows));
}

static void replaceToShip(etsy::FetchResult& res) {
    uint64_t selId = 0;
    auto& v = app.toShip;
    if (app.sel[TAB_TOSHIP] < (int)v.size()) selId = v[app.sel[TAB_TOSHIP]].receiptId;
    std::swap(v, res.orders);
    app.toShipTotal = max(res.total, (int)v.size());
    app.loaded[TAB_TOSHIP] = true;
    int idx = 0;
    for (size_t i = 0; i < v.size(); i++)
        if (v[i].receiptId == selId) idx = i;
    app.sel[TAB_TOSHIP] = idx;
    clampList(TAB_TOSHIP);
    data::updatePending();
}

static uint64_t shippedIdAt(int idx) {
    ShipRow r;
    return app.shipped.get(idx, r) ? r.id : 0;
}

static int findShipped(uint64_t id) {
    for (size_t i = 0; i < app.shipped.size(); i++)
        if (shippedIdAt(i) == id) return i;
    return -1;
}

static void alertNewOrders(int n) {
    wake();
    toast(String(n) + (n == 1 ? " new order!" : " new orders!"), ui::GREEN, 8000);
    M5Cardputer.Speaker.tone(1760, 120, 0, true);
    M5Cardputer.Speaker.tone(2637, 180, 0, false);
}

static void openDetail(int idx);

static void syncNow() {
    if (!cfg.hasEtsy()) return;
    if (WiFi.status() != WL_CONNECTED) {
        app.lastError = "WiFi offline";
        nextSyncMs = millis() + 5000;
        needRedraw = true;
        return;
    }
    if (!timeIsSet()) waitForTime(5000);  // TLS certificate checks need the real time
    data::checkPayoutsNow();               // payouts too, not just on their half-hourly round
    app.syncing = true;
    ui::render();

    uint64_t detailId = 0;
    if (app.screen == Screen::Detail) {
        if (app.tab == TAB_TOSHIP && app.detailIdx < (int)app.toShip.size())
            detailId = app.toShip[app.detailIdx].receiptId;
        else if (app.tab == TAB_SHIPPED)
            detailId = shippedIdAt(app.detailIdx);
    }
    uint64_t shipSelId = shippedIdAt(app.sel[TAB_SHIPPED]);

    String err;
    bool ok = true;
    if (!cfg.shopName.length()) etsy::fetchShopName(err);  // cosmetic; ignore failures
    err = "";
    {
        etsy::FetchResult res;
        ok = etsy::fetchOrders(etsy::Filter::ToShip, MAX_TOSHIP, res, err);
        if (ok) {
            std::set<uint64_t> ids;
            for (auto& o : res.orders) ids.insert(o.receiptId);
            int fresh = 0;
            if (haveBaseline)
                for (auto id : ids)
                    if (!knownOpen.count(id)) fresh++;
            knownOpen.swap(ids);
            haveBaseline = true;
            replaceToShip(res);
            if (fresh) alertNewOrders(fresh);
        }
    }
    if (ok) {
        if (!app.loaded[TAB_SHIPPED]) {
            app.syncing = true;
            needRedraw = true;
        }
        ok = data::syncShipped(err);
        if (shipSelId && shippedIdAt(app.sel[TAB_SHIPPED]) != shipSelId) {
            int i = findShipped(shipSelId);
            if (i >= 0) app.sel[TAB_SHIPPED] = i;
        }
        clampList(TAB_SHIPPED);
    }
    app.syncing = false;
    if (ok) {
        app.lastError = "";
        app.lastSync = time(nullptr);
        nextSyncMs = millis() + SYNC_INTERVAL_MS;
    } else {
        app.lastError = err;
        Serial.println("sync error: " + err);
        toast(err, ui::RED, 5000);
        nextSyncMs = millis() + RETRY_INTERVAL_MS;
    }

    // Keep an open detail view pointing at the same order.
    if (detailId) {
        int found = -1;
        if (app.tab == TAB_TOSHIP) {
            for (size_t i = 0; i < app.toShip.size(); i++)
                if (app.toShip[i].receiptId == detailId) found = i;
        } else {
            found = shippedIdAt(app.detailIdx) == detailId ? app.detailIdx : findShipped(detailId);
        }
        if (found >= 0) {
            int scroll = app.docScroll;
            shippedDetail = Order();  // reload: the sync may have updated it
            openDetail(found);
            app.docScroll = min(scroll, max(0, (int)app.doc.size() - ui::DOC_LINES));
        } else {
            app.screen = Screen::List;
        }
    }
    needRedraw = true;
}

// ---------- documents ----------

static void showDoc(const String& title) {
    app.docTitle = title;
    app.docRight = "";
    app.docReturn = app.screen == Screen::Doc ? app.docReturn : app.screen;
    app.screen = Screen::Doc;
}

static void showHelp() {
    ui::docClear();
    using ui::docAdd; using ui::TEXT; using ui::DIM; using ui::ORANGE;
    using ui::AMBER; using ui::BLUE; using ui::PURPLE; using ui::RED; using ui::GREEN;
    docAdd("LISTS", ORANGE, 1);
    docAdd("; and .    move up / down");
    docAdd(", and /    switch tab (or Tab)");
    docAdd("1-5        To ship/Shipped/Payouts/");
    docAdd("           Account/Instagram");
    docAdd("Enter      open order (payouts: totals,");
    docAdd("           account & Instagram: details)");
    docAdd("R          sync now");
    docAdd("F          full refresh of this tab");
    docAdd("ORDER DETAIL", ORANGE, 1);
    docAdd("; and .    scroll");
    docAdd("Space      page down");
    docAdd(", and /    previous / next order");
    docAdd("Del or `   back");
    docAdd("OTHER", ORANGE, 1);
    docAdd("I    device & shop info");
    docAdd("W    change WiFi");
    docAdd("B    screen brightness");
    docAdd("T    tools: level, calculator, notes,");
    docAdd("     timer, WiFi analyzer, sound meter");
    docAdd("     & tuner, TV remote, dice, light");
    docAdd("H    this help");
    docAdd("BADGES", ORANGE, 1);
    docAdd("P  personalization", AMBER);
    docAdd("M  note from buyer", BLUE);
    docAdd("G  gift", PURPLE);
    docAdd("DELIVERY", ORANGE, 1);
    docAdd("Pre-transit  label made, not scanned", AMBER);
    docAdd("In transit / Out for delivery", BLUE);
    docAdd("Delivered", GREEN);
    docAdd("Delivery alert  attempt, return, held", RED);
    docAdd("Pre-transit and in-transit need USPS keys (etsy_setup.py --usps). Without them, orders show Shipped until "
           "Etsy marks them delivered.",
           DIM, 2);
    docAdd("Orders sync every 5 minutes. The screen dims after 2 minutes idle; a new order wakes it and beeps.",
           DIM, 2);
    showDoc("Help");
}

static void showInfo() {
    ui::docClear();
    using ui::docAdd; using ui::TEXT; using ui::DIM; using ui::ORANGE;
    using ui::AMBER; using ui::BLUE; using ui::PURPLE; using ui::RED; using ui::GREEN;
    docAdd("SHOP", ORANGE, 1);
    docAdd(cfg.shopName.length() ? cfg.shopName : "(name not loaded)", TEXT, 3);
    docAdd("Shop ID " + cfg.shopId, DIM, 2);
    docAdd("To ship: " + String(app.toShipTotal) + "   Shipped: " + String(app.shipped.size()));
    docAdd("Payouts: " + String(app.paySum.count) + (app.ledgerCaughtUp ? "" : " (still reading history)"));
    docAdd("Last sync: " + (app.lastSync ? fmtDateTime(app.lastSync) : String("never")));
    if (app.lastError.length()) docAdd("Last error: " + app.lastError, RED);
    if (app.ledgerStatus.length()) docAdd(app.ledgerStatus, app.ledgerStatus.startsWith("Payouts:") ? RED : DIM, 2);
    docAdd("USPS TRACKING", ORANGE, 1);
    if (!cfg.hasUsps()) docAdd("Off - run etsy_setup.py --usps", DIM);
    else docAdd(app.uspsStatus.length() ? app.uspsStatus : String("Waiting for first lookup"),
                usps::blockedReason.length() ? RED : TEXT);
    docAdd("INSTAGRAM", ORANGE, 1);
    if (!cfg.hasInstagram()) docAdd("Off - run etsy_setup.py --instagram", DIM);
    else {
        docAdd(app.ig.username.length() ? "@" + app.ig.username : String("Connecting..."), TEXT);
        if (app.ig.error.length()) docAdd(app.ig.error, RED, 2);
        if (cfg.igToken.startsWith("IG") && cfg.igTokenAt)
            docAdd("Login renewed " + fmtDate(cfg.igTokenAt) + ", renews itself every 5 days", DIM, 2);
    }
    docAdd("SD CARD", ORANGE, 1);
    if (store::hasSd()) docAdd(store::sdInfo());
    else docAdd("No card - shipped list limited to 60, nothing kept after restart", AMBER);
    docAdd("WIFI", ORANGE, 1);
    docAdd(cfg.wifiSsid.length() ? cfg.wifiSsid : "(not set)", TEXT, 3);
    if (WiFi.status() == WL_CONNECTED)
        docAdd(WiFi.localIP().toString() + "   " + String(WiFi.RSSI()) + " dBm", DIM, 2);
    else
        docAdd("not connected", RED, 2);
    docAdd("DEVICE", ORANGE, 1);
    docAdd("Firmware v" FW_VERSION);
    docAdd("Battery " + String(M5Cardputer.Power.getBatteryLevel()) + "%");
    docAdd("Free RAM " + String(ESP.getFreeHeap() / 1024) + " KB (min " + String(ESP.getMinFreeHeap() / 1024) + " KB)");
    docAdd("Time zone " + cfg.tz, DIM, 2);
    showDoc("Info");
}

static String moneyMinor(int64_t v, const String& cur) { return fmtMinor(v, cur.c_str()); }

static void showPayoutTotals() {
    ui::docClear();
    using ui::docAdd; using ui::TEXT; using ui::DIM; using ui::ORANGE; using ui::RED; using ui::GREEN;
    const PayoutSummary& s = app.paySum;
    docAdd("ALL TIME", ORANGE, 1);
    docAdd(String(s.count) + (s.count == 1 ? " payout" : " payouts") + " to your bank", TEXT, 3);
    docAdd("Total " + moneyMinor(s.total, s.cur), GREEN, 3);
    if (s.returned) docAdd(String(s.returned) + " returned by the bank (subtracted)", RED);
    if (s.first) docAdd(fmtDate(s.first) + " " + String(1900 + localtime(&s.first)->tm_year) + " - " + fmtDate(s.last) +
                            " " + String(1900 + localtime(&s.last)->tm_year), DIM, 2);
    if (!app.ledgerCaughtUp) docAdd(app.ledgerStatus.length() ? app.ledgerStatus : String("Still reading history"),
                                    ui::AMBER, 2);
    // Per year, newest first.
    struct Yr { int year, n; int64_t sum; };
    std::vector<Yr> years;
    for (size_t i = 0; i < app.payouts.size(); i++) {
        Payout p;
        if (!app.payouts.get(i, p)) break;
        time_t t = p.created;
        int y = 1900 + localtime(&t)->tm_year;
        if (years.empty() || years.back().year != y) years.push_back({y, 0, 0});
        int64_t a = p.amount < 0 ? -(int64_t)p.amount : p.amount;
        if (p.returned) years.back().sum -= a;
        else {
            years.back().sum += a;
            years.back().n++;
        }
    }
    if (!years.empty()) docAdd("BY YEAR", ORANGE, 1);
    for (auto it = years.rbegin(); it != years.rend(); ++it)
        docAdd(String(it->year) + ":  " + moneyMinor(it->sum, s.cur) + "  (" + String(it->n) + ")");
    showDoc("Payouts");
}

static void showAccountHelp() {
    ui::docClear();
    using ui::docAdd; using ui::TEXT; using ui::DIM; using ui::ORANGE; using ui::GREEN; using ui::AMBER;
    const AccountInfo& a = app.account;
    docAdd("CURRENT BALANCE", ORANGE, 1);
    if (a.hasBalance) {
        docAdd(fmtMinor(a.balance, a.cur.c_str()), a.balance < 0 ? ui::RED : GREEN, 3);
        if (a.balanceAt) docAdd("Last change " + fmtDateTime(a.balanceAt), DIM, 2);
    }
    docAdd("Money in your Etsy payment account right now: the running balance on Etsy's ledger after "
           "sales, fees, sales tax, refunds and payouts. Etsy adds an order the moment it's placed, so this "
           "already includes the pending money below.",
           DIM, 2);
    docAdd("PENDING", ORANGE, 1);
    docAdd(fmtMinor(a.pending, a.pendingCur.length() ? a.pendingCur.c_str() : a.cur.c_str()), AMBER, 3);
    docAdd(String(a.pendingOrders) + " paid orders not shipped yet", TEXT);
    docAdd("Their share of the balance: the payment minus card processing fees, sales tax and Etsy's 6.5% "
           "transaction fee. Etsy lets you deposit it once you ship. Small fees like listing renewals or "
           "Offsite Ads can make the real figure a little lower.",
           DIM, 2);
    if (a.hasBalance && !a.pendingWaiting) {
        docAdd("BALANCE MINUS PENDING", ORANGE, 1);
        docAdd(fmtMinor(a.balance - a.pending, a.cur.c_str()), GREEN, 3);
        docAdd("Not tied to open orders. Etsy can still hold some of it back (a reserve, or until delivery); "
               "the API doesn't show how much is available to deposit.",
               DIM, 2);
    }
    docAdd("ORDERS RECEIVED", ORANGE, 1);
    if (a.received >= 0) docAdd(String(a.received) + " orders since the shop opened", TEXT, 3);
    if (a.canceled > 0) docAdd(String(a.canceled) + " of them were canceled", DIM);
    if (a.itemsSold >= 0) docAdd(String(a.itemsSold) + " items sold (Etsy's sales count)", DIM);
    docAdd("Every order (receipt) on the shop, shipped or not. One order can have several items.", DIM, 2);
    docAdd("F on the Account tab re-checks all of this now.", DIM, 2);
    showDoc("Account");
}

static String num(long v) {
    if (v < 0) return "-";
    String d = String(v), out;
    for (int i = 0; i < (int)d.length(); i++) {
        if (i && (d.length() - i) % 3 == 0) out += ',';
        out += d[i];
    }
    return out;
}

static String signedNum(long v) { return (v > 0 ? "+" : "") + (v < 0 ? "-" + num(-v) : num(v)); }

static void showInstaDetail() {
    ui::docClear();
    using ui::docAdd; using ui::TEXT; using ui::DIM; using ui::ORANGE; using ui::GREEN; using ui::RED;
    const insta::Stats& s = app.ig;
    docAdd("@" + s.username, ORANGE, 1);
    if (s.name.length()) docAdd(s.name, TEXT, 3);
    docAdd(num(s.followers) + " followers   " + num(s.follows) + " following", TEXT);
    docAdd(num(s.media) + " posts", TEXT);
    if (s.haveGained) {
        docAdd("Today " + signedNum(s.gainedToday) + "   7 days " + signedNum(s.gainedWeek),
               s.gainedWeek < 0 ? RED : GREEN);
        if (s.countingSince)
            docAdd("Counted by the Cardputer since " + fmtDate(s.countingSince) + ", so 7 days isn't complete yet.",
                   DIM, 2);
    }
    if (s.error.length()) docAdd(s.error, RED, 2);
    docAdd("TODAY / LAST 7 DAYS", ORANGE, 1);
    bool any = false;
    for (int i = 0; i < insta::M_COUNT; i++) {
        if (s.today[i] < 0 && s.week[i] < 0) continue;
        any = true;
        docAdd(String(insta::METRIC_LABELS[i]) + ":  " + num(s.today[i]) + "  /  " + num(s.week[i]));
    }
    if (!any) docAdd(s.insightsAt ? "Instagram returned no stats" : "Loading...", DIM);
    docAdd("Instagram can take up to 48 hours to count everything, and keeps some numbers back until you "
           "have 100 followers.",
           DIM, 2);
    docAdd("LATEST POSTS", ORANGE, 1);
    if (s.posts.empty()) docAdd(s.postsAt ? "No posts yet" : "Loading...", DIM);
    for (const insta::Post& p : s.posts) {
        String line = fmtDate(p.at) + "  " + num(p.likes) + " likes  " + num(p.comments) + " comments";
        docAdd(line, TEXT, 3);
        if (p.caption.length()) docAdd(p.caption, DIM, 2);
    }
    if (s.profileAt) docAdd("Updated " + fmtClock(s.profileAt) + ". F on the Instagram tab refreshes now.", DIM, 2);
    showDoc("Instagram");
}

static void openDetail(int idx) {
    if (app.tab == TAB_TOSHIP) {
        auto& v = app.toShip;
        if (idx < 0 || idx >= (int)v.size()) return;
        app.detailIdx = idx;
        app.sel[app.tab] = idx;
        ui::buildDetail(v[idx], idx, v.size(), nullptr);
        app.screen = Screen::Detail;
    } else if (app.tab == TAB_SHIPPED) {
        ShipRow row;
        if (idx < 0 || !app.shipped.get(idx, row)) return;
        String err;
        if (shippedDetail.receiptId != row.id && !data::loadShipped(idx, shippedDetail, err)) {
            toast(err, ui::RED);
            return;
        }
        app.detailIdx = idx;
        app.sel[app.tab] = idx;
        ui::buildDetail(shippedDetail, idx, app.shipped.size(), &row);
        app.screen = Screen::Detail;
    } else if (app.tab == TAB_PAYOUTS) {
        showPayoutTotals();
    } else if (app.tab == TAB_ACCOUNT) {
        showAccountHelp();
    } else if (cfg.hasInstagram()) {
        showInstaDetail();
    }
}

// ---------- input ----------

static KeyEv heldEv;
static uint32_t holdStart = 0, lastRepeat = 0;

static KeyEv pollKeys() {
    KeyEv ev;
    auto& kb = M5Cardputer.Keyboard;
    if (kb.isChange()) {
        if (kb.isPressed()) {
            auto& st = kb.keysState();
            ev.any = true;
            ev.up = st.up;
            ev.down = st.down;
            ev.left = st.left;
            ev.right = st.right;
            ev.enter = st.enter;
            ev.back = st.backspace || st.del;
            ev.bksp = st.backspace;
            ev.del = st.del;
            ev.fn = st.fn;
            ev.ctrl = st.ctrl;
            ev.opt = st.opt;
            ev.alt = st.alt;
            ev.esc = st.esc;
            ev.tab = st.tab;
            ev.space = st.space;
            if (!st.word.empty()) ev.ch = st.word.back();
            heldEv = ev;
            holdStart = lastRepeat = millis();
        } else {
            heldEv = KeyEv();
        }
        return ev;
    }
    // Auto-repeat navigation keys while held.
    if (heldEv.any && kb.isPressed()) {
        bool nav = heldEv.up || heldEv.down || heldEv.back || heldEv.ch == ';' || heldEv.ch == '.' ||
                   (app.screen == Screen::Tool && (heldEv.left || heldEv.right || heldEv.ch == ',' || heldEv.ch == '/'));
        uint32_t now = millis();
        if (nav && now - holdStart > 400 && now - lastRepeat > 70) {
            lastRepeat = now;
            return heldEv;
        }
    }
    return ev;
}

static bool kUp(const KeyEv& e) { return e.up || e.ch == ';'; }
static bool kDown(const KeyEv& e) { return e.down || e.ch == '.'; }
static bool kLeft(const KeyEv& e) { return e.left || e.ch == ','; }
static bool kRight(const KeyEv& e) { return e.right || e.ch == '/'; }
static bool kBack(const KeyEv& e) { return e.back || e.esc || e.ch == '`'; }
static char kChar(const KeyEv& e) { return tolower(e.ch); }

static void handleCommonKeys(const KeyEv& e) {
    switch (kChar(e)) {
        case 'r': syncNow(); break;
        case 'f':
            if (app.screen != Screen::List) break;
            if (app.tab == TAB_PAYOUTS) {
                data::rescanPayouts();
                toast("Re-reading all payouts...", ui::TEXT);
            } else if (app.tab == TAB_ACCOUNT) {
                data::refreshAccount();
                toast("Checking with Etsy...", ui::TEXT, 1500);
            } else if (app.tab == TAB_INSTA) {
                insta::refreshNow();
                toast("Checking Instagram...", ui::TEXT, 1500);
            } else {
                data::forceFullResync();
                toast("Full refresh...", ui::TEXT, 1500);
                ui::render();
                syncNow();
            }
            break;
        case 'i': showInfo(); break;
        case 'h':
        case '?': showHelp(); break;
        case 'w': startWifiScan(); break;
        case 't': tools::openMenu(app.screen); break;
        case 'b': {
            int i = 0;
            while (i < (int)sizeof(BRIGHTNESS_STEPS) && BRIGHTNESS_STEPS[i] <= cfg.brightness) i++;
            cfg.brightness = BRIGHTNESS_STEPS[i % sizeof(BRIGHTNESS_STEPS)];
            ui::setBrightness(cfg.brightness);
            configSave();
            toast("Brightness " + String(cfg.brightness * 100 / 255) + "%", ui::TEXT, 1200);
            break;
        }
    }
}

static void keysList(const KeyEv& e) {
    int n = app.listSize(app.tab);
    int& sel = app.sel[app.tab];
    if (kUp(e) && sel > 0) sel--;
    else if (kDown(e) && sel + 1 < n) sel++;
    else if (kLeft(e)) app.tab = (app.tab + TAB_COUNT - 1) % TAB_COUNT;
    else if (kRight(e) || e.tab) app.tab = (app.tab + 1) % TAB_COUNT;
    else if (e.ch == '1') app.tab = TAB_TOSHIP;
    else if (e.ch == '2') app.tab = TAB_SHIPPED;
    else if (e.ch == '3') app.tab = TAB_PAYOUTS;
    else if (e.ch == '4') app.tab = TAB_ACCOUNT;
    else if (e.ch == '5') app.tab = TAB_INSTA;
    else if (e.enter && (n || app.tab >= TAB_PAYOUTS)) openDetail(sel);
    else handleCommonKeys(e);
    clampList(app.tab);
}

static void scrollDoc(int delta) {
    int maxScroll = max(0, (int)app.doc.size() - ui::DOC_LINES);
    app.docScroll = constrain(app.docScroll + delta, 0, maxScroll);
}

static void keysDetail(const KeyEv& e) {
    int n = app.listSize(app.tab);
    if (kUp(e)) scrollDoc(-1);
    else if (kDown(e)) scrollDoc(1);
    else if (e.space) scrollDoc(ui::DOC_LINES - 1);
    else if (kLeft(e) && app.detailIdx > 0) openDetail(app.detailIdx - 1);
    else if (kRight(e) && app.detailIdx + 1 < n) openDetail(app.detailIdx + 1);
    else if (kBack(e)) {
        app.screen = Screen::List;
        clampList(app.tab);
    } else handleCommonKeys(e);
}

static void keysDoc(const KeyEv& e) {
    if (kUp(e)) scrollDoc(-1);
    else if (kDown(e)) scrollDoc(1);
    else if (e.space) scrollDoc(ui::DOC_LINES - 1);
    else if (kBack(e) || e.enter) {
        app.screen = app.docReturn;
        if (app.screen == Screen::Detail) openDetail(app.detailIdx);
    } else if (kChar(e) == 'r' && app.docTitle == "Payouts") showPayoutTotals();
}

static void keysWifiScan(const KeyEv& e) {
    if (kUp(e) && app.wifiSel > 0) app.wifiSel--;
    else if (kDown(e) && app.wifiSel + 1 < (int)app.nets.size()) app.wifiSel++;
    else if (kChar(e) == 'r') startWifiScan();
    else if (e.enter && !app.nets.empty()) {
        const WifiNet& n = app.nets[app.wifiSel];
        app.wifiSsid = n.ssid;
        app.wifiPass = n.ssid == cfg.wifiSsid ? cfg.wifiPass : "";
        app.wifiMsg = "";
        if (n.open) tryWifi(n.ssid, "");
        else app.screen = Screen::WifiPass;
    } else if (kBack(e) && cfg.hasWifi()) {
        if (WiFi.status() != WL_CONNECTED) WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
        enterMain();
    }
}

static void keysWifiPass(const KeyEv& e) {
    if (e.enter) tryWifi(app.wifiSsid, app.wifiPass);
    else if (e.esc) app.screen = Screen::WifiScan;
    else if (e.back) {
        if (app.wifiPass.length()) app.wifiPass.remove(app.wifiPass.length() - 1);
        else app.screen = Screen::WifiScan;
    } else if (e.ch) app.wifiPass += e.ch;
    else if (e.space) app.wifiPass += ' ';
}

static void keysNeedSetup(const KeyEv& e) {
    if (kChar(e) == 'w') startWifiScan();
    else if (kChar(e) == 'i') showInfo();
    else if (kChar(e) == 't') tools::openMenu(Screen::NeedSetup);
}

static void handleKey(const KeyEv& e) {
    switch (app.screen) {
        case Screen::List: keysList(e); break;
        case Screen::Detail: keysDetail(e); break;
        case Screen::Doc: keysDoc(e); break;
        case Screen::WifiScan: keysWifiScan(e); break;
        case Screen::WifiPass: keysWifiPass(e); break;
        case Screen::NeedSetup: keysNeedSetup(e); break;
        case Screen::Tools:
        case Screen::Tool: tools::key(e); break;
        default: break;
    }
}

// ---------- touches on the CYD ----------
// A key comes in as if typed; a tap that picks something (an order, a network) selects it first.

static KeyEv keyFor(uint8_t k) {
    KeyEv e;
    e.any = true;
    switch (k) {
        case KC_ENTER: e.enter = true; break;
        case KC_ESC: e.esc = true; break;
        case KC_BACK: e.back = e.bksp = true; break;
        case KC_TAB: e.tab = true; break;
        case ' ': e.space = true; e.ch = ' '; break;
        default: e.ch = (char)k; break;
    }
    return e;
}

static void handleTouch(const deck::Touch& t) {
    switch (t.type) {
        case deck::T_KEY:
            if (t.a != KC_TOUCHED) handleKey(keyFor(t.a));
            break;
        case deck::T_OPEN:   // a row of the CYD's list: To ship / Shipped open the order, Payouts pick it
            if ((app.screen != Screen::List && app.screen != Screen::Detail) || t.a > TAB_PAYOUTS) break;
            if (t.b >= app.listSize(t.a)) break;
            app.tab = t.a;
            if (t.a == TAB_PAYOUTS) {
                app.sel[t.a] = t.b;
                clampList(t.a);
            } else openDetail(t.b);
            break;
        case deck::T_PICK:   // a Wi-Fi network: as if picked and Enter pressed
            if (t.a == PK_WIFI && app.screen == Screen::WifiScan && t.b < app.nets.size()) {
                app.wifiSel = t.b;
                handleKey(keyFor(KC_ENTER));
            }
            break;
    }
}

// ---------- USB serial setup protocol ----------
//   PING            -> PONG etsy-cardputer <version>
//   STATUS          -> one line of JSON (no secrets)
//   CFG {json}      -> store any of: wifi_ssid wifi_pass api_key api_secret
//                      refresh_token shop_id shop_name usps_key usps_secret tz
//                      ig_token ig_user_id;
//                      replies OK, then reboots
//   RESET           -> erase all settings, reboot
//   GET <path>      -> debug: raw Etsy API response for /v3/application<path>
//   USPS <number>   -> debug: look up one tracking number
//   IG              -> debug: fetch the Instagram profile now
//   SDPUT <path> <size> -> write a file to the SD card: replies READY, then
//                      takes the bytes in 1 KB chunks, answering ACK <total>
//                      after each, and OK <crc32> at the end

static void sdPut(const String& args) {
    int sp = args.lastIndexOf(' ');
    String path = sp > 0 ? args.substring(0, sp) : "";
    long size = sp > 0 ? args.substring(sp + 1).toInt() : 0;
    if (!store::hasSd()) {
        Serial.println("ERR no SD card");
        return;
    }
    if (!path.startsWith("/") || size <= 0) {
        Serial.println("ERR usage: SDPUT /path size");
        return;
    }
    String tmp = path + ".part";
    File f = SD.open(tmp, FILE_WRITE);
    if (!f) {
        Serial.println("ERR can't create " + tmp);
        return;
    }
    Screen before = app.screen;
    splash("Receiving file", path);
    Serial.println("READY");
    static uint8_t buf[1024];
    long got = 0;
    uint32_t crc = 0;
    bool ok = true;
    String why;
    int retries = 0;
    // Each chunk arrives framed: 'S' 'D' len(2) offset(4) crc32(4) data[len], little endian.
    auto readFully = [](uint8_t* p, size_t want) {
        size_t n = 0;
        uint32_t t0 = millis();
        while (n < want && millis() - t0 < 1500) {
            int avail = Serial.available();
            if (avail > 0) n += Serial.readBytes(p + n, min((size_t)avail, want - n));
            else delay(1);
        }
        return n == want;
    };
    while (got < size) {
        size_t want = min((long)sizeof buf, size - got), n = want;
        uint8_t hdr[12];
        auto u32 = [&](int i) { return (uint32_t)(hdr[i] | hdr[i + 1] << 8 | hdr[i + 2] << 16 | (uint32_t)hdr[i + 3] << 24); };
        size_t len = 0;
        bool good = readFully(hdr, sizeof hdr) && hdr[0] == 'S' && hdr[1] == 'D' &&
                    (len = hdr[2] | hdr[3] << 8) > 0 && len <= sizeof buf && readFully(buf, len) &&
                    esp_rom_crc32_le(0, buf, len) == u32(8);
        if (good && (long)u32(4) < got) continue;  // a late copy of a chunk we already have
        if (good && ((long)u32(4) != got || len != want)) good = false;
        if (!good) {
            // USB occasionally drops or delays bytes: discard and ask for the chunk again.
            if (++retries > 30) {
                why = "too many lost chunks";
                ok = false;
                break;
            }
            delay(150);
            while (Serial.available()) Serial.read();
            Serial.printf("NAK %ld\n", got);
            continue;
        }
        if (f.write(buf, n) != n) {
            why = "SD write failed";
            ok = false;
            break;
        }
        crc = esp_rom_crc32_le(crc, buf, n);
        got += n;
        Serial.printf("ACK %ld\n", got);
    }
    f.close();
    if (ok) {
        if (SD.exists(path)) SD.remove(path);
        ok = SD.rename(tmp, path);
    }
    if (!ok) {
        SD.remove(tmp);
        Serial.println("ERR " + why + " after " + String(got) + " bytes");
    } else {
        Serial.printf("OK %08lx\n", (unsigned long)crc);
    }
    app.screen = before;
    needRedraw = true;
}

static void setIfPresent(JsonDocument& d, const char* key, String& field) {
    if (d[key].is<const char*>()) field = d[key].as<const char*>();
}

static void handleSerialLine(String line) {
    line.trim();
    if (line == "PING") {
        Serial.println("PONG etsy-cardputer " FW_VERSION);
    } else if (line == "STATUS") {
        JsonDocument d;
        d["version"] = FW_VERSION;
        d["wifi_ssid"] = cfg.wifiSsid;
        d["wifi_connected"] = WiFi.status() == WL_CONNECTED;
        d["ip"] = WiFi.localIP().toString();
        d["etsy_configured"] = cfg.hasEtsy();
        d["shop_id"] = cfg.shopId;
        d["shop_name"] = cfg.shopName;
        d["to_ship"] = app.toShipTotal;
        d["shipped"] = app.shipped.size();
        d["payouts"] = app.paySum.count;
        d["payouts_returned"] = app.paySum.returned;
        d["payouts_total_minor"] = app.paySum.total;
        d["payouts_currency"] = app.paySum.cur;
        const AccountInfo& a = app.account;
        if (a.hasBalance) {
            d["balance_minor"] = a.balance;
            d["balance_currency"] = a.cur;
            d["balance_at"] = (long)a.balanceAt;
        }
        d["pending_minor"] = a.pending;
        d["pending_orders"] = a.pendingOrders;
        d["pending_waiting"] = a.pendingWaiting;
        d["orders_received"] = a.received;
        d["orders_canceled"] = a.canceled;
        d["items_sold"] = a.itemsSold;
        d["account_error"] = a.error;
        d["ledger_caught_up"] = app.ledgerCaughtUp;
        d["ledger_status"] = app.ledgerStatus;
        d["usps_configured"] = cfg.hasUsps();
        d["usps_status"] = app.uspsStatus;
        d["ig_configured"] = cfg.hasInstagram();
        if (cfg.hasInstagram()) {
            const insta::Stats& g = app.ig;
            d["ig_username"] = g.username;
            d["ig_followers"] = g.followers;
            d["ig_gained_today"] = g.gainedToday;
            d["ig_gained_week"] = g.gainedWeek;
            d["ig_reach_today"] = g.today[insta::M_REACH];
            d["ig_reach_week"] = g.week[insta::M_REACH];
            d["ig_views_week"] = g.week[insta::M_VIEWS];
            d["ig_posts_loaded"] = g.posts.size();
            d["ig_token_at"] = cfg.igTokenAt;
            d["ig_error"] = g.error;
        }
        d["sd"] = store::sdInfo();
        d["last_sync"] = (long)app.lastSync;
        d["last_error"] = app.lastError;
        d["display"] = String(M5Cardputer.Display.width()) + "x" + String(M5Cardputer.Display.height()) +
                       " rot" + String(M5Cardputer.Display.getRotation());
        d["board"] = (int)M5.getBoard();
        d["free_heap"] = ESP.getFreeHeap();
        d["min_free_heap"] = ESP.getMinFreeHeap();
        serializeJson(d, Serial);
        Serial.println();
    } else if (line.startsWith("CFG ")) {
        JsonDocument d;
        if (deserializeJson(d, line.substring(4))) {
            Serial.println("ERR bad json");
            return;
        }
        setIfPresent(d, "wifi_ssid", cfg.wifiSsid);
        setIfPresent(d, "wifi_pass", cfg.wifiPass);
        setIfPresent(d, "api_key", cfg.apiKey);
        setIfPresent(d, "api_secret", cfg.apiSecret);
        setIfPresent(d, "refresh_token", cfg.refreshToken);
        setIfPresent(d, "shop_id", cfg.shopId);
        setIfPresent(d, "shop_name", cfg.shopName);
        setIfPresent(d, "usps_key", cfg.uspsKey);
        setIfPresent(d, "usps_secret", cfg.uspsSecret);
        setIfPresent(d, "tz", cfg.tz);
        if (d["ig_token"].is<const char*>()) {
            setIfPresent(d, "ig_token", cfg.igToken);
            cfg.igTokenAt = d["ig_token_at"] | 0UL;  // unknown age: counted from first use
        }
        setIfPresent(d, "ig_user_id", cfg.igUserId);
        configSave();
        Serial.println("OK");
        Serial.flush();
        splash("Settings saved", "Restarting...");
        delay(800);
        ESP.restart();
    } else if (line == "RESET") {
        configClear();
        Serial.println("OK");
        Serial.flush();
        delay(300);
        ESP.restart();
    } else if (line.startsWith("GET /")) {
        String body, err;
        bool ok = etsy::rawGet(line.substring(4), body, err);
        Serial.println(ok ? "BODY " + err : "ERR " + err);
        Serial.println(body);
        Serial.println("END");
    } else if (line.startsWith("USPS ")) {
        usps::Track t;
        String err;
        usps::Result r = usps::track(line.substring(5), t, err);
        if (r == usps::OK)
            Serial.printf("OK %s | %s | %s | %ld\n", shipStateLabel(t.state), t.text.c_str(), t.where.c_str(),
                          (long)t.eventAt);
        else
            Serial.println("ERR " + String((int)r) + " " + err);
    } else if (line.startsWith("SDPUT ")) {
        sdPut(line.substring(6));
    } else if (line == "IG") {
        Serial.println(insta::probe());
    } else if (line.length()) {
        Serial.println("ERR unknown command");
    }
}

// ---------- main ----------

void setup() {
    Serial.setRxBufferSize(2048);  // CFG lines arrive while a sync may be blocking the loop
    Serial.begin(115200);
    deck::begin();  // the CYD above, and the way back to TinyDeck Home
    auto mcfg = M5.config();
    M5Cardputer.begin(mcfg, true);
    M5Cardputer.Speaker.setVolume(160);
    configLoad();
    ui::begin();
    store::begin();
    data::begin();
    insta::begin();
    tools::begin();
    ui::setBrightness(cfg.brightness);
    lastInputMs = millis();

    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);

    if (!cfg.hasWifi()) {
        splash("Welcome!", "Let's connect to WiFi");
        delay(1200);
        startWifiScan();
        return;
    }
    splash("Connecting to WiFi", cfg.wifiSsid);
    if (connectWifi(cfg.wifiSsid, cfg.wifiPass, 15000)) {
        splash("Getting time", cfg.wifiSsid);
        startTime();
        waitForTime(8000);
    } else {
        startTime();  // picks up once WiFi reconnects
        toast("WiFi failed - press W to change", ui::RED, 6000);
    }
    enterMain();
}

void loop() {
    M5Cardputer.update();
    pollSerial();
    deck::poll();

    KeyEv e = pollKeys();
    if (e.any) {
        bool wasDimmed = dimmed;
        wake();
        if (tools::dismissAlarm()) {
        } else if (!wasDimmed) handleKey(e);  // first key press only wakes the screen
        needRedraw = true;
    }
    deck::Touch t;
    while (deck::nextTouch(t)) {   // the CYD's taps, the same way
        bool wasDimmed = dimmed;
        wake();
        if (t.type == deck::T_KEY && t.a == KC_TOUCHED) continue;   // just a finger on the glass: awake
        if (tools::dismissAlarm()) {
        } else if (!wasDimmed) handleTouch(t);
        needRedraw = true;
    }

    // Etsy/Instagram syncing pauses while a tool is open (a sync blocks for a
    // few seconds), but keeps running on the Tools menu.
    bool mainScreen = app.screen == Screen::List || app.screen == Screen::Detail || app.screen == Screen::Doc ||
                      app.screen == Screen::Tools;
    if (mainScreen && app.screen != Screen::Doc && cfg.hasEtsy() && !app.syncing &&
        (int32_t)(millis() - nextSyncMs) >= 0)
        syncNow();
    else if (mainScreen && cfg.hasEtsy() && !app.syncing && haveBaseline && millis() - lastInputMs > BG_IDLE_MS &&
             data::backgroundStep()) {
        clampList(TAB_SHIPPED);
        if (app.screen == Screen::List) needRedraw = true;
    } else if (mainScreen && !app.syncing && haveBaseline && millis() - lastInputMs > BG_IDLE_MS && insta::step()) {
        if (app.screen == Screen::List) needRedraw = true;
    }

    if (tools::tick()) needRedraw = true;  // the open tool, plus the countdown alarm anywhere
    if (tools::keepAwake()) lastInputMs = millis();
    if (tools::wantsWake()) wake();

    if (!dimmed && millis() - lastInputMs > DIM_AFTER_MS) {
        dimmed = true;
        ui::setBrightness(DIM_LEVEL);
    }

    if (timeIsSet()) {
        int minute = time(nullptr) / 60;
        if (minute != lastMinute) {
            lastMinute = minute;
            needRedraw = true;
        }
    }
    static bool toastShown = false;
    bool toastNow = app.toast.length() && (int32_t)(app.toastUntil - millis()) > 0;
    if (toastNow != toastShown) {
        toastShown = toastNow;
        needRedraw = true;
    }
    static wl_status_t lastWifi = WL_IDLE_STATUS;
    if (WiFi.status() != lastWifi) {
        lastWifi = WiFi.status();
        needRedraw = true;
    }

    if (needRedraw) {
        needRedraw = false;
        ui::render();
    }
    deck::update(dimmed);
    delay(10);
}
