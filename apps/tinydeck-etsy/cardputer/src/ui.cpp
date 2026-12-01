#include "ui.h"
#include <M5Cardputer.h>
#include <WiFi.h>
#include "config.h"
#include "deck.h"
#include "text.h"
#include "tools.h"
#include "usps.h"

namespace ui {

static M5Canvas canvas(&M5Cardputer.Display);
static const lgfx::IFont* F_BODY = &fonts::efontJA_12;
static const lgfx::IFont* F_BOLD = &fonts::efontJA_12_b;
static const lgfx::IFont* F_SMALL = &fonts::efontJA_10;

static const lgfx::IFont* fontFor(uint8_t style) {
    switch (style) {
        case 1:
        case 3: return F_BOLD;
        case 2: return F_SMALL;
        default: return F_BODY;
    }
}

void begin() {
    // M5GFX >= 0.3 already maps rotation 0 to landscape on the Cardputer/ADV;
    // older versions need rotation 1. Only rotate if the panel came up portrait.
    auto& d = M5Cardputer.Display;
    if (d.width() < d.height()) d.setRotation(1);
    canvas.setColorDepth(16);
    if (!canvas.createSprite(W, H)) {  // fall back to 8-bit if RAM is tight
        canvas.setColorDepth(8);
        canvas.createSprite(W, H);
    }
    canvas.setTextWrap(false);
}

void setBrightness(uint8_t b) { M5Cardputer.Display.setBrightness(b); }

M5Canvas& gfx() { return canvas; }

// ---------- text helpers ----------

static int utf8Len(uint8_t c) {
    if (c < 0x80) return 1;
    if ((c >> 5) == 6) return 2;
    if ((c >> 4) == 14) return 3;
    if ((c >> 3) == 30) return 4;
    return 1;
}

static void popUtf8(String& s) {
    while (s.length() && (s[s.length() - 1] & 0xC0) == 0x80) s.remove(s.length() - 1);
    if (s.length()) s.remove(s.length() - 1);
}

// Truncate to fit maxW pixels in the current font, adding "..".
String fit(const String& s, int maxW) {
    if (canvas.textWidth(s) <= maxW) return s;
    String t = s;
    int ell = canvas.textWidth("..");
    while (t.length() && canvas.textWidth(t) + ell > maxW) popUtf8(t);
    t.trim();
    return t + "..";
}

static String firstLine(const String& s) {
    int nl = s.indexOf('\n');
    return nl < 0 ? s : s.substring(0, nl);
}

static String u64str(uint64_t v) {
    char buf[24];
    snprintf(buf, sizeof buf, "%llu", (unsigned long long)v);
    return buf;
}

// ---------- document (scrollable text) ----------

void docClear() {
    app.doc.clear();
    app.docRaw.clear();
    app.docScroll = 0;
}

static void pushLine(const String& text, uint16_t color, uint8_t style) {
    app.doc.push_back({text, color, style});
}

static void wrapPara(const String& para, uint16_t color, uint8_t style, const String& prefix, int maxW) {
    String line = prefix;
    bool hasWord = false;
    int n = para.length();
    int i = 0;
    while (i < n) {
        int j = para.indexOf(' ', i);
        if (j < 0) j = n;
        String word = para.substring(i, j);
        String cand = hasWord ? line + " " + word : line + word;
        if (canvas.textWidth(cand) <= maxW) {
            line = cand;
            hasWord = true;
        } else if (hasWord) {
            pushLine(line, color, style);
            line = prefix;
            hasWord = false;
            continue;  // retry the same word on a fresh line
        } else {
            // Single word wider than the line: hard-break it.
            String part = line;
            int k = 0;
            while (k < (int)word.length()) {
                int cl = utf8Len(word[k]);
                String next = part + word.substring(k, k + cl);
                if (canvas.textWidth(next) > maxW && part.length() > prefix.length()) {
                    pushLine(part, color, style);
                    part = prefix;
                    continue;
                }
                part = next;
                k += cl;
            }
            line = part;
            hasWord = true;
        }
        i = j + 1;
    }
    if (hasWord) pushLine(line, color, style);
}

void docAdd(const String& text, uint16_t color, uint8_t style, int indent) {
    app.docRaw.push_back({text, color, style, (uint8_t)indent});
    canvas.setFont(fontFor(style));
    String prefix;
    for (int i = 0; i < indent; i++) prefix += ' ';
    int maxW = W - 12;
    int start = 0;
    while (true) {
        int nl = text.indexOf('\n', start);
        String para = text.substring(start, nl < 0 ? text.length() : nl);
        para.trim();
        if (para.length()) wrapPara(para, color, style, prefix, maxW);
        else if (nl >= 0) pushLine("", color, style);
        if (nl < 0) break;
        start = nl + 1;
    }
}

static void docHeading(const String& text, uint16_t color = ORANGE) {
    if (!app.doc.empty()) pushLine("", TEXT, 0);
    pushLine(text, color, 1);
    app.docRaw.push_back({text, color, 1, 0});
}

static void docKV(const String& k, const String& v, uint16_t vColor = TEXT) {
    if (!v.length()) return;
    docAdd(k + ": " + v, vColor, 0);
}

void buildDetail(const Order& o, int idx, int count, const ShipRow* row) {
    docClear();
    app.docTitle = "#" + u64str(o.receiptId);
    app.docRight = String(idx + 1) + "/" + String(count);

    if (o.isShipped) {
        uint8_t st = row ? row->state : SS_SHIPPED;
        String head = shipStateLabel(st);
        head.toUpperCase();
        if (st == SS_DELIVERED && row && row->eventAt) head += " " + fmtDate(row->eventAt);
        docAdd(head, st == SS_SHIPPED || st == SS_UNKNOWN ? GREEN : shipStateColor(st), 3);
        docAdd("Shipped " + fmtDate(o.shippedAt), DIM, 2);
    } else {
        int urg;
        String lbl = shipByLabel(o.shipBy, urg);
        uint16_t c = urg == 3 ? RED : urg >= 1 ? AMBER : TEXT;
        docAdd(lbl.length() ? "To ship - " + lbl : "To ship", c, 3);
    }
    docAdd("Ordered " + fmtDateTime(o.created), DIM, 2);
    if (!o.isPaid) docAdd("NOT PAID YET", RED, 3);

    docHeading("SHIP TO");
    docAdd(o.address.length() ? o.address : o.buyer);

    docHeading("ITEMS (" + String(o.itemCount()) + ")");
    for (auto& it : o.items) {
        docAdd(String(it.qty) + " x " + it.title, TEXT, 3);
        int start = 0;
        while (it.options.length()) {
            int nl = it.options.indexOf('\n', start);
            String opt = it.options.substring(start, nl < 0 ? it.options.length() : nl);
            bool pers = opt.indexOf("ersonali") >= 0;
            docAdd(opt, pers ? AMBER : TEXT, 0, 2);
            if (nl < 0) break;
            start = nl + 1;
        }
        if (it.sku.length()) docAdd("SKU " + it.sku, DIM, 2, 2);
        if (it.digital) docAdd("Digital download", BLUE, 2, 2);
        if (it.price.length()) docAdd(it.price + " each", DIM, 2, 2);
    }

    if (o.shipMethod.length()) {
        docHeading("SHIPPING");
        docAdd(o.shipMethod);
    }
    if (o.buyerMsg.length()) {
        docHeading("NOTE FROM BUYER", BLUE);
        docAdd(o.buyerMsg);
    }
    if (o.isGift) {
        docHeading("GIFT", PURPLE);
        docAdd(o.giftMsg.length() ? o.giftMsg : "Marked as a gift (no message)");
    }

    docHeading("PAYMENT");
    docKV("Items", o.subtotal);
    docKV("Shipping", o.shipping);
    docKV("Tax", o.tax);
    if (o.discount.length()) docKV("Discount", "-" + o.discount, GREEN);
    docAdd("Total: " + o.total, TEXT, 3);

    if (o.isShipped || o.tracking.length()) {
        docHeading("TRACKING", GREEN);
        docKV("Carrier", o.carrier);
        docKV("Number", o.tracking);
        if (!o.tracking.length()) docAdd("No tracking number", DIM, 2);
        if (row && row->state != SS_DIGITAL) {
            if (row->trackText[0]) docAdd(row->trackText, shipStateColor(row->state));
            String when = row->where;
            if (row->eventAt && row->checkedAt) when += (when.length() ? "  " : "") + fmtDateTime(row->eventAt);
            if (when.length()) docAdd(when, DIM, 2);
            bool uspsParcel = usps::isUsps(row->carrier, row->tracking) && row->tracking[0];
            if (row->checkedAt) docAdd("Checked with USPS " + fmtDateTime(row->checkedAt), FAINT, 2);
            else if (row->state == SS_DELIVERED) docAdd("Delivered according to Etsy", FAINT, 2);
            else if (uspsParcel && cfg.hasUsps() && !usps::blockedReason.length())
                docAdd("Waiting for USPS lookup", FAINT, 2);
            else if (uspsParcel && usps::blockedReason.length()) docAdd(usps::blockedReason, RED, 2);
            else if (!cfg.hasUsps()) docAdd("Status from Etsy (add USPS keys for transit detail)", FAINT, 2);
        }
    }
    pushLine("", TEXT, 0);
    app.docRaw.push_back({"", TEXT, 4, 0});
    docAdd("Etsy status: " + o.status, FAINT, 2);
}

// ---------- drawing ----------

void drawScrollbar(int y0, int h, int total, int visible, int first) {
    if (total <= visible) return;
    int th = max(8, h * visible / total);
    int ty = y0 + (h - th) * first / max(1, total - visible);
    canvas.fillRect(W - 2, y0, 2, h, PANEL);
    canvas.fillRect(W - 2, ty, 2, th, DIM);
}

// Draws battery / clock / sync state right-aligned; returns the x where it ends.
int drawStatusRight(int rightX) {
    canvas.setFont(F_SMALL);
    canvas.setTextDatum(top_right);
    int x = rightX;
    int bat = M5Cardputer.Power.getBatteryLevel();
    if (bat >= 0 && bat <= 100) {
        canvas.setTextColor(bat <= 15 ? RED : DIM);
        String b = String(bat) + "%";
        canvas.drawString(b, x, 3);
        x -= canvas.textWidth(b) + 5;
    }
    if (timeIsSet()) {
        canvas.setTextColor(TEXT);
        String c = fmtClock(time(nullptr));
        canvas.drawString(c, x, 3);
        x -= canvas.textWidth(c) + 5;
    }
    const char* st = nullptr;
    if (app.syncing) {
        canvas.setTextColor(ORANGE);
        st = "sync";
    } else if (WiFi.status() != WL_CONNECTED) {
        canvas.setTextColor(RED);
        st = "offline";
    } else if (app.lastError.length()) {
        canvas.setTextColor(RED);
        st = "!";
    }
    if (st) {
        canvas.drawString(st, x, 3);
        x -= canvas.textWidth(st) + 5;
    }
    canvas.setTextDatum(top_left);
    return x;
}

void drawTitleBar(const String& title, const String& right) {
    canvas.fillRect(0, 0, W, HEADER_H, PANEL);
    canvas.setFont(F_BOLD);
    canvas.setTextColor(TEXT);
    canvas.setTextDatum(top_left);
    int rightW = 0;
    if (right.length()) {
        canvas.setFont(F_SMALL);
        rightW = canvas.textWidth(right) + 6;
        canvas.setTextColor(DIM);
        canvas.setTextDatum(top_right);
        canvas.drawString(right, W - 4, 3);
        canvas.setTextDatum(top_left);
        canvas.setFont(F_BOLD);
        canvas.setTextColor(TEXT);
    }
    canvas.drawString(fit(title, W - 8 - rightW), 4, 2);
}

void drawCentered(const String& text, int y, const lgfx::IFont* f, uint16_t color) {
    canvas.setFont(f);
    canvas.setTextColor(color);
    canvas.setTextDatum(top_center);
    canvas.drawString(fit(text, W - 10), W / 2, y);
    canvas.setTextDatum(top_left);
}

static int drawBadge(int xRight, int y, const char* letter, uint16_t color) {
    canvas.setFont(F_SMALL);
    int w = canvas.textWidth(letter) + 5;
    int x = xRight - w;
    canvas.fillRoundRect(x, y, w, 12, 2, color);
    canvas.setTextColor(BG);
    canvas.drawString(letter, x + 3, y + 1);
    return w + 3;
}

static void drawTabs() {
    canvas.fillRect(0, 0, W, HEADER_H, PANEL);
    int avail = drawStatusRight(W - 3) - 6;
    static const char* names[TAB_COUNT] = {"TO SHIP", "SHIPPED", "PAYOUTS", "ACCOUNT", "INSTA"};
    static const char* shortNames[TAB_COUNT] = {"SHIP", "SENT", "PAY", "ACCT", "IG"};
    int counts[TAB_COUNT] = {app.toShipTotal, (int)app.shipped.size(), app.paySum.count, 0, 0};
    String labels[TAB_COUNT];
    // Shrink to fit: bold with counts, small with counts, counts on the active
    // tab only, then short names.
    for (int pass = 0; pass < 4; pass++) {
        canvas.setFont(pass == 0 ? F_BOLD : F_SMALL);
        int total = 0;
        for (int t = 0; t < TAB_COUNT; t++) {
            labels[t] = pass < 3 ? names[t] : shortNames[t];
            if (app.loaded[t] && t < TAB_ACCOUNT && (pass < 2 || t == app.tab)) labels[t] += " " + String(counts[t]);
            total += canvas.textWidth(labels[t]) + 8 + 3;
        }
        if (total <= avail + 3) break;
    }
    int x = 2;
    for (int t = 0; t < TAB_COUNT; t++) {
        int w = canvas.textWidth(labels[t]) + 8;
        bool active = app.tab == t;
        if (active) canvas.fillRoundRect(x, 1, w, HEADER_H - 2, 3, ORANGE);
        canvas.setTextColor(active ? BG : DIM);
        canvas.drawString(labels[t], x + 4, canvas.getFont() == F_SMALL ? 3 : 2);
        x += w + 3;
    }
}

static void drawRowFrame(int y, bool isSel, int h) {
    if (isSel) {
        canvas.fillRect(0, y, W, h - 1, SELBG);
        canvas.fillRect(0, y, 3, h - 1, ORANGE);
    }
}

// Two-line order row: buyer, badges and total on top; summary and status below.
static void drawOrderRow(int y, bool isSel, const String& buyer, const String& total, uint8_t flags,
                         const String& left, const String& right, uint16_t rightColor) {
    drawRowFrame(y, isSel, ROW_H);
    canvas.setFont(F_BODY);
    canvas.setTextColor(TEXT);
    canvas.setTextDatum(top_right);
    canvas.drawString(total, W - 6, y + 2);
    int xr = W - 6 - canvas.textWidth(total) - 5;
    canvas.setTextDatum(top_left);
    if (flags & SF_GIFT) xr -= drawBadge(xr, y + 2, "G", PURPLE);
    if (flags & SF_MSG) xr -= drawBadge(xr, y + 2, "M", BLUE);
    if (flags & SF_PERS) xr -= drawBadge(xr, y + 2, "P", AMBER);
    // Item color dots before the name. Black gets a light ring so it shows on the dark background.
    int xl = 7;
    if (flags & SF_BLACK) {
        canvas.fillCircle(xl + 4, y + 8, 4, rgb(0, 0, 0));
        canvas.drawCircle(xl + 4, y + 8, 4, rgb(170, 170, 180));
        xl += 12;
    }
    if (flags & SF_PURPLE) {
        canvas.fillCircle(xl + 4, y + 8, 4, rgb(150, 60, 230));
        xl += 12;
    }
    canvas.setFont(F_BOLD);
    canvas.setTextColor(TEXT);
    canvas.drawString(fit(buyer.length() ? buyer : "(no name)", xr - xl - 1), xl, y + 2);

    canvas.setFont(F_SMALL);
    canvas.setTextDatum(top_right);
    canvas.setTextColor(rightColor);
    canvas.drawString(right, W - 6, y + 16);
    int rw = canvas.textWidth(right);
    canvas.setTextDatum(top_left);
    canvas.setTextColor(DIM);
    canvas.drawString(fit(left, W - 7 - rw - 14), 7, y + 16);
    if (!isSel) canvas.drawFastHLine(7, y + ROW_H - 1, W - 14, PANEL);
}

static String itemsSummary(int n, const String& firstTitle) {
    String s = String(n) + (n == 1 ? " item" : " items");
    if (firstTitle.length()) s += " - " + firstTitle;
    return s;
}

uint16_t shipStateColor(uint8_t s) {
    switch (s) {
        case SS_PRE: return AMBER;
        case SS_TRANSIT:
        case SS_OFD: return BLUE;
        case SS_DELIVERED: return GREEN;
        case SS_ALERT: return RED;
        case SS_DIGITAL: return PURPLE;
        default: return DIM;
    }
}

static String shipStateShort(const ShipRow& r) {
    switch (r.state) {
        case SS_DELIVERED: return r.eventAt ? "Delivered " + fmtDate(r.eventAt) : String("Delivered");
        case SS_PRE: return "Pre-transit";
        case SS_TRANSIT: return "In transit";
        case SS_OFD: return "Out for delivery";
        case SS_ALERT: return "Alert";
        case SS_DIGITAL: return "Digital";
        default: return "Shipped " + fmtDate(r.shippedAt ? r.shippedAt : r.created);
    }
}

static bool renderListState(int n, const char* loading, const char* empty1, const char* empty2) {
    if (!app.loaded[app.tab]) {
        if (app.lastError.length() && app.tab != TAB_PAYOUTS) {
            drawCentered("Couldn't load orders", 46, F_BOLD, RED);
            canvas.setFont(F_SMALL);
            docClear();
            docAdd(app.lastError, DIM, 2);
            for (size_t i = 0; i < app.doc.size() && i < 3; i++) drawCentered(app.doc[i].text, 64 + i * 12, F_SMALL, DIM);
            app.doc.clear();
            drawCentered("Press R to retry", 108, F_SMALL, FAINT);
        } else {
            drawCentered(loading, 56, F_BODY, DIM);
            if (app.tab == TAB_PAYOUTS && app.ledgerStatus.length())
                drawCentered(app.ledgerStatus, 74, F_SMALL, app.ledgerStatus.startsWith("Payouts:") ? RED : FAINT);
        }
        return true;
    }
    if (n == 0) {
        bool good = app.tab == TAB_TOSHIP;
        drawCentered(empty1, 50, F_BOLD, good ? GREEN : DIM);
        drawCentered(empty2, 68, F_SMALL, DIM);
        return true;
    }
    return false;
}

static void renderToShip() {
    auto& v = app.toShip;
    if (renderListState(v.size(), "Loading orders...", "All caught up!", "No orders waiting to ship")) return;
    int y0 = HEADER_H + 1;
    int sel = app.sel[app.tab], top = app.top[app.tab];
    for (int r = 0; r < ROWS && top + r < (int)v.size(); r++) {
        const Order& o = v[top + r];
        uint8_t flags = (o.isGift ? SF_GIFT : 0) | (o.buyerMsg.length() ? SF_MSG : 0) |
                        (o.hasPersonalization() ? SF_PERS : 0) | o.colorFlags();
        int urg;
        String right = shipByLabel(o.shipBy, urg);
        uint16_t rc = urg == 3 ? RED : urg >= 1 ? AMBER : DIM;
        drawOrderRow(y0 + r * ROW_H, top + r == sel, o.buyer, o.total, flags,
                     itemsSummary(o.itemCount(), o.items.empty() ? "" : firstLine(o.items[0].title)), right, rc);
    }
    drawScrollbar(y0, H - y0, v.size(), ROWS, top);
}

static void renderShipped() {
    int n = app.shipped.size();
    if (renderListState(n, app.syncing ? "Loading shipped orders..." : "Loading...", "No shipped orders yet", ""))
        return;
    int y0 = HEADER_H + 1;
    int sel = app.sel[app.tab], top = app.top[app.tab];
    for (int r = 0; r < ROWS && top + r < n; r++) {
        ShipRow row;
        if (!app.shipped.get(top + r, row)) break;
        drawOrderRow(y0 + r * ROW_H, top + r == sel, row.buyer, row.total, row.flags, itemsSummary(row.items, row.item),
                     shipStateShort(row), shipStateColor(row.state));
    }
    drawScrollbar(y0, H - y0, n, ROWS, top);
}

static void renderPayouts() {
    int n = app.payouts.size();
    const PayoutSummary& s = app.paySum;
    int y0 = HEADER_H + 1;
    if (n == 0) {
        if (!app.ledgerCaughtUp) {
            drawCentered("Reading payout history...", 56, F_BODY, DIM);
            if (app.ledgerStatus.length())
                drawCentered(app.ledgerStatus, 74, F_SMALL, app.ledgerStatus.startsWith("Payouts:") ? RED : FAINT);
        } else {
            drawCentered("No payouts yet", 50, F_BOLD, DIM);
            drawCentered("Etsy hasn't sent money to your bank", 68, F_SMALL, DIM);
        }
        return;
    }
    // Totals strip
    canvas.fillRect(0, y0, W, PAY_SUM_H - 1, BG);
    canvas.setFont(F_BOLD);
    canvas.setTextColor(GREEN);
    String tot = fmtMinor(s.total, s.cur.c_str());
    canvas.drawString(tot, 6, y0 + 1);
    int tw = canvas.textWidth(tot);
    canvas.setFont(F_SMALL);
    canvas.setTextColor(DIM);
    String cnt = String(s.count) + (s.count == 1 ? " payout" : " payouts");
    if (!app.ledgerCaughtUp) {
        canvas.setTextColor(AMBER);
        cnt += " so far";
    }
    canvas.drawString(fit(cnt, W - tw - 20), tw + 12, y0 + 3);
    canvas.drawFastHLine(0, y0 + PAY_SUM_H - 1, W, PANEL);

    int ly = y0 + PAY_SUM_H;
    int sel = app.sel[app.tab], top = app.top[app.tab];
    for (int r = 0; r < PAY_ROWS && top + r < n; r++) {
        Payout p;
        if (!app.payouts.get(n - 1 - (top + r), p)) break;  // newest first
        int y = ly + r * PAY_ROW_H;
        drawRowFrame(y, top + r == sel, PAY_ROW_H + 1);
        time_t t = p.created;
        struct tm tm;
        localtime_r(&t, &tm);
        char date[20];
        strftime(date, sizeof date, "%a %b %d %Y", &tm);
        canvas.setFont(F_BODY);
        canvas.setTextColor(TEXT);
        canvas.drawString(date, 7, y + 1);
        int64_t a = p.amount < 0 ? -(int64_t)p.amount : p.amount;
        String amt = (p.returned ? "returned " : "") + fmtMinor(a, p.cur);
        canvas.setTextDatum(top_right);
        canvas.setTextColor(p.returned ? RED : GREEN);
        canvas.drawString(amt, W - 6, y + 1);
        canvas.setTextDatum(top_left);
    }
    drawScrollbar(ly, H - ly, n, PAY_ROWS, top);
}

// One block of the Account tab: label and amount, with a note underneath.
static void drawStat(int y, const String& label, const String& value, uint16_t valueColor, const String& note,
                     uint16_t noteColor) {
    canvas.setFont(F_BOLD);
    canvas.setTextDatum(top_right);
    canvas.setTextColor(valueColor);
    canvas.drawString(value, W - 6, y + 2);
    int vw = canvas.textWidth(value);
    canvas.setTextDatum(top_left);
    canvas.setFont(F_BODY);
    canvas.setTextColor(TEXT);
    canvas.drawString(fit(label, W - 13 - vw - 8), 7, y + 2);
    canvas.setFont(F_SMALL);
    canvas.setTextColor(noteColor);
    canvas.drawString(fit(note, W - 14), 7, y + 16);
    canvas.drawFastHLine(7, y + ROW_H - 1, W - 14, PANEL);
}

static String plural(int n, const char* one, const char* many) { return String(n) + " " + (n == 1 ? one : many); }

static void renderAccount() {
    const AccountInfo& a = app.account;
    String err = a.error;
    int y = HEADER_H + 1;

    // Current balance
    String note;
    uint16_t nc = DIM;
    if (err.startsWith("Balance:")) note = err, nc = RED;
    else if (!a.hasBalance) note = app.ledgerCaughtUp ? "Looking up..." : "Reading ledger history...", nc = FAINT;
    else if (a.balanceAt) note = "Includes pending, changed " + fmtDate(a.balanceAt) + " " + fmtClock(a.balanceAt);
    else note = "No activity on the ledger yet";
    drawStat(y, "Current balance", a.hasBalance ? fmtMinor(a.balance, a.cur.c_str()) : String("--"),
             a.balance < 0 ? RED : GREEN, note, nc);
    y += ROW_H;

    // Pending: paid but not shipped
    const char* pcur = a.pendingCur.length() ? a.pendingCur.c_str() : a.cur.c_str();
    nc = DIM;
    if (err.startsWith("Pending:")) note = err, nc = RED;
    else if (!app.loaded[TAB_TOSHIP]) note = "Loading open orders...", nc = FAINT;
    else if (a.pendingWaiting) note = "Checking " + String(a.pendingOrders) + " of " +
                                      String(a.pendingOrders + a.pendingWaiting) + " unshipped orders...", nc = FAINT;
    else note = plural(a.pendingOrders, "unshipped order", "unshipped orders") + ", after fees & tax";
    if (app.loaded[TAB_TOSHIP] && app.toShipTotal > (int)app.toShip.size())
        note = "First " + String(app.toShip.size()) + " of " + String(app.toShipTotal) + " open orders";
    bool pendingKnown = app.loaded[TAB_TOSHIP] && (a.pendingOrders || !a.pendingWaiting);
    drawStat(y, "Pending", pendingKnown ? fmtMinor(a.pending, pcur) : String("--"), AMBER, note, nc);
    y += ROW_H;

    // Orders received
    nc = DIM;
    note = "";
    if (err.startsWith("Orders:")) note = err, nc = RED;
    else if (a.received < 0) note = "Looking up...", nc = FAINT;
    else {
        if (a.canceled > 0) note = String(a.canceled) + " canceled";
        if (a.itemsSold >= 0) note += (note.length() ? ", " : "") + plural(a.itemsSold, "item sold", "items sold");
        if (!note.length()) note = "Since the shop opened";
    }
    drawStat(y, "Orders received", a.received >= 0 ? String(a.received) : String("--"), TEXT, note, nc);
    y += ROW_H;

    // Paid out to the bank
    const PayoutSummary& ps = app.paySum;
    note = plural(ps.count, "payout", "payouts") + (app.ledgerCaughtUp ? "" : " so far");
    if (ps.last) note += ", last " + fmtDate(ps.last);
    drawStat(y, "Paid to bank", app.loaded[TAB_PAYOUTS] ? fmtMinor(ps.total, ps.cur.length() ? ps.cur.c_str() : a.cur.c_str())
                                                       : String("--"),
             GREEN, note, app.ledgerCaughtUp ? DIM : AMBER);
}

static String num(long v) {
    if (v < 0) return "--";
    String d = String(v), out;
    for (int i = 0; i < (int)d.length(); i++) {
        if (i && (d.length() - i) % 3 == 0) out += ',';
        out += d[i];
    }
    return out;
}

static String signedNum(long v) { return v > 0 ? "+" + num(v) : v < 0 ? "-" + num(-v) : String("0"); }

static void renderInsta() {
    const insta::Stats& g = app.ig;
    if (!cfg.hasInstagram()) {
        drawCentered("Instagram not set up", 48, F_BOLD, DIM);
        drawCentered("On the PC run:", 68, F_SMALL, DIM);
        drawCentered("etsy_setup.py --instagram", 82, F_SMALL, TEXT);
        return;
    }
    if (!g.profileAt) {
        drawCentered(g.error.length() ? "Instagram error" : "Loading Instagram...", 50, F_BOLD,
                     g.error.length() ? RED : DIM);
        if (g.error.length()) {
            docClear();
            docAdd(g.error, DIM, 2);
            for (size_t i = 0; i < app.doc.size() && i < 3; i++) drawCentered(app.doc[i].text, 68 + i * 12, F_SMALL, DIM);
            app.doc.clear();
        }
        return;
    }
    int y = HEADER_H + 1;

    // Followers
    String note;
    uint16_t nc = DIM;
    if (g.error.length()) note = g.error, nc = RED;
    else if (g.haveGained)
        note = signedNum(g.gainedToday) + " today, " + signedNum(g.gainedWeek) +
               (g.countingSince ? " since " + fmtDate(g.countingSince) : String(" in 7 days")) + ", @" + g.username;
    else note = "@" + g.username;
    drawStat(y, "Followers", num(g.followers), PURPLE, note, nc);
    y += ROW_H;

    // Reach
    const long* t = g.today;
    const long* w = g.week;
    if (!g.insightsAt) note = "Loading stats...", nc = FAINT;
    else {
        note = "7 days " + num(w[insta::M_REACH]) + ", views today " + num(t[insta::M_VIEWS]);
        nc = DIM;
    }
    drawStat(y, "Reach today", num(t[insta::M_REACH]), TEXT, note, nc);
    y += ROW_H;

    // Interactions
    note = g.insightsAt ? num(t[insta::M_LIKES]) + " likes, " + num(t[insta::M_COMMENTS]) + " comments, " +
                              num(t[insta::M_SHARES]) + " shares"
                        : String("Loading stats...");
    drawStat(y, "Interactions today", num(t[insta::M_INTERACTIONS]), TEXT, note, g.insightsAt ? DIM : FAINT);
    y += ROW_H;

    // Latest post
    if (g.posts.empty()) {
        drawStat(y, "Latest post", "--", TEXT, g.postsAt ? "No posts yet" : "Loading posts...", FAINT);
    } else {
        const insta::Post& p = g.posts.front();
        note = fmtDate(p.at) + ", " + num(p.comments) + " comments" + (p.caption.length() ? " - " + p.caption : "");
        drawStat(y, "Latest post", num(p.likes) + " likes", TEXT, note, DIM);
    }
}

static void renderList() {
    canvas.fillScreen(BG);
    drawTabs();
    if (app.tab == TAB_TOSHIP) renderToShip();
    else if (app.tab == TAB_SHIPPED) renderShipped();
    else if (app.tab == TAB_PAYOUTS) renderPayouts();
    else if (app.tab == TAB_ACCOUNT) renderAccount();
    else renderInsta();
}

static void renderDoc() {
    canvas.fillScreen(BG);
    drawTitleBar(app.docTitle, app.docRight);
    int y0 = HEADER_H + 2;
    for (int i = 0; i < DOC_LINES && app.docScroll + i < (int)app.doc.size(); i++) {
        const DocLine& l = app.doc[app.docScroll + i];
        canvas.setFont(fontFor(l.style));
        canvas.setTextColor(l.color);
        canvas.drawString(l.text, 5, y0 + i * DOC_LINE_H + (l.style == 2 ? 1 : 0));
    }
    drawScrollbar(y0, H - y0, app.doc.size(), DOC_LINES, app.docScroll);
}

static void renderWifiScan() {
    canvas.fillScreen(BG);
    drawTitleBar("Choose WiFi", "R rescan");
    if (app.scanning) {
        drawCentered("Scanning...", 60, F_BODY, DIM);
        return;
    }
    if (app.nets.empty()) {
        drawCentered("No networks found", 52, F_BODY, DIM);
        drawCentered("Press R to scan again", 70, F_SMALL, FAINT);
        return;
    }
    const int rowH = 15;
    const int rows = (H - HEADER_H - 2) / rowH;
    if (app.wifiSel < app.wifiTop) app.wifiTop = app.wifiSel;
    if (app.wifiSel >= app.wifiTop + rows) app.wifiTop = app.wifiSel - rows + 1;
    int y0 = HEADER_H + 2;
    for (int r = 0; r < rows && app.wifiTop + r < (int)app.nets.size(); r++) {
        const WifiNet& n = app.nets[app.wifiTop + r];
        int y = y0 + r * rowH;
        if (app.wifiTop + r == app.wifiSel) canvas.fillRect(0, y, W, rowH, SELBG);
        canvas.setFont(F_SMALL);
        canvas.setTextDatum(top_right);
        canvas.setTextColor(n.rssi > -60 ? GREEN : n.rssi > -75 ? AMBER : RED);
        String sig = String(n.rssi) + (n.open ? " open" : "");
        canvas.drawString(sig, W - 6, y + 3);
        int sw = canvas.textWidth(sig);
        canvas.setTextDatum(top_left);
        canvas.setFont(F_BODY);
        canvas.setTextColor(n.ssid == cfg.wifiSsid ? ORANGE : TEXT);
        canvas.drawString(fit(n.ssid, W - 16 - sw), 6, y + 1);
    }
    drawScrollbar(y0, H - y0, app.nets.size(), rows, app.wifiTop);
}

static void renderWifiPass() {
    canvas.fillScreen(BG);
    drawTitleBar("WiFi password");
    canvas.setFont(F_SMALL);
    canvas.setTextColor(DIM);
    canvas.drawString("Network", 6, 22);
    canvas.setFont(F_BOLD);
    canvas.setTextColor(TEXT);
    canvas.drawString(fit(app.wifiSsid, W - 12), 6, 34);
    canvas.drawRoundRect(4, 52, W - 8, 22, 3, ORANGE);
    canvas.setFont(F_BODY);
    String shown = app.wifiPass;
    while (shown.length() && canvas.textWidth(shown + "_") > W - 18) shown.remove(0, 1);
    canvas.drawString(shown + "_", 9, 57);
    canvas.setFont(F_SMALL);
    canvas.setTextColor(FAINT);
    canvas.drawString("Enter: connect   Del on empty: back", 6, 80);
    if (app.wifiMsg.length()) {
        canvas.setFont(F_BOLD);
        canvas.setTextColor(app.wifiMsg.startsWith("Conn") ? AMBER : RED);
        canvas.drawString(fit(app.wifiMsg, W - 12), 6, 100);
    }
}

static void renderNeedSetup() {
    canvas.fillScreen(BG);
    drawTitleBar("Connect your Etsy shop");
    canvas.setFont(F_BODY);
    canvas.setTextColor(TEXT);
    canvas.drawString("1. Plug this into your PC (USB)", 6, 22);
    canvas.drawString("2. On the PC run:", 6, 38);
    canvas.setTextColor(ORANGE);
    canvas.drawString("python tools/etsy_setup.py", 14, 53);
    canvas.setTextColor(TEXT);
    canvas.drawString("3. Log in to Etsy in the browser", 6, 68);
    canvas.setFont(F_SMALL);
    canvas.setTextColor(DIM);
    String w = WiFi.status() == WL_CONNECTED ? "WiFi: " + cfg.wifiSsid + " (" + WiFi.localIP().toString() + ")"
                                             : "WiFi: not connected";
    canvas.drawString(fit(w, W - 12), 6, 92);
    canvas.setTextColor(FAINT);
    canvas.drawString("W: change WiFi    Waiting for setup...", 6, 110);
}

static void renderSplash() {
    canvas.fillScreen(BG);
    canvas.setFont(&fonts::DejaVu24);
    canvas.setTextColor(ORANGE);
    canvas.setTextDatum(top_center);
    canvas.drawString("Etsy Orders", W / 2, 30);
    canvas.setTextDatum(top_left);
    drawCentered(app.splashTitle, 70, F_BOLD, TEXT);
    drawCentered(app.splashSub, 88, F_SMALL, DIM);
    drawCentered("v" FW_VERSION, 118, F_SMALL, FAINT);
}

static void drawToast() {
    if (!app.toast.length() || (int32_t)(app.toastUntil - millis()) <= 0) return;
    canvas.setFont(F_BOLD);
    String t = fit(app.toast, W - 28);
    int w = canvas.textWidth(t) + 16;
    int x = (W - w) / 2;
    int y = H - 24;
    canvas.fillRoundRect(x, y, w, 20, 5, PANEL);
    canvas.drawRoundRect(x, y, w, 20, 5, app.toastColor);
    canvas.setTextColor(app.toastColor);
    canvas.drawString(t, x + 8, y + 4);
}

void render() {
    switch (app.screen) {
        case Screen::Splash: renderSplash(); break;
        case Screen::List: renderList(); break;
        case Screen::Detail:
        case Screen::Doc: renderDoc(); break;
        case Screen::WifiScan: renderWifiScan(); break;
        case Screen::WifiPass: renderWifiPass(); break;
        case Screen::NeedSetup: renderNeedSetup(); break;
        case Screen::Tools:
        case Screen::Tool: tools::draw(); break;
    }
    drawToast();
    canvas.pushSprite(0, 0);
    deck::pushStatus();
}

}  // namespace ui
