#include "data.h"
#include <WiFi.h>
#include <algorithm>
#include "app.h"
#include "config.h"
#include "etsy.h"
#include "store.h"
#include "text.h"
#include "usps.h"

namespace data {

static const int ROWS_VER = 2;  // bump when ShipRow contents change, to rebuild the list
static const size_t RAM_SHIPPED = 60;  // list size without an SD card
static const size_t RAM_PAYOUTS = 400;
static const long DAY = 86400;
static const long TRACK_WINDOW = 120 * DAY;      // follow deliveries for orders this recent
static const uint32_t USPS_GAP_MS = 80 * 1000;   // ~45 lookups an hour, under USPS's 60/hour
static const long USPS_RECHECK_S = 60 * 60;      // look at each parcel at most hourly
static const long LEDGER_WINDOW = 30 * DAY;      // ledger is fetched a month at a time
static const uint32_t LEDGER_IDLE_MS = 30 * 60 * 1000;
static const uint32_t COUNTS_EVERY_MS = 15 * 60 * 1000;
static const uint32_t PAYMENT_GAP_MS = 2000;

static time_t shipSynced = 0;
static bool forceFull = false;
static time_t ledgerFrom = 0, ledgerDone = 0;
static uint32_t ledgerNextMs = 0;
static uint32_t uspsNextMs = 0;
static int64_t balanceSeq = 0;
static time_t balanceSearchTo = 0;  // looking back for the newest ledger entry (0 = not searching)
static uint32_t countsNextMs = 0, paymentNextMs = 0;

// Estimated net per open order, so pending survives list refreshes.
struct OrderNet {
    uint64_t id;
    int64_t net;
    char cur[4];
};
static std::vector<OrderNet> nets;

static void saveState() {
    JsonDocument d;
    d["ship_synced"] = (long)shipSynced;
    d["ledger_from"] = (long)ledgerFrom;
    d["ledger_done"] = (long)ledgerDone;
    d["rows_ver"] = ROWS_VER;
    const AccountInfo& a = app.account;
    if (a.hasBalance) {
        d["balance"] = a.balance;
        d["balance_seq"] = balanceSeq;
        d["balance_at"] = (long)a.balanceAt;
        d["balance_checked"] = (long)a.balanceChecked;
        d["balance_cur"] = a.cur;
    }
    if (a.countsAt) {
        d["orders_received"] = a.received;
        d["orders_canceled"] = a.canceled;
        d["items_sold"] = a.itemsSold;
        d["counts_at"] = (long)a.countsAt;
    }
    store::writeJson("state.json", d);
}

static void addToSummary(const Payout& p) {
    PayoutSummary& s = app.paySum;
    int64_t a = p.amount < 0 ? -(int64_t)p.amount : p.amount;
    if (p.returned) {
        s.returned++;
        s.total -= a;
    } else {
        s.count++;
        s.total += a;
    }
    if (!s.cur.length()) s.cur = p.cur;
    if (!s.first || (time_t)p.created < s.first) s.first = p.created;
    if ((time_t)p.created > s.last) s.last = p.created;
}

static String monthYear(time_t t) {
    struct tm tm;
    localtime_r(&t, &tm);
    char buf[16];
    strftime(buf, sizeof buf, "%b %Y", &tm);
    return buf;
}

void begin() {
    app.shipped.open("shipped.dat", RAM_SHIPPED);
    app.payouts.open("payouts.dat", RAM_PAYOUTS);
    shipSynced = ledgerFrom = ledgerDone = 0;
    balanceSeq = 0;
    app.account = AccountInfo();
    JsonDocument d;
    if (store::readJson("state.json", d)) {
        shipSynced = d["ship_synced"] | 0L;
        ledgerFrom = d["ledger_from"] | 0L;
        ledgerDone = d["ledger_done"] | 0L;
        if ((d["rows_ver"] | 0) < ROWS_VER) forceFull = true;  // rows from older firmware lack new fields
        AccountInfo& a = app.account;
        if (d["balance"].is<long long>()) {
            a.hasBalance = true;
            a.balance = d["balance"].as<long long>();
            balanceSeq = d["balance_seq"] | (int64_t)0;
            a.balanceAt = d["balance_at"] | 0L;
            a.balanceChecked = d["balance_checked"] | 0L;
            a.cur = d["balance_cur"] | "";
        }
        if (d["counts_at"].is<long>()) {
            a.received = d["orders_received"] | -1;
            a.canceled = d["orders_canceled"] | -1;
            a.itemsSold = d["items_sold"] | -1;
            a.countsAt = d["counts_at"] | 0L;
        }
    }
    app.paySum = PayoutSummary();
    for (size_t i = 0; i < app.payouts.size(); i++) {
        Payout p;
        if (app.payouts.get(i, p)) addToSummary(p);
    }
    app.loaded[TAB_SHIPPED] = app.shipped.size() > 0;
    app.loaded[TAB_PAYOUTS] = ledgerDone > 0;
    app.ledgerCaughtUp = false;
    ledgerNextMs = millis() + 20000;  // let the first order sync go first
    uspsNextMs = millis() + 30000;
    countsNextMs = millis() + 10000;
    paymentNextMs = millis() + 12000;
    balanceSearchTo = 0;
    nets.clear();
}

// ---------- shipped orders ----------

struct IdIdx {
    uint64_t id;
    uint32_t idx;
    bool operator<(const IdIdx& o) const { return id < o.id; }
};

static std::vector<IdIdx> buildIndex() {
    std::vector<IdIdx> ix;
    ix.reserve(app.shipped.size());
    for (size_t i = 0; i < app.shipped.size(); i++) {
        ShipRow r;
        if (app.shipped.get(i, r)) ix.push_back({r.id, (uint32_t)i});
    }
    std::sort(ix.begin(), ix.end());
    return ix;
}

static int findIdx(const std::vector<IdIdx>& ix, uint64_t id) {
    auto it = std::lower_bound(ix.begin(), ix.end(), IdIdx{id, 0});
    return it != ix.end() && it->id == id ? (int)it->idx : -1;
}

// Keep what tracking already learned about a row, unless the tracking number changed.
static void mergeRow(ShipRow& fresh, const ShipRow& old) {
    if (strcmp(fresh.tracking, old.tracking) != 0) return;
    if (fresh.state != SS_DIGITAL) fresh.state = old.state;
    fresh.checkedAt = old.checkedAt;
    fresh.eventAt = old.eventAt;
    memcpy(fresh.trackText, old.trackText, sizeof fresh.trackText);
    memcpy(fresh.where, old.where, sizeof fresh.where);
}

static bool isUndelivered(const std::vector<uint64_t>& und, uint64_t id) {
    return std::binary_search(und.begin(), und.end(), id);
}

static void applyEtsyDelivered(ShipRow& r, bool undelivered) {
    if (r.state == SS_DIGITAL) return;
    if (!undelivered) r.state = SS_DELIVERED;
    else if (r.state == SS_UNKNOWN) r.state = SS_SHIPPED;
}

static bool fullShipped(String& err) {
    time_t started = time(nullptr);
    std::vector<uint64_t> und;
    if (!etsy::fetchUndelivered(0, und, err)) return false;
    std::vector<IdIdx> ix = buildIndex();
    if (!app.shipped.beginRewrite()) {
        err = "SD card write failed";
        return false;
    }
    bool writeFail = false;
    int total = 0;
    bool ok = etsy::forEachShipped(
        "",
        [&](const Order& o) {
            ShipRow r = etsy::toRow(o);
            ShipRow old;
            int i = findIdx(ix, r.id);
            if (i >= 0 && app.shipped.get(i, old)) mergeRow(r, old);
            applyEtsyDelivered(r, isUndelivered(und, r.id));
            store::saveOrder(o);
            if (app.shipped.rewriteAdd(r)) return true;
            writeFail = app.shipped.persistent();  // in RAM it's just full
            return false;
        },
        total, err);
    if (!ok || writeFail) {
        app.shipped.abortRewrite();
        if (writeFail) err = "SD card write failed";
        return false;
    }
    if (!app.shipped.commitRewrite()) {
        err = "SD card write failed";
        return false;
    }
    shipSynced = started;
    forceFull = false;
    saveState();
    Serial.printf("shipped: full sync, %d orders (%u undelivered)\n", (int)app.shipped.size(), (unsigned)und.size());
    return true;
}

static bool insertNewest(std::vector<ShipRow>& fresh) {
    std::sort(fresh.begin(), fresh.end(), [](const ShipRow& a, const ShipRow& b) { return a.created > b.created; });
    if (!app.shipped.beginRewrite()) return false;
    size_t fi = 0;
    bool room = true;
    for (size_t i = 0; i < app.shipped.size() && room; i++) {
        ShipRow old;
        if (!app.shipped.get(i, old)) break;
        while (room && fi < fresh.size() && fresh[fi].created >= old.created) room = app.shipped.rewriteAdd(fresh[fi++]);
        if (room) room = app.shipped.rewriteAdd(old);
    }
    while (room && fi < fresh.size()) room = app.shipped.rewriteAdd(fresh[fi++]);
    if (!room && app.shipped.persistent()) {
        app.shipped.abortRewrite();
        return false;
    }
    return app.shipped.commitRewrite();
}

static bool incrementalShipped(String& err) {
    time_t started = time(nullptr);
    std::vector<ShipRow> changed;
    int total = 0;
    bool ok = etsy::forEachShipped(
        "min_last_modified=" + String((long)(shipSynced - 600)),
        [&](const Order& o) {
            changed.push_back(etsy::toRow(o));
            store::saveOrder(o);
            return changed.size() < 400;
        },
        total, err);
    if (!ok) return false;
    std::vector<uint64_t> und;
    if (!etsy::fetchUndelivered(started - TRACK_WINDOW, und, err)) return false;

    std::vector<IdIdx> ix = buildIndex();
    std::vector<ShipRow> fresh;
    for (ShipRow& r : changed) {
        int i = findIdx(ix, r.id);
        ShipRow old;
        if (i >= 0 && app.shipped.get(i, old)) {
            mergeRow(r, old);
            if (memcmp(&r, &old, sizeof r)) app.shipped.set(i, r);
        } else {
            applyEtsyDelivered(r, isUndelivered(und, r.id) || (time_t)r.created < started - TRACK_WINDOW);
            fresh.push_back(r);
        }
    }
    if (!fresh.empty() && !insertNewest(fresh)) {
        err = "SD card write failed";
        return false;
    }
    // Etsy's delivered flag for recent orders (the list is newest first).
    for (size_t i = 0; i < app.shipped.size(); i++) {
        ShipRow r;
        if (!app.shipped.get(i, r) || (time_t)r.created < started - TRACK_WINDOW) break;
        uint8_t before = r.state;
        applyEtsyDelivered(r, isUndelivered(und, r.id));
        if (r.state != before) app.shipped.set(i, r);
    }
    shipSynced = started;
    saveState();
    if (changed.size()) Serial.printf("shipped: %u changed, %u new\n", (unsigned)changed.size(), (unsigned)fresh.size());
    return true;
}

bool syncShipped(String& err) {
    bool full = forceFull || !shipSynced || app.shipped.size() == 0;
    bool ok = full ? fullShipped(err) : incrementalShipped(err);
    if (ok) app.loaded[TAB_SHIPPED] = true;
    return ok;
}

void forceFullResync() { forceFull = true; }

bool loadShipped(int idx, Order& o, String& err) {
    ShipRow r;
    if (!app.shipped.get(idx, r)) {
        err = "order not found";
        return false;
    }
    if (store::loadOrder(r.id, o)) return true;
    if (WiFi.status() != WL_CONNECTED) {
        err = "offline - can't load order";
        return false;
    }
    if (!etsy::fetchReceipt(r.id, o, err)) return false;
    store::saveOrder(o);
    return true;
}

// ---------- USPS tracking ----------

static bool uspsStep() {
    if (!cfg.hasUsps()) {
        app.uspsStatus = "";
        return false;
    }
    if ((int32_t)(millis() - uspsNextMs) < 0) return false;
    uspsNextMs = millis() + USPS_GAP_MS;
    if (usps::blockedReason.length()) {
        app.uspsStatus = usps::blockedReason;
        return false;
    }
    time_t now = time(nullptr);
    int best = -1;
    ShipRow br;
    for (size_t i = 0; i < app.shipped.size(); i++) {
        ShipRow r;
        if (!app.shipped.get(i, r) || (time_t)r.created < now - TRACK_WINDOW) break;
        if (r.state == SS_DELIVERED || r.state == SS_DIGITAL || !r.tracking[0]) continue;
        if (!usps::isUsps(r.carrier, r.tracking)) continue;
        if (r.checkedAt && now - (time_t)r.checkedAt < USPS_RECHECK_S) continue;
        if (best < 0 || r.checkedAt < br.checkedAt) {
            best = i;
            br = r;
        }
    }
    if (best < 0) return false;

    usps::Track t;
    String err;
    usps::Result res = usps::track(br.tracking, t, err);
    switch (res) {
        case usps::OK:
            br.state = t.state;
            br.eventAt = t.eventAt;
            copyStr(br.trackText, sizeof br.trackText, t.text);
            copyStr(br.where, sizeof br.where, t.where);
            br.checkedAt = now;
            app.shipped.set(best, br);
            app.uspsStatus = "Working, last lookup " + fmtClock(now);
            Serial.printf("USPS %s: %s (%s)\n", br.tracking, t.text.c_str(), shipStateLabel(t.state));
            return true;
        case usps::NOT_FOUND:
            br.checkedAt = now;
            copyStr(br.trackText, sizeof br.trackText, "Not in USPS system yet");
            br.where[0] = 0;
            app.shipped.set(best, br);
            app.uspsStatus = "Working, last lookup " + fmtClock(now);
            return true;
        case usps::RATE_LIMITED:
            uspsNextMs = millis() + 20 * 60 * 1000;
            app.uspsStatus = "Rate limited, pausing 20 min";
            break;
        case usps::DENIED:
            app.uspsStatus = usps::blockedReason;
            Serial.println(err);
            break;
        default:
            uspsNextMs = millis() + 5 * 60 * 1000;
            app.uspsStatus = err;
            break;
    }
    Serial.println("USPS: " + err);
    return true;
}

// ---------- payouts ----------

static bool haveRecent(uint64_t entryId, time_t since) {
    for (size_t i = app.payouts.size(); i-- > 0;) {
        Payout p;
        if (!app.payouts.get(i, p) || (time_t)p.created < since) break;
        if (p.entryId == entryId) return true;
    }
    return false;
}

static void takeBalance(const etsy::LedgerLatest& l, bool current) {
    AccountInfo& a = app.account;
    if (l.found && (!a.hasBalance || l.seq >= balanceSeq)) {
        a.hasBalance = true;
        a.balance = l.balance;
        a.balanceAt = l.at;
        a.cur = l.cur;
        balanceSeq = l.seq;
    }
    if (current && a.hasBalance) a.balanceChecked = time(nullptr);
}

static bool ledgerStep() {
    if ((int32_t)(millis() - ledgerNextMs) < 0) return false;
    time_t now = time(nullptr);
    String err;
    if (!ledgerFrom) {
        time_t created;
        if (!etsy::fetchShopCreated(created, err)) {
            app.ledgerStatus = "Payouts: " + err;
            ledgerNextMs = millis() + 2 * 60 * 1000;
            return true;
        }
        ledgerFrom = ledgerDone = created - DAY;
        saveState();
    }
    time_t from, to;
    if (ledgerDone > now - 3 * DAY) {  // caught up: re-read the last 2 days to catch late entries
        from = ledgerDone - 2 * DAY;
        to = now;
    } else {
        from = ledgerDone + 1;
        to = min(now, ledgerDone + LEDGER_WINDOW);
    }
    std::vector<Payout> got;
    int scanned = 0;
    etsy::LedgerLatest latest;
    if (!etsy::fetchPayouts(from, to, got, scanned, err, &latest)) {
        app.ledgerStatus = "Payouts: " + err;
        Serial.println("ledger: " + err);
        ledgerNextMs = millis() + 2 * 60 * 1000;
        return true;
    }
    std::sort(got.begin(), got.end(), [](const Payout& a, const Payout& b) { return a.created < b.created; });
    int added = 0;
    for (const Payout& p : got) {
        if (haveRecent(p.entryId, from - DAY)) continue;
        if (!app.payouts.append(p)) break;
        addToSummary(p);
        added++;
    }
    ledgerDone = to;
    takeBalance(latest, to >= now);
    saveState();
    app.ledgerCaughtUp = to >= now;
    app.ledgerStatus = app.ledgerCaughtUp ? "" : "Reading history: " + monthYear(ledgerDone);
    app.loaded[TAB_PAYOUTS] = true;
    ledgerNextMs = millis() + (app.ledgerCaughtUp ? LEDGER_IDLE_MS : 1500);
    if (scanned || added)
        Serial.printf("ledger %s..%s: %d entries, %d payouts added\n", fmtDate(from).c_str(), fmtDate(to).c_str(),
                      scanned, added);
    return true;
}

// ---------- account ----------

// After an upgrade the ledger may already be caught up with no balance saved:
// walk back from today a month at a time until the newest entry turns up.
static bool balanceSearchStep() {
    AccountInfo& a = app.account;
    if (a.hasBalance || !app.ledgerCaughtUp || !ledgerFrom) return false;
    time_t now = time(nullptr);
    if (!balanceSearchTo) balanceSearchTo = now;
    if (balanceSearchTo <= ledgerFrom) {  // nothing ever happened on the ledger
        a.hasBalance = true;
        a.balance = 0;
        a.balanceChecked = now;
        saveState();
        return true;
    }
    time_t from = max(ledgerFrom, balanceSearchTo - LEDGER_WINDOW);
    std::vector<Payout> ignore;
    int scanned = 0;
    etsy::LedgerLatest latest;
    String err;
    if (!etsy::fetchPayouts(from, balanceSearchTo, ignore, scanned, err, &latest)) {
        a.error = "Balance: " + err;
        return true;
    }
    if (latest.found) {
        takeBalance(latest, true);
        balanceSearchTo = 0;
        saveState();
        Serial.printf("balance: %lld %s\n", (long long)a.balance, a.cur.c_str());
    } else {
        balanceSearchTo = from;
    }
    return true;
}

static bool countsStep() {
    if ((int32_t)(millis() - countsNextMs) < 0) return false;
    countsNextMs = millis() + COUNTS_EVERY_MS;
    etsy::OrderCounts c;
    String err;
    if (!etsy::fetchOrderCounts(c, err)) {
        app.account.error = "Orders: " + err;
        countsNextMs = millis() + 2 * 60 * 1000;
        return true;
    }
    AccountInfo& a = app.account;
    a.received = c.received;
    a.canceled = c.canceled;
    if (c.itemsSold >= 0) a.itemsSold = c.itemsSold;
    a.countsAt = time(nullptr);
    a.error = "";
    saveState();
    return true;
}

static const OrderNet* findNet(uint64_t id) {
    for (const OrderNet& n : nets)
        if (n.id == id) return &n;
    return nullptr;
}

static bool isOpen(uint64_t id) {
    for (const Order& o : app.toShip)
        if (o.receiptId == id) return true;
    return false;
}

void updatePending() {
    // Forget orders that shipped or were canceled.
    nets.erase(std::remove_if(nets.begin(), nets.end(), [](const OrderNet& n) { return !isOpen(n.id); }),
               nets.end());
    AccountInfo& a = app.account;
    a.pending = 0;
    a.pendingOrders = a.pendingWaiting = 0;
    for (const Order& o : app.toShip) {
        if (!o.isPaid) continue;
        const OrderNet* n = findNet(o.receiptId);
        if (!n) {
            a.pendingWaiting++;
            continue;
        }
        a.pending += n->net;
        a.pendingOrders++;
        if (!a.pendingCur.length()) a.pendingCur = n->cur;
    }
}

static bool paymentStep() {
    if (!app.loaded[TAB_TOSHIP] || (int32_t)(millis() - paymentNextMs) < 0) return false;
    const Order* next = nullptr;
    for (const Order& o : app.toShip)
        if (o.isPaid && !findNet(o.receiptId)) {
            next = &o;
            break;
        }
    if (!next) return false;
    paymentNextMs = millis() + PAYMENT_GAP_MS;
    int64_t net;
    String cur, err;
    if (!etsy::fetchReceiptNet(next->receiptId, net, cur, err)) {
        app.account.error = "Pending: " + err;
        paymentNextMs = millis() + 2 * 60 * 1000;
        return true;
    }
    // What the ledger keeps: Etsy also takes the sales tax it collected and its
    // 6.5% transaction fee on items and shipping.
    net -= next->taxMinor + (next->subtotalMinor * 65 + 500) / 1000 + (next->shippingMinor * 65 + 500) / 1000;
    OrderNet n = {next->receiptId, net, {0}};
    copyStr(n.cur, sizeof n.cur, cur);
    nets.push_back(n);
    updatePending();
    return true;
}

void refreshAccount() {
    countsNextMs = paymentNextMs = millis();
    nets.clear();
    updatePending();
    if (app.ledgerCaughtUp) ledgerNextMs = millis();
}

void rescanPayouts() {
    app.payouts.clear();
    app.paySum = PayoutSummary();
    ledgerFrom = ledgerDone = 0;
    saveState();
    app.ledgerCaughtUp = false;
    app.loaded[TAB_PAYOUTS] = false;
    app.ledgerStatus = "Reading history...";
    ledgerNextMs = millis();
}

bool backgroundStep() {
    if (!cfg.hasEtsy() || WiFi.status() != WL_CONNECTED || !timeIsSet()) return false;
    if (uspsStep()) return true;
    if (ledgerStep()) return true;
    if (paymentStep()) return true;
    if (countsStep()) return true;
    return balanceSearchStep();
}

}  // namespace data
