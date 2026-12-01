#pragma once
#include <Arduino.h>
#include <vector>
#include "insta.h"
#include "orders.h"
#include "ship.h"
#include "store.h"

#define FW_VERSION "0.5.0"

enum class Screen { Splash, List, Detail, Doc, WifiScan, WifiPass, NeedSetup, Tools, Tool };

enum Tab { TAB_TOSHIP = 0, TAB_SHIPPED = 1, TAB_PAYOUTS = 2, TAB_ACCOUNT = 3, TAB_INSTA = 4, TAB_COUNT = 5 };

// One key press (or auto-repeat) from the keyboard.
struct KeyEv {
    bool any = false;
    bool up = false, down = false, left = false, right = false;  // fn + ; . , /
    bool enter = false, back = false, esc = false, tab = false, space = false;
    bool bksp = false, del = false;  // back = either
    bool fn = false, ctrl = false, opt = false, alt = false;
    char ch = 0;  // the typed character (shift applied), 0 for none
};

// One rendered line of a scrollable document (order detail, info, help).
struct DocLine {
    String text;
    uint16_t color;
    uint8_t style;  // 0 body, 1 heading, 2 small/dim, 3 bold
};

// The same document as written, before wrapping to this screen: the CYD wraps it to its own.
struct RawPara {
    String text;
    uint16_t color;
    uint8_t style;  // as DocLine, plus 4 = a blank line
    uint8_t indent;
};

struct WifiNet {
    String ssid;
    int rssi;
    bool open;
};

struct PayoutSummary {
    int count = 0;     // payouts that reached the bank
    int returned = 0;  // payouts the bank sent back
    int64_t total = 0; // minor units, net of returned ones
    String cur;
    time_t first = 0, last = 0;
};

// Account tab: Etsy payment account balance, money waiting on unshipped
// orders, and all-time order counts.
struct AccountInfo {
    bool hasBalance = false;
    int64_t balance = 0;  // minor units, running balance after the newest ledger entry
    String cur;
    time_t balanceAt = 0;  // when that entry was made
    time_t balanceChecked = 0;

    int64_t pending = 0;  // net of paid orders not shipped yet
    String pendingCur;
    int pendingOrders = 0;  // orders counted in `pending`
    int pendingWaiting = 0; // open orders whose payment hasn't been looked up yet

    int received = -1, canceled = -1, itemsSold = -1;
    time_t countsAt = 0;
    String error;
};

struct AppState {
    Screen screen = Screen::Splash;
    int tab = TAB_TOSHIP;
    std::vector<Order> toShip;  // open orders, kept fully in RAM
    Table<ShipRow> shipped;     // every shipped order, newest first (SD card)
    Table<Payout> payouts;      // every payout to the bank, oldest first (SD card)
    PayoutSummary paySum;
    AccountInfo account;
    insta::Stats ig;
    int toShipTotal = 0;
    bool loaded[TAB_COUNT] = {};
    int sel[TAB_COUNT] = {};
    int top[TAB_COUNT] = {};

    // Scrollable document view (detail / info / help)
    std::vector<DocLine> doc;
    std::vector<RawPara> docRaw;
    String docTitle, docRight;
    int docScroll = 0;
    int detailIdx = 0;
    Screen docReturn = Screen::List;

    // Status
    bool syncing = false;
    time_t lastSync = 0;
    String lastError;
    String ledgerStatus;  // "Scanning Mar 2025..." / ""
    bool ledgerCaughtUp = false;
    String uspsStatus;
    String toast;
    uint16_t toastColor = 0xFFFF;
    uint32_t toastUntil = 0;

    // Splash / setup messages
    String splashTitle, splashSub;

    // WiFi setup
    std::vector<WifiNet> nets;
    int wifiSel = 0, wifiTop = 0;
    String wifiSsid, wifiPass, wifiMsg;
    bool scanning = false;

    int listSize(int t) {
        switch (t) {
            case TAB_TOSHIP: return toShip.size();
            case TAB_SHIPPED: return shipped.size();
            case TAB_PAYOUTS: return payouts.size();
            default: return 0;
        }
    }
};

extern AppState app;
